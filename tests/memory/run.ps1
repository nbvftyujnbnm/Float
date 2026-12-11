# Playback memory benchmark for Float.
#
#   pwsh tests/memory/run.ps1 -Exe build\MinSizeRel\Float.exe [-Online] [-Configs base,saver]
#   pwsh tests/memory/run.ps1 -Exe Float.exe -Minutes 20 -Scenarios local-mse [-Url URL]
#
# Needs a build configured with -DFLOAT_SELFTEST=ON (it adds --memtest).
# Each configuration starts Float with its own empty WebView2 profile, opens
# the start page, then the video page, turns on fit mode, waits 10 s and takes
# 30 samples of every process Float started (host, WebView2 browser,
# renderer, GPU, utilities, crash handler). With -Minutes N: one sample every
# 10 s for N minutes, and how much each kind of process grew after the first
# minute (memory that builds up while a video keeps playing).
param(
  [Parameter(Mandatory = $true)][string]$Exe,
  [string]$Out = 'memtest-out',
  [string]$Media,   # default: media.html next to this script
  [switch]$Online,
  [string[]]$Configs,
  [string[]]$Scenarios,  # only these (local, local-mse, youtube, niconico, yt-home, ..., custom)
  [string]$Url,          # also this video (scenario "custom", Float's defaults)
  [int]$Minutes = 0,     # long run: N minutes of samples, 10 s apart
  # Spec budgets (docs/SPEC.md, chapter 3): required ones fail the run.
  [string]$Budget   # default: ..\budget.json; "none": no budgets (long runs)
)
$ErrorActionPreference = 'Stop'
# powershell -File passes "a,b" as one string: split lists given that way.
$Configs = @($Configs | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Scenarios = @($Scenarios | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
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
  @{ name = 'default+trim0'; defaults = $true; trim = 0 },  # no working-set trims (TrimInFit, TrimInBackground, TrimAfterLoad)
  @{ name = 'default+mse0'; defaults = $true; mediabuf = 0 },  # MediaBufferMB=0: Chromium keeps played MSE data up to 150 MB a buffer
  # #13 P3 (on request): smaller MSE buffers, a shorter look-ahead (long runs: memory-long).
  @{ name = 'default+mse32'; defaults = $true; mediabuf = 32 },
  @{ name = 'default+mse48'; defaults = $true; mediabuf = 48 },
  @{ name = 'default+ahead15'; defaults = $true; ahead = 15 },
  @{ name = 'default+maxh480'; defaults = $true; maxh = 480 },  # ... and 480p at most (a VR panel's size)
  # #13 P3 (on request, on every scenario): Float's defaults with one of its Chromium
  # arguments undone, to see whether it still does anything (a runtime update can drop one).
  @{ name = 'ab-network'; defaults = $true; args = '--disable-features=NetworkServiceInProcess2' },
  @{ name = 'ab-audio'; defaults = $true; args = '--enable-features=AudioServiceOutOfProcess' },
  @{ name = 'ab-bfcache'; defaults = $true; args = '--enable-features=BackForwardCache' },
  @{ name = 'ab-spare'; defaults = $true; args = '--enable-features=SpareRendererForSitePerProcess' },
  @{ name = 'ab-jssize'; defaults = $true; args = '--js-flags=--no-optimize-for-size' },
  @{ name = 'ab-ooui'; defaults = $true; args = '--enable-features=msWebOOUI,msPdfOOUI' },
  @{ name = 'default+vr'; defaults = $true; vr = 'on' },  # the VR side in Float: window capture and texture copy (no SteamVR)
  @{ name = 'default+vr-away'; defaults = $true; vr = 'away' },  # ... the window out of the headset's sight (V-4: no copies)
  # #13: the Discord window open beside (Discord's origin served by Float: no network, no login), on the
  # same WebView2 browser; its host is counted too. Not with browser arguments of its own (local-mse):
  # windows with different ones cannot share a browser.
  @{ name = 'default+vr+discord'; defaults = $true; vr = 'on'; discord = $true },
  # G-5 (on request): Chromium's GPU memory limits, VR on. Without a GPU (CI) the
  # textures are in the GPU process's own memory, so its commit stands for VRAM.
  @{ name = 'default+vr+gpumem64'; defaults = $true; vr = 'on'; args = '--force-gpu-mem-available-mb=64' },
  @{ name = 'default+vr+discard16'; defaults = $true; vr = 'on'; args = '--force-gpu-mem-discardable-limit-mb=16' },
  @{ name = 'default+vr+lowres'; defaults = $true; vr = 'on'; args = '--enable-low-res-tiling' },
  @{ name = 'ref:single-process'; args = '--single-process' }
)
$siteConfigs = @('base', 'default', 'default+ahead0', 'default+throttle0')
if ($Configs -contains 'default+profile') { $siteConfigs += 'default+profile' }  # on request: the profiler costs CPU
# On request, on every video: the long-run comparisons (played MSE data kept, no trims).
$videoExtras = @($Configs | Where-Object { $_ -in @('default+mse0', 'default+trim0', 'default+mse32', 'default+mse48', 'default+ahead15', 'default+maxh480') })
$siteConfigs += $videoExtras
# #13 P3: the one-argument A/B runs go to every scenario asked for.
$abConfigs = @($Configs | Where-Object { $_ -like 'ab-*' })
$siteConfigs += $abConfigs
if ($Configs) { $all = $all | Where-Object { $Configs -contains $_.name } }

$localConfigs = if ($Configs) { $Configs } else { @('base', 'default', 'default+vr', 'default+vr-away', 'default+vr+discord') }  # local videos: any configuration asked for
$plan = @(@{ name = 'local'; url = (Resolve-Path $Media).Path; configs = $localConfigs })
# The same video through Media Source Extensions, as streaming sites play it
# (needs media-v.webm / media-a.webm, made by CI next to media.webm).
$mse = Join-Path (Split-Path -Parent $Media) 'mse.html'
if ((Test-Path $mse) -and (Test-Path (Join-Path (Split-Path -Parent $Media) 'media-v.webm'))) {
  # HardwareDecodeOnly off: without a GPU (CI) the page would be told VP9 is not supported.
  $plan += @{ name = 'local-mse'; url = (Resolve-Path $mse).Path; configs = @($localConfigs | Where-Object { $_ -ne 'default+vr+discord' }); args = '--allow-file-access-from-files'; hw = 0 }
}
if ($Online) {
  # YouTube refuses video data to datacenter addresses (CI): page weight only.
  # default: Float's player page (YouTubePlayer=1); default+watchpage: the watch page.
  # default+maxh0 (on request): no MaxVideoHeight cap; CI gets no video, so it shows nothing there.
  $ytConfigs = @('base', 'default', 'default+watchpage')
  if ($Configs -contains 'default+maxh0') { $ytConfigs += 'default+maxh0' }
  $ytConfigs += $videoExtras + $abConfigs
  $plan += @{ name = 'youtube'; url = 'https://www.youtube.com/watch?v=aqz-KE-bpKQ'; configs = $ytConfigs }
  $plan += @{ name = 'niconico'; url = 'https://www.nicovideo.jp/watch/sm9'; configs = $siteConfigs }
  # Browsing pages: no video to wait for; the mouse rests on a new thumbnail every 3 s.
  # default: Float's light page (YouTubeHome=1); default+ythome0: YouTube's own pages with the other defaults.
  $pageConfigs = @('base', 'default', 'default+ythome0', 'default+background') + $abConfigs
  $plan += @{ name = 'yt-home'; url = 'https://www.youtube.com/'; configs = $pageConfigs; page = $true }
  $plan += @{ name = 'yt-search'; url = 'https://www.youtube.com/results?search_query=lofi+hip+hop'; configs = $pageConfigs; page = $true }
  $plan += @{ name = 'yt-channel'; url = 'https://www.youtube.com/@LofiGirl/videos'; configs = @('base', 'default'); page = $true }
}
if ($Url) { $plan += @{ name = 'custom'; url = $Url; configs = $(if ($Configs) { $Configs } else { @('default') }) } }
# PowerShell names ignore case: $Scenarios is the parameter, $plan what will run.
if ($Scenarios) { $plan = @($plan | Where-Object { $Scenarios -contains $_.name }) }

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

# Long runs: each sample's totals, per process type and the video's buffer, as CSV.
$seriesTypes = @('host', 'browser', 'renderer', 'gpu-process')
function Write-Series($j, [string]$path) {
  $lines = @((@('t_s', 'low', 'ws_mb', 'private_ws_mb', 'commit_mb') + ($seriesTypes | ForEach-Object { "$($_)_private_ws_mb"; "$($_)_commit_mb" }) +
             @('other_commit_mb', 'renderers', 'video_t', 'behind_s', 'ahead_s', 'dropped', 'heap_mb', 'nodes')) -join ',')
  foreach ($x in $j.series) {
    $cols = @($x.t_s, $x.low, $x.ws_mb, $x.private_ws_mb, $x.commit_mb)
    $other = [double]$x.commit_mb
    foreach ($t in $seriesTypes) {
      $v = $x.types.$t
      if ($v) { $cols += @($v.private_ws_mb, $v.commit_mb); $other -= [double]$v.commit_mb }
      else { $cols += @('', '') }
    }
    $n = if ($x.types.renderer) { $x.types.renderer.n } else { 0 }
    $vd = $x.video
    $cols += @([math]::Round($other, 1), $n, $vd.t, $vd.behind_s, $vd.ahead_s, $vd.dropped, $vd.heap_mb, $vd.nodes)
    $lines += ($cols -join ',')
  }
  $lines | Set-Content $path -Encoding utf8
}

# How much memory was added after the first minute (the trims and the page's
# start are over by then), per process type, and per 10 minutes.
function Get-Growth($j) {
  $ser = @($j.series)
  if ($ser.Count -lt 3) { return $null }
  $a = $ser | Where-Object { $_.t_s -ge 60 } | Select-Object -First 1
  if (-not $a) { $a = $ser[0] }
  $b = $ser[-1]
  $span = [double]$b.t_s - [double]$a.t_s
  if ($span -le 0) { return $null }
  $per10 = 600.0 / $span
  $d = { param($x, $y) [math]::Round([double]$y - [double]$x, 1) }
  $types = @()
  foreach ($t in $seriesTypes) {
    if ($a.types.$t -and $b.types.$t) { $types += '{0} {1:+0.0;-0.0} MB' -f $t, (& $d $a.types.$t.commit_mb $b.types.$t.commit_mb) }
  }
  $r = [pscustomobject]@{
    from_s = $a.t_s; to_s = $b.t_s
    private_ws = "$($a.private_ws_mb) → $($b.private_ws_mb)"; commit = "$($a.commit_mb) → $($b.commit_mb)"
    commit_per_10min = [math]::Round((& $d $a.commit_mb $b.commit_mb) * $per10, 1)
    private_ws_per_10min = [math]::Round((& $d $a.private_ws_mb $b.private_ws_mb) * $per10, 1)
    types = $types -join ', '
    video = if ($b.video) { 'behind {0} s, ahead {1} s, heap {2} → {3} MB, nodes {4} → {5}' -f $b.video.behind_s, $b.video.ahead_s, $a.video.heap_mb, $b.video.heap_mb, $a.video.nodes, $b.video.nodes } else { '' }
  }
  $r | Add-Member text ('{0}–{1} s: private WS {2} MB ({3:+0.0;-0.0}/10 min), commit {4} MB ({5:+0.0;-0.0}/10 min); commit by type: {6}; {7}' -f `
      $r.from_s, $r.to_s, $r.private_ws, $r.private_ws_per_10min, $r.commit, $r.commit_per_10min, $r.types, $r.video)
  return $r
}

$rows = @()
$profiles = @()
$localFailures = @()
foreach ($s in $plan) {
  foreach ($c in ($all | Where-Object { $s.configs -contains $_.name })) {
    $dir = Join-Path $Out ("{0}-{1}" -f $s.name, ($c.name -replace '[^\w+-]', '_'))
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    $line = "--memtest `"$dir`""
    $browserArgs = (@($c.args, $s.args) | Where-Object { $_ }) -join ' '
    if ($browserArgs) { $line += " --browser-args `"$browserArgs`"" }
    if ($c.defaults) { $line += ' --product-defaults' }
    if ($c.saver) { $line += ' --saver' }
    if ($c.ContainsKey('ahead')) { $line += " --ahead $($c.ahead)" }
    if ($c.ContainsKey('throttle')) { $line += " --throttle $($c.throttle)" }
    if ($c.profile) { $line += ' --profile' }
    if ($c.ContainsKey('ytplayer')) { $line += " --yt-player $($c.ytplayer)" }
    if ($c.ContainsKey('browse')) { $line += " --browse-opt $($c.browse)" }
    if ($c.ContainsKey('maxh')) { $line += " --max-height $($c.maxh)" }
    if ($c.ContainsKey('ythome')) { $line += " --yt-home $($c.ythome)" }
    if ($c.ContainsKey('trim')) { $line += " --trim $($c.trim)" }
    if ($c.ContainsKey('mediabuf')) { $line += " --media-buffer $($c.mediabuf)" }
    if ($s.ContainsKey('hw')) { $line += " --hw-decode $($s.hw)" }
    if ($Minutes -gt 0) { $line += " --minutes $Minutes" }
    if ($s.page) { $line += ' --page' }
    if ($c.background) { $line += ' --background' }
    if ($c.vr) { $line += ' --vr-capture' }
    if ($c.vr -eq 'away') { $line += ' --vr-away' }
    if ($c.discord) { $line += ' --with-discord' }
    $line += " `"$($s.url)`""
    Write-Host "== $($s.name) / $($c.name): Float.exe $line"
    $p = Start-Process $Exe -ArgumentList $line -PassThru
    $null = $p.Handle
    $timedOut = -not $p.WaitForExit(200000 + 60000 * [math]::Max($Minutes, 0))
    if ($timedOut) { $p.Kill(); Write-Host '   timed out' }
    Start-Sleep -Seconds 3  # let the WebView2 processes of this profile exit
    $json = Join-Path $dir 'memtest.json'
    if (-not (Test-Path $json)) {
      Write-Host '   no result'
      if ($s.name -eq 'local') { $localFailures += "$($c.name) produced no result" }
      continue
    }
    $j = Get-Content $json -Raw | ConvertFrom-Json
    $want = if ($Minutes -gt 0) { 6 * $Minutes } else { 30 }
    if ($s.name -eq 'local' -and ($timedOut -or $p.ExitCode -ne 0 -or -not $j.playing -or $j.samples -lt $want)) {
      $localFailures += "$($c.name) did not complete local playback with $want samples"
    }
    $growth = Get-Growth $j
    if ($j.series) { Write-Series $j (Join-Path $dir 'series.csv') }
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
      types = $types; args = $j.args; minutes = $j.minutes; growth = $growth; vr = $j.vr_capture
    }
    $rows += $row
    Write-Host ("   playing={0} ws={1} MB private_ws={2} MB commit={3} MB procs={4} cpu={5}%" -f `
        $row.playing, $row.ws, $row.private_ws, $row.commit, $row.procs, $row.cpu)
    Write-Host "   $types"
    if ($j.vr_capture) { Write-Host "   VR capture: $($j.vr_capture | ConvertTo-Json -Compress)" }
    if ($j.discord_window) { Write-Host "   Discord window: $($j.discord_window | ConvertTo-Json -Compress)" }
    if ($row.main) { Write-Host "   page main thread % (task / script / layout / style): $($row.main)" }
    if ($Minutes -gt 0 -and $growth) {
      Write-Host "   growth after the first minute: $($growth.text)"
      foreach ($x in @($j.series | Where-Object { $_.t_s % 60 -lt 10 })) {  # one line a minute
        $r = $x.types.renderer
        Write-Host ('     {0,4} s  commit {1,6} MB  private WS {2,6} MB  renderer commit {3,6} MB  played and kept {4} s' -f `
            $x.t_s, $x.commit_mb, $x.private_ws_mb, $(if ($r) { $r.commit_mb } else { '' }), $x.video.behind_s)
      }
    }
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
if ($Minutes -gt 0) {
  $md += ''
  $md += "### Long playback ($Minutes min, a sample every 10 s; growth after the first minute)"
  $md += ''
  $md += '| scenario | config | playing | private WS MB (1 min → end) | per 10 min | commit MB (1 min → end) | per 10 min | commit change by process type | video at the end |'
  $md += '|---|---|---|---|---|---|---|---|---|'
  foreach ($r in $rows) {
    $g = $r.growth
    if ($g) { $md += "| $($r.scenario) | $($r.config) | $($r.playing) | $($g.private_ws) | $($g.private_ws_per_10min) | $($g.commit) | $($g.commit_per_10min) | $($g.types) | $($g.video) |" }
  }
  $md += ''
  $md += 'Every sample: `series.csv` in each run''s folder.'
}
$md += ''
$md += '<details><summary>per-process working set (last sample) and command line</summary>'
$md += ''
foreach ($r in $rows) {
  $vr = if ($r.vr) { "  VR capture: $($r.vr | ConvertTo-Json -Compress)" } else { '' }
  $md += "- **$($r.scenario) / $($r.config)**: $($r.types)  ``$($r.args)``$vr"
}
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
    if (-not ($plan | Where-Object { $_.name -eq $b.scenario })) { continue }  # e.g. offline run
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
if (-not $rows) { throw 'Nothing was measured: no scenario and configuration matched.' }
if ($localFailures) { throw ($localFailures -join '; ') }
if ($failed) { throw "$failed required benchmark budget(s) failed." }
