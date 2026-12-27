# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
# Verifies real ACP v1 stdio handshake against the built zd-ai Rust sidecar.

$ErrorActionPreference = "Stop"

$sidecarExe = "D:\Projects\ZeroDeaths\sidecar\zd-ai\target\debug\zd-ai.exe"
if (-not (Test-Path $sidecarExe)) {
    throw "zd-ai.exe not found at $sidecarExe — run cargo build --manifest-path sidecar/zd-ai/Cargo.toml"
}

$py = @'
import json, subprocess, sys

exe = sys.argv[1]
proc = subprocess.Popen(
    [exe],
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
        raise RuntimeError(f"EOF from zd-ai; stderr={proc.stderr.read()}")
    return json.loads(line)

try:
    send({
        "jsonrpc": "2.0",
        "id": 1,
        "method": "initialize",
        "params": {"protocolVersion": 1, "clientCapabilities": {}},
    })
    init_resp = recv()
    print("[PASS] initialize:", json.dumps(init_resp))
    assert init_resp.get("id") == 1 and "result" in init_resp

    send({
        "jsonrpc": "2.0",
        "id": 2,
        "method": "session/new",
        "params": {"cwd": r"D:\Projects\ZeroDeaths", "mcpServers": []},
    })
    sess_resp = recv()
    print("[PASS] session/new:", json.dumps(sess_resp))
    assert sess_resp.get("id") == 2 and sess_resp.get("result", {}).get("sessionId")
finally:
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except Exception:
        proc.kill()
'@

$tmpPy = Join-Path $env:TEMP "zd_verify_acp.py"
$py | Set-Content -Path $tmpPy -Encoding UTF8
try {
    & python $tmpPy $sidecarExe
    if ($LASTEXITCODE -ne 0) { throw "ACP handshake failed" }
} finally {
    Remove-Item -Force $tmpPy -ErrorAction SilentlyContinue
}
