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
  @{ name = 'default+profile'; defaults = $true; profile = $true },
  @{ name = 'default+watchpage'; defaults = $true; ytplayer = 0 },
  @{ name = 'default+browse0'; defaults = $true; browse = 0 },  # no YouTubeClean / BlockAds
  @{ name = 'default+background'; defaults = $true; background = $true },  # page left alone in the background
  @{ name = 'default+maxh0'; defaults = $true; maxh = 0 },  # no MaxVideoHeight cap
  @{ name = 'default+ythome0'; defaults = $true; ythome = 0 },  # YouTube's own home / results, not Float's light page
  @{ name = 'ref:single-process'; args = '--single-process' }
)
$siteConfigs = @('base', 'default', 'default+ahead0', 'default+throttle0')
if ($Configs -contains 'default+profile') { $siteConfigs += 'default+profile' }  # on request: the profiler costs CPU
if ($Configs) { $all = $all | Where-Object { $Configs -contains $_.name } }

$localConfigs = @('base', 'default')
$scenarios = @(@{ name = 'local'; url = (Resolve-Path $Media).Path; configs = $localConfigs })
if ($Online) {
  # YouTube refuses video data to datacenter addresses (CI): page weight only.
  # default: Float's player page (YouTubePlayer=1); default+watchpage: the watch page.
  # default+maxh0 (on request): no MaxVideoHeight cap; CI gets no video, so it shows nothing there.
  $ytConfigs = @('base', 'default', 'default+watchpage')
  if ($Configs -contains 'default+maxh0') { $ytConfigs += 'default+maxh0' }
  $scenarios += @{ name = 'youtube'; url = 'https://www.youtube.com/watch?v=aqz-KE-bpKQ'; configs = $ytConfigs }
  $scenarios += @{ name = 'niconico'; url = 'https://www.nicovideo.jp/watch/sm9'; configs = $siteConfigs }
  # Browsing pages: no video to wait for; the mouse rests on a new thumbnail every 3 s.
  # default: Float's light page (YouTubeHome=1); default+ythome0: YouTube's own pages with the other defaults.
  $pageConfigs = @('base', 'default', 'default+ythome0', 'default+background')
  $scenarios += @{ name = 'yt-home'; url = 'https://www.youtube.com/'; configs = $pageConfigs; page = $true }
  $scenarios += @{ name = 'yt-search'; url = 'https://www.youtube.com/results?search_query=lofi+hip+hop'; configs = $pageConfigs; page = $true }
  $scenarios += @{ name = 'yt-channel'; url = 'https://www.youtube.com/@LofiGirl/videos'; configs = @('base', 'default'); page = $true }
}

# Self time per function and per script in a DevTools CPU profile (Profiler.stop result).
function Summarize-Profile([string]$path) {
  $p = (Get-Content $path -Raw | ConvertFrom-Json).profile
  if (-not $p) { return @('(no profile)') }
  $nodes = @{}
  foreach ($n in $p.nodes) { $nodes[[int]$n.id] = $n.callFrame }
  $self = @{}
  $total = 0.0
  for ($i = 0; $i -lt $p.samples.Count; $i++) {
    $d = [double]$p.timeDeltas[$i]
    $id = [int]$p.samples[$i]
    $self[$id] = $self[$id] + $d
    $total += $d
  }
  if ($total -le 0) { return @('(empty profile)') }
  $fn = @{}; $script = @{}
  foreach ($id in $self.Keys) {
    $cf = $nodes[$id]
    $file = if ($cf.url) { ($cf.url -split '[?#]')[0] -replace '^.*/', '' } else { '' }
    $name = if ($cf.functionName) { $cf.functionName } else { '(anonymous)' }
    $k = if ($file) { "$name ($($file):$($cf.lineNumber + 1))" } else { $name }
    $fn[$k] = $fn[$k] + $self[$id]
    $sk = if ($cf.url) { ($cf.url -split '[?#]')[0] } else { $name }
    $script[$sk] = $script[$sk] + $self[$id]
  }
  $out = @("profile $([math]::Round($total / 1e6, 1)) s; self time, % of the profile")
  $out += '  by function:'
  $fn.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 20 |
    ForEach-Object { $out += ('    {0,5:N1}%  {1}' -f (100 * $_.Value / $total), $_.Key) }
  $out += '  by script:'
  $script.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 12 |
    ForEach-Object { $out += ('    {0,5:N1}%  {1}' -f (100 * $_.Value / $total), $_.Key) }
  return $out
}

$rows = @()
$profiles = @()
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
    if ($c.profile) { $line += ' --profile' }
    if ($c.ContainsKey('ytplayer')) { $line += " --yt-player $($c.ytplayer)" }
    if ($c.ContainsKey('browse')) { $line += " --browse-opt $($c.browse)" }
    if ($c.ContainsKey('maxh')) { $line += " --max-height $($c.maxh)" }
    if ($c.ContainsKey('ythome')) { $line += " --yt-home $($c.ythome)" }
    if ($s.page) { $line += ' --page' }
    if ($c.background) { $line += ' --background' }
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
    $types = ($j.last.processes | ForEach-Object {
      if ($null -ne $_.cpu_pct) { '{0} {1} MB {2}%' -f $_.type, $_.ws_mb, $_.cpu_pct } else { '{0} {1} MB' -f $_.type, $_.ws_mb } }) -join ', '
    $row = [pscustomobject]@{
      scenario = $s.name; config = $c.name; playing = $j.playing; ahead = $j.buffer_ahead_s
      samples = $j.samples; fitted_samples = $j.fitted_samples; low_memory_samples = $j.low_memory_samples
      ws = $j.ws_mb.median; private_ws = $j.private_ws_mb.median; commit = $j.commit_mb.median
      dropped_pct = if ($j.playback.frames -gt 0) { [math]::Round(100.0 * $j.playback.dropped / $j.playback.frames, 2) } else { $null }
      ws_min = $j.ws_mb.min; ws_last = $j.last.ws_mb; pws_last = $j.last.private_ws_mb; procs = @($j.last.processes).Count; cpu = $j.cpu_percent
      video = if ($s.page) { 'page: nodes={0} imgs={1} videos={2} (src {3}, played {4}) ads={5} (shown {6}) shorts={7} requests={8} heap={9}MB hovered={10} float-items={11} {12}' -f $j.playback.nodes, $j.playback.imgs, $j.playback.videos, $j.playback.videosWithSrc, $j.playback.videosPlayed, $j.playback.ads, $j.playback.adsShown, $j.playback.shorts, $j.playback.requests, $j.playback.heapMB, $j.playback.hovered, $j.playback.floatItems, $j.playback.note } else { '{0}x{1} {5} t={2} dropped={3}/{4} heap={6}MB nodes={7} canvas={8} buf={9}s src={10} progress={11}{12}' -f $j.playback.w, $j.playback.h, $j.playback.t, $j.playback.dropped, $j.playback.frames, $j.playback.mime, $j.playback.heapMB, $j.playback.nodes, $j.playback.canvases, $j.playback.bufferedS, $j.playback.src, $j.playback.progress, $(if ($j.playback.switched) { ' (switched)' } else { '' }) }
      main = if ($j.page_main) { '{0} / {1} / {2} / {3}' -f $j.page_main.task_pct, $j.page_main.script_pct, $j.page_main.layout_pct, $j.page_main.style_pct } else { '' }
      types = $types; args = $j.args
    }
    $rows += $row
    Write-Host ("   playing={0} ws={1} MB private_ws={2} MB commit={3} MB procs={4} cpu={5}%" -f `
        $row.playing, $row.ws, $row.private_ws, $row.commit, $row.procs, $row.cpu)
    Write-Host "   $types"
    if ($row.main) { Write-Host "   page main thread % (task / script / layout / style): $($row.main)" }
    $prof = Join-Path $dir 'profile.json'
    if (Test-Path $prof) { $profiles += @{ name = "$($s.name) / $($c.name)"; lines = (Summarize-Profile $prof) } }
    if (-not $j.playing) { Write-Host "   page: $($j.playback.title) | t=$($j.playback.t) progress=$($j.playback.progress) frames | $($j.playback.text)"
      if ($j.playback.diag) { Write-Host "   diag: $($j.playback.diag | ConvertTo-Json -Compress -Depth 3)" } }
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
$md += @('| scenario | config | playing | BufferAhead (s) | samples fitted / LOW / total | working set MB (median / min / last) | private WS MB (median / last) | commit MB | processes | CPU % (1 core) | page main thread % (task / script / layout / style) | video |',
        '|---|---|---|---|---|---|---|---|---|---|---|---|')
foreach ($r in $rows) {
  $md += "| $($r.scenario) | $($r.config) | $($r.playing) | $($r.ahead) | $($r.fitted_samples) / $($r.low_memory_samples) / $($r.samples) | $($r.ws) / $($r.ws_min) / $($r.ws_last) | $($r.private_ws) / $($r.pws_last) | $($r.commit) | $($r.procs) | $($r.cpu) | $($r.main) | $($r.video) |"
}
$md += ''
$md += '<details><summary>per-process working set (last sample) and command line</summary>'
$md += ''
foreach ($r in $rows) { $md += "- **$($r.scenario) / $($r.config)**: $($r.types)  ``$($r.args)``" }
$md += '</details>'
foreach ($pr in $profiles) {
  $md += ''
  $md += "<details><summary>CPU profile of the page: $($pr.name)</summary>"
  $md += ''
  $md += '```'
  $md += $pr.lines
  $md += '```'
  $md += '</details>'
  Write-Host "== CPU profile: $($pr.name)"
  $pr.lines | ForEach-Object { Write-Host $_ }
}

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
