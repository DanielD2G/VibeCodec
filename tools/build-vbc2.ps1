$ErrorActionPreference = "Stop"
$oldPath = $env:Path
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    $env:Path = "$PWD\build\vk\ucrt64\bin;C:\msys64\ucrt64\bin;$oldPath"
    $packages = @{
        "glslang-16.6.0-1" = "74742908B850637E4F0710CD9630F511B0DEF5B0F18D653CF9657197758BDA82"
        "shaderc-2026.4-1" = "A4AD271F76ACD2307ED67738770B30D6486BD3C7ACFF63BA83DD13E56CE9AB82"
        "spirv-tools-3~1.4.363.0-1" = "D31D67FE918AEEE21D1E930FD96360856A60146D23094E4AE8BAF071A4049AAA"
        "vulkan-headers-1~1.4.363.0-1" = "BE602B2657CACE531316E78B1EDA4087E8F7F84EBB877F08FBA198A2DB06406A"
        "vulkan-loader-1~1.4.363.0-1" = "065076FE13D39AB97EEA4740596426D5AE741B5044E48E1C9495D04835C92DBE"
    }
    New-Item -Path build\vk -ItemType Directory -Force | Out-Null
    foreach ($package in $packages.Keys) {
        $name = "mingw-w64-ucrt-x86_64-$package-any.pkg.tar.zst"
        $file = "build\vk\$name"
        if (!(Test-Path -LiteralPath $file)) {
            curl.exe -fsSL --retry 2 "https://mirror.msys2.org/mingw/ucrt64/$name" -o $file
            if ($LASTEXITCODE) { throw "Download failed for $name" }
        }
        if ((Get-FileHash -LiteralPath $file).Hash -ne $packages[$package]) { throw "Invalid SHA256 for $name" }
        & C:\msys64\usr\bin\tar.exe -xf $file -C build/vk ucrt64
        if ($LASTEXITCODE) { throw "Extraction failed for $name" }
    }
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVBC2=ON
    if ($LASTEXITCODE) { throw "CMake failed" }
    cmake --build build
    if ($LASTEXITCODE) { throw "Build failed" }
    foreach ($shader in Get-ChildItem build\shaders\*.spv) {
        spirv-val.exe --target-env vulkan1.1 $shader.FullName
        if ($LASTEXITCODE) { throw "Invalid SPIR-V $shader" }
    }
    ctest --test-dir build --output-on-failure
    if ($LASTEXITCODE) { throw "Tests failed" }
} finally {
    $env:Path = $oldPath
    Pop-Location
}
