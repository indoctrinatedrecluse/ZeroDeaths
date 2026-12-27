# Copyright (c) 2026 Abhishek Mitra (indoctrinatedrecluse). All Rights Reserved.
# Proprietary — see LICENSE file.
# Live end-to-end smoke verification of installed external tools used by Zero Deaths.

$ErrorActionPreference = "Continue"

# Refresh Machine + User PATH (plus common user tool locations and VS bundled CMake/Ninja)
$machinePath = [Environment]::GetEnvironmentVariable("Path", "Machine")
$userPath    = [Environment]::GetEnvironmentVariable("Path", "User")
$extraDirs   = New-Object System.Collections.Generic.List[string]
foreach ($d in @("C:\Program Files\LLVM\bin", (Join-Path $env:USERPROFILE ".local\bin"), (Join-Path $env:USERPROFILE ".cargo\bin"))) {
    if (Test-Path $d) { $extraDirs.Add($d) }
}
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $vsCmake = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
        $vsNinja = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
        if (Test-Path $vsCmake) { $extraDirs.Add($vsCmake) }
        if (Test-Path $vsNinja) { $extraDirs.Add($vsNinja) }
    }
}
# Ensure python3.dll is discoverable for LLVM lldb-dap on Windows
$pyRoot = Join-Path $env:LOCALAPPDATA "Python"
if (Test-Path $pyRoot) {
    $pyCore = Get-ChildItem -Path $pyRoot -Directory -Filter "pythoncore-*" -ErrorAction SilentlyContinue |
              Sort-Object Name -Descending |
              Where-Object { Test-Path (Join-Path $_.FullName "python3.dll") } |
              Select-Object -First 1
    if ($pyCore) { $extraDirs.Add($pyCore.FullName) }
}
$env:Path = ($extraDirs + @($machinePath, $userPath)) -join ";"

$results = New-Object System.Collections.Generic.List[object]

function Record-Result([string]$Name, [bool]$Ok, [string]$Detail) {
    $status = if ($Ok) { "PASS" } else { "FAIL" }
    $color  = if ($Ok) { "Green" } else { "Red" }
    Write-Host ("[{0}] {1,-16} {2}" -f $status, $Name, $Detail) -ForegroundColor $color
    $results.Add([pscustomobject]@{ Tool = $Name; Ok = $Ok; Detail = $Detail })
}

function Find-Tool([string]$Cmd) {
    $c = Get-Command $Cmd -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    return $null
}

$tmpRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("zd_live_verify_" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $tmpRoot -Force | Out-Null

try {
    Write-Host "`n=== Zero Deaths Live Tool Verification ===" -ForegroundColor Cyan
    Write-Host "Temp workspace: $tmpRoot`n"

    # Prepare tiny C++20 CMake project
    @'
cmake_minimum_required(VERSION 3.21)
project(zd_smoke LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_executable(zd_smoke main.cpp)
'@ | Set-Content -Path (Join-Path $tmpRoot "CMakeLists.txt") -Encoding UTF8

    @'
#include <iostream>
int add_nums(int a, int b) {
    return a + b;
}
int main() {
    int total = add_nums(20, 22);
    std::cout << "total=" << total << "\n";
    return total == 42 ? 0 : 1;
}
'@ | Set-Content -Path (Join-Path $tmpRoot "main.cpp") -Encoding UTF8

    @'
#include <iostream>
int add_nums(int a, int b) {
    return a + b;
}
int main() {
    int sum = add_nums(10, 32);
    std::cout << "sum=" << sum << "\n";
    return sum == 42 ? 0 : 1;
}
'@ | Set-Content -Path (Join-Path $tmpRoot "main_v2.cpp") -Encoding UTF8

    $cmakePath  = Find-Tool "cmake"
    $ninjaPath  = Find-Tool "ninja"
    $clangxx    = Find-Tool "clang++"
    $clangd     = Find-Tool "clangd"
    $clangFmt   = Find-Tool "clang-format"
    $clangTidy  = Find-Tool "clang-tidy"
    $lldbDap    = Find-Tool "lldb-dap"
    $jjPath     = Find-Tool "jj"
    $gitPath    = Find-Tool "git"
    $diffmPath  = Find-Tool "diffm"
    $difftPath  = Find-Tool "difft"
    $sgPath     = Find-Tool "sg"
    $tracyCap   = Find-Tool "tracy-capture"
    $semgrep    = Find-Tool "semgrep"

    # 1. CMake + Ninja + clang++ (-g) configure & build
    $buildDir = Join-Path $tmpRoot "build"
    if ($cmakePath -and $ninjaPath -and $clangxx) {
        $cfgOut = & $cmakePath -S $tmpRoot -B $buildDir -G Ninja "-DCMAKE_CXX_COMPILER=$clangxx" "-DCMAKE_BUILD_TYPE=Debug" 2>&1
        Record-Result "cmake+ninja" ($LASTEXITCODE -eq 0) (($cfgOut | Select-Object -Last 1) -join " ")
        $bldOut = & $cmakePath --build $buildDir 2>&1
        Record-Result "clang++" ($LASTEXITCODE -eq 0) (($bldOut | Select-Object -Last 1) -join " ")
        $exe = Join-Path $buildDir "zd_smoke.exe"
        if (Test-Path $exe) {
            $runOut = & $exe 2>&1
            Record-Result "smoke-run" ($LASTEXITCODE -eq 0 -and ($runOut -match "total=42")) ($runOut -join " ")
        } else {
            Record-Result "smoke-run" $false "zd_smoke.exe not produced"
        }
    } else {
        Record-Result "cmake+ninja" $false "Missing cmake/ninja/clang++"
    }

    # 2. clangd --check
    if ($clangd) {
        $mainCpp = Join-Path $tmpRoot "main.cpp"
        $out = & $clangd "--check=$mainCpp" "--compile-commands-dir=$buildDir" 2>&1
        $ok = ($LASTEXITCODE -eq 0)
        $ver = (& $clangd --version | Select-Object -First 1)
        Record-Result "clangd" $ok $ver
    } else {
        Record-Result "clangd" $false "not found"
    }

    # 3. clang-format
    if ($clangFmt) {
        $out = & $clangFmt --version 2>&1
        Record-Result "clang-format" ($LASTEXITCODE -eq 0) ($out -join " ")
    } else {
        Record-Result "clang-format" $false "not found"
    }

    # 4. clang-tidy
    if ($clangTidy) {
        $out = & $clangTidy --version 2>&1
        Record-Result "clang-tidy" ($LASTEXITCODE -eq 0) (($out | Select-Object -First 1) -join " ")
    } else {
        Record-Result "clang-tidy" $false "not found"
    }

    # 5. lldb-dap
    if ($lldbDap) {
        $out = & $lldbDap --version 2>&1
        Record-Result "lldb-dap" ($LASTEXITCODE -eq 0) (($out | Select-Object -First 1) -join " ")
    } else {
        Record-Result "lldb-dap" $false "not found"
    }

    # 6. Colocated jj + Git + parallel workspace + op log + undo
    if ($jjPath -and $gitPath) {
        Push-Location $tmpRoot
        try {
            & $jjPath git init --colocate 2>&1 | Out-Null
            $initOk = ($LASTEXITCODE -eq 0) -and (Test-Path ".jj") -and (Test-Path ".git")
            $wsDir = Join-Path (Split-Path $tmpRoot -Parent) ((Split-Path $tmpRoot -Leaf) + "_ws_agent")
            & $jjPath workspace add --name agent-smoke $wsDir 2>&1 | Out-Null
            $wsOk = ($LASTEXITCODE -eq 0) -and (Test-Path $wsDir)
            $stOut = & $jjPath status 2>&1
            $opOut = & $jjPath op log --limit 3 2>&1
            $undoOut = & $jjPath undo 2>&1
            $undoOk = ($LASTEXITCODE -eq 0)
            Record-Result "jj+git" ($initOk -and $wsOk -and $undoOk) "colocate=$initOk workspace=$wsOk undo=$undoOk"
            if (Test-Path $wsDir) {
                Remove-Item -Recurse -Force $wsDir -ErrorAction SilentlyContinue
            }
        } finally {
            Pop-Location
        }
    } else {
        Record-Result "jj+git" $false "Missing jj or git"
    }

    # 7. diffmantic (diffm)
    if ($diffmPath) {
        $m1 = Join-Path $tmpRoot "main.cpp"
        $m2 = Join-Path $tmpRoot "main_v2.cpp"
        $out = & $diffmPath -f json $m1 $m2 2>&1
        $ok = ($LASTEXITCODE -eq 0)
        $ver = (& $diffmPath --version 2>&1 | Select-Object -First 1)
        Record-Result "diffm" $ok "ver=$ver exit=$LASTEXITCODE"
    } else {
        Record-Result "diffm" $false "not found"
    }

    # 8. difftastic (difft)
    if ($difftPath) {
        $m1 = Join-Path $tmpRoot "main.cpp"
        $m2 = Join-Path $tmpRoot "main_v2.cpp"
        $out = & $difftPath --color=never $m1 $m2 2>&1
        $ver = (& $difftPath --version 2>&1 | Select-Object -First 1)
        Record-Result "difft" ($LASTEXITCODE -eq 0) "$ver"
    } else {
        Record-Result "difft" $false "not found"
    }

    # 9. ast-grep (sg)
    if ($sgPath) {
        $out = & $sgPath run --lang cpp --pattern 'return $A + $B;' --json (Join-Path $tmpRoot "main.cpp") 2>&1
        $ok = ($LASTEXITCODE -eq 0) -and (($out -join "`n") -match "add_nums|a \+ b")
        $ver = ((& $sgPath --version 2>&1 | Where-Object { $_ -match "ast-grep" } | Select-Object -First 1) -join "")
        if (-not $ver) { $ver = "found at $sgPath" }
        Record-Result "ast-grep (sg)" $ok $ver
    } else {
        Record-Result "ast-grep (sg)" $false "not found"
    }

    # 10. tracy-capture
    if ($tracyCap) {
        $out = & $tracyCap --help 2>&1
        Record-Result "tracy-capture" ($LASTEXITCODE -eq 0 -or ($out -join " ") -match "tracy|port|output") "found at $tracyCap"
    } else {
        Record-Result "tracy-capture" $false "not found"
    }

    # 11. semgrep
    if ($semgrep) {
        $out = & $semgrep --version 2>&1
        Record-Result "semgrep" ($LASTEXITCODE -eq 0) (($out | Select-Object -First 1) -join " ")
    } else {
        Record-Result "semgrep" $false "not found"
    }
} finally {
    Remove-Item -Recurse -Force $tmpRoot -ErrorAction SilentlyContinue
}

$passed = ($results | Where-Object { $_.Ok }).Count
$total  = $results.Count
Write-Host ("`nSummary: {0}/{1} checks passed." -f $passed, $total) -ForegroundColor Cyan
if ($passed -ne $total) { exit 1 }
exit 0
