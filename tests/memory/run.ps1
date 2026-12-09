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
  [string]$Media,   # default: media.html next to this script
  [switch]$Online,
  [string[]]$Configs,
  # Spec budgets (docs/SPEC.md, chapter 3): required ones fail the run.
  [string]$Budget   # default: ..\budget.json
)
$ErrorActionPreference = 'Stop'
# Windows PowerShell 5.1 leaves $PSScriptRoot empty in parameter defaults.
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Media) { $Media = Join-Path $here 'media.html' }
if (-not $Budget) { $Budget = Join-Path $here '..\budget.json' }
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path

# Product defaults come from the application's Config, including new options.
$all = @(
  @{ name = 'base' },
  @{ name = 'saver'; saver = $true },
  @{ name = 'default'; defaults = $true },
  @{ name = 'default+ahead0'; defaults = $true; ahead = 0 },
  @{ name = 'default+throttle0'; defaults = $true; throttle = 0 },  # page animation frames not slowed
  @{ name = 'ref:single-process'; args = '--single-process' }
)
$siteConfigs = @('base', 'default', 'default+ahead0', 'default+throttle0')
if ($Configs) { $all = $all | Where-Object { $Configs -contains $_.name } }

$localConfigs = @('base', 'default')
$scenarios = @(@{ name = 'local'; url = (Resolve-Path $Media).Path; configs = $localConfigs })
if ($Online) {
  # YouTube refuses video data to datacenter addresses (CI): page weight only.
  # Player-only pages (embed) were measured once and do not autoplay here:
  # YouTube embed 93 MB / Niconico embed 84 MB working set (watch pages 181 / 243).
  $scenarios += @{ name = 'youtube'; url = 'https://www.youtube.com/watch?v=aqz-KE-bpKQ'; configs = @('base', 'default', 'default+throttle0') }
  $scenarios += @{ name = 'niconico'; url = 'https://www.nicovideo.jp/watch/sm9'; configs = $siteConfigs }
}

$rows = @()
$localFailures = @()
foreach ($s in $scenarios) {
  foreach ($c in ($all | Where-Object { $s.configs -contains $_.name })) {
    $dir = Join-Path $Out ("{0}-{1}" -f $s.name, ($c.name -replace '[^\w+-]', '_'))
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    $line = "--memtest `"$dir`""
    if ($c.args) { $line += " --browser-args `"$($c.args)`"" }
    if ($c.defaults) { $line += ' --product-defaults' }
    if ($c.saver) { $line += ' --saver' }
    if ($c.ContainsKey('ahead')) { $line += " --ahead $($c.ahead)" }
    if ($c.ContainsKey('throttle')) { $line += " --throttle $($c.throttle)" }
    $line += " `"$($s.url)`""
    Write-Host "== $($s.name) / $($c.name): Float.exe $line"
    $p = Start-Process $Exe -ArgumentList $line -PassThru
    $null = $p.Handle
    $timedOut = -not $p.WaitForExit(200000)
    if ($timedOut) { $p.Kill(); Write-Host '   timed out' }
    Start-Sleep -Seconds 3  # let the WebView2 processes of this profile exit
    $json = Join-Path $dir 'memtest.json'
    if (-not (Test-Path $json)) {
      Write-Host '   no result'
      if ($s.name -eq 'local') { $localFailures += "$($c.name) produced no result" }
      continue
    }
    $j = Get-Content $json -Raw | ConvertFrom-Json
    if ($s.name -eq 'local' -and ($timedOut -or $p.ExitCode -ne 0 -or -not $j.playing -or $j.samples -ne 30)) {
      $localFailures += "$($c.name) did not complete local playback with 30 samples"
    }
    $types = ($j.last.processes | ForEach-Object { '{0} {1}' -f $_.type, $_.ws_mb }) -join ', '
    $row = [pscustomobject]@{
      scenario = $s.name; config = $c.name; playing = $j.playing; ahead = $j.buffer_ahead_s
      samples = $j.samples; fitted_samples = $j.fitted_samples; low_memory_samples = $j.low_memory_samples
      ws = $j.ws_mb.median; private_ws = $j.private_ws_mb.median; commit = $j.commit_mb.median
      dropped_pct = if ($j.playback.frames -gt 0) { [math]::Round(100.0 * $j.playback.dropped / $j.playback.frames, 2) } else { $null }
      ws_min = $j.ws_mb.min; ws_last = $j.last.ws_mb; pws_last = $j.last.private_ws_mb; procs = @($j.last.processes).Count; cpu = $j.cpu_percent
      video = '{0}x{1} {5} t={2} dropped={3}/{4} heap={6}MB nodes={7} canvas={8} buf={9}s src={10} progress={11}{12}' -f $j.playback.w, $j.playback.h, $j.playback.t, $j.playback.dropped, $j.playback.frames, $j.playback.mime, $j.playback.heapMB, $j.playback.nodes, $j.playback.canvases, $j.playback.bufferedS, $j.playback.src, $j.playback.progress, $(if ($j.playback.switched) { ' (switched)' } else { '' })
      types = $types; args = $j.args
    }
    $rows += $row
    Write-Host ("   playing={0} ws={1} MB private_ws={2} MB commit={3} MB procs={4} cpu={5}%" -f `
        $row.playing, $row.ws, $row.private_ws, $row.commit, $row.procs, $row.cpu)
    Write-Host "   $types"
    if (-not $j.playing) { Write-Host "   page: $($j.playback.title) | t=$($j.playback.t) progress=$($j.playback.progress) frames | $($j.playback.text)" }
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
$md += @('| scenario | config | playing | BufferAhead (s) | samples fitted / LOW / total | working set MB (median / min / last) | private WS MB (median / last) | commit MB | processes | CPU % (1 core) | video |',
        '|---|---|---|---|---|---|---|---|---|---|---|')
foreach ($r in $rows) {
  $md += "| $($r.scenario) | $($r.config) | $($r.playing) | $($r.ahead) | $($r.fitted_samples) / $($r.low_memory_samples) / $($r.samples) | $($r.ws) / $($r.ws_min) / $($r.ws_last) | $($r.private_ws) / $($r.pws_last) | $($r.commit) | $($r.procs) | $($r.cpu) | $($r.video) |"
}
$md += ''
$md += '<details><summary>per-process working set (last sample) and command line</summary>'
$md += ''
foreach ($r in $rows) { $md += "- **$($r.scenario) / $($r.config)**: $($r.types)  ``$($r.args)``" }
$md += '</details>'

# ---- spec budgets ----------------------------------------------------------
$failed = 0
if ($Budget -and (Test-Path $Budget)) {
  $md += ''
  $md += '### Spec budgets (docs/SPEC.md, chapter 3)'
  $md += ''
  $md += '| ID | scenario / config | metric | value | budget | result |'
  $md += '|---|---|---|---|---|---|'
  foreach ($b in (Get-Content $Budget -Raw | ConvertFrom-Json).memory) {
    if (-not ($scenarios | Where-Object { $_.name -eq $b.scenario })) { continue }  # e.g. offline run
    if ($Configs -and $b.config -notin $Configs) { continue }
    $r = $rows | Where-Object { $_.scenario -eq $b.scenario -and $_.config -eq $b.config } | Select-Object -First 1
    $kind = if ($b.required) { 'required' } else { 'warning' }
    $v = if ($r) { $r.($b.metric) } else { $null }
    if ($null -eq $v) {
      $res = 'no result'; $ok = $false
    } else {
      $ok = [double]$v -le [double]$b.max; $res = if ($ok) { 'pass' } else { 'over' }
    }
    if ($b.metric -eq 'dropped_pct' -and $r -and -not $r.playing) { $ok = $false; $res = 'not playing' }
    $mark = if ($ok) { '✅' } elseif ($b.required) { '❌' } else { '⚠️' }
    $md += "| $($b.id) | $($b.scenario) / $($b.config) | $($b.metric) | $v | ≤ $($b.max) ($kind) | $mark $res |"
    if (-not $ok) {
      $msg = "$($b.id) $($b.scenario)/$($b.config) $($b.metric) = $v (budget $($b.max)): $res"
      if ($b.required) { Write-Host "::error title=Spec budget $($b.id)::$msg"; $failed++ }
      else { Write-Host "::warning title=Spec budget $($b.id)::$msg" }
    }
  }
}

$md -join "`n" | Set-Content (Join-Path $Out 'results.md') -Encoding utf8
if ($env:GITHUB_STEP_SUMMARY) { $md -join "`n" | Add-Content $env:GITHUB_STEP_SUMMARY -Encoding utf8 }
$md -join "`n"
if ($localFailures) { throw ($localFailures -join '; ') }
if ($failed) { throw "$failed required benchmark budget(s) failed." }
