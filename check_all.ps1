# 一键回归：调试器驱动自检 + 编译固件 + 跑地面站自检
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

$proj = Join-Path $root 'firmware\AEAI_Car.uvprojx'

# ---------- 1) 调试器驱动自检（防止 "ST-LINKIII-KEIL_SWO.dll not found"） ----------
Write-Host "`n=== 调试器驱动自检 ===" -ForegroundColor Cyan
$code = 1
if ((Test-Path $proj) -and (Test-Path $Uv4)) {
    $keilDir = Split-Path (Split-Path $Uv4 -Parent) -Parent    # ...\Keil5 MDK
    $armDir  = Join-Path $keilDir 'ARM'
    $xml     = Get-Content $proj -Raw
    $code    = 0
    foreach ($tag in 'TargetDllName', 'Flash2') {
        $m = [regex]::Match($xml, "<$tag>([^<]+)</$tag>")
        if (-not $m.Success) { Write-Host ("[--] 工程里没有 <{0}> 节点" -f $tag) -ForegroundColor Yellow; continue }
        $rel = $m.Groups[1].Value.Trim()
        $abs = Join-Path $armDir $rel
        if (Test-Path $abs) {
            Write-Host ("[ OK ] {0} = {1}" -f $tag, $rel) -ForegroundColor Green
        } else {
            Write-Host ("[FAIL] {0} = {1}" -f $tag, $rel) -ForegroundColor Red
            Write-Host ("       实际不存在：{0}" -f $abs) -ForegroundColor Red
            Write-Host ("       修法见 docs\烧录与调试.md" ) -ForegroundColor Yellow
            $code = 1
        }
    }
    # 目标侧对话框 DLL 必须是 TCM.DLL（写成 DCM.DLL 会报 "invalid debug dll"）
    $md = [regex]::Match($xml, '<TargetDlgDll>([^<]+)</TargetDlgDll>')
    if ($md.Success) {
        $val = $md.Groups[1].Value.Trim()
        if ($val -eq 'TCM.DLL' -and (Test-Path (Join-Path $armDir 'BIN\TCM.DLL'))) {
            Write-Host "[ OK ] TargetDlgDll = $val" -ForegroundColor Green
        } else {
            Write-Host "[FAIL] TargetDlgDll = $val  (必须是 TCM.DLL，否则报 invalid debug dll)" -ForegroundColor Red
            $code = 1
        }
    }
} else {
    Write-Host "跳过：找不到工程文件或 UV4（用 -Uv4 指定）" -ForegroundColor Yellow
}
Report '调试器驱动自检' $code

# ---------- 2) 固件编译 ----------
Write-Host "`n=== 固件编译 (Keil UV4) ===" -ForegroundColor Cyan
$code = 1
if (Test-Path $Uv4) {
    $log  = Join-Path $root 'firmware\build.log'
    $proc = Start-Process -FilePath $Uv4 -ArgumentList '-b', $proj, '-j0', '-o', $log -Wait -PassThru -NoNewWindow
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

# ---------- 汇总 ----------
Write-Host ''
if ($fail -eq 0) {
    Write-Host '全部检查通过' -ForegroundColor Green
    exit 0
}
Write-Host "$fail 项检查失败" -ForegroundColor Red
exit 1