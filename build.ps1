param(
    [switch]$Test,
    [string]$Compiler = 'g++'
)
$ErrorActionPreference = 'Stop'
$compilerPath = (Get-Command $Compiler -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (-not $compilerPath) {
    throw 'MinGW g++ was not found. Add its bin directory to PATH or pass -Compiler with the full path to g++.exe.'
}
Push-Location -LiteralPath $PSScriptRoot
try {
    $options = @('-std=c++14', '-O2', '-Wall', '-Wextra', '-Wpedantic', '-Werror')
    $core = @('src/input.cpp', 'src/scheduler.cpp', 'src/datasets.cpp')
    & $compilerPath @options src/main.cpp @core -o roomsync.exe
    if ($LASTEXITCODE -ne 0) { throw 'CLI build failed.' }
    & $compilerPath @options src/server.cpp @core -o roomsync-web.exe -lws2_32
    if ($LASTEXITCODE -ne 0) { throw 'Web server build failed.' }
    if ($Test) {
        & $compilerPath @options -Isrc tests/tests.cpp @core -o roomsync-tests.exe
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
        & .\roomsync-tests.exe
        if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
    }
} finally {
    Pop-Location
}
