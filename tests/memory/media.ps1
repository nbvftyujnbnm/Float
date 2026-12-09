# The test video for run.ps1: VP9 + Opus, 1280x720, 60 s (media.webm), and
# its video and its audio alone for mse.html (media-v.webm, media-a.webm:
# Chromium's MSE takes this muxed file only as separate tracks, the way
# streaming sites send them anyway). Needs Python: pip installs ffmpeg.
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
python -m pip install --quiet imageio-ffmpeg
if ($LASTEXITCODE) { throw "pip failed: $LASTEXITCODE" }
$ff = python -c "import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())"
$m = Join-Path $here 'media.webm'
# ffmpeg is called directly: a PowerShell function would take -c:v as its own -c parameter.
& $ff -hide_banner -loglevel error -y -f lavfi -i testsrc2=size=1280x720:rate=30 `
  -f lavfi -i sine=frequency=440:sample_rate=48000 -t 60 `
  -c:v libvpx-vp9 -b:v 1500k -deadline realtime -cpu-used 8 -row-mt 1 -c:a libopus -b:a 96k $m
if ($LASTEXITCODE) { throw "ffmpeg failed: $LASTEXITCODE" }
& $ff -hide_banner -loglevel error -y -i $m -c copy -an (Join-Path $here 'media-v.webm')
if ($LASTEXITCODE) { throw "ffmpeg failed: $LASTEXITCODE" }
& $ff -hide_banner -loglevel error -y -i $m -c copy -vn (Join-Path $here 'media-a.webm')
if ($LASTEXITCODE) { throw "ffmpeg failed: $LASTEXITCODE" }
Get-ChildItem $here -Filter 'media*.webm' | Format-Table Name, Length
