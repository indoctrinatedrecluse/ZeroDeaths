# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
# Verifies real rmcp MCP stdio server handshake & tool discovery on zd-ai.exe --mcp-stdio.

$ErrorActionPreference = "Stop"

$sidecarExe = "D:\Projects\ZeroDeaths\sidecar\zd-ai\target\debug\zd-ai.exe"
if (-not (Test-Path $sidecarExe)) {
    throw "zd-ai.exe not found at $sidecarExe — run cargo build --manifest-path sidecar/zd-ai/Cargo.toml"
}

$py = @'
import json, subprocess, sys

exe = sys.argv[1]
root = sys.argv[2]
proc = subprocess.Popen(
    [exe, "--mcp-stdio", root],
    stdin=subprocess.PIPE,
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    text=True,
    encoding="utf-8",
    bufsize=1,
)

def send(obj):
    proc.stdin.write(json.dumps(obj) + "\n")
    proc.stdin.flush()

def recv():
    line = proc.stdout.readline()
    if not line:
        raise RuntimeError(f"EOF from zd-ai --mcp-stdio; stderr={proc.stderr.read()}")
    return json.loads(line)

try:
    send({
        "jsonrpc": "2.0",
        "id": 1,
        "method": "initialize",
        "params": {
            "protocolVersion": "2025-03-26",
            "capabilities": {},
            "clientInfo": {"name": "zd-verify", "version": "0.1.0"},
        },
    })
    init_resp = recv()
    print("[PASS] mcp initialize:", init_resp.get("result", {}).get("serverInfo"))
    assert init_resp.get("id") == 1 and "result" in init_resp

    send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    send({"jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": {}})
    tools_resp = recv()
    names = [t.get("name") for t in tools_resp.get("result", {}).get("tools", [])]
    print("[PASS] mcp tools/list:", names)
    for required in ("list_files", "read_file", "search_text", "vcs_status"):
        assert required in names, f"missing tool: {required}"

    send({
        "jsonrpc": "2.0",
        "id": 3,
        "method": "tools/call",
        "params": {"name": "read_file", "arguments": {"path": "NOTICE", "max_bytes": 256}},
    })
    call_resp = recv()
    content = call_resp.get("result", {}).get("content", [{}])[0].get("text", "")
    assert "Zero Deaths" in content
    print("[PASS] mcp tools/call(read_file NOTICE): ok")
finally:
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except Exception:
        proc.kill()
'@

$tmpPy = Join-Path $env:TEMP "zd_verify_mcp.py"
$py | Set-Content -Path $tmpPy -Encoding UTF8
try {
    & python $tmpPy $sidecarExe "D:\Projects\ZeroDeaths"
    if ($LASTEXITCODE -ne 0) { throw "MCP verification failed" }
} finally {
    Remove-Item -Force $tmpPy -ErrorAction SilentlyContinue
}
