# Grava a TELA INTEIRA enquanto roda a demonstracao (feche antes o que for privado).
# Gera demonstracao.mp4. Use -Teste para nao transmitir a tela e o microfone reais.
param([int]$Segundos = 90, [switch]$Teste)
$ErrorActionPreference = 'Stop'
if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) { throw "Instale o ffmpeg: winget install Gyan.FFmpeg" }
& "$PSScriptRoot\demo.ps1" -Teste:$Teste
ffmpeg -y -f gdigrab -framerate 30 -t $Segundos -i desktop -vf "scale=1280:-2" -pix_fmt yuv420p "$PSScriptRoot\demonstracao.mp4"
