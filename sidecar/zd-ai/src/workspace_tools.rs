// Copyright 2026 ZeroDeaths Contributors
// SPDX-License-Identifier: Apache-2.0
//
// Read-only workspace inspection tools exposed via the official `rmcp` (Apache-2.0)
// MCP server (`zd-ai --mcp-stdio [root]`) and usable inside ACP slash commands.

use rmcp::handler::server::router::tool::ToolRouter;
use rmcp::handler::server::wrapper::Parameters;
use rmcp::model::{CallToolResult, ContentBlock, ServerCapabilities, ServerConfig};
use rmcp::{schemars, tool, tool_handler, tool_router, ErrorData as McpError, ServerHandler};
use serde::Deserialize;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::process::Command;

const SKIP_DIRS: &[&str] = &[".git", ".jj", "build", "target", "dist", "node_modules", ".vs"];

/// Resolves `relative` safely inside `root`, rejecting absolute paths outside
/// `root` and any `..` traversal segments.
pub fn resolve_safe_path(root: &Path, relative: &str) -> Result<PathBuf, String> {
    let rel_path = Path::new(relative);
    if rel_path.is_absolute() {
        return Err("Absolute paths are not allowed; pass a workspace-relative path.".into());
    }
    for comp in rel_path.components() {
        if matches!(comp, Component::ParentDir) {
            return Err("Path traversal ('..') is not allowed.".into());
        }
    }
    let joined = root.join(rel_path);
    let canon_root = root
        .canonicalize()
        .map_err(|e| format!("Invalid workspace root: {e}"))?;
    let canon_target = joined
        .canonicalize()
        .map_err(|e| format!("Path not found ({relative}): {e}"))?;
    if !canon_target.starts_with(&canon_root) {
        return Err("Resolved path escapes workspace root.".into());
    }
    Ok(canon_target)
}

fn collect_files(root: &Path, dir: &Path, out: &mut Vec<String>, limit: usize) {
    if out.len() >= limit {
        return;
    }
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    let mut paths: Vec<PathBuf> = entries.filter_map(|e| e.ok().map(|x| x.path())).collect();
    paths.sort();
    for path in paths {
        if out.len() >= limit {
            break;
        }
        let name = path.file_name().and_then(|n| n.to_str()).unwrap_or("");
        if path.is_dir() {
            if SKIP_DIRS.contains(&name) {
                continue;
            }
            collect_files(root, &path, out, limit);
        } else if path.is_file() {
            if let Ok(rel) = path.strip_prefix(root) {
                out.push(rel.to_string_lossy().replace('\\', "/"));
            }
        }
    }
}

pub fn list_files_impl(root: &Path, subdir: Option<&str>, limit: usize) -> Result<String, String> {
    let cap = limit.clamp(1, 500);
    let start = match subdir {
        Some(s) if !s.trim().is_empty() && s.trim() != "." => resolve_safe_path(root, s.trim())?,
        _ => root.to_path_buf(),
    };
    let mut files = Vec::new();
    collect_files(root, &start, &mut files, cap);
    if files.is_empty() {
        return Ok("(no files found)".into());
    }
    Ok(files.join("\n"))
}

pub fn read_file_impl(root: &Path, rel_path: &str, max_bytes: usize) -> Result<String, String> {
    let target = resolve_safe_path(root, rel_path)?;
    let bytes = fs::read(&target).map_err(|e| format!("Failed reading {rel_path}: {e}"))?;
    let cap = max_bytes.clamp(64, 65_536);
    let truncated = bytes.len() > cap;
    let slice = if truncated { &bytes[..cap] } else { &bytes[..] };
    let mut text = String::from_utf8_lossy(slice).into_owned();
    if truncated {
        text.push_str(&format!("\n\n... [truncated at {cap} bytes]"));
    }
    Ok(text)
}

pub fn search_text_impl(root: &Path, query: &str, max_results: usize) -> Result<String, String> {
    let q = query.trim();
    if q.is_empty() {
        return Err("Search query cannot be empty.".into());
    }
    let q_lower = q.to_lowercase();
    let cap = max_results.clamp(1, 100);
    let mut files = Vec::new();
    collect_files(root, root, &mut files, 500);

    let mut hits = Vec::new();
    for rel in files {
        if hits.len() >= cap {
            break;
        }
        let full = root.join(&rel);
        let Ok(content) = fs::read_to_string(&full) else {
            continue;
        };
        for (idx, line) in content.lines().enumerate() {
            if line.to_lowercase().contains(&q_lower) {
                hits.push(format!("{rel}:{}: {}", idx + 1, line.trim()));
                if hits.len() >= cap {
                    break;
                }
            }
        }
    }
    if hits.is_empty() {
        return Ok(format!("No matches for '{q}'."));
    }
    Ok(hits.join("\n"))
}

pub fn vcs_status_impl(root: &Path) -> Result<String, String> {
    if root.join(".jj").is_dir() {
        if let Ok(out) = Command::new("jj").arg("status").current_dir(root).output() {
            if out.status.success() {
                return Ok(String::from_utf8_lossy(&out.stdout).into_owned());
            }
        }
    }
    let out = Command::new("git")
        .args(["status", "--short"])
        .current_dir(root)
        .output()
        .map_err(|e| format!("Failed running git status: {e}"))?;
    if !out.status.success() {
        return Err(String::from_utf8_lossy(&out.stderr).into_owned());
    }
    let text = String::from_utf8_lossy(&out.stdout).into_owned();
    if text.trim().is_empty() {
        Ok("(clean working copy)".into())
    } else {
        Ok(text)
    }
}

pub fn write_file_atomic_impl(root: &Path, rel_path: &str, content: &str) -> Result<String, String> {
    let rel = Path::new(rel_path);
    if rel.is_absolute() {
        return Err("Absolute paths are not allowed; pass a workspace-relative path.".into());
    }
    for comp in rel.components() {
        if matches!(comp, Component::ParentDir) {
            return Err("Path traversal ('..') is not allowed.".into());
        }
    }
    let file_name = rel
        .file_name()
        .ok_or_else(|| "Target path must include a filename.".to_string())?;
    let canon_root = root
        .canonicalize()
        .map_err(|e| format!("Invalid workspace root: {e}"))?;
    let parent_rel = rel.parent().unwrap_or_else(|| Path::new(""));
    let parent_abs = if parent_rel.as_os_str().is_empty() {
        canon_root.clone()
    } else {
        let joined = root.join(parent_rel);
        fs::create_dir_all(&joined).map_err(|e| format!("Failed creating directories: {e}"))?;
        joined
            .canonicalize()
            .map_err(|e| format!("Invalid parent directory: {e}"))?
    };
    if !parent_abs.starts_with(&canon_root) {
        return Err("Resolved path escapes workspace root.".into());
    }
    let target = parent_abs.join(file_name);
    let tmp = parent_abs.join(format!("{}.zd-tmp", file_name.to_string_lossy()));
    fs::write(&tmp, content.as_bytes()).map_err(|e| format!("Failed writing temp file: {e}"))?;
    if let Err(e) = fs::rename(&tmp, &target) {
        let _ = fs::remove_file(&tmp);
        return Err(format!("Failed renaming temp file: {e}"));
    }
    Ok(format!("Wrote {} bytes to {}", content.len(), rel_path))
}

#[derive(Debug, Deserialize, schemars::JsonSchema)]
pub struct ListFilesArgs {
    #[schemars(description = "Optional workspace-relative subdirectory to list")]
    pub subdir: Option<String>,
    #[schemars(description = "Maximum number of files to return (default 100, max 500)")]
    pub limit: Option<usize>,
}

#[derive(Debug, Deserialize, schemars::JsonSchema)]
pub struct ReadFileArgs {
    #[schemars(description = "Workspace-relative path to read")]
    pub path: String,
    #[schemars(description = "Maximum bytes to return (default 16384, max 65536)")]
    pub max_bytes: Option<usize>,
}

#[derive(Debug, Deserialize, schemars::JsonSchema)]
pub struct SearchTextArgs {
    #[schemars(description = "Case-insensitive substring query")]
    pub query: String,
    #[schemars(description = "Maximum number of matching lines (default 30, max 100)")]
    pub max_results: Option<usize>,
}

#[derive(Clone)]
pub struct ZdWorkspaceTools {
    root: PathBuf,
    #[allow(dead_code)]
    tool_router: ToolRouter<Self>,
}

#[tool_router]
impl ZdWorkspaceTools {
    pub fn new(root: PathBuf) -> Self {
        Self {
            root,
            tool_router: Self::tool_router(),
        }
    }

    #[tool(description = "List files inside the Zero Deaths workspace (skips build/target/.git/.jj).")]
    async fn list_files(
        &self,
        Parameters(args): Parameters<ListFilesArgs>,
    ) -> Result<CallToolResult, McpError> {
        let out = list_files_impl(&self.root, args.subdir.as_deref(), args.limit.unwrap_or(100))
            .map_err(|e| McpError::invalid_params(e, None))?;
        Ok(CallToolResult::success(vec![ContentBlock::text(out)]))
    }

    #[tool(description = "Read a UTF-8 file inside the Zero Deaths workspace safely.")]
    async fn read_file(
        &self,
        Parameters(args): Parameters<ReadFileArgs>,
    ) -> Result<CallToolResult, McpError> {
        let out = read_file_impl(&self.root, &args.path, args.max_bytes.unwrap_or(16_384))
            .map_err(|e| McpError::invalid_params(e, None))?;
        Ok(CallToolResult::success(vec![ContentBlock::text(out)]))
    }

    #[tool(description = "Case-insensitive substring search across files in the Zero Deaths workspace.")]
    async fn search_text(
        &self,
        Parameters(args): Parameters<SearchTextArgs>,
    ) -> Result<CallToolResult, McpError> {
        let out = search_text_impl(&self.root, &args.query, args.max_results.unwrap_or(30))
            .map_err(|e| McpError::invalid_params(e, None))?;
        Ok(CallToolResult::success(vec![ContentBlock::text(out)]))
    }

    #[tool(description = "Read working-copy VCS status (prefers colocated jj, falls back to git).")]
    async fn vcs_status(&self) -> Result<CallToolResult, McpError> {
        let out = vcs_status_impl(&self.root)
            .map_err(|e| McpError::internal_error(e, None))?;
        Ok(CallToolResult::success(vec![ContentBlock::text(out)]))
    }
}

#[tool_handler]
impl ServerHandler for ZdWorkspaceTools {
    fn get_info(&self) -> ServerConfig {
        ServerConfig::new(ServerCapabilities::builder().enable_tools().build())
            .with_instructions("Zero Deaths read-only workspace inspection tools (MCP).")
    }
}
