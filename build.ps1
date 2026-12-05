param([switch]$Test)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $options = @('-std=c++14', '-O2', '-Wall', '-Wextra', '-Wpedantic', '-Werror')
    $core = @('src/input.cpp', 'src/scheduler.cpp', 'src/datasets.cpp')
    & g++ @options src/main.cpp @core -o roomsync.exe
    if ($LASTEXITCODE -ne 0) { throw 'CLI build failed.' }
    & g++ @options src/server.cpp @core -o roomsync-web.exe -lws2_32
    if ($LASTEXITCODE -ne 0) { throw 'Web server build failed.' }
    if ($Test) {
        & g++ @options -Isrc tests/tests.cpp @core -o roomsync-tests.exe
        if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
        & .\roomsync-tests.exe
        if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
    }
} finally {
    Pop-Location
}
