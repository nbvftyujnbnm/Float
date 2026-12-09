# Playback memory benchmark for Float.
#
#   pwsh tests/memory/run.ps1 -Exe build\MinSizeRel\Float.exe [-Online] [-Configs base,saver]
#
# Needs a build configured with -DFLOAT_SELFTEST=ON (it adds --memtest).
# Each configuration starts Float with its own empty WebView2 profile, opens
# the start page, then the video page, turns on fit mode, waits 10 s and takes
# 30 samples of every process Float started (host, WebView2 browser,
# renderer, GPU, utilities, crash handler).
param(
  [Parameter(Mandatory = $true)][string]$Exe,
  [string]$Out = 'memtest-out',
  [string]$Media = (Join-Path $PSScriptRoot 'media.html'),
  [switch]$Online,
  [string[]]$Configs
)
$ErrorActionPreference = 'Stop'
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path

# saver = Float's default MemorySaver flag set; args = extra browser flags.
$all = @(
  @{ name = 'base' },
  @{ name = 'saver' },
  @{ name = 'default' },  # Float's defaults (below)
  @{ name = 'default+ahead30'; ahead = 30 },
  @{ name = 'default+ahead15'; ahead = 15 },
  @{ name = 'ref:single-process'; args = '--single-process' }
)
# Parts of a name turn on: saver = MemorySaver flags, trim = TrimInFit,
# hw = HardwareDecodeOnly, strict = StrictTracking; default = all four.
foreach ($c in $all) {
  $d = $c.name -match 'default'
  $c.saver = $d -or $c.name -match 'saver'; $c.trim = $d -or $c.name -match 'trim'
  $c.hw = $d -or $c.name -match '\bhw\b'; $c.strict = $d -or $c.name -match 'strict'
}
$siteConfigs = @('base', 'default', 'default+ahead30', 'default+ahead15')
if ($Configs) { $all = $all | Where-Object { $Configs -contains $_.name } }

$localConfigs = @('base', 'default')
$scenarios = @(@{ name = 'local'; url = (Resolve-Path $Media).Path; configs = $localConfigs })
if ($Online) {
  # YouTube refuses video data to datacenter addresses (CI): page weight only.
  $scenarios += @{ name = 'youtube'; url = 'https://www.youtube.com/watch?v=aqz-KE-bpKQ'; configs = @('base', 'default') }
  $scenarios += @{ name = 'youtube-embed'; url = 'https://www.youtube.com/embed/aqz-KE-bpKQ?autoplay=1'; configs = @('default') }
  $scenarios += @{ name = 'niconico'; url = 'https://www.nicovideo.jp/watch/sm9'; configs = $siteConfigs }
  $scenarios += @{ name = 'niconico-embed'; url = 'https://embed.nicovideo.jp/watch/sm9?autoplay=1'; configs = @('default', 'default+ahead30') }
}

$rows = @()
foreach ($s in $scenarios) {
  foreach ($c in ($all | Where-Object { $s.configs -contains $_.name })) {
    $dir = Join-Path $Out ("{0}-{1}" -f $s.name, ($c.name -replace '[^\w+-]', '_'))
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    $line = "--memtest `"$dir`""
    if ($c.args) { $line += " --browser-args `"$($c.args)`"" }
    if ($c.saver) { $line += ' --saver' }
    if ($c.trim) { $line += ' --mem-low' }
    if ($c.hw) { $line += ' --hw-only' }
    if ($c.strict) { $line += ' --strict' }
    if ($c.ahead) { $line += " --ahead $($c.ahead)" }
    $line += " `"$($s.url)`""
    Write-Host "== $($s.name) / $($c.name): Float.exe $line"
    $p = Start-Process $Exe -ArgumentList $line -PassThru
    $null = $p.Handle
    if (-not $p.WaitForExit(200000)) { $p.Kill(); Write-Host '   timed out' }
    Start-Sleep -Seconds 3  # let the WebView2 processes of this profile exit
    $json = Join-Path $dir 'memtest.json'
    if (-not (Test-Path $json)) { Write-Host '   no result'; continue }
    $j = Get-Content $json -Raw | ConvertFrom-Json
    $types = ($j.last.processes | ForEach-Object { '{0} {1}' -f $_.type, $_.ws_mb }) -join ', '
    $row = [pscustomobject]@{
      scenario = $s.name; config = $c.name; playing = $j.playing
      ws = $j.ws_mb.median; private_ws = $j.private_ws_mb.median; commit = $j.commit_mb.median
      ws_min = $j.ws_mb.min; ws_last = $j.last.ws_mb; pws_last = $j.last.private_ws_mb; procs = @($j.last.processes).Count; cpu = $j.cpu_percent
      video = '{0}x{1} {5} t={2} dropped={3}/{4} heap={6}MB nodes={7} canvas={8} buf={9}s' -f $j.playback.w, $j.playback.h, $j.playback.t, $j.playback.dropped, $j.playback.frames, $j.playback.mime, $j.playback.heapMB, $j.playback.nodes, $j.playback.canvases, $j.playback.bufferedS
      types = $types; args = $j.args
    }
    $rows += $row
    Write-Host ("   playing={0} ws={1} MB private_ws={2} MB commit={3} MB procs={4} cpu={5}%" -f `
        $row.playing, $row.ws, $row.private_ws, $row.commit, $row.procs, $row.cpu)
    Write-Host "   $types"
    if (-not $j.playing) { Write-Host "   page: $($j.playback.title) | $($j.playback.text)" }
  }
}

$machine = Get-ChildItem $Out -Recurse -Filter memtest.json | Select-Object -First 1 |
           ForEach-Object { (Get-Content $_.FullName -Raw | ConvertFrom-Json).machine }
$rows | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $Out 'results.json') -Encoding utf8
$md = @()
if ($machine) {
  $md += "Machine: Windows $($machine.os), $($machine.cpus) CPUs, $($machine.ram_gb) GB RAM, " +
         "GPU: $($machine.gpus -join ' / '), $($machine.dpi) DPI"
  $md += ''
}
$md += @('| scenario | config | playing | working set MB (median / min / last) | private WS MB (median / last) | commit MB | processes | CPU % (1 core) | video |',
        '|---|---|---|---|---|---|---|---|---|')
foreach ($r in $rows) {
  $md += "| $($r.scenario) | $($r.config) | $($r.playing) | $($r.ws) / $($r.ws_min) / $($r.ws_last) | $($r.private_ws) / $($r.pws_last) | $($r.commit) | $($r.procs) | $($r.cpu) | $($r.video) |"
}
$md += ''
$md += '<details><summary>per-process working set (last sample) and command line</summary>'
$md += ''
foreach ($r in $rows) { $md += "- **$($r.scenario) / $($r.config)**: $($r.types)  ``$($r.args)``" }
$md += '</details>'
$md -join "`n" | Set-Content (Join-Path $Out 'results.md') -Encoding utf8
if ($env:GITHUB_STEP_SUMMARY) { $md -join "`n" | Add-Content $env:GITHUB_STEP_SUMMARY -Encoding utf8 }
$md -join "`n"
