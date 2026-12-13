# 一键切换 MCU 型号：STM32F103C8（64K/20K） <-> STM32F103RC（256K/48K）
#
# 用法（先退出 Keil）：
#     .\switch_mcu.ps1 -Mcu C8     # 蓝宝石板 / blue pill（LQFP48）
#     .\switch_mcu.ps1 -Mcu RC     # 任务书推荐的 RCT6（LQFP64）
#
# 会同步改 6 处，缺一不可：
#   1. Device                型号
#   2. Cpu                   片内 Flash/RAM 大小
#   3. FlashDriverDll        Flash 算法（128K / 512K）
#   4. RegisterFile / SFDFile  器件头文件与 SVD
#   5. STM32F10X_MD / _HD    密度宏（决定 SPL 编哪套寄存器定义）
#   6. startup_stm32f10x_md/hd.s 启动文件
#   另有 OnChipMemories 里的 4 个 Size（IROM/IRAM/OCR_RVCT4/OCR_RVCT9）
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('C8', 'RC')]
    [string]$Mcu,
    [string]$Project = ''
)

if ($Project -eq '') { $Project = Join-Path $PSScriptRoot 'firmware\AEAI_Car.uvprojx' }
$enc = New-Object System.Text.UTF8Encoding($false)

if (-not (Test-Path $Project)) { Write-Host "[FAIL] 找不到工程：$Project" -ForegroundColor Red; exit 1 }
$t = [System.IO.File]::ReadAllText($Project)
$original = $t

# 已经是目标型号就直接退出（幂等）
$cur = if ($t -match '<Device>([^<]+)</Device>') { $matches[1] } else { '未知' }
$want = "STM32F103$Mcu"
if ($cur -eq $want) {
    Write-Host "已经是 $want，无需修改。" -ForegroundColor Green
    exit 0
}
Write-Host "当前型号：$cur  ->  目标：$want" -ForegroundColor Cyan

# 每项：old -> new，以及期望出现次数
$sets = @{
    'C8' = @(
        @{ Old = '<Device>STM32F103RC</Device>';                        New = '<Device>STM32F103C8</Device>'; Count = 1 },
        @{ Old = 'IRAM(0x20000000,0x0000C000) IROM(0x08000000,0x00040000)'; New = 'IRAM(0x20000000,0x5000) IROM(0x08000000,0x10000)'; Count = 1 },
        @{ Old = 'FF0STM32F10x_512 -FS08000000 -FL080000';              New = 'FF0STM32F10x_128 -FS08000000 -FL020000'; Count = 1 },
        @{ Old = '$$Device:STM32F103RC$Flash\STM32F10x_512.flm';        New = '$$Device:STM32F103C8$Flash\STM32F10x_128.FLM'; Count = 1 },
        @{ Old = '$$Device:STM32F103RC$Device';                         New = '$$Device:STM32F103C8$Device'; Count = 1 },
        @{ Old = '$$Device:STM32F103RC$SVD';                            New = '$$Device:STM32F103C8$SVD'; Count = 1 },
        @{ Old = 'STM32F10X_HD';                                        New = 'STM32F10X_MD'; Count = 1 },
        @{ Old = 'startup_stm32f10x_hd.s';                              New = 'startup_stm32f10x_md.s'; Count = 2 },
        @{ Old = '<Size>0x40000</Size>';                                New = '<Size>0x10000</Size>'; Count = 2 },
        @{ Old = '<Size>0xc000</Size>';                                 New = '<Size>0x5000</Size>'; Count = 2 }
    )
    'RC' = @(
        @{ Old = '<Device>STM32F103C8</Device>';                        New = '<Device>STM32F103RC</Device>'; Count = 1 },
        @{ Old = 'IRAM(0x20000000,0x5000) IROM(0x08000000,0x10000)';    New = 'IRAM(0x20000000,0x0000C000) IROM(0x08000000,0x00040000)'; Count = 1 },
        @{ Old = 'FF0STM32F10x_128 -FS08000000 -FL020000';              New = 'FF0STM32F10x_512 -FS08000000 -FL080000'; Count = 1 },
        @{ Old = '$$Device:STM32F103C8$Flash\STM32F10x_128.FLM';        New = '$$Device:STM32F103RC$Flash\STM32F10x_512.flm'; Count = 1 },
        @{ Old = '$$Device:STM32F103C8$Device';                         New = '$$Device:STM32F103RC$Device'; Count = 1 },
        @{ Old = '$$Device:STM32F103C8$SVD';                            New = '$$Device:STM32F103RC$SVD'; Count = 1 },
        @{ Old = 'STM32F10X_MD';                                        New = 'STM32F10X_HD'; Count = 1 },
        @{ Old = 'startup_stm32f10x_md.s';                              New = 'startup_stm32f10x_hd.s'; Count = 2 },
        @{ Old = '<Size>0x10000</Size>';                                New = '<Size>0x40000</Size>'; Count = 2 },
        @{ Old = '<Size>0x5000</Size>';                                 New = '<Size>0xc000</Size>'; Count = 2 }
    )
}

Write-Host "=== 切换到 STM32F103$Mcu ===" -ForegroundColor Cyan
$fail = 0
foreach ($r in $sets[$Mcu]) {
    $n = ([regex]::Matches($t, [regex]::Escape($r.Old))).Count
    if ($n -ne $r.Count) {
        Write-Host ("[FAIL] {0} 出现 {1} 次（期望 {2}）——工程可能已是 {3} 或已被手工改过" -f $r.Old, $n, $r.Count, $Mcu) -ForegroundColor Red
        $fail++
        continue
    }
    $t = $t.Replace($r.Old, $r.New)
}

if ($fail -gt 0) {
    Write-Host "`n没有修改文件。请检查工程当前状态。" -ForegroundColor Yellow
    exit 1
}

if ($t -eq $original) {
    Write-Host "无需修改（已经是 STM32F103$Mcu）。" -ForegroundColor Green
} else {
    [System.IO.File]::WriteAllText($Project, $t, $enc)
    Write-Host "已切换为 STM32F103$Mcu。" -ForegroundColor Green
}

Write-Host "`n提示：C8 是 LQFP48（PC0-PC12 不存在），本工程用到的引脚都在 PA0-15 / PB0-15 / PC13 范围内，可直接用。" -ForegroundColor Cyan
Write-Host "      切换后建议全量重编：UV4.exe -r firmware\AEAI_Car.uvprojx" -ForegroundColor Cyan
