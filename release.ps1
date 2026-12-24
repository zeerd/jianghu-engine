# release.ps1 — 发布入口：全量重建 Release|x64 → 组装运行包与调试包 → 可选发 GitHub Release
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File release.ps1                  # 只构建 + 打包
#   powershell -ExecutionPolicy Bypass -File release.ps1 release v1.2.0   # 构建 + 打包 + gh 发布
#   powershell -ExecutionPolicy Bypass -File release.ps1 -Tag v1.2.0      # 同上（命名参数写法）
#
# 两份压缩包，均落在 dist\：
#   运行包 jianghu-<版本>-x64.zip，解开为同名目录，内容为
#     jianghu.exe、libmysql.dll、config.ini、lua-default\、lua-sample\、
#     jianghu_cli.exe、cli.conf、cli\sample.dat、skills\
#     （dataset-authoring、quest-design、quest-authoring 三个内容创作技能，随运行包
#     一并分发，供编写数据集、设计剧情任务与编写任务代码时参考）
#   调试包 jianghu-<版本>-x64-symbols.zip，解开为 jianghu-<版本>-symbols\，
#     内容为 jianghu.pdb、jianghu.map、jianghu_cli.pdb。它们与运行包里的
#     可执行文件出自同一次构建，做 dump 回溯时把 pdb 放到可执行文件同目录
#     （或加入调试器符号路径）即可按 GUID 匹配。
# 静态库的调试信息已由链接器并入最终 exe 的 pdb，jianghu_core.pdb /
# jianghu_cli_lib.pdb 不再单独收集；测试可执行文件与测试符号两份包都不含。
# cli\sample.dat 保持 cli\ 前缀：jianghu_cli 的默认 map_file 就是
# cli/sample.dat（相对 CWD），在包目录起客户端即可直接自动寻路。
# cli.conf 是连接配置示例（源文件 cli\cli.conf.sample），CLI 只认
# --config 指定的路径，不自动加载包内配置，故示例随包放根目录。
#
# config.ini 由 config.ini.sample 生成，[lua] 的两处脚本根改写成随包相对目录：
# 服务器按 CWD 解析相对路径，在包目录起服即可加载脚本；仓库根的 sample 保留
# 开发机的绝对路径，本脚本不改动它。

param(
    [Parameter(Position = 0)]
    [string]$Release,

    [Parameter(Position = 1)]
    [string]$Tag
)

$ErrorActionPreference = 'Stop'
$RootDir = Split-Path -Parent $MyInvocation.MyCommand.Path

# ===========================================================================
# 参数：首个参数是 'release' 时进入发布；tag 由其后参数给出（-Tag 亦可）
# ===========================================================================
if ($Release -and $Release -ine 'release') {
    throw "首个参数只认 'release'（其后跟 tag），收到：$Release"
}
if ($Release -ieq 'release' -and -not $Tag) {
    throw "release 之后必须跟 tag，例如：release.ps1 release v1.2.0"
}
$DoPublish = [bool]$Tag   # 有 tag 即发布（'release <tag>' 或 -Tag <tag>）

# 版本名：发布用 tag，否则退回 git 描述 / 时间戳
$Version = $Tag
if (-not $Version) {
    $ErrorActionPreference = 'Continue'
    $Version = (git -C $RootDir describe --tags --always 2>$null)
    $ErrorActionPreference = 'Stop'
    if (-not $Version) { $Version = 'dev-' + (Get-Date -Format 'yyyyMMdd-HHmm') }
}
$Version = ($Version -replace '[\\/:*?"<>|]', '-').Trim()
$DistDir = Join-Path $RootDir 'dist'
$StageDir = Join-Path $DistDir "jianghu-$Version"
$ZipPath = Join-Path $DistDir "jianghu-$Version-x64.zip"
$SymStageDir = Join-Path $DistDir "jianghu-$Version-symbols"
$SymZipPath = Join-Path $DistDir "jianghu-$Version-x64-symbols.zip"

# ===========================================================================
# 1. 构建 Release|x64
# ===========================================================================
function Get-MSBuildPath {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $p = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" 2>$null
        if ($p) { return @($p)[0].Trim() }
    }
    $cmd = Get-Command msbuild.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    throw "找不到 MSBuild（请安装 Visual Studio 或把 msbuild.exe 加入 PATH）"
}

$OutDir = Join-Path $RootDir 'x64\Release'

Write-Host "=== 全量重建 Release|x64 ===" -ForegroundColor Cyan
$msbuild = Get-MSBuildPath
Write-Host "MSBuild: $msbuild" -ForegroundColor DarkGray
# 发行包必须来自当前源码的完整编译，因此走 /t:Rebuild（Clean + 全量编译），
# 不走增量 Build：增量产物可能沿用旧对象文件与旧头文件。
# 先重建被引用的 jianghu_core 再重建 jianghu——命令行下 ProjectReference 只对
# 引用方调 Build，指望一次 Rebuild 连带清掉核心库是不可靠的。
# SolutionDir 显式给出：直接构建 vcxproj 时该属性为空，输出目录要与从解决方案
# 构建时一致（$(SolutionDir)x64\$(Configuration)\），不能落到相对路径上。
# cli 同理：先 jianghu_cli_lib 后 jianghu_cli。
foreach ($proj in @(
        'jianghu_core.vcxproj', 'jianghu.vcxproj',
        'cli\jianghu_cli_lib.vcxproj', 'cli\jianghu_cli.vcxproj'
    )) {
    & $msbuild (Join-Path $RootDir $proj) /t:Rebuild /p:Configuration=Release /p:Platform=x64 `
        "/p:SolutionDir=$RootDir\" /m /nologo /verbosity:minimal
    if ($LASTEXITCODE -ne 0) { throw "全量重建失败（$proj Release|x64）" }
}

$ExePath = Join-Path $OutDir 'jianghu.exe'
$DllPath = Join-Path $OutDir 'libmysql.dll'
if (-not (Test-Path $ExePath)) { throw "构建产物缺失：$ExePath" }

# cli 输出目录：$(SolutionDir)\bin\cli\x64\（Release|x64）
$CliOutDir = Join-Path $RootDir 'bin\cli\x64'
$CliExePath = Join-Path $CliOutDir 'jianghu_cli.exe'
if (-not (Test-Path $CliExePath)) { throw "构建产物缺失：$CliExePath" }
# PostBuildEvent 只在目标不存在时补 DLL，直接构建时兜底复制一份
if (-not (Test-Path $DllPath)) {
    $srcDll = Join-Path $RootDir '3rd\x64\mysql-connector-c-6.1.11-winx64\lib\libmysql.dll'
    if (-not (Test-Path $srcDll)) { throw "运行期 DLL 缺失：$DllPath" }
    Copy-Item $srcDll $DllPath
}
Write-Host ("构建完成：{0}（{1}）" -f $ExePath, (Get-Item $ExePath).LastWriteTime) -ForegroundColor Green

# 压成「源目录本身」为顶层条目的 zip，两份包共用
function New-ZipArchive {
    param(
        [Parameter(Mandatory = $true)][string]$SourceDir,
        [Parameter(Mandatory = $true)][string]$ZipFile
    )
    if (Test-Path $ZipFile) { Remove-Item $ZipFile -Force }
    Compress-Archive -Path $SourceDir -DestinationPath $ZipFile
    if (-not (Test-Path $ZipFile)) { throw "打包失败：$ZipFile" }
    Write-Host ("压缩包：{0}（{1:N1} MB）" -f $ZipFile, ((Get-Item $ZipFile).Length / 1MB)) -ForegroundColor Green
}

# ===========================================================================
# 2. 组装运行包
# ===========================================================================
Write-Host "`n=== 组装运行包 $StageDir ===" -ForegroundColor Cyan
if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

Copy-Item $ExePath $StageDir
Copy-Item $DllPath $StageDir

# cli 客户端 + 房间地图（sample.dat 放 cli\ 子目录，匹配默认 map_file 路径）
Copy-Item $CliExePath $StageDir
$SampleDat = Join-Path $RootDir 'cli\sample.dat'
if (-not (Test-Path $SampleDat)) { throw "地图数据缺失：$SampleDat" }
New-Item -ItemType Directory -Force -Path (Join-Path $StageDir 'cli') | Out-Null
Copy-Item $SampleDat (Join-Path $StageDir 'cli')

# CLI 连接配置示例：放包根目录，用 --config cli.conf 指定
$CliConfSample = Join-Path $RootDir 'cli\cli.conf.sample'
if (-not (Test-Path $CliConfSample)) { throw "CLI 配置示例缺失：$CliConfSample" }
Copy-Item $CliConfSample (Join-Path $StageDir 'cli.conf')

# 配置：sample → 包内 config.ini，脚本根改随包相对目录（服务器按 CWD 解析）
$samplePath = Join-Path $RootDir 'config.ini.sample'
if (-not (Test-Path $samplePath)) { throw "配置模板缺失：$samplePath" }
$cfg = [System.IO.File]::ReadAllText($samplePath)
$cfg = $cfg -replace '(?m)^(\s*script_root\s*=\s*).*$', '${1}lua-sample'
$cfg = $cfg -replace '(?m)^(\s*default_script_root\s*=\s*).*$', '${1}lua-default'
[System.IO.File]::WriteAllText((Join-Path $StageDir 'config.ini'), $cfg, (New-Object Text.UTF8Encoding($false)))

Copy-Item (Join-Path $RootDir 'lua-default') -Destination $StageDir -Recurse
Copy-Item (Join-Path $RootDir 'lua-sample') -Destination $StageDir -Recurse

# 内容创作技能：数据集与任务链的创作规程随包分发，放 skills\ 顶层
$SkillsStageDir = Join-Path $StageDir 'skills'
New-Item -ItemType Directory -Force -Path $SkillsStageDir | Out-Null
foreach ($SkillName in @('dataset-authoring', 'quest-design', 'quest-authoring')) {
    $SkillSrc = Join-Path $RootDir (Join-Path '.claude\skills' $SkillName)
    if (-not (Test-Path $SkillSrc)) { throw "技能目录缺失：$SkillSrc" }
    Copy-Item $SkillSrc -Destination $SkillsStageDir -Recurse
}

$exeCount = (Get-ChildItem $StageDir -Recurse -File | Measure-Object).Count
Write-Host ("运行目录就绪：{0} 个文件" -f $exeCount) -ForegroundColor Green

New-ZipArchive -SourceDir $StageDir -ZipFile $ZipPath

# ===========================================================================
# 3. 组装调试包（dump 回溯用的 pdb / map）
# ===========================================================================
Write-Host "`n=== 组装调试包 $SymStageDir ===" -ForegroundColor Cyan
if (Test-Path $SymStageDir) { Remove-Item $SymStageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $SymStageDir | Out-Null
foreach ($SymFile in @(
        (Join-Path $OutDir 'jianghu.pdb'),
        (Join-Path $OutDir 'jianghu.map'),
        (Join-Path $CliOutDir 'jianghu_cli.pdb')
    )) {
    if (-not (Test-Path $SymFile)) { throw "调试符号缺失：$SymFile" }
    Copy-Item $SymFile $SymStageDir
}
New-ZipArchive -SourceDir $SymStageDir -ZipFile $SymZipPath

# ===========================================================================
# 4. 发布（-Tag / release <tag> 时）
# ===========================================================================
if (-not $DoPublish) {
    Write-Host "`n未指定 tag，跳过发布。" -ForegroundColor DarkGray
    exit 0
}

if (-not (Get-Command gh -ErrorAction SilentlyContinue)) {
    throw "找不到 gh（GitHub CLI），无法发布"
}

Write-Host "`n=== 发布 $Tag ===" -ForegroundColor Cyan
Push-Location $RootDir
try {
    # gh 从当前目录推断仓库；stderr 重定向在 Stop 下会抛错，先放宽再恢复
    $ErrorActionPreference = 'Continue'
    $null = gh auth status 2>$null
    if ($LASTEXITCODE -ne 0) { throw "gh 未登录，请先执行：gh auth login" }

    $null = gh release view $Tag 2>$null
    if ($LASTEXITCODE -eq 0) {
        # release 已存在：只换附件，标题与说明保持原样
        gh release upload $Tag $ZipPath $SymZipPath --clobber
    } else {
        gh release create $Tag $ZipPath $SymZipPath --title $Tag --generate-notes
    }
    $rc = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($rc -ne 0) { throw "发布失败（tag=$Tag）" }
} finally {
    Pop-Location
}

Write-Host "`n发布完成：$Tag" -ForegroundColor Green
