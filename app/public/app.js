const elements = {
  role: document.querySelector("#roleSelect"),
  room: document.querySelector("#roomInput"),
  connect: document.querySelector("#connectButton"),
  leave: document.querySelector("#leaveButton"),
  copy: document.querySelector("#copyButton"),
  feedback: document.querySelector("#feedback"),
  state: document.querySelector("#connectionState"),
  videoStats: document.querySelector("#videoStats"),
  latencyStats: document.querySelector("#latencyStats"),
  viewerCount: document.querySelector("#viewerCount"),
  liveIndicator: document.querySelector("#liveIndicator"),
  liveLabel: document.querySelector("#liveLabel"),
  videoFrame: document.querySelector("#videoFrame"),
  localVideo: document.querySelector("#localVideo"),
  remoteVideo: document.querySelector("#remoteVideo"),
};

const rtcConfig = {
  iceServers: [{ urls: "stun:stun.l.google.com:19302" }],
};

let clientId = null;
let localStream = null;
let roomRole = null;
let activeRoom = null;
let metricTimer = null;
let pollTimer = null;
let polling = false;
let cleaningUp = false;
const peers = new Map();
const pendingCandidates = new Map();

function setFeedback(message, isError = false) {
  elements.feedback.textContent = message;
  elements.feedback.classList.toggle("error", isError);
}

function setConnectionState(message) {
  elements.state.textContent = message;
}

function setLiveStatus(label, mode = "") {
  elements.liveLabel.textContent = label;
  elements.liveIndicator.classList.toggle("active", mode === "active");
  elements.liveIndicator.classList.toggle("broadcasting", mode === "broadcasting");
}

function updateViewerCount() {
  const count = peers.size;
  elements.viewerCount.textContent = `${count} ${count === 1 ? "espectador" : "espectadores"}`;
}

function updateControls(isConnected) {
  elements.role.disabled = isConnected;
  elements.room.disabled = isConnected;
  elements.copy.disabled = isConnected;
  elements.connect.hidden = isConnected;
  elements.leave.hidden = !isConnected;
}

function sendSignal(signalType, peerId, payload) {
  if (!clientId) return;
  fetch("/api/signal", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ clientId, signalType, peerId, payload }),
  }).then(async (response) => {
    if (!response.ok) {
      const result = await response.json().catch(() => ({}));
      throw new Error(result.message || "Falha ao enviar sinalização.");
    }
  }).catch((error) => {
    console.error("Falha ao enviar sinalização:", error);
    setFeedback(error.message, true);
  });
}

function getPeerConnection(peerId) {
  if (peers.has(peerId)) return peers.get(peerId);

  const peer = new RTCPeerConnection(rtcConfig);
  peers.set(peerId, peer);
  pendingCandidates.set(peerId, []);
  updateViewerCount();

  if (roomRole === "host" && localStream) {
    for (const track of localStream.getTracks()) peer.addTrack(track, localStream);
  }

  peer.onicecandidate = (event) => {
    if (event.candidate) sendSignal("ice-candidate", peerId, event.candidate);
  };

  peer.ontrack = (event) => {
    if (roomRole === "viewer") {
      if (event.streams[0]) {
        elements.remoteVideo.srcObject = event.streams[0];
      } else {
        const stream = elements.remoteVideo.srcObject || new MediaStream();
        stream.addTrack(event.track);
        elements.remoteVideo.srcObject = stream;
      }
      elements.videoFrame.classList.add("is-viewing");
      setConnectionState("Vídeo recebido");
      setLiveStatus("Ao vivo", "active");
      elements.remoteVideo.play().catch(() => {});
    }
  };

  peer.onconnectionstatechange = () => {
    if (peer.connectionState === "connected") {
      setConnectionState(roomRole === "host" ? "Transmissão conectada" : "Conectado");
      if (roomRole === "host") setLiveStatus("Transmitindo", "broadcasting");
    } else if (peer.connectionState === "failed") {
      setConnectionState("Falha na conexão");
      setFeedback("Não foi possível conectar os navegadores. Confira a rede e tente novamente.", true);
    } else if (peer.connectionState === "disconnected") {
      setConnectionState("Reconectando…");
    }
  };

  return peer;
}

async function flushPendingCandidates(peerId, peer) {
  const candidates = pendingCandidates.get(peerId) || [];
  pendingCandidates.set(peerId, []);
  for (const candidate of candidates) {
    await peer.addIceCandidate(candidate);
  }
}

async function handlePeerJoined(peerId) {
  if (roomRole !== "host" || peers.has(peerId)) return;
  const peer = getPeerConnection(peerId);
  try {
    const offer = await peer.createOffer();
    await peer.setLocalDescription(offer);
    sendSignal("offer", peerId, peer.localDescription);
    setFeedback("Espectador conectado à sala. Aguardando a negociação do vídeo.");
  } catch (error) {
    console.error("Falha ao criar oferta WebRTC:", error);
    setFeedback("Não foi possível iniciar a conexão com o espectador.", true);
  }
}

async function handleSignal(message) {
  const peer = getPeerConnection(message.peerId);
  try {
    if (message.signalType === "offer" && roomRole === "viewer") {
      await peer.setRemoteDescription(message.payload);
      await flushPendingCandidates(message.peerId, peer);
      const answer = await peer.createAnswer();
      await peer.setLocalDescription(answer);
      sendSignal("answer", message.peerId, peer.localDescription);
      setConnectionState("Conectando vídeo…");
      setFeedback("Negociando a conexão de áudio e vídeo.");
    } else if (message.signalType === "answer" && roomRole === "host") {
      await peer.setRemoteDescription(message.payload);
      await flushPendingCandidates(message.peerId, peer);
    } else if (message.signalType === "ice-candidate" && message.payload) {
      if (peer.remoteDescription) {
        await peer.addIceCandidate(message.payload);
      } else {
        pendingCandidates.get(message.peerId)?.push(message.payload);
      }
    }
  } catch (error) {
    console.error("Falha durante a negociação WebRTC:", error);
    setFeedback("A negociação da conexão falhou. Saia da sala e tente novamente.", true);
  }
}

function removePeer(peerId) {
  const peer = peers.get(peerId);
  if (peer) peer.close();
  peers.delete(peerId);
  pendingCandidates.delete(peerId);
  updateViewerCount();

  if (roomRole === "viewer") {
    elements.remoteVideo.srcObject = null;
    elements.videoFrame.classList.remove("is-viewing");
    elements.videoStats.textContent = "—";
    elements.latencyStats.textContent = "—";
    setLiveStatus("Aguardando", "");
  }
  if (roomRole === "host" && peers.size === 0) setLiveStatus("Transmitindo", "broadcasting");
}

async function connectToRoom() {
  if (!window.RTCPeerConnection) {
    setFeedback("Este navegador não oferece suporte ao WebRTC.", true);
    return;
  }

  const role = elements.role.value;
  const roomId = elements.room.value.trim();
  if (!/^[a-zA-Z0-9_-]{1,32}$/.test(roomId)) {
    setFeedback("O código deve ter de 1 a 32 caracteres: letras, números, hífen ou sublinhado.", true);
    elements.room.focus();
    return;
  }

  elements.connect.disabled = true;
  setFeedback(role === "host" ? "Escolha a tela ou janela e permita o acesso ao microfone…" : "Entrando na sala…");

  let screenShareEnded = false;
  if (role === "host") {
    if (!navigator.mediaDevices?.getDisplayMedia || !navigator.mediaDevices?.getUserMedia) {
      setFeedback("O compartilhamento exige localhost ou uma página HTTPS neste navegador.", true);
      elements.connect.disabled = false;
      return;
    }
    let screenStream = null;
    let microphoneStream = null;
    try {
      screenStream = await navigator.mediaDevices.getDisplayMedia({
        video: {
          width: { ideal: 1280 },
          height: { ideal: 720 },
          frameRate: { ideal: 30, max: 30 },
        },
        audio: false,
      });
      microphoneStream = await navigator.mediaDevices.getUserMedia({
        audio: { echoCancellation: true, noiseSuppression: true },
        video: false,
      });
      localStream = new MediaStream([
        ...screenStream.getVideoTracks(),
        ...microphoneStream.getAudioTracks(),
      ]);
      const screenTrack = screenStream.getVideoTracks()[0];
      screenTrack.addEventListener("ended", () => {
        if (cleaningUp) return;
        if (roomRole !== "host" || !activeRoom) {
          screenShareEnded = true;
          return;
        }
        leaveRoom();
        setFeedback("O compartilhamento de tela foi encerrado.");
      }, { once: true });
      elements.localVideo.srcObject = localStream;
      elements.videoFrame.classList.add("is-hosting");
    } catch (error) {
      console.error("Compartilhamento de tela ou acesso ao microfone negado:", error);
      for (const stream of [screenStream, microphoneStream]) {
        for (const track of stream?.getTracks() || []) track.stop();
      }
      localStream = null;
      setFeedback("Compartilhe uma tela e permita o acesso ao microfone para iniciar.", true);
      elements.connect.disabled = false;
      return;
    }
  }

  roomRole = role;
  activeRoom = roomId;
  if (role === "host" && screenShareEnded) {
    leaveRoom(false);
    setFeedback("O compartilhamento de tela foi encerrado antes de entrar na sala.", true);
    return;
  }
  try {
    const response = await fetch("/api/join", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ roomId, role }),
    });
    const result = await response.json();
    if (!response.ok) throw new Error(result.message || "Não foi possível entrar na sala.");

    clientId = result.clientId;
    updateControls(true);
    elements.connect.disabled = false;
    setConnectionState(role === "host" ? "Sala pronta" : "Na sala");
    setLiveStatus(role === "host" ? "Transmitindo" : "Aguardando", role === "host" ? "broadcasting" : "");
    if (role === "host") {
      elements.viewerCount.textContent = `${result.viewerCount} ${result.viewerCount === 1 ? "espectador" : "espectadores"}`;
      setFeedback(`Transmissão ativa na sala “${roomId}”. Compartilhe o código com os espectadores.`);
    } else {
      setFeedback(`Você entrou na sala “${roomId}”.`);
    }

    startMetrics();
    startPolling();
    if (role === "host") {
      for (const peerId of result.existingPeers) await handlePeerJoined(peerId);
    } else if (!result.hasHost) {
      setConnectionState("Aguardando transmissão");
      setFeedback("Você entrou na sala. O vídeo começará quando o transmissor se conectar.");
    }
  } catch (error) {
    console.error("Falha ao entrar na sala:", error);
    setFeedback(error.message || "Não foi possível conectar ao servidor.", true);
    leaveRoom(false);
  }
}

function handleServerMessage(message) {
  if (message.type === "peer-joined") {
    handlePeerJoined(message.peerId);
  } else if (message.type === "peer-left") {
    removePeer(message.peerId);
    if (roomRole === "host") setFeedback("Um espectador saiu da sala.");
  } else if (message.type === "signal") {
    handleSignal(message);
  } else if (message.type === "waiting-for-host") {
    setConnectionState("Aguardando transmissão");
    setFeedback("Você entrou na sala. O vídeo começará quando o transmissor se conectar.");
  } else if (message.type === "stream-ended") {
    setConnectionState("Transmissão encerrada");
    setFeedback("O transmissor encerrou a sala.");
    for (const peerId of [...peers.keys()]) removePeer(peerId);
  }
}

function startPolling() {
  stopPolling();
  pollTimer = setInterval(async () => {
    if (!clientId || polling) return;
    polling = true;
    try {
      const response = await fetch(`/api/poll?clientId=${encodeURIComponent(clientId)}`, { cache: "no-store" });
      const result = await response.json();
      if (!response.ok) throw new Error(result.message || "A conexão com o servidor foi encerrada.");
      for (const message of result.messages) handleServerMessage(message);
    } catch (error) {
      console.error("Falha ao consultar a sala:", error);
      setFeedback(error.message || "A conexão com o servidor foi encerrada.", true);
      setConnectionState("Desconectado");
      leaveRoom(false);
    } finally {
      polling = false;
    }
  }, 300);
}

function stopPolling() {
  if (pollTimer) clearInterval(pollTimer);
  pollTimer = null;
  polling = false;
}

function stopMetrics() {
  if (metricTimer) clearInterval(metricTimer);
  metricTimer = null;
}

function startMetrics() {
  stopMetrics();
  metricTimer = setInterval(async () => {
    const peer = peers.values().next().value;
    if (!peer) {
      elements.videoStats.textContent = roomRole === "host" ? "Pronto" : "Aguardando";
      elements.latencyStats.textContent = "—";
      return;
    }

    try {
      const stats = await peer.getStats();
      let video = null;
      let roundTrip = null;
      stats.forEach((stat) => {
        if (stat.type === "inbound-rtp" && stat.kind === "video" && !stat.isRemote) video = stat;
        if (stat.type === "candidate-pair" && stat.state === "succeeded" && stat.nominated) roundTrip = stat.currentRoundTripTime;
      });

      if (video) {
        const fps = Number.isFinite(video.framesPerSecond) ? `${Math.round(video.framesPerSecond)} fps` : "Recebendo";
        const width = video.frameWidth && video.frameHeight ? ` · ${video.frameWidth}×${video.frameHeight}` : "";
        elements.videoStats.textContent = `${fps}${width}`;
      } else {
        elements.videoStats.textContent = roomRole === "host" ? "Enviando" : "Aguardando vídeo";
      }
      elements.latencyStats.textContent = Number.isFinite(roundTrip) ? `${Math.round(roundTrip * 1000)} ms` : "—";
    } catch {
      elements.videoStats.textContent = "—";
    }
  }, 2000);
}

function leaveRoom(notifyServer = true) {
  if (cleaningUp) return;
  cleaningUp = true;
  const leavingClientId = clientId;
  if (notifyServer && leavingClientId) {
    fetch("/api/leave", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ clientId: leavingClientId }),
      keepalive: true,
    }).catch(() => {});
  }
  clientId = null;
  stopPolling();
  stopMetrics();
  for (const peerId of [...peers.keys()]) removePeer(peerId);

  if (localStream) {
    for (const track of localStream.getTracks()) track.stop();
  }
  localStream = null;
  roomRole = null;
  activeRoom = null;
  pendingCandidates.clear();
  elements.localVideo.srcObject = null;
  elements.remoteVideo.srcObject = null;
  elements.videoFrame.classList.remove("is-hosting", "is-viewing");
  elements.videoStats.textContent = "—";
  elements.latencyStats.textContent = "—";
  elements.viewerCount.textContent = "0 espectadores";
  setConnectionState("Desconectado");
  setLiveStatus("Aguardando", "");
  updateControls(false);
  elements.connect.disabled = false;
  cleaningUp = false;
}

elements.connect.addEventListener("click", connectToRoom);
elements.leave.addEventListener("click", () => {
  leaveRoom();
  setFeedback("Você saiu da sala.");
});

elements.role.addEventListener("change", () => {
  elements.connect.textContent = elements.role.value === "host" ? "Compartilhar tela" : "Entrar para assistir";
});

elements.copy.addEventListener("click", async () => {
  try {
    await navigator.clipboard.writeText(elements.room.value.trim());
    elements.copy.textContent = "Copiado";
    setTimeout(() => { elements.copy.textContent = "Copiar"; }, 1400);
  } catch {
    elements.room.select();
    setFeedback("Selecione e copie o código da sala manualmente.");
  }
});

window.addEventListener("pagehide", () => leaveRoom());
