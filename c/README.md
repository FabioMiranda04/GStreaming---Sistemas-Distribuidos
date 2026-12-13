# StreamSala em C (GStreamer)

Versão nativa do protótipo web em `..\app`. Mantém salas, um transmissor, até cinco
espectadores e os indicadores de estado, FPS, resolução e RTT.

## Preparar (uma vez)

```powershell
winget install gstreamerproject.gstreamer
```

É necessário também o `gcc` (MinGW-w64, por exemplo `winget install BrechtSanders.WinLibs.POSIX.UCRT`).

```powershell
.\compilar.ps1
```

## Executar

Com janela (vídeo em cima; transmitir, assistir, mutar o microfone e trocar a qualidade embaixo):

Dê dois cliques em `abrir.bat`.

Se o PowerShell recusar os scripts `.ps1`, rode-os com `powershell -ExecutionPolicy Bypass -File nome.ps1`.

"Transmitir tela" com o servidor `127.0.0.1` já inicia o servidor de salas. Linha de comando:

Em cada janela do PowerShell, carregue o ambiente com `. .\ambiente.ps1` e rode um papel:

```powershell
.\streamsala.exe servidor
```

```powershell
.\streamsala.exe transmitir 127.0.0.1 sala-demo
```

```powershell
.\streamsala.exe assistir 127.0.0.1 sala-demo
```

Em computadores diferentes, rode o servidor no computador do transmissor e troque `127.0.0.1`
pelo IP dele na rede local nos espectadores. O transmissor continua usando o IP da rede local
(não `127.0.0.1`) se o servidor estiver em outra máquina. Libere no firewall a porta TCP 5000 no
servidor e a entrada UDP nos espectadores.

Para gravar o vídeo da demonstração (grava a tela inteira; feche antes o que for privado):

```powershell
.\gravar-demo.ps1
```

Para uma demonstração completa (abre servidor, transmissor e um espectador):

```powershell
.\demo.ps1
```

`Ctrl+C` encerra e libera tela e microfone.

## Testar

```powershell
.\testar.ps1
```

Usa vídeo e áudio sintéticos (`--teste`), inicia cinco espectadores, tenta um sexto e um segundo
transmissor, e verifica RF-02, RF-03, RF-04, RNF-01 e RNF-02. Logs em `logs\`.
RF-01 e RNF-03 dependem de tela e microfone reais: confira com `demo.ps1` e com o indicador de
microfone do Windows.

## Limitações

- Somente rede local: não há travessia de NAT (STUN/TURN).
- Mídia e controle sem criptografia e sem autenticação. Use apenas em redes confiáveis.
- O transmissor envia uma cópia do fluxo a cada espectador (cerca de 2,5 Mbit/s de vídeo cada).
- O RTCP segue só do transmissor para o espectador (sincronismo de áudio e vídeo via `rtpbin`).
- Avisos sobre `giolibproxy.dll` ao iniciar são inofensivos.
- O RTT mostrado passa pelo servidor (espectador, servidor, transmissor e volta), não pelo caminho da mídia.
