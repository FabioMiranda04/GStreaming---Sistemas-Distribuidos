# Compila streamsala.c com gcc (MinGW) contra o GStreamer oficial para Windows.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\ambiente.ps1"
$flags = (& "$gst\bin\pkg-config.exe" --cflags --libs gstreamer-1.0 gstreamer-video-1.0 gio-2.0) -split '\s+' | Where-Object { $_ }
gcc -std=c11 -O2 -Wall "$PSScriptRoot\streamsala.c" "$PSScriptRoot\janela.c" -o "$PSScriptRoot\streamsala.exe" @flags -luser32 -lgdi32
if ($LASTEXITCODE) { throw "falha na compilacao" }
Write-Host "OK: streamsala.exe"
