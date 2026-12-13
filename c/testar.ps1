# Verifica RF-01..RF-04 e RNF-01..RNF-02 com fontes sinteticas, sem janelas. Logs em .\logs
param([int]$Segundos = 65, [int]$Porta = 5099)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\ambiente.ps1"
$exe = "$PSScriptRoot\streamsala.exe"
$logs = "$PSScriptRoot\logs"
New-Item -ItemType Directory -Force $logs | Out-Null
$iniciados = @()
function Start-Papel($nome, [string[]]$argumentos) {
    $p = Start-Process $exe -ArgumentList $argumentos -PassThru -NoNewWindow `
        -RedirectStandardOutput "$logs\$nome.log" -RedirectStandardError "$logs\$nome.err"
    $null = $p.Handle   # sem isso o ExitCode volta vazio no PowerShell 5.1
    $script:iniciados += $p
    $p
}
$falhas = 0
function Test-Item2($nome, $ok) {
    if ($ok) { Write-Host "PASSOU  $nome" } else { Write-Host "FALHOU  $nome"; $script:falhas++ }
}
try {
    Start-Papel servidor @('servidor', "$Porta") | Out-Null
    Start-Sleep 1
    $alvo = "127.0.0.1:$Porta"
    Start-Papel transmissor @('transmitir', $alvo, 'sala-demo', '--teste') | Out-Null
    Start-Sleep 2
    $esp = 1..5 | ForEach-Object { Start-Papel "espectador$_" @('assistir', $alvo, 'sala-demo', '--teste', "$Segundos") }
    Start-Sleep 3
    $sexto = Start-Papel sexto @('assistir', $alvo, 'sala-demo', '--teste', '5')
    $segundo = Start-Papel segundo-transmissor @('transmitir', $alvo, 'sala-demo', '--teste')
    Test-Item2 'RF-04 sexto espectador recusado' ($sexto.WaitForExit(10000) -and $sexto.ExitCode -eq 2)
    Test-Item2 'RF-04 segundo transmissor recusado' ($segundo.WaitForExit(10000) -and $segundo.ExitCode -eq 2)
    $i = 0
    foreach ($p in $esp) {
        $i++
        $terminou = $p.WaitForExit(($Segundos + 20) * 1000)
        $log = Get-Content "$logs\espectador$i.log" -Raw
        $atraso = if ($log -match 'Primeiro quadro apos ([\d.]+)') { [double]$Matches[1] } else { 999 }
        $fps = if ($log -match 'fps_medio=([\d.]+)') { [double]$Matches[1] } else { 0 }
        Test-Item2 "RF-02 espectador $i recebeu video e audio" ($terminou -and $p.ExitCode -eq 0)
        Test-Item2 "RNF-01 espectador ${i}: primeiro quadro em $atraso s (<= 10)" ($atraso -le 10)
        Test-Item2 "RNF-02 espectador ${i}: $fps fps (> 15) em 1280x720" ($fps -gt 15 -and $log -match '1280x720')
        Test-Item2 "Sincronismo espectador ${i}: relatorios RTCP recebidos" ($log -match 'rtcp=[1-9]')
        Test-Item2 "RF-03 espectador ${i}: RTT informado" ($log -match 'rtt=[\d.]+ ms')
    }
} finally {
    $iniciados | Where-Object { -not $_.HasExited } | ForEach-Object { Stop-Process -Id $_.Id }
}
if ($falhas) { throw "$falhas verificacao(oes) falharam" }
Write-Host "Todos os testes passaram."
