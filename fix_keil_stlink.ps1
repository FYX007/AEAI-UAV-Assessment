# 修复 Keil 的 ST-Link 烧录配置（幂等，可重复执行）
#
# 症状：
#   *** Error: '...\ARM\BIN\STLink\ST-LINKIII-KEIL_SWO.dll' not found
#   *** Error: '...\ARM\BIN\STLink\ST-LINKIII-KEIL_SWO.dll' invalid debug Dll
#   *** Error: Flash Download failed - Target DLL has been cancelled
#
# 根因（实测确认，详见 docs\烧录与调试.md）：
#   *.uvprojx 的 <TargetDllName> 放的是 **CPU DLL**（SARMCM3.DLL），不是 ST-Link 驱动！
#   真正选择 "ST-Link Debugger" 的是 *.uvoptx 里的 <pMon>。
#   把 ST-Link 驱动路径填进 TargetDllName，Keil 会用 ARM\BIN\ 去拼，于是 not found / invalid。
#
# 用法：先完全退出 Keil，然后
#     .\fix_keil_stlink.ps1
param(
    [string]$Project = (Join-Path $PSScriptRoot 'firmware\AEAI_Car.uvprojx'),
    [string]$KeilArm = 'D:\Tool\Keil5 MDK\ARM'
)

$enc = New-Object System.Text.UTF8Encoding($false)

Write-Host "=== 1) 检查 Keil 是否还开着 ===" -ForegroundColor Cyan
$uv4 = Get-Process UV4 -ErrorAction SilentlyContinue
if ($uv4) {
    Write-Host "Keil 正在运行（PID $($uv4.Id)），请先 File -> Exit 完全退出。" -ForegroundColor Yellow
    Write-Host "否则它退出时会把内存里的旧配置写回工程文件。" -ForegroundColor Yellow
} else {
    Write-Host "Keil 未运行，可以安全修正。" -ForegroundColor Green
}

Write-Host "`n=== 2) 修正 *.uvprojx 的调试器配置 ===" -ForegroundColor Cyan
if (-not (Test-Path $Project)) { Write-Host "[FAIL] 找不到工程：$Project" -ForegroundColor Red; exit 1 }
$xml = [System.IO.File]::ReadAllText($Project)

$rules = @(
    @{ From = '<TargetDllName>[^<]*</TargetDllName>';     To = '<TargetDllName>SARMCM3.DLL</TargetDllName>' },
    @{ From = '<TargetDlgDll>[^<]*</TargetDlgDll>';       To = '<TargetDlgDll>TCM.DLL</TargetDlgDll>' },
    @{ From = '<Flash2>[^<]*</Flash2>';                   To = '<Flash2>BIN\UL2CM3.DLL</Flash2>' },
    @{ From = '<Flash3>[^<]*</Flash3>';                   To = '<Flash3></Flash3>' },
    @{ From = '<Capability>[^<]*</Capability>';           To = '<Capability>0</Capability>' },
    @{ From = '<DriverSelection>[^<]*</DriverSelection>'; To = '<DriverSelection>-1</DriverSelection>' },
    @{ From = '<bUseTDR>[01]</bUseTDR>';                  To = '<bUseTDR>1</bUseTDR>' }
)
$changed = 0
foreach ($r in $rules) {
    $new = [regex]::Replace($xml, $r.From, $r.To)
    if ($new -ne $xml) { $changed++ }
    $xml = $new
}
if ($changed -gt 0) {
    [System.IO.File]::WriteAllText($Project, $xml, $enc)
    Write-Host "已修正 $changed 处。" -ForegroundColor Green
} else {
    Write-Host "配置本来就正确。" -ForegroundColor Green
}

Write-Host "`n=== 3) 清理错误的驱动副本 ===" -ForegroundColor Cyan
$bad = Join-Path $KeilArm 'BIN\STLink'
if (Test-Path $bad) {
    Remove-Item $bad -Recurse -Force
    Write-Host "已删除 $bad（它会导致 invalid debug Dll）" -ForegroundColor Green
} else {
    Write-Host "无多余副本。" -ForegroundColor Green
}

Write-Host "`n=== 4) 校验依赖 DLL ===" -ForegroundColor Cyan
$checks = @(
    @{ Path = (Join-Path $KeilArm 'BIN\SARMCM3.DLL');                What = 'CPU DLL' },
    @{ Path = (Join-Path $KeilArm 'BIN\UL2CM3.DLL');                 What = 'Flash 驱动' },
    @{ Path = (Join-Path $KeilArm 'BIN\TCM.DLL');                    What = '目标对话框' },
    @{ Path = (Join-Path $KeilArm 'STLink\ST-LINKIII-KEIL_SWO.dll'); What = 'ST-Link 驱动' }
)
foreach ($c in $checks) {
    if (Test-Path $c.Path) { Write-Host ("[ OK ] {0}: {1}" -f $c.What, $c.Path) -ForegroundColor Green }
    else { Write-Host ("[FAIL] {0}: {1}" -f $c.What, $c.Path) -ForegroundColor Red }
}

Write-Host "`n=== 5) 检查 uvoptx 是否记住 ST-Link（pMon）===" -ForegroundColor Cyan
$optx = [System.IO.Path]::ChangeExtension($Project, '.uvoptx')
if (Test-Path $optx) {
    $t = [System.IO.File]::ReadAllText($optx)
    $m = [regex]::Match($t, '<pMon>([^<]*)</pMon>')
    if ($m.Success -and $m.Groups[1].Value.Trim() -ne '') {
        Write-Host ("[ OK ] pMon = " + $m.Groups[1].Value.Trim()) -ForegroundColor Green
    } else {
        Write-Host "[WARN] uvoptx 没有 pMon：打开工程后要在 Options -> Debug 里选一次 ST-Link Debugger" -ForegroundColor Yellow
    }
} else {
    Write-Host "[WARN] 没有 uvoptx：打开工程后要在 Options -> Debug 里选一次 ST-Link Debugger（选完会自动生成）" -ForegroundColor Yellow
}

Write-Host "`n下一步：重新打开工程，按 F8 烧录。" -ForegroundColor Cyan
Write-Host "若报 Contents mismatch：那是校验读回问题（不是 DLL），见 docs\烧录与调试.md 第 3 节。" -ForegroundColor Cyan
