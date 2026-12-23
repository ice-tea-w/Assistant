<#
.SYNOPSIS
    把 examples/ 里的插件打成包，生成内置市场索引（seed-index.json），并登记进 resources.qrc。

.DESCRIPTION
    产物：
      resources/market/plugins/<id>-<version>.zip   实际分发的插件包（随安装包内置）
      resources/market/seed-index.json              索引（url 用 qrc:，带 sha256/size）
      resources/resources.qrc                       在 market-plugins 标记之间写入 <file> 行

    安装器对 qrc:/file: 来源走的是同一条链路：复制到临时文件 → sha256 校验 →
    解压（zip-slip 防护）→ 校验清单 → 提交 → 启用。所以内置插件和在线插件
    在行为上没有任何特殊待遇。

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\market-build.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$outDir   = Join-Path $repoRoot 'resources\market\plugins'
$indexPath = Join-Path $repoRoot 'resources\market\seed-index.json'
$qrcPath  = Join-Path $repoRoot 'resources\resources.qrc'
$packScript = Join-Path $PSScriptRoot 'plugin-pack.ps1'

# 内置插件清单：目录 + 分类（分类只影响市场筛选，不进插件包）
$plugins = @(
    @{ Dir = 'examples\text-tools';   Categories = @('工具', '文本') },
    @{ Dir = 'examples\color-tools';  Categories = @('工具', '设计') },
    @{ Dir = 'examples\unit-convert'; Categories = @('工具', '换算') },
    @{ Dir = 'examples\pomodoro';     Categories = @('效率') },
    @{ Dir = 'examples\ppt-outline';  Categories = @('效率', '演示') },
    @{ Dir = 'examples\ppt-defense';  Categories = @('效率', '演示') }
)

New-Item -ItemType Directory -Path $outDir -Force | Out-Null

$entries = New-Object System.Collections.ArrayList

foreach ($p in $plugins) {
    $dir = Join-Path $repoRoot $p.Dir
    $manifestPath = Join-Path $dir 'plugin.json'
    if (-not (Test-Path $manifestPath)) {
        throw "缺清单：$manifestPath"
    }

    $m = Get-Content $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json

    Write-Host ("打包 {0} v{1} …" -f $m.id, $m.version) -ForegroundColor Cyan
    & $packScript -PluginDir $dir -OutDir $outDir -NoEntryFile `
                  -WarningAction SilentlyContinue 6>$null 3>$null | Out-Null

    $zipName = "$($m.id)-$($m.version).zip"
    $zipPath = Join-Path $outDir $zipName
    if (-not (Test-Path $zipPath)) { throw "打包没产出：$zipPath" }

    $sha  = (Get-FileHash $zipPath -Algorithm SHA256).Hash.ToLower()
    $size = (Get-Item $zipPath).Length

    $entry = [ordered]@{
        id          = $m.id
        name        = $m.name
        summary     = $m.description
        description = $m.description
        author      = $m.author
        categories  = @($p.Categories)
        tags        = @('内置')
        icon        = $m.icon
        screenshots = @()
        latest      = [ordered]@{
            version       = $m.version
            # 随安装包内置：安装器把 qrc: 当本地来源，复制出来照样校验 sha256
            url           = "qrc:/market/plugins/$zipName"
            sha256        = $sha
            size          = $size
            minAppVersion = if ($m.engines -and $m.engines.assistant) { $m.engines.assistant } else { '0.3.0' }
            changelog     = if ($m.engines -and $m.engines.api) { "需要插件 API $($m.engines.api)" } else { '' }
        }
        versions    = @()
        downloads   = 0
        updatedAt   = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    }

    [void]$entries.Add($entry)
}

$index = [ordered]@{
    schemaVersion = 1
    generatedAt   = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    appMinVersion = '0.3.0'
    plugins       = @($entries)
}

$indexJson = ($index | ConvertTo-Json -Depth 12)
$indexJson = $indexJson.Replace('\u003e', '>').Replace('\u003c', '<').Replace('\u0026', '&')
[System.IO.File]::WriteAllText($indexPath, $indexJson + "`n",
                               [System.Text.UTF8Encoding]::new($false))

# ---- 把 zip 登记进 qrc（标记之间，重复运行幂等）----
$qrc = [System.IO.File]::ReadAllText($qrcPath, [System.Text.Encoding]::UTF8)
$begin = '<!-- market-plugins:begin -->'
$end   = '<!-- market-plugins:end -->'
$i1 = $qrc.IndexOf($begin)
$i2 = $qrc.IndexOf($end)
if ($i1 -lt 0 -or $i2 -lt 0 -or $i2 -lt $i1) {
    throw "resources.qrc 缺少 market-plugins 标记，先手工加一行 $begin / $end"
}

$lines = @($begin, '        <!-- 由 tools/market-build.ps1 生成：随安装包内置的插件包 -->')
foreach ($e in $entries) {
    # url 形如 qrc:/market/plugins/<file>.zip；用 '/' 切比 Split-Path 稳（PS 5.1 对正斜杠不可靠）
    $zipName = ($e.latest.url -split '/')[-1]
    $lines += "        <file>market/plugins/$zipName</file>"
}
$lines += "        $end"

$newQrc = $qrc.Substring(0, $i1) + ($lines -join "`r`n") + $qrc.Substring($i2 + $end.Length)
[System.IO.File]::WriteAllText($qrcPath, $newQrc, [System.Text.UTF8Encoding]::new($false))

Write-Host ""
Write-Host "已生成：" -ForegroundColor Green
Write-Host "  $indexPath（$($entries.Count) 个插件）"
foreach ($e in $entries) {
    Write-Host ("  {0,-28} v{1,-6} {2,7} 字节  {3}" -f $e.id, $e.latest.version, $e.latest.size, $e.latest.sha256.Substring(0, 12))
}
Write-Host ""
Write-Host "下一步：重新 configure + build（qrc 变了），然后在「插件市场」里安装。"
