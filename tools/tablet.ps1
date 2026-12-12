param(
    [ValidateSet('mixed', 'zoom', 'pan', 'pattern', 'noise')][string]$Scene = 'mixed',
    [ValidateRange(1,600)][int]$Seconds = 120,
    [string]$Adb = "C:\Program Files\DroidScreen\adb\adb.exe",
    [string]$Serial = "",
    [switch]$DryRun
)
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    $jar = 'build\vibe-tablet.jar'
    if (!(Test-Path -LiteralPath $jar)) { & .\tools\build-android.ps1 }
    $clips = @("out\$Scene-baseline-0.vbc", "out\$Scene-vibe-0.vbc")
    foreach ($path in $clips) {
        if (!(Test-Path -LiteralPath $path)) { throw "Missing $path. Run tools/bench.py first." }
    }
    java.exe -cp build\classes BitstreamTest @clips
    if ($LASTEXITCODE) { throw "Invalid VBC1 clip" }
    if ($DryRun) { return }
    $selection = @()
    if ($Serial) { $selection = @('-s', $Serial) }
    function Invoke-VibeAdb {
        & $Adb @selection @args
        if ($LASTEXITCODE) { throw "ADB command failed" }
    }
    $model = (Invoke-VibeAdb shell getprop ro.product.model).Trim()
    if ($model -notmatch "TB323FU") { throw "Expected Legion TB323FU. Got $model" }
    $foreground = Invoke-VibeAdb shell dumpsys activity activities | Select-String 'mResumedActivity|topResumedActivity'
    if ($foreground -match 'com.limelight.Game|com.clue.client/.+Game') { throw "Active stream" }
    $dir = '/data/local/tmp/vibe-' + [guid]::NewGuid().ToString('N')
    $log = "out\tablet-$Scene-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
    Invoke-VibeAdb shell mkdir $dir
    try {
        Invoke-VibeAdb push $jar "$dir/bench.jar"
        Invoke-VibeAdb shell chmod 444 "$dir/bench.jar"
        foreach ($path in $clips) {
            $leaf = Split-Path $path -Leaf
            Invoke-VibeAdb push $path "$dir/$leaf"
        }
        foreach ($index in 0,1,1,0) {
            $leaf = Split-Path $clips[$index] -Leaf
            $leaf | Tee-Object -FilePath $log -Append
            Invoke-VibeAdb shell "CLASSPATH=$dir/bench.jar app_process /system/bin vibe.Tablet $dir/$leaf $Seconds" |
                Tee-Object -FilePath $log -Append
        }
    } finally {
        foreach ($leaf in "bench.jar","$Scene-baseline-0.vbc","$Scene-vibe-0.vbc") {
            Invoke-VibeAdb shell rm -f "$dir/$leaf"
        }
        Invoke-VibeAdb shell rmdir $dir
    }
} finally {
    Pop-Location
}
