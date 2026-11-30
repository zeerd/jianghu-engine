chcp 65001 | Out-Null; [Console]::OutputEncoding = [System.Text.Encoding]::UTF8; $OutputEncoding = [System.Text.Encoding]::UTF8

# 启用范围（warning,style,performance,portability）只在本脚本一处维护，CI 直接调这里。
# 为什么不 --enable=all：all 额外带出的 missingInclude（本仓库约 686 条，找不到系统头
# 文件的信息类）纯属噪音，实质增量为 0；information 同理不启用。
#
# 退出码由本脚本按 severity 自行判定：cppcheck 默认不因发现改退出码（实测连 error 级
# nullPointer 都返回 0），其 --error-exitcode 的触发条件又不透明（style 单独跑不触发、
# 混入 note 级却触发），所以不采用。判定口径：
#   error / warning 级            -> 退出 1（真问题，应当变红）
#   style / performance /
#   portability / note 级         -> 退出 0（本仓库存量约 400+315 条，观察期不误伤）
New-Item -ItemType Directory -Force -Path bin | Out-Null
# MAPPING_VALUE_FMT 的展开值在此显式配置（源头 src/config/MainConfig.h，生产 x64
# 口径为 %lld）：裸调不带 include 路径，拿不到头文件里的定义，cppcheck 会报
# unknownMacro 并放弃对该格式串的类型核对。值里的引号必须写成 \"——PS 5.1 的
# 原生参数传递会吞掉未转义引号，宏值一旦变成裸 %lld，宏调用点直接语法错误。
$lines = cppcheck --enable=warning,style,performance,portability '-DMAPPING_VALUE_FMT=\"%lld\"' --suppress=*:3rd\sqlite\* src 2>&1 | ForEach-Object { "$_" }
$cppExit = $LASTEXITCODE
[IO.File]::WriteAllText((Join-Path (Get-Location) "bin\cppcheck.result.txt"), ($lines -join [char]10) + [char]10, (New-Object Text.UTF8Encoding($false)))

$gate = @($lines | Where-Object { $_ -match ': (error|warning): ' })
if ($gate.Count -gt 0) {
    Write-Host "cppcheck error/warning findings: $($gate.Count)" -ForegroundColor Red
    $gate | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    exit 1
}
if ($cppExit -ne 0) {
    Write-Host "cppcheck failed to run (exit=$cppExit)" -ForegroundColor Red
    exit $cppExit
}
Write-Host "cppcheck: no error/warning findings (style/performance/portability are informational, see bin\cppcheck.result.txt)"
exit 0
