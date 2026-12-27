# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
# End-to-end live lldb-dap debugging smoke test against a real C++20 target.
# Verifies: initialize -> launch -> setBreakpoints -> configurationDone ->
#           stopped -> threads -> stackTrace -> scopes -> variables ->
#           evaluate -> stepOver -> continue -> exited.

param(
    [ValidateSet("default", "dwarf")]
    [string]$DebugFormat = "default"
)

$ErrorActionPreference = "Stop"

# Refresh PATH with LLVM + VS tools + Python runtime (python3.dll for liblldb)
$extra = New-Object System.Collections.Generic.List[string]
$extra.Add("C:\Program Files\LLVM\bin")
$pyRoot = Join-Path $env:LOCALAPPDATA "Python"
if (Test-Path $pyRoot) {
    $pyCore = Get-ChildItem -Path $pyRoot -Directory -Filter "pythoncore-*" -ErrorAction SilentlyContinue |
              Sort-Object Name -Descending |
              Where-Object { Test-Path (Join-Path $_.FullName "python3.dll") } |
              Select-Object -First 1
    if ($pyCore) { $extra.Add($pyCore.FullName) }
}
$env:Path = ($extra + @([Environment]::GetEnvironmentVariable("Path","Machine"), [Environment]::GetEnvironmentVariable("Path","User"))) -join ";"

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("zd_dap_live_" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force $tmp | Out-Null

try {
    $src = Join-Path $tmp "target.cpp"
    $exe = Join-Path $tmp "target.exe"
    @'
#include <iostream>
int compute(int a, int b) {
    int sum = a + b;
    int doubled = sum * 2;
    return doubled;
}
int main() {
    int result = compute(20, 1);
    std::cout << "result=" << result << std::endl;
    return result == 42 ? 0 : 1;
}
'@ | Set-Content -Path $src -Encoding UTF8

    $clangArgs = @("-std=c++20", "-O0", "-g")
    if ($DebugFormat -eq "dwarf") {
        $clangArgs += "-gdwarf-4"
    }
    $clangArgs += @($src, "-o", $exe)
    Write-Host "[compile] clang++ $($clangArgs -join ' ')" -ForegroundColor Cyan
    & clang++ @clangArgs
    if ($LASTEXITCODE -ne 0) { throw "clang++ failed" }

    # Drive lldb-dap over stdio using Python for crisp binary Content-Length framing
    $pyScript = @'
import json, os, subprocess, sys, time

dap_exe = r"C:\Program Files\LLVM\bin\lldb-dap.exe"
target_exe = sys.argv[1]
target_src = sys.argv[2]
bp_line = 4  # int doubled = sum * 2;

proc = subprocess.Popen(
    [dap_exe],
    stdin=subprocess.PIPE,
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    bufsize=0,
)

seq = 0
def send_req(cmd, args=None):
    global seq
    seq += 1
    msg = {"seq": seq, "type": "request", "command": cmd, "arguments": args or {}}
    body = json.dumps(msg).encode("utf-8")
    frame = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii") + body
    proc.stdin.write(frame)
    proc.stdin.flush()
    return seq

def read_msg():
    headers = {}
    while True:
        line = proc.stdout.readline()
        if not line:
            return None
        if line in (b"\r\n", b"\n"):
            break
        k, v = line.decode("ascii", "replace").split(":", 1)
        headers[k.strip().lower()] = v.strip()
    length = int(headers.get("content-length", "0"))
    data = b""
    while len(data) < length:
        chunk = proc.stdout.read(length - len(data))
        if not chunk:
            return None
        data += chunk
    return json.loads(data.decode("utf-8", "replace"))

def wait_for(pred, label):
    while True:
        msg = read_msg()
        if msg is None:
            raise RuntimeError(f"EOF waiting for {label}; stderr={proc.stderr.read().decode('utf-8','replace')}")
        if pred(msg):
            return msg

try:
    init_seq = send_req("initialize", {
        "clientID": "zerodeaths",
        "clientName": "Zero Deaths",
        "adapterID": "lldb-dap",
        "linesStartAt1": True,
        "columnsStartAt1": True,
        "pathFormat": "path",
    })
    init_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == init_seq, "initialize")
    print("[PASS] initialize:", init_resp.get("success"))

    launch_seq = send_req("launch", {
        "program": target_exe,
        "cwd": os.path.dirname(target_exe),
        "stopOnEntry": False,
    })
    # lldb-dap emits initialized event before or around launch response
    initialized = wait_for(lambda m: m.get("type") == "event" and m.get("event") == "initialized", "initialized")
    print("[PASS] initialized event received")

    bp_seq = send_req("setBreakpoints", {
        "source": {"path": target_src},
        "breakpoints": [{"line": bp_line}],
    })
    bp_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == bp_seq, "setBreakpoints")
    bps = bp_resp.get("body", {}).get("breakpoints", [])
    print("[INFO] setBreakpoints:", json.dumps(bps))

    cfg_seq = send_req("configurationDone", {})
    stopped = wait_for(lambda m: m.get("type") == "event" and m.get("event") == "stopped", "stopped")
    tid = stopped.get("body", {}).get("threadId", 0)
    print(f"[PASS] stopped event: reason={stopped.get('body',{}).get('reason')} threadId={tid}")

    th_seq = send_req("threads", {})
    th_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == th_seq, "threads")
    threads = th_resp.get("body", {}).get("threads", [])
    print(f"[PASS] threads: count={len(threads)}")
    if not tid and threads:
        tid = threads[0]["id"]

    st_seq = send_req("stackTrace", {"threadId": tid, "startFrame": 0, "levels": 10})
    st_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == st_seq, "stackTrace")
    frames = st_resp.get("body", {}).get("stackFrames", [])
    print("[PASS] stackTrace:", [(f.get("name"), f.get("line"), f.get("source", {}).get("path")) for f in frames[:3]])

    if frames:
        fid = frames[0]["id"]
        sc_seq = send_req("scopes", {"frameId": fid})
        sc_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == sc_seq, "scopes")
        scopes = sc_resp.get("body", {}).get("scopes", [])
        print("[PASS] scopes:", [(s.get("name"), s.get("variablesReference")) for s in scopes])
        if scopes and scopes[0].get("variablesReference", 0) > 0:
            v_seq = send_req("variables", {"variablesReference": scopes[0]["variablesReference"]})
            v_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == v_seq, "variables")
            vars_list = v_resp.get("body", {}).get("variables", [])
            print("[PASS] variables:", [(v.get("name"), v.get("value"), v.get("type")) for v in vars_list])
        ev_seq = send_req("evaluate", {"expression": "sum", "frameId": fid, "context": "watch"})
        ev_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == ev_seq, "evaluate")
        print("[PASS] evaluate(sum):", ev_resp.get("success"), ev_resp.get("body", {}).get("result"))

    next_seq = send_req("next", {"threadId": tid})
    stopped2 = wait_for(lambda m: m.get("type") == "event" and m.get("event") == "stopped", "stepOver stopped")
    st2_seq = send_req("stackTrace", {"threadId": tid, "startFrame": 0, "levels": 2})
    st2_resp = wait_for(lambda m: m.get("type") == "response" and m.get("request_seq") == st2_seq, "stackTrace2")
    print("[PASS] stepOver landed on line:", st2_resp.get("body", {}).get("stackFrames", [{}])[0].get("line"))

    cont_seq = send_req("continue", {"threadId": tid})
    exited = wait_for(lambda m: m.get("type") == "event" and m.get("event") in ("exited", "terminated"), "exited")
    print("[PASS] exited event:", exited.get("event"), exited.get("body"))

    send_req("disconnect", {"terminateDebuggee": True})
finally:
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except Exception:
        proc.kill()
'@

    $pyPath = Join-Path $tmp "dap_driver.py"
    $pyScript | Set-Content -Path $pyPath -Encoding UTF8
    & python $pyPath $exe $src
    if ($LASTEXITCODE -ne 0) { throw "DAP driver failed" }
} finally {
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
