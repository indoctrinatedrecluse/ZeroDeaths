// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0
//
// Zero Deaths AI companion sidecar (Option 2):
// Built directly on top of:
//   - agent-client-protocol (Apache-2.0, official ACP Rust SDK)
//   - genai (MIT OR Apache-2.0, unified multi-provider LLM client)
//
// Strictly logs diagnostics to stderr; stdout carries ACP JSON-RPC only.

use agent_client_protocol::v1::schema::{
    AgentCapabilities, ContentBlock, ContentChunk, InitializeRequest, InitializeResponse,
    NewSessionRequest, NewSessionResponse, PromptRequest, PromptResponse, SessionId,
    SessionNotification, SessionUpdate, StopReason, TextContent,
};
use agent_client_protocol::{Agent, Result, Stdio};
use genai::chat::{ChatMessage, ChatRequest};
use genai::Client;
use std::collections::HashMap;
use std::sync::{Arc, Mutex};

#[derive(Clone, Debug)]
struct TurnMessage {
    is_user: bool,
    text: String,
}

#[derive(Default)]
struct SessionStore {
    next_id: u64,
    sessions: HashMap<String, Vec<TurnMessage>>,
}

impl SessionStore {
    fn create_session(&mut self) -> String {
        self.next_id += 1;
        let id = format!("zd-sess-{}", self.next_id);
        self.sessions.insert(id.clone(), Vec::new());
        id
    }

    fn append_user(&mut self, session_id: &str, text: String) {
        self.sessions
            .entry(session_id.to_string())
            .or_default()
            .push(TurnMessage {
                is_user: true,
                text,
            });
    }

    fn append_assistant(&mut self, session_id: &str, text: String) {
        self.sessions
            .entry(session_id.to_string())
            .or_default()
            .push(TurnMessage {
                is_user: false,
                text,
            });
    }

    fn history(&self, session_id: &str) -> Vec<TurnMessage> {
        self.sessions.get(session_id).cloned().unwrap_or_default()
    }
}

fn select_model() -> String {
    if let Ok(explicit) = std::env::var("ZD_AI_MODEL") {
        let trimmed = explicit.trim();
        if !trimmed.is_empty() {
            return trimmed.to_string();
        }
    }
    if std::env::var("GEMINI_API_KEY").is_ok_and(|v| !v.trim().is_empty()) {
        return "gemini-2.0-flash".to_string();
    }
    if std::env::var("ANTHROPIC_API_KEY").is_ok_and(|v| !v.trim().is_empty()) {
        return "claude-3-5-sonnet-latest".to_string();
    }
    if std::env::var("OPENAI_API_KEY").is_ok_and(|v| !v.trim().is_empty()) {
        return "gpt-4o-mini".to_string();
    }
    // Local default via Ollama (zero cloud account required)
    "qwen2.5-coder:7b".to_string()
}

fn extract_prompt_text(blocks: &[ContentBlock]) -> String {
    let mut parts = Vec::new();
    for block in blocks {
        if let ContentBlock::Text(text) = block {
            parts.push(text.text.clone());
        }
    }
    parts.join("\n")
}

fn build_chat_request(history: &[TurnMessage]) -> ChatRequest {
    let mut messages = Vec::with_capacity(history.len() + 1);
    messages.push(ChatMessage::system(
        "You are Zero Deaths AI, a concise, accurate C/C++ systems engineering assistant.",
    ));
    for turn in history {
        if turn.is_user {
            messages.push(ChatMessage::user(turn.text.clone()));
        } else {
            messages.push(ChatMessage::assistant(turn.text.clone()));
        }
    }
    ChatRequest::new(messages)
}

#[tokio::main]
async fn main() -> Result<()> {
    let store = Arc::new(Mutex::new(SessionStore::default()));
    let client = Arc::new(Client::default());
    eprintln!(
        "[zd-ai] Starting ACP v1 sidecar (default model: {})",
        select_model()
    );

    let store_new = Arc::clone(&store);
    let store_prompt = Arc::clone(&store);
    let client_prompt = Arc::clone(&client);

    Agent
        .v1()
        .name("zd-ai")
        .on_receive_request(
            async move |initialize: InitializeRequest, responder, _connection| {
                eprintln!(
                    "[zd-ai] initialize protocol_version={:?}",
                    initialize.protocol_version
                );
                responder.respond(
                    InitializeResponse::new(initialize.protocol_version)
                        .agent_capabilities(AgentCapabilities::new()),
                )
            },
            agent_client_protocol::on_receive_request!(),
        )
        .on_receive_request(
            async move |req: NewSessionRequest, responder, _connection| {
                let id = store_new
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .create_session();
                eprintln!("[zd-ai] session/new id={id} cwd={:?}", req.cwd);
                responder.respond(NewSessionResponse::new(SessionId::new(id)))
            },
            agent_client_protocol::on_receive_request!(),
        )
        .on_receive_request(
            async move |req: PromptRequest, responder, connection| {
                let session_id = req.session_id.0.to_string();
                let user_text = extract_prompt_text(&req.prompt);
                let history = {
                    let mut guard = store_prompt.lock().unwrap_or_else(|e| e.into_inner());
                    guard.append_user(&session_id, user_text);
                    guard.history(&session_id)
                };

                let model = select_model();
                let chat_req = build_chat_request(&history);
                let reply_text = match client_prompt.exec_chat(&model, chat_req, None).await {
                    Ok(res) => res
                        .content_text_as_str()
                        .unwrap_or("(empty response)")
                        .to_string(),
                    Err(err) => format!(
                        "[zd-ai error] model={model}: {err}\nSet ZD_AI_MODEL or API key env var (GEMINI_API_KEY / ANTHROPIC_API_KEY / OPENAI_API_KEY), or run Ollama locally."
                    ),
                };

                store_prompt
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .append_assistant(&session_id, reply_text.clone());

                let _ = connection.send_notification(SessionNotification::new(
                    req.session_id,
                    SessionUpdate::AgentMessageChunk(ContentChunk::new(ContentBlock::Text(
                        TextContent::new(reply_text),
                    ))),
                ));

                responder.respond(PromptResponse::new(StopReason::EndTurn))
            },
            agent_client_protocol::on_receive_request!(),
        )
        .connect_to(Stdio::new())
        .await
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn session_store_tracks_multi_turn_history() {
        let mut store = SessionStore::default();
        let id = store.create_session();
        assert_eq!(id, "zd-sess-1");
        store.append_user(&id, "Explain std::jthread".into());
        store.append_assistant(&id, "RAII thread that joins on destruction.".into());
        let h = store.history(&id);
        assert_eq!(h.len(), 2);
        assert!(h[0].is_user);
        assert!(!h[1].is_user);
    }

    #[test]
    fn extract_prompt_text_joins_text_blocks() {
        let blocks = vec![
            ContentBlock::Text(TextContent::new("Line 1")),
            ContentBlock::Text(TextContent::new("Line 2")),
        ];
        assert_eq!(extract_prompt_text(&blocks), "Line 1\nLine 2");
    }

    #[test]
    fn build_chat_request_prepends_system_prompt() {
        let history = vec![
            TurnMessage {
                is_user: true,
                text: "hi".into(),
            },
            TurnMessage {
                is_user: false,
                text: "hello".into(),
            },
        ];
        let req = build_chat_request(&history);
        assert_eq!(req.messages.len(), 3);
    }
}
