# 一键回归：调试器配置自检 + 编译固件 + 跑地面站自检
#
# 用法（仓库根目录）：
#     .\check_all.ps1
#     .\check_all.ps1 -Uv4 'D:\Tool\Keil5 MDK\UV4\UV4.exe' -Python 'python'
param(
    [string]$Uv4    = 'D:\Tool\Keil5 MDK\UV4\UV4.exe',
    [string]$Python = 'python'
)

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$fail = 0

function Report([string]$name, [int]$code) {
    if ($code -eq 0) { Write-Host "[ OK ] $name" -ForegroundColor Green }
    else { Write-Host "[FAIL] $name (exit $code)" -ForegroundColor Red; $script:fail++ }
}

$proj = Join-Path $root 'firmware\AEAI_Car.uvprojx'
$optx = Join-Path $root 'firmware\AEAI_Car.uvoptx'

# ---------- 1) 调试器配置自检 ----------
# 规则（实测得出，见 docs\烧录与调试.md）：
#   TargetDllName = CPU DLL（SARMCM3.DLL），解析于 ARM\BIN\
#   Flash2        = 下载驱动（BIN\UL2CM3.DLL），解析于 ARM\
#   TargetDlgDll  = TCM.DLL（Cortex-M 目标对话框，不能是 DCM.DLL）
#   真正的 "ST-Link" 选择在 .uvoptx 的 <pMon>
Write-Host "`n=== 调试器配置自检 ===" -ForegroundColor Cyan
$code = 1
if ((Test-Path $proj) -and (Test-Path $Uv4)) {
    $keilDir = Split-Path (Split-Path $Uv4 -Parent) -Parent
    $armDir  = Join-Path $keilDir 'ARM'
    $xml     = Get-Content $proj -Raw
    $code    = 0

    $m = [regex]::Match($xml, '<TargetDllName>([^<]+)</TargetDllName>')
    if ($m.Success) {
        $v = $m.Groups[1].Value.Trim()
        $p = if ($v -match '[\\/]') { Join-Path $armDir $v } else { Join-Path $armDir ('BIN\' + $v) }
        if (Test-Path $p) { Write-Host "[ OK ] TargetDllName = $v" -ForegroundColor Green }
        else { Write-Host "[FAIL] TargetDllName = $v (应为 CPU DLL，如 SARMCM3.DLL；解析到 $p)" -ForegroundColor Red; $code = 1 }
    }

    $m = [regex]::Match($xml, '<Flash2>([^<]+)</Flash2>')
    if ($m.Success) {
        $v = $m.Groups[1].Value.Trim()
        $p = Join-Path $armDir $v
        if (Test-Path $p) { Write-Host "[ OK ] Flash2 = $v" -ForegroundColor Green }
        else { Write-Host "[FAIL] Flash2 = $v (解析到 $p)" -ForegroundColor Red; $code = 1 }
    }

    $m = [regex]::Match($xml, '<TargetDlgDll>([^<]+)</TargetDlgDll>')
    if ($m.Success) {
        $v = $m.Groups[1].Value.Trim()
        if ($v -eq 'TCM.DLL' -and (Test-Path (Join-Path $armDir 'BIN\TCM.DLL'))) {
            Write-Host "[ OK ] TargetDlgDll = $v" -ForegroundColor Green
        } else {
            Write-Host "[FAIL] TargetDlgDll = $v (必须是 TCM.DLL)" -ForegroundColor Red; $code = 1
        }
    }

    # 器件 / 密度宏 / Flash 算法 三者必须一致，否则会出现 Contents mismatch 或跑飞
    $dev = if ($xml -match '<Device>([^<]+)</Device>') { $matches[1] } else { '' }
    $def = if ($xml -match '<Define>([^<]*)</Define>') { $matches[1] } else { '' }
    $algo = if ($xml -match 'FF0([A-Za-z0-9_]+) -FS') { $matches[1] } else { '' }
    $expect = @{
        'STM32F103C8' = @{ Macro = 'STM32F10X_MD'; Algo = 'STM32F10x_128' }
        'STM32F103RC' = @{ Macro = 'STM32F10X_HD'; Algo = 'STM32F10x_512' }
    }
    if ($expect.ContainsKey($dev)) {
        $e = $expect[$dev]
        $okMacro = $def -like ('*' + $e.Macro + '*')
        $okAlgo  = $algo -eq $e.Algo
        if ($okMacro -and $okAlgo) {
            Write-Host "[ OK ] 器件一致性: $dev / $($e.Macro) / $($e.Algo)" -ForegroundColor Green
        } else {
            Write-Host "[FAIL] 器件一致性: Device=$dev Define=$def Algo=$algo（应为 $($e.Macro) / $($e.Algo)）" -ForegroundColor Red
            $code = 1
        }
    } else {
        Write-Host "[WARN] 未知器件 $dev，跳过一致性检查" -ForegroundColor Yellow
    }

    if (Test-Path $optx) {
        $pm = [regex]::Match((Get-Content $optx -Raw), '<pMon>([^<]*)</pMon>')
        if ($pm.Success -and $pm.Groups[1].Value.Trim() -ne '') {
            Write-Host "[ OK ] uvoptx pMon = $($pm.Groups[1].Value.Trim())" -ForegroundColor Green
        } else {
            Write-Host "[WARN] uvoptx 里没有 pMon：打开工程后需在 Debug 里选一次 ST-Link Debugger" -ForegroundColor Yellow
        }
    } else {
        Write-Host "[WARN] 缺少 AEAI_Car.uvoptx：首次打开需在 Debug 里选一次 ST-Link Debugger" -ForegroundColor Yellow
    }
} else {
    Write-Host "跳过：找不到工程文件或 UV4（用 -Uv4 指定）" -ForegroundColor Yellow
}
Report '调试器配置自检' $code

# ---------- 2) 固件编译 ----------
Write-Host "`n=== 固件编译 (Keil UV4) ===" -ForegroundColor Cyan
$code = 1
if (Test-Path $Uv4) {
    $log  = Join-Path $root 'firmware\build.log'
    $proc = Start-Process -FilePath $Uv4 -ArgumentList @('-b', ('"' + $proj + '"'), '-j0', '-o', ('"' + $log + '"')) -Wait -PassThru -NoNewWindow
    $code = $proc.ExitCode
    if (Test-Path $log) { Get-Content $log | Select-Object -Last 4 }
} else {
    Write-Host "找不到 UV4：$Uv4（用 -Uv4 参数指定路径）" -ForegroundColor Yellow
}
Report '固件编译' $code

# ---------- 3) 协议自检 ----------
Write-Host "`n=== 协议自检 ===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\protocol_selftest.py')
Report '协议自检' $LASTEXITCODE

# ---------- 4) 链路闭环自检 ----------
Write-Host "`n=== 链路闭环自检（模拟车）===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\link_selftest.py')
Report '链路闭环自检' $LASTEXITCODE

# ---------- 5) 导入静态检查 ----------
Write-Host "`n=== 导入静态检查 ===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\check_imports.py')
Report '导入静态检查' $LASTEXITCODE

Write-Host ''
if ($fail -eq 0) { Write-Host '全部检查通过' -ForegroundColor Green; exit 0 }
Write-Host "$fail 项检查失败" -ForegroundColor Red
exit 1