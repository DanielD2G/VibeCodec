param([string]$Ndk = $env:ANDROID_NDK_HOME)
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    & .\tools\build-vbc2.ps1
    if (!$Ndk) {
        $Ndk = "$PWD\build\android-ndk-r29"
        $file = "build\android-ndk-r29-windows.zip"
        if (!(Test-Path -LiteralPath $file)) {
            curl.exe -fsSL --retry 2 "https://dl.google.com/android/repository/android-ndk-r29-windows.zip" -o $file
            if ($LASTEXITCODE) { throw "Download failed" }
        }
        if ((Get-FileHash $file).Hash -ne "4F83A1A87EA0D33AE2B43812CE27B768BE949BC78ACF90B955134D19E3068F1C") {
            throw "NDK SHA256 mismatch"
        }
        if (!(Test-Path "$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe")) {
            tar.exe -xf $file -C build android-ndk-r29/toolchains/llvm/prebuilt/windows-x86_64
            if ($LASTEXITCODE) { throw "NDK extraction failed" }
        }
    }
    $bin = "$Ndk\toolchains\llvm\prebuilt\windows-x86_64\bin"
    & "$bin\clang++.exe" --target=aarch64-linux-android31 -std=c++20 -O3 -fPIE -pie -static-libstdc++ -Iinclude compute/check.cpp compute/engine.cpp -lvulkan -o build/vbc2-arm64
    if ($LASTEXITCODE) { throw "NDK compilation failed" }
    & "$bin\llvm-readelf.exe" -h build/vbc2-arm64 | Select-String "AArch64"
    if ($LASTEXITCODE) { throw "ARM64 ELF validation failed" }
} finally {
    Pop-Location
}
