# 修复 Keil 的 ST-Link 调试/下载配置（可重复执行，幂等）
#
# 症状：烧录时出现
#     *** Error: '...\ARM\BIN\STLink\ST-LINKIII-KEIL_SWO.dll' not found
#     *** Error: '...\ARM\BIN\STLink\ST-LINKIII-KEIL_SWO.dll' invalid debug Dll
#
# 用法（先关闭 Keil！）：
#     .\fix_keil_stlink.ps1
#     .\fix_keil_stlink.ps1 -KeilArm 'C:\Keil_v5\ARM'
param(
    [string]$Project = (Join-Path $PSScriptRoot 'firmware\AEAI_Car.uvprojx'),
    [string]$KeilArm = 'D:\Tool\Keil5 MDK\ARM'
)

Write-Host "=== 1) 检查 Keil 是否还开着 ===" -ForegroundColor Cyan
$uv4 = Get-Process UV4 -ErrorAction SilentlyContinue
if ($uv4) {
    Write-Host "Keil 正在运行（PID $($uv4.Id)）。" -ForegroundColor Yellow
    Write-Host "请先完全退出 Keil（File -> Exit），否则它退出时会把旧配置写回工程文件。" -ForegroundColor Yellow
    Write-Host "本脚本仍会继续修正文件，但你需要在关闭 Keil 之后再运行一次。" -ForegroundColor Yellow
} else {
    Write-Host "Keil 未运行，可以安全修正。" -ForegroundColor Green
}

Write-Host "`n=== 2) 修正工程文件 ===" -ForegroundColor Cyan
if (-not (Test-Path $Project)) {
    Write-Host "[FAIL] 找不到工程：$Project" -ForegroundColor Red
    exit 1
}
$xml = [System.IO.File]::ReadAllText($Project)
$changed = 0
$fixes = @(
    @{ From = '<TargetDllName>[^<]*</TargetDllName>';            To = '<TargetDllName>STLink\ST-LINKIII-KEIL_SWO.dll</TargetDllName>' },
    @{ From = '<Flash2>[^<]*</Flash2>';                          To = '<Flash2>STLink\ST-LINKIII-KEIL_SWO.dll</Flash2>' },
    @{ From = '<TargetDlgDll>[^<]*</TargetDlgDll>';              To = '<TargetDlgDll>TCM.DLL</TargetDlgDll>' },
    @{ From = '<bUseTDR>[01]</bUseTDR>';                         To = '<bUseTDR>1</bUseTDR>' }
)
foreach ($f in $fixes) {
    $new = [regex]::Replace($xml, $f.From, $f.To)
    if ($new -ne $xml) { $changed++ }
    $xml = $new
}
if ($changed -gt 0) {
    $enc = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Project, $xml, $enc)
    Write-Host "已修正 $changed 处配置。" -ForegroundColor Green
} else {
    Write-Host "配置本来就正确，无需修改。" -ForegroundColor Green
}

Write-Host "`n=== 3) 移除多余/错误的驱动副本 ===" -ForegroundColor Cyan
$bad = Join-Path $KeilArm 'BIN\STLink'
if (Test-Path $bad) {
    Remove-Item $bad -Recurse -Force
    Write-Host "已删除 $bad（它会引发 invalid debug dll）" -ForegroundColor Green
} else {
    Write-Host "无多余副本。" -ForegroundColor Green
}

Write-Host "`n=== 4) 检查驱动是否就位 ===" -ForegroundColor Cyan
$dll = Join-Path $KeilArm 'STLink\ST-LINKIII-KEIL_SWO.dll'
if (Test-Path $dll) {
    Write-Host "[ OK ] $dll" -ForegroundColor Green
} else {
    Write-Host "[FAIL] 缺少驱动：$dll" -ForegroundColor Red
    Write-Host "       说明 -KeilArm 参数给错了，请指向 Keil 的 ARM 目录。" -ForegroundColor Yellow
}

Write-Host "`n=== 5) 清除用户级缓存（强制重读 .uvprojx）===" -ForegroundColor Cyan
$dir = Split-Path $Project -Parent
Get-ChildItem $dir -Filter 'AEAI_Car.uvoptx' -ErrorAction SilentlyContinue | ForEach-Object {
    Remove-Item $_.FullName -Force
    Write-Host "已删除 $($_.Name)" -ForegroundColor Green
}
Get-ChildItem $dir -Filter 'AEAI_Car.uvguix*' -ErrorAction SilentlyContinue | ForEach-Object {
    Remove-Item $_.FullName -Force
    Write-Host "已删除 $($_.Name)" -ForegroundColor Green
}

Write-Host "`n下一步：重新打开 firmware\AEAI_Car.uvprojx，按 F8 烧录。" -ForegroundColor Cyan