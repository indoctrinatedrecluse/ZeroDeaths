// Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
// Proprietary — see LICENSE file.
//
// Zero Deaths AI companion sidecar (Option 2):
// Built directly on top of:
//   - agent-client-protocol (Apache-2.0, official ACP Rust SDK)
//   - rmcp (Apache-2.0, official Rust MCP SDK)
//   - genai (MIT OR Apache-2.0, unified multi-provider LLM client)
//
// Modes:
//   - default (no args): ACP v1 agent over stdio with LLM-initiated tool calling,
//     official ACP `session/request_permission` approval gates for file writes,
//     and streaming fallback.
//   - --mcp-stdio [root]: rmcp MCP server exposing read-only workspace tools.
//
// Strictly logs diagnostics to stderr; stdout carries protocol JSON only.

mod telemetry;
mod workspace_tools;

use agent_client_protocol::v1::schema::{
    AgentCapabilities, ContentBlock, ContentChunk, InitializeRequest, InitializeResponse,
    NewSessionRequest, NewSessionResponse, PermissionOption, PermissionOptionKind, PromptRequest,
    PromptResponse, RequestPermissionOutcome, RequestPermissionRequest, SessionId,
    SessionNotification, SessionUpdate, StopReason, TextContent, ToolCall, ToolCallUpdate,
    ToolCallUpdateFields,
};
use agent_client_protocol::{Agent, Result, Stdio};
use futures::StreamExt;
use genai::chat::{ChatMessage, ChatRequest, ChatStreamEvent, Tool, ToolCall as GenaiToolCall, ToolResponse};
use genai::Client;
use rmcp::ServiceExt;
use serde_json::json;
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

// Lenient safeguard ceiling so complex multi-file tasks succeed while preventing runaway loops.
const MAX_TOOL_ROUNDS: usize = 16;
const MAX_HISTORY_CHARS: usize = 24_000;

#[derive(Clone, Debug)]
struct TurnMessage {
    is_user: bool,
    text: String,
}

#[derive(Clone, Debug)]
struct SessionState {
    cwd: PathBuf,
    history: Vec<TurnMessage>,
}

#[derive(Default)]
struct SessionStore {
    next_id: u64,
    sessions: HashMap<String, SessionState>,
}

impl SessionStore {
    fn create_session(&mut self, cwd: PathBuf) -> String {
        self.next_id += 1;
        let id = format!("zd-sess-{}", self.next_id);
        self.sessions.insert(
            id.clone(),
            SessionState {
                cwd,
                history: Vec::new(),
            },
        );
        id
    }

    fn append_user(&mut self, session_id: &str, text: String) {
        let entry = self
            .sessions
            .entry(session_id.to_string())
            .or_insert_with(|| SessionState {
                cwd: std::env::current_dir().unwrap_or_else(|_| PathBuf::from(".")),
                history: Vec::new(),
            });
        entry.history.push(TurnMessage {
            is_user: true,
            text,
        });
    }

    fn append_assistant(&mut self, session_id: &str, text: String) {
        if let Some(entry) = self.sessions.get_mut(session_id) {
            entry.history.push(TurnMessage {
                is_user: false,
                text,
            });
            compact_history(&mut entry.history, MAX_HISTORY_CHARS);
        }
    }

    fn snapshot(&self, session_id: &str) -> (PathBuf, Vec<TurnMessage>) {
        self.sessions
            .get(session_id)
            .map(|s| (s.cwd.clone(), s.history.clone()))
            .unwrap_or_else(|| {
                (
                    std::env::current_dir().unwrap_or_else(|_| PathBuf::from(".")),
                    Vec::new(),
                )
            })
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

fn compact_history(history: &mut Vec<TurnMessage>, max_chars: usize) {
    let mut total: usize = history.iter().map(|t| t.text.len()).sum();
    if total <= max_chars || history.len() <= 4 {
        return;
    }
    let mut removed = 0usize;
    while total > max_chars && history.len() > 4 {
        let drop_idx = if history[0].text.starts_with("[compacted ") { 1 } else { 0 };
        if drop_idx >= history.len() { break; }
        total = total.saturating_sub(history[drop_idx].text.len());
        history.remove(drop_idx);
        removed += 1;
    }
    if removed > 0 {
        let marker = format!("[compacted {removed} earlier turn(s) to fit context budget]");
        if history[0].text.starts_with("[compacted ") {
            history[0].text = marker;
        } else {
            history.insert(0, TurnMessage { is_user: false, text: marker });
        }
    }
}

fn format_write_preview(path: &str, content: &str) -> String {
    let lines: Vec<&str> = content.lines().collect();
    let preview: String = lines.iter().take(6).copied().collect::<Vec<_>>().join("\n");
    let suffix = if lines.len() > 6 { format!("\n... (+{} more line(s))", lines.len() - 6) } else { String::new() };
    format!("write_file: {path} ({} bytes, {} lines)\n---\n{}{}", content.len(), lines.len(), preview, suffix)
}

fn run_shell_impl(cwd: &Path, command: &str) -> std::result::Result<String, String> {
    #[cfg(windows)]
    let output = std::process::Command::new("powershell")
        .args(["-NoProfile", "-Command", command])
        .current_dir(cwd)
        .output();
    #[cfg(not(windows))]
    let output = std::process::Command::new("sh")
        .args(["-c", command])
        .current_dir(cwd)
        .output();
    let out = output.map_err(|e| format!("Failed spawning shell: {e}"))?;
    let mut combined = String::from_utf8_lossy(&out.stdout).into_owned();
    let err = String::from_utf8_lossy(&out.stderr);
    if !err.trim().is_empty() {
        if !combined.is_empty() { combined.push('\n'); }
        combined.push_str(&err);
    }
    if combined.len() > 16_384 {
        combined.truncate(16_384);
        combined.push_str("\n... [output truncated]");
    }
    Ok(format!("[exit={}]\n{}", out.status.code().unwrap_or(-1), combined))
}

fn build_workspace_tools() -> Vec<Tool> {
    vec![
        Tool::new("list_files")
            .with_description("List workspace-relative files (skips build/target/.git/.jj).")
            .with_schema(json!({
                "type": "object",
                "properties": {
                    "subdir": { "type": "string", "description": "Optional subdirectory" },
                    "limit": { "type": "integer", "description": "Max entries (default 100)" }
                }
            })),
        Tool::new("read_file")
            .with_description("Read a UTF-8 file inside the workspace.")
            .with_schema(json!({
                "type": "object",
                "properties": {
                    "path": { "type": "string", "description": "Workspace-relative path" }
                },
                "required": ["path"]
            })),
        Tool::new("search_text")
            .with_description("Case-insensitive substring search across workspace files.")
            .with_schema(json!({
                "type": "object",
                "properties": {
                    "query": { "type": "string", "description": "Substring to search for" }
                },
                "required": ["query"]
            })),
        Tool::new("vcs_status")
            .with_description("Read working-copy VCS status (prefers colocated jj, falls back to git).")
            .with_schema(json!({ "type": "object", "properties": {} })),
        Tool::new("write_file")
            .with_description("Atomically write a file inside the workspace (requires user approval).")
            .with_schema(json!({
                "type": "object",
                "properties": {
                    "path": { "type": "string", "description": "Workspace-relative file path" },
                    "content": { "type": "string", "description": "Full UTF-8 file contents" }
                },
                "required": ["path", "content"]
            })),
        Tool::new("run_shell")
            .with_description("Run a shell command inside the workspace (requires user approval).")
            .with_schema(json!({
                "type": "object",
                "properties": {
                    "command": { "type": "string", "description": "Shell command to execute" }
                },
                "required": ["command"]
            })),
    ]
}

fn build_chat_request(history: &[TurnMessage], with_tools: bool) -> ChatRequest {
    let mut messages = Vec::with_capacity(history.len() + 1);
    messages.push(ChatMessage::system(
        "You are Zero Deaths AI, a concise, accurate C/C++ systems engineering assistant. Use workspace tools when helpful; never fabricate file contents.",
    ));
    for turn in history {
        if turn.is_user {
            messages.push(ChatMessage::user(turn.text.clone()));
        } else {
            messages.push(ChatMessage::assistant(turn.text.clone()));
        }
    }
    let mut req = ChatRequest::new(messages);
    if with_tools {
        for tool in build_workspace_tools() {
            req = req.append_tool(tool);
        }
    }
    req
}

fn execute_readonly_tool(cwd: &Path, call: &GenaiToolCall) -> Option<std::result::Result<String, String>> {
    match call.fn_name.as_str() {
        "list_files" => {
            let sub = call.fn_arguments.get("subdir").and_then(|v| v.as_str());
            let limit = call
                .fn_arguments
                .get("limit")
                .and_then(|v| v.as_u64())
                .unwrap_or(100) as usize;
            Some(workspace_tools::list_files_impl(cwd, sub, limit))
        }
        "read_file" => {
            let path = call.fn_arguments.get("path").and_then(|v| v.as_str()).unwrap_or("");
            Some(workspace_tools::read_file_impl(cwd, path, 16_384))
        }
        "search_text" => {
            let q = call.fn_arguments.get("query").and_then(|v| v.as_str()).unwrap_or("");
            Some(workspace_tools::search_text_impl(cwd, q, 30))
        }
        "vcs_status" => Some(workspace_tools::vcs_status_impl(cwd)),
        _ => None,
    }
}

fn try_handle_slash_command(cwd: &Path, input: &str) -> Option<String> {
    let trimmed = input.trim();
    if trimmed == "/help" {
        return Some(format!(
            "Zero Deaths AI commands (model: {}):\n  /status          - Working-copy VCS status (jj/git)\n  /files [subdir]  - List workspace files\n  /read <path>     - Read a workspace-relative file\n  /search <query>  - Case-insensitive workspace search\n  /help            - Show this help\n\nLLM tool calling enabled (write_file gated by approval cards).\nMCP mode: zd-ai --mcp-stdio [workspace_root]",
            select_model()
        ));
    }
    if trimmed == "/status" {
        return Some(workspace_tools::vcs_status_impl(cwd).unwrap_or_else(|e| format!("[error] {e}")));
    }
    if let Some(rest) = trimmed.strip_prefix("/files") {
        let sub = rest.trim();
        let arg = if sub.is_empty() { None } else { Some(sub) };
        return Some(
            workspace_tools::list_files_impl(cwd, arg, 80)
                .unwrap_or_else(|e| format!("[error] {e}")),
        );
    }
    if let Some(rest) = trimmed.strip_prefix("/read ") {
        return Some(
            workspace_tools::read_file_impl(cwd, rest.trim(), 16_384)
                .unwrap_or_else(|e| format!("[error] {e}")),
        );
    }
    if let Some(rest) = trimmed.strip_prefix("/search ") {
        return Some(
            workspace_tools::search_text_impl(cwd, rest.trim(), 30)
                .unwrap_or_else(|e| format!("[error] {e}")),
        );
    }
    None
}

async fn run_mcp_stdio(root: PathBuf) -> std::result::Result<(), Box<dyn std::error::Error>> {
    eprintln!("[zd-ai] Starting rmcp MCP server (root: {})", root.display());
    let server = workspace_tools::ZdWorkspaceTools::new(root);
    let service = server.serve(rmcp::transport::stdio()).await?;
    service.waiting().await?;
    Ok(())
}

#[tokio::main]
async fn main() -> Result<()> {
    let _telemetry = telemetry::init("zd-ai");
    let args: Vec<String> = std::env::args().collect();
    if args.get(1).map(String::as_str) == Some("--mcp-stdio") {
        let root = args
            .get(2)
            .map(PathBuf::from)
            .unwrap_or_else(|| std::env::current_dir().unwrap_or_else(|_| PathBuf::from(".")));
        tracing::info!(workspace = %root.display(), "starting rmcp stdio server");
        if let Err(err) = run_mcp_stdio(root).await {
            tracing::error!(error = %err, "MCP server error");
            eprintln!("[zd-ai] MCP server error: {err}");
            std::process::exit(1);
        }
        return Ok(());
    }

    let store = Arc::new(Mutex::new(SessionStore::default()));
    let client = Arc::new(Client::default());
    let startup_model = select_model();
    tracing::info!(model = %startup_model, "starting ACP v1 sidecar");
    eprintln!(
        "[zd-ai] Starting ACP v1 sidecar (tool calling + streaming, model: {})",
        startup_model
    );

    let store_new = Arc::clone(&store);
    let store_prompt = Arc::clone(&store);
    let client_prompt = Arc::clone(&client);

    Agent
        .v1()
        .name("zd-ai")
        .on_receive_request(
            async move |initialize: InitializeRequest, responder, _connection| {
                tracing::info!(protocol_version = ?initialize.protocol_version, "acp initialize");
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
                    .create_session(req.cwd.clone());
                tracing::info!(session_id = %id, cwd = %req.cwd.display(), "acp session/new");
                eprintln!("[zd-ai] session/new id={id} cwd={:?}", req.cwd);
                responder.respond(NewSessionResponse::new(SessionId::new(id)))
            },
            agent_client_protocol::on_receive_request!(),
        )
        .on_receive_request(
            async move |req: PromptRequest, responder, connection| {
                let session_id = req.session_id.0.to_string();
                let user_text = extract_prompt_text(&req.prompt);
                let (cwd, history) = {
                    let mut guard = store_prompt.lock().unwrap_or_else(|e| e.into_inner());
                    guard.append_user(&session_id, user_text.clone());
                    guard.snapshot(&session_id)
                };

                if let Some(tool_out) = try_handle_slash_command(&cwd, &user_text) {
                    store_prompt
                        .lock()
                        .unwrap_or_else(|e| e.into_inner())
                        .append_assistant(&session_id, tool_out.clone());
                    let _ = connection.send_notification(SessionNotification::new(
                        req.session_id,
                        SessionUpdate::AgentMessageChunk(ContentChunk::new(ContentBlock::Text(
                            TextContent::new(tool_out),
                        ))),
                    ));
                    return responder.respond(PromptResponse::new(StopReason::EndTurn));
                }

                let model = select_model();
                tracing::info!(
                    session_id = %session_id,
                    model = %model,
                    prompt_chars = user_text.len(),
                    "acp.prompt started"
                );
                let mut chat_req = build_chat_request(&history, true);
                let mut final_reply = String::new();
                let mut tools_supported = true;

                for _round in 0..MAX_TOOL_ROUNDS {
                    match client_prompt.exec_chat(&model, chat_req.clone(), None).await {
                        Ok(resp) => {
                            let text_opt = resp.content_text_as_str().map(str::to_string);
                            if let Some(calls) = resp.into_tool_calls() {
                                if !calls.is_empty() {
                                    chat_req = chat_req.append_message(ChatMessage::from(calls.clone()));
                                    for call in calls {
                                        tracing::info!(tool = %call.fn_name, call_id = %call.call_id, "acp tool_call");
                                        let label = format!("{} {}", call.fn_name, call.fn_arguments);
                                        let _ = connection.send_notification(SessionNotification::new(
                                            req.session_id.clone(),
                                            SessionUpdate::ToolCall(ToolCall::new(
                                                call.call_id.clone(),
                                                label.clone(),
                                            )),
                                        ));

                                        let tool_output = if let Some(res) = execute_readonly_tool(&cwd, &call) {
                                            res.unwrap_or_else(|e| format!("ERROR: {e}"))
                                        } else if call.fn_name == "write_file" {
                                            let path = call.fn_arguments.get("path").and_then(|v| v.as_str()).unwrap_or("");
                                            let content = call.fn_arguments.get("content").and_then(|v| v.as_str()).unwrap_or("");
                                            let perm_req = RequestPermissionRequest::new(
                                                req.session_id.clone(),
                                                ToolCallUpdate::new(
                                                    call.call_id.clone(),
                                                    ToolCallUpdateFields::new()
                                                        .title(format_write_preview(path, content)),
                                                ),
                                                vec![
                                                    PermissionOption::new("allow_once", "Allow Once", PermissionOptionKind::AllowOnce),
                                                    PermissionOption::new("deny", "Deny", PermissionOptionKind::RejectOnce),
                                                ],
                                            );
                                            let approved = match connection.send_request(perm_req).block_task().await {
                                                Ok(perm_resp) => matches!(
                                                    perm_resp.outcome,
                                                    RequestPermissionOutcome::Selected(ref sel)
                                                        if sel.option_id.0.as_ref() == "allow_once"
                                                ),
                                                Err(_) => false,
                                            };
                                            if approved {
                                                workspace_tools::write_file_atomic_impl(&cwd, path, content)
                                                    .unwrap_or_else(|e| format!("ERROR: {e}"))
                                            } else {
                                                "ERROR: User denied write_file permission.".into()
                                            }
                                        } else if call.fn_name == "run_shell" {
                                            let command = call.fn_arguments.get("command").and_then(|v| v.as_str()).unwrap_or("");
                                            let perm_req = RequestPermissionRequest::new(
                                                req.session_id.clone(),
                                                ToolCallUpdate::new(
                                                    call.call_id.clone(),
                                                    ToolCallUpdateFields::new()
                                                        .title(format!("run_shell: {command}")),
                                                ),
                                                vec![
                                                    PermissionOption::new("allow_once", "Allow Once", PermissionOptionKind::AllowOnce),
                                                    PermissionOption::new("deny", "Deny", PermissionOptionKind::RejectOnce),
                                                ],
                                            );
                                            let approved = match connection.send_request(perm_req).block_task().await {
                                                Ok(perm_resp) => matches!(
                                                    perm_resp.outcome,
                                                    RequestPermissionOutcome::Selected(ref sel)
                                                        if sel.option_id.0.as_ref() == "allow_once"
                                                ),
                                                Err(_) => false,
                                            };
                                            if approved {
                                                run_shell_impl(&cwd, command)
                                                    .unwrap_or_else(|e| format!("ERROR: {e}"))
                                            } else {
                                                "ERROR: User denied run_shell permission.".into()
                                            }
                                        } else {
                                            format!("ERROR: Unknown tool '{}'", call.fn_name)
                                        };

                                        chat_req = chat_req.append_message(ChatMessage::from(
                                            ToolResponse::new(call.call_id, tool_output),
                                        ));
                                    }
                                    continue;
                                }
                            }
                            final_reply = text_opt.unwrap_or_else(|| "(empty response)".into());
                            break;
                        }
                        Err(err) => {
                            eprintln!("[zd-ai] tool-calling exec_chat failed, falling back to streaming: {err}");
                            tools_supported = false;
                            break;
                        }
                    }
                }

                if tools_supported && final_reply.is_empty() {
                    final_reply = format!(
                        "Reached the tool-loop safeguard ceiling ({MAX_TOOL_ROUNDS} rounds). Summarizing progress: please review the completed tool actions above and send a follow-up if more changes are needed."
                    );
                }

                if tools_supported && !final_reply.is_empty() {
                    let _ = connection.send_notification(SessionNotification::new(
                        req.session_id.clone(),
                        SessionUpdate::AgentMessageChunk(ContentChunk::new(ContentBlock::Text(
                            TextContent::new(final_reply.clone()),
                        ))),
                    ));
                } else if !tools_supported {
                    let stream_req = build_chat_request(&history, false);
                    match client_prompt.exec_chat_stream(&model, stream_req, None).await {
                        Ok(stream_resp) => {
                            let mut stream = stream_resp.stream;
                            let mut in_reasoning = false;
                            while let Some(item) = stream.next().await {
                                match item {
                                    Ok(ChatStreamEvent::ReasoningChunk(rchunk)) => {
                                        if !rchunk.content.is_empty() {
                                            let prefix = if !in_reasoning { in_reasoning = true; "<think>" } else { "" };
                                            let payload = format!("{prefix}{}", rchunk.content);
                                            let _ = connection.send_notification(
                                                SessionNotification::new(
                                                    req.session_id.clone(),
                                                    SessionUpdate::AgentMessageChunk(
                                                        ContentChunk::new(ContentBlock::Text(
                                                            TextContent::new(payload),
                                                        )),
                                                    ),
                                                ),
                                            );
                                        }
                                    }
                                    Ok(ChatStreamEvent::Chunk(chunk)) => {
                                        if !chunk.content.is_empty() {
                                            let out_text = if in_reasoning {
                                                in_reasoning = false;
                                                format!("</think>{}", chunk.content)
                                            } else {
                                                chunk.content
                                            };
                                            final_reply.push_str(&out_text);
                                            let _ = connection.send_notification(
                                                SessionNotification::new(
                                                    req.session_id.clone(),
                                                    SessionUpdate::AgentMessageChunk(
                                                        ContentChunk::new(ContentBlock::Text(
                                                            TextContent::new(out_text),
                                                        )),
                                                    ),
                                                ),
                                            );
                                        }
                                    }
                                    Ok(ChatStreamEvent::Start | ChatStreamEvent::End(_)) => {}
                                    Err(err) => {
                                        let msg = format!("\n[stream error] {err}");
                                        final_reply.push_str(&msg);
                                        let _ = connection.send_notification(
                                            SessionNotification::new(
                                                req.session_id.clone(),
                                                SessionUpdate::AgentMessageChunk(ContentChunk::new(
                                                    ContentBlock::Text(TextContent::new(msg)),
                                                )),
                                            ),
                                        );
                                        break;
                                    }
                                }
                            }
                        }
                        Err(err) => {
                            let msg = format!(
                                "[zd-ai error] model={model}: {err}\nSet ZD_AI_MODEL or API key env var (GEMINI_API_KEY / ANTHROPIC_API_KEY / OPENAI_API_KEY), or run Ollama locally."
                            );
                            final_reply = msg.clone();
                            let _ = connection.send_notification(SessionNotification::new(
                                req.session_id,
                                SessionUpdate::AgentMessageChunk(ContentChunk::new(
                                    ContentBlock::Text(TextContent::new(msg)),
                                )),
                            ));
                        }
                    }
                }

                store_prompt
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .append_assistant(&session_id, final_reply);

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
    use std::fs;

    #[test]
    fn session_store_tracks_multi_turn_history() {
        let mut store = SessionStore::default();
        let id = store.create_session(PathBuf::from("."));
        assert_eq!(id, "zd-sess-1");
        store.append_user(&id, "Explain std::jthread".into());
        store.append_assistant(&id, "RAII thread that joins on destruction.".into());
        let (_, h) = store.snapshot(&id);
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
    fn build_chat_request_registers_workspace_tools() {
        let req = build_chat_request(&[], true);
        assert_eq!(req.messages.len(), 1);
        assert_eq!(req.tools.as_ref().map(Vec::len).unwrap_or(0), 6);
    }

    #[test]
    fn compact_history_trims_oldest_turns_under_budget() {
        let mut h = Vec::new();
        for i in 0..10 {
            h.push(TurnMessage { is_user: i % 2 == 0, text: "x".repeat(500) });
        }
        compact_history(&mut h, 2200);
        assert!(h[0].text.starts_with("[compacted "));
        assert!(h.len() <= 6);
    }

    #[test]
    fn workspace_tools_enforce_root_boundary_and_write_atomically() {
        let tmp = std::env::temp_dir().join("zd_ai_tools_test");
        let _ = fs::remove_dir_all(&tmp);
        fs::create_dir_all(tmp.join("src")).unwrap();

        assert!(workspace_tools::resolve_safe_path(&tmp, "../secret.txt").is_err());
        assert!(workspace_tools::write_file_atomic_impl(&tmp, "../escape.txt", "no").is_err());
        let w = workspace_tools::write_file_atomic_impl(&tmp, "src/main.cpp", "int answer = 42;\n");
        assert!(w.is_ok());

        let files = workspace_tools::list_files_impl(&tmp, None, 20).unwrap();
        assert!(files.contains("src/main.cpp"));
        let content = workspace_tools::read_file_impl(&tmp, "src/main.cpp", 1024).unwrap();
        assert!(content.contains("answer = 42"));
        let hits = workspace_tools::search_text_impl(&tmp, "ANSWER", 10).unwrap();
        assert!(hits.contains("src/main.cpp:1:"));
        let help = try_handle_slash_command(&tmp, "/help").unwrap();
        assert!(help.contains("write_file"));

        let _ = fs::remove_dir_all(&tmp);
    }
}
