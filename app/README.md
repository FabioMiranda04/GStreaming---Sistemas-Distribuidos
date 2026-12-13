# StreamSala

Protótipo acadêmico para transmitir áudio e vídeo ao vivo entre navegadores. O transmissor compartilha uma tela, janela ou aba e envia o áudio do microfone; os espectadores entram usando o código da mesma sala.

## Executar

É necessário Node.js 18 ou superior. O servidor usa apenas módulos que acompanham o Node.js, então não precisa instalar pacotes do projeto. A conexão com a internet é necessária para consultar o servidor STUN configurado.

### Linux

No terminal, entre na pasta `app` e inicie o servidor:

```bash
cd app
npm start
```

### Windows PowerShell

```powershell
cd app
npm start
```

Abra `http://localhost:3000` em duas abas do mesmo computador. Na primeira, mantenha o código `sala-demo`, escolha **Compartilhar minha tela** e clique em **Compartilhar tela**. Selecione a tela, janela ou aba no diálogo do navegador e permita o microfone. Na segunda aba, escolha **Assistir a uma transmissão** e entre com o mesmo código.

Se a porta 3000 estiver ocupada, escolha outra antes de iniciar. No Linux, use `PORT=3001 npm start`; no PowerShell, use `$env:PORT = "3001"` e depois rode `npm start`. Nesse caso, abra `http://localhost:3001`.

O navegador precisa permitir o compartilhamento de tela e o microfone. `localhost` é tratado como contexto seguro pelos navegadores; para acessar por outro dispositivo, publique a página com HTTPS e configure um servidor TURN para redes que não aceitam conexão direta.

## Como funciona

- O servidor Node.js entrega os arquivos da aplicação e coordena a entrada na sala e as mensagens de sinalização por chamadas HTTP curtas.
- A API WebRTC do navegador captura mídia, negocia a sessão e transmite áudio e vídeo diretamente entre cada transmissor e espectador.
- O servidor aceita um transmissor e até cinco espectadores por sala. Não grava nem encaminha o conteúdo de mídia.
- A interface mostra o estado da conexão, a taxa de quadros e a resolução recebida, além do RTT estimado do par ICE.

O protótipo usa um servidor STUN público para descobrir caminhos de rede. Ele não tem TURN, autenticação, gravação, chat ou moderação. Por isso, destina-se a demonstrações em redes confiáveis, não à publicação aberta na internet. Cada espectador cria uma conexão direta com o transmissor; o consumo de banda do transmissor cresce conforme o número de espectadores.

## Requisitos para avaliação

| ID | Requisito | Verificação prevista |
| --- | --- | --- |
| RF-01 | O transmissor compartilha uma tela e o microfone e exibe a prévia local. | Iniciar uma sala, selecionar uma tela ou janela e verificar imagem e áudio locais. |
| RF-02 | Um espectador pode entrar pelo código da sala e receber áudio e vídeo. | Abrir uma segunda aba e conferir mídia e estado da conexão. |
| RF-03 | A interface informa estado, FPS, resolução recebida e RTT estimado. | Observar os indicadores durante uma sessão. |
| RF-04 | O servidor limita cada sala a um transmissor e cinco espectadores. | Tentar iniciar um segundo transmissor e adicionar seis espectadores. |
| RNF-01 | Em rede local, a mídia deve começar em até 10 s após a entrada do espectador. | Cronometrar cinco tentativas e registrar cada valor. |
| RNF-02 | Em uma sessão de 60 s, a média deve ficar acima de 15 FPS em 720p, se a tela e a rede sustentarem essa qualidade. | Registrar FPS e resolução exibidos a cada 5 s. |
| RNF-03 | Ao sair ou encerrar o compartilhamento, a captura de tela e o microfone devem ser liberados. | Encerrar a sala e verificar que os indicadores do navegador desligam. |

Registre navegador, sistema operacional, resolução, tipo de rede, valores observados e eventuais falhas. Os números não devem ser preenchidos por estimativa.
