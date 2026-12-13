# Abre servidor, transmissor (tela + microfone) e um espectador, cada um em sua janela.
# -Teste usa video e audio sinteticos no lugar da tela e do microfone.
param([switch]$Teste, [string]$Sala = 'sala-demo')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\ambiente.ps1"
if (-not (Test-Path "$PSScriptRoot\streamsala.exe")) { & "$PSScriptRoot\compilar.ps1" }
function Open-Papel($argumentos) {
    Start-Process powershell -ArgumentList '-NoExit', '-Command', "& '$PSScriptRoot\streamsala.exe' $argumentos"
}
Open-Papel 'servidor'
Start-Sleep 1
Open-Papel "transmitir 127.0.0.1 $Sala $(if ($Teste) { '--teste' })"
Start-Sleep 2
Open-Papel "assistir 127.0.0.1 $Sala"
