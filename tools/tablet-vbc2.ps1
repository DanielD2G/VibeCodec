param(
    [string]$Clip = "out\nv12\cuts-0.vbc2",
    [ValidateRange(1,600)][int]$Seconds = 120,
    [string]$Adb = "C:\Program Files\DroidScreen\adb\adb.exe",
    [string]$Serial = "",
    [switch]$DryRun
)
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    if (!(Test-Path -LiteralPath $Clip)) { throw "Missing $Clip. Run tools/vbc2.py first." }
    if (!(Test-Path -LiteralPath build\vbc2-arm64)) { & .\tools\build-vbc2-android.ps1 }
    $files = @{
        "vbc2check" = "build\vbc2-arm64"
        "clip.vbc2" = $Clip
        "shaders/restore.spv" = "build\shaders\restore.spv"
        "shaders/unpalette.spv" = "build\shaders\unpalette.spv"
        "shaders/refresh.spv" = "build\shaders\refresh.spv"
        "shaders/nv12out.spv" = "build\shaders\nv12out.spv"
    }
    foreach ($file in $files.Values) {
        if (!(Test-Path -LiteralPath $file)) { throw "Missing $file" }
    }
    $result = & .\build\vbc2check.exe $Clip 0
    if ($LASTEXITCODE -or $result -notmatch 'digest=([0-9a-f]+)') { throw "Reference decode failed" }
    $digest = $Matches[1]
    Write-Output "PC $result"
    if ($DryRun) { return }
    $selection = @()
    if ($Serial) { $selection = @('-s', $Serial) }
    function Invoke-Vbc2Adb {
        & $Adb @selection @args
        if ($LASTEXITCODE) { throw "ADB command failed" }
    }
    $model = (Invoke-Vbc2Adb shell getprop ro.product.model).Trim()
    if ($model -notmatch "TB323FU") { throw "Expected Legion TB323FU. Got $model" }
    $foreground = Invoke-Vbc2Adb shell dumpsys activity activities | Select-String 'mResumedActivity|topResumedActivity'
    if ($foreground -match 'com.limelight.Game|com.clue.client/.+Game') { throw "Active stream" }
    $dir = '/data/local/tmp/vbc2-' + [guid]::NewGuid().ToString('N')
    $log = "out\tablet-vbc2-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
    Invoke-Vbc2Adb shell mkdir $dir
    try {
        Invoke-Vbc2Adb shell mkdir "$dir/shaders"
        foreach ($leaf in $files.Keys) {
            Invoke-Vbc2Adb push $files[$leaf] "$dir/$leaf"
        }
        Invoke-Vbc2Adb shell chmod 500 "$dir/vbc2check"
        Invoke-Vbc2Adb shell "$dir/vbc2check $dir/clip.vbc2 $Seconds $digest" | Tee-Object -FilePath $log
    } finally {
        foreach ($leaf in $files.Keys) { Invoke-Vbc2Adb shell rm -f "$dir/$leaf" }
        Invoke-Vbc2Adb shell rmdir "$dir/shaders" $dir
    }
} finally {
    Pop-Location
}
