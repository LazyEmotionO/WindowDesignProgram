# ============================================================================
# single-pc-test.ps1：EdgeFlow 單機傳輸測試
# ----------------------------------------------------------------------------
# 在同一台電腦開兩個 EdgeFlow：「主力機」負責傳送、「測試機」負責接收，
# 兩者只綁定 127.0.0.1，並且互相指定對方的探索埠，所以不需要第二台電腦與網路。
# 由「單機傳輸測試.bat」呼叫。本檔必須存成 UTF-8（含 BOM），
# Windows PowerShell 5.1 才能正確讀取中文。
# ============================================================================

# 兩個 EdgeFlow 的 UDP 探索埠。埠號被占用時，改下面兩個數字即可（不要相同）。
$MainPort = 45641
$TestPort = 45642

$ErrorActionPreference = 'Stop'
$Host.UI.RawUI.WindowTitle = 'EdgeFlow 單機傳輸測試'

function Stop-WithError([string]$message) {
    Write-Host ''
    Write-Host "[錯誤] $message" -ForegroundColor Red
    Read-Host '按 Enter 關閉' | Out-Null
    exit 1
}

# ---- 找 FinalProject.exe：可攜版在上一層資料夾；原始碼則在 build 資料夾 ----
$base = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $base 'FinalProject.exe'
if (-not (Test-Path $exe)) {
    $exe = Get-ChildItem (Join-Path $base 'build') -Recurse -Filter 'FinalProject.exe' -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $exe) {
    Stop-WithError '找不到 FinalProject.exe。請複製整個資料夾；若是原始碼，請先用 Qt Creator 建置。'
}

# ---- Qt 執行檔案：可攜版就在 exe 旁邊；原始碼建置時改用電腦上安裝的 Qt ----
$exeDir = Split-Path -Parent $exe
if (-not (Test-Path (Join-Path $exeDir 'Qt6Core.dll'))) {
    $qtBin = $null
    $qmake = Get-Command qmake -ErrorAction SilentlyContinue
    if ($qmake) { $qtBin = Split-Path -Parent $qmake.Source }
    if (-not $qtBin) {
        $qtBin = Get-ChildItem 'C:\Qt', 'D:\Qt' -Directory -Filter '6.*' -ErrorAction SilentlyContinue |
            ForEach-Object { Join-Path $_.FullName 'mingw_64\bin' } |
            Where-Object { Test-Path (Join-Path $_ 'Qt6Core.dll') } | Select-Object -First 1
    }
    if (-not $qtBin) {
        Stop-WithError '找不到 Qt 執行所需的檔案（Qt6Core.dll）。請改用「EdgeFlow-單機測試版」資料夾內的版本。'
    }
    $env:PATH = "$qtBin;$env:PATH"
}

# ---- 啟動 ----
$running = Get-Process FinalProject -ErrorAction SilentlyContinue
if ($running) {
    Write-Host '正在關閉已在執行的 EdgeFlow……'
    $running | Stop-Process -Force
    Start-Sleep -Milliseconds 500
}

$data = Join-Path $env:TEMP 'EdgeFlow-測試機'
$main = Start-Process $exe -PassThru -ArgumentList @(
    '--loopback', '--discovery-port', $MainPort, '--discovery-target', "127.0.0.1:$TestPort", '--device-name', '主力機')
$test = Start-Process $exe -PassThru -ArgumentList @(
    '--no-strips', '--no-hotkey', '--loopback', '--discovery-port', $TestPort, '--discovery-target', "127.0.0.1:$MainPort",
    '--device-name', '測試機', '--data-dir', "`"$data`"")

Start-Sleep -Seconds 2
if ($main.HasExited -or $test.HasExited) {
    Get-Process -Id $main.Id, $test.Id -ErrorAction SilentlyContinue | Stop-Process -Force
    Stop-WithError '有一個 EdgeFlow 沒有成功啟動。請關掉這個視窗後再試一次。'
}

Write-Host ''
Write-Host '已啟動兩個 EdgeFlow：' -ForegroundColor Green
Write-Host '  主力機：有螢幕邊緣感應條，負責傳送'
Write-Host '  測試機：模擬另一台電腦，負責接收'
Write-Host ''
Write-Host '測試方法：'
Write-Host '  1. 主力機視窗右側「區網裝置」應出現「測試機」'
Write-Host '  2. 選一段文字，拖到螢幕最右邊；有多個螢幕時，是最右邊那個螢幕的外側'
Write-Host '  3. 停住，等邊緣亮起「放開即傳送到 測試機」再放開'
Write-Host '  4. 測試機視窗會多一筆「來自 主力機」的片段，右下角跳出通知'
Write-Host ''
Write-Host '傳送截圖：按 Win+Shift+S 截圖，再按 Ctrl+Alt+S，' -ForegroundColor Cyan
Write-Host '         測試機收到後，在小畫家或 LINE 按 Ctrl+V 就能貼上圖片' -ForegroundColor Cyan
Write-Host ''
Read-Host '測試完成後，回到這個視窗按 Enter，就會關閉兩個 EdgeFlow' | Out-Null

Get-Process -Id $main.Id, $test.Id -ErrorAction SilentlyContinue | Stop-Process -Force
Write-Host '已結束測試。'
Start-Sleep -Seconds 1
