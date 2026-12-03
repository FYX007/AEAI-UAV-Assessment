# 一键回归：编译固件 + 跑地面站自检
#
# 用法（在仓库根目录，或任意位置调用本文件）：
#     .\check_all.ps1
# 可选参数：
#     .\check_all.ps1 -Uv4 'D:\Tool\Keil5 MDK\UV4\UV4.exe' -Python 'python'
param(
    [string]$Uv4    = 'D:\Tool\Keil5 MDK\UV4\UV4.exe',
    [string]$Python = 'python'
)

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$fail = 0

function Report([string]$name, [int]$code) {
    if ($code -eq 0) {
        Write-Host "[ OK ] $name" -ForegroundColor Green
    } else {
        Write-Host "[FAIL] $name (exit $code)" -ForegroundColor Red
        $script:fail++
    }
}

# ---------- 1) 固件编译 ----------
Write-Host "`n=== 固件编译 (Keil UV4) ===" -ForegroundColor Cyan
$code = 1
if (Test-Path $Uv4) {
    $proj = Join-Path $root 'firmware\AEAI_Car.uvprojx'
    $log  = Join-Path $root 'firmware\build.log'
    $proc = Start-Process -FilePath $Uv4 -ArgumentList '-b', $proj, '-j0', '-o', $log -Wait -PassThru -NoNewWindow
    $code = $proc.ExitCode
    if (Test-Path $log) { Get-Content $log | Select-Object -Last 4 }
} else {
    Write-Host "找不到 UV4：$Uv4（用 -Uv4 参数指定路径）" -ForegroundColor Yellow
}
Report '固件编译' $code

# ---------- 2) 协议自检 ----------
Write-Host "`n=== 协议自检 ===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\protocol_selftest.py')
Report '协议自检' $LASTEXITCODE

# ---------- 3) 链路闭环自检 ----------
Write-Host "`n=== 链路闭环自检（模拟车）===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\link_selftest.py')
Report '链路闭环自检' $LASTEXITCODE

# ---------- 4) 导入静态检查 ----------
Write-Host "`n=== 导入静态检查 ===" -ForegroundColor Cyan
& $Python (Join-Path $root 'groundstation\tools\check_imports.py')
Report '导入静态检查' $LASTEXITCODE

# ---------- 汇总 ----------
Write-Host ''
if ($fail -eq 0) {
    Write-Host '全部检查通过' -ForegroundColor Green
    exit 0
}
Write-Host "$fail 项检查失败" -ForegroundColor Red
exit 1