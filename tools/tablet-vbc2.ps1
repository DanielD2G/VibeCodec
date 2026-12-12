param(
    [string]$Clip = "out\nv12\cuts-0.vbc2",
    [ValidateRange(1,600)][int]$Seconds = 120,
    [string]$Adb = "C:\Program Files\DroidScreen\adb\adb.exe",
    [string]$Serial = "",
    [switch]$Compare,
    [ValidateRange(1,8)][int]$Repeat = 1,
    [string]$HevcClip = "out\nv12\cuts-vbc1-0.vbc",
    [switch]$DryRun
)
$ErrorActionPreference = "Stop"
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    if ($Compare -and $Repeat -ne 1) { throw "Use either -Compare or -Repeat" }
    if (!(Test-Path -LiteralPath $Clip)) { throw "Missing $Clip. Run tools/vbc2.py first." }
    if (!(Test-Path -LiteralPath build\vbc2-arm64)) { & .\tools\build-vbc2-android.ps1 }
    $files = @{
        "vbc2check" = "build\vbc2-arm64"
        "clip.vbc2" = $Clip
        "shaders/restore16.spv" = "build\shaders\restore16.spv"
        "shaders/restore.spv" = "build\shaders\restore.spv"
        "shaders/unpalette.spv" = "build\shaders\unpalette.spv"
        "shaders/refresh.spv" = "build\shaders\refresh.spv"
        "shaders/nv12out.spv" = "build\shaders\nv12out.spv"
    }
    if ($Compare) {
        if (!(Test-Path -LiteralPath build\vibe-tablet.jar)) { & .\tools\build-android.ps1 }
        $files['hevc.jar'] = "build\vibe-tablet.jar"
        $files['hevc.vbc'] = $HevcClip
    }
    foreach ($file in $files.Values) {
        if (!(Test-Path -LiteralPath $file)) { throw "Missing $file" }
    }
    $result = & .\build\vbc2check.exe $Clip 0
    if ($LASTEXITCODE -or $result -notmatch 'digest=([0-9a-f]+)') { throw "Reference decode failed" }
    $digest = $Matches[1]
    Write-Output "PC $result"
    if ($Compare) {
        $hevc = java.exe -cp build\classes BitstreamTest $HevcClip
        if ($LASTEXITCODE -or $hevc -notmatch 'ticks=(\d+) holds=0$') { throw "Use a VBC1 clip without HOLD" }
        $count = $Matches[1]
        if ($result -notmatch "^frames=$count ") { throw "Different clip lengths" }
    }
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
    $folder = "out\tablet-vbc2-$(Get-Date -Format yyyyMMdd-HHmmss)"
    New-Item $folder -ItemType Directory | Out-Null
    $log = "$folder\log.txt"
    "model=$model seconds=$Seconds $result repeats=$Repeat" | Tee-Object -FilePath $log
    foreach ($key in $files.Keys) {
        "$key $((Get-FileHash -LiteralPath $files[$key]).Hash)" | Add-Content -LiteralPath $log
    }
    Invoke-Vbc2Adb shell mkdir $dir
    try {
        Invoke-Vbc2Adb shell mkdir "$dir/shaders"
        foreach ($leaf in $files.Keys) {
            Invoke-Vbc2Adb push $files[$leaf] "$dir/$leaf"
        }
        Invoke-Vbc2Adb shell chmod 500 "$dir/vbc2check"
        $order = @('vbc2') * $Repeat
        if ($Compare) {
            Invoke-Vbc2Adb shell chmod 444 "$dir/hevc.jar"
            $order = @('vbc1','vbc2','vbc2','vbc1')
        }
        for ($i=0; $i -lt $order.Count; $i++) {
            $name = "$i-$($order[$i])"
            $foreground = Invoke-Vbc2Adb shell dumpsys activity activities | Select-String 'mResumedActivity|topResumedActivity'
            if ($foreground -match 'com.limelight.Game|com.clue.client/.+Game') { throw "Active stream" }
            "leg=$name" | Tee-Object -FilePath $log -Append
            Invoke-Vbc2Adb shell "dumpsys power | grep 'mWakefulness='; dumpsys battery | grep temperature; dumpsys thermalservice | grep 'Thermal Status' || true" |
                Tee-Object -FilePath $log -Append
            if ($order[$i] -eq 'vbc1') {
                $line = "CLASSPATH=$dir/hevc.jar app_process /system/bin vibe.Tablet $dir/hevc.vbc $Seconds $dir/timing.csv"
            } else {
                $line = "VBC_SAMPLES=$dir/timing.csv $dir/vbc2check $dir/clip.vbc2 $Seconds $digest"
            }
            Invoke-Vbc2Adb shell $line | Tee-Object -FilePath $log -Append
            Invoke-Vbc2Adb pull "$dir/timing.csv" "$folder\$name.csv"
            Invoke-Vbc2Adb shell rm -f "$dir/timing.csv"
        }
        Write-Output "Saved $folder"
    } finally {
        Invoke-Vbc2Adb shell rm -f "$dir/timing.csv"
        foreach ($leaf in $files.Keys) { Invoke-Vbc2Adb shell rm -f "$dir/$leaf" }
        Invoke-Vbc2Adb shell rmdir "$dir/shaders" $dir
    }
} finally {
    Pop-Location
}
