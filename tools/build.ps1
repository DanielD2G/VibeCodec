$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$oldPath = $env:Path
Push-Location $root
try {
    if (Test-Path C:\msys64\ucrt64\bin\g++.exe) { $env:Path = "C:\msys64\ucrt64\bin;$env:Path" }
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE) { throw "CMake failed" }
    cmake --build build
    if ($LASTEXITCODE) { throw "Build failed" }
    ctest --test-dir build --output-on-failure
    if ($LASTEXITCODE) { throw "Tests failed" }
    python.exe -m unittest discover -s tests
    if ($LASTEXITCODE) { throw "Reader tests failed" }
} finally {
    Pop-Location
    $env:Path = $oldPath
}
