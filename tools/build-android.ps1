param([string]$Sdk = $env:ANDROID_HOME)
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    New-Item -Path build\classes -ItemType Directory -Force | Out-Null
    if ($Sdk) {
        $android = Join-Path $Sdk "platforms\android-35\android.jar"
        $d8 = Join-Path $Sdk "build-tools\36.0.0\lib\d8.jar"
    } else {
        $packages = @{
            "platform-35_r02.zip" = "0988CACAD01B38A18A47BAC14A0695F246BC76C1B06C0EEB8EB0DC825AB0C8E0"
            "build-tools_r36_windows.zip" = "AA1095CB14D83E483818A748A2C06FAAEB8E601561B06A356A119A1B2CA280D3"
        }
        foreach ($name in $packages.Keys) {
            $path = Join-Path "build" $name
            if (!(Test-Path -LiteralPath $path)) {
                curl.exe -fsSL --retry 2 "https://dl.google.com/android/repository/$name" -o $path
                if ($LASTEXITCODE) { throw "Download failed for $name" }
            }
            if ((Get-FileHash -LiteralPath $path).Hash -ne $packages[$name]) { throw "Invalid SHA256 for $name" }
            Expand-Archive -LiteralPath $path -DestinationPath build\sdk -Force
        }
        $android = "build\sdk\android-35\android.jar"
        $d8 = "build\sdk\android-16\lib\d8.jar"
    }
    $sources = (Get-ChildItem -LiteralPath android -Filter "*.java").FullName
    javac.exe --release 11 -encoding UTF-8 -cp $android -d build\classes @sources tests\BitstreamTest.java
    if ($LASTEXITCODE) { throw "javac failed" }
    jar.exe cf build\android-input.jar -C build\classes vibe
    if ($LASTEXITCODE) { throw "jar failed" }
    java.exe -cp $d8 com.android.tools.r8.D8 --min-api 31 --release --lib $android --output build\vibe-tablet.jar build\android-input.jar
    if ($LASTEXITCODE) { throw "D8 failed" }
    Write-Output "Ready: build\vibe-tablet.jar"
} finally {
    Pop-Location
}
