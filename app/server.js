const http = require("node:http");
const fs = require("node:fs");
const path = require("node:path");
const { randomUUID } = require("node:crypto");

const PORT = Number(process.env.PORT || 3000);
const PUBLIC_DIR = path.join(__dirname, "public");
const MAX_VIEWERS = 5;
const MAX_BODY = 64 * 1024;
const rooms = new Map();
const clients = new Map();

const mimeTypes = {
  ".html": "text/html; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".json": "application/json; charset=utf-8",
  ".svg": "image/svg+xml",
};

function json(response, status, value) {
  response.writeHead(status, {
    "Content-Type": "application/json; charset=utf-8",
    "Cache-Control": "no-store",
    "X-Content-Type-Options": "nosniff",
  });
  response.end(JSON.stringify(value));
}

function readJson(request) {
  return new Promise((resolve, reject) => {
    let body = "";
    request.on("data", (chunk) => {
      body += chunk;
      if (body.length > MAX_BODY) {
        reject(Object.assign(new Error("A mensagem excede o limite permitido."), { status: 413 }));
        request.destroy();
      }
    });
    request.on("end", () => {
      try {
        resolve(JSON.parse(body || "{}"));
      } catch {
        reject(Object.assign(new Error("A mensagem recebida não é válida."), { status: 400 }));
      }
    });
    request.on("error", reject);
  });
}

function roomFor(roomId) {
  if (!rooms.has(roomId)) rooms.set(roomId, { hostId: null, viewerIds: new Set() });
  return rooms.get(roomId);
}

function enqueue(clientId, message) {
  const client = clients.get(clientId);
  if (!client) return;
  if (client.queue.length >= 1000) client.queue.shift();
  client.queue.push(message);
}

function removeClient(clientId) {
  const client = clients.get(clientId);
  if (!client) return;
  clients.delete(clientId);
  const room = rooms.get(client.roomId);
  if (!room) return;

  if (client.role === "host" && room.hostId === clientId) {
    room.hostId = null;
    for (const viewerId of room.viewerIds) enqueue(viewerId, { type: "stream-ended" });
  } else if (client.role === "viewer" && room.viewerIds.delete(clientId)) {
    if (room.hostId) enqueue(room.hostId, { type: "peer-left", peerId: clientId });
  }

  if (!room.hostId && room.viewerIds.size === 0) rooms.delete(client.roomId);
}

function joinRoom(payload, response) {
  const roomId = typeof payload.roomId === "string" ? payload.roomId.trim() : "";
  const role = payload.role;
  if (!/^[a-zA-Z0-9_-]{1,32}$/.test(roomId) || !["host", "viewer"].includes(role)) {
    json(response, 400, { message: "Informe uma sala válida e escolha transmissão ou visualização." });
    return;
  }

  const room = roomFor(roomId);
  if (role === "host" && room.hostId) {
    json(response, 409, { message: "Esta sala já tem uma transmissão ativa." });
    return;
  }
  if (role === "viewer" && room.viewerIds.size >= MAX_VIEWERS) {
    json(response, 409, { message: `A sala atingiu o limite de ${MAX_VIEWERS} espectadores.` });
    return;
  }

  const id = randomUUID();
  const client = { id, roomId, role, queue: [] };
  clients.set(id, client);

  if (role === "host") {
    const existingPeers = [...room.viewerIds];
    room.hostId = id;
    json(response, 200, { clientId: id, role, roomId, viewerCount: room.viewerIds.size, existingPeers });
  } else {
    room.viewerIds.add(id);
    const hasHost = Boolean(room.hostId);
    if (hasHost) enqueue(room.hostId, { type: "peer-joined", peerId: id });
    json(response, 200, { clientId: id, role, roomId, viewerCount: room.viewerIds.size, hasHost });
  }
}

async function relaySignal(payload, response) {
  const client = clients.get(payload.clientId);
  const peerId = payload.peerId;
  const room = client && rooms.get(client.roomId);
  const signalTypes = new Set(["offer", "answer", "ice-candidate"]);
  if (!client || !room || typeof peerId !== "string" || !signalTypes.has(payload.signalType)) {
    json(response, 400, { message: "Não foi possível encaminhar a mensagem de sinalização." });
    return;
  }

  const targetId = client.role === "host" ? peerId : room.hostId;
  if (!targetId || (client.role === "host" && !room.viewerIds.has(targetId)) || (client.role === "viewer" && targetId !== peerId)) {
    json(response, 404, { message: "O participante de destino não está mais na sala." });
    return;
  }

  enqueue(targetId, {
    type: "signal",
    signalType: payload.signalType,
    peerId: client.id,
    payload: payload.payload,
  });
  json(response, 200, { ok: true });
}

function serveStatic(request, response, pathname) {
  if (request.method !== "GET" && request.method !== "HEAD") {
    response.writeHead(405, { "Content-Type": "text/plain; charset=utf-8", Allow: "GET, HEAD" });
    response.end("Método não permitido");
    return;
  }
  if (pathname === "/") pathname = "/index.html";

  const target = path.resolve(PUBLIC_DIR, `.${pathname}`);
  const relative = path.relative(PUBLIC_DIR, target);
  if (relative.startsWith("..") || path.isAbsolute(relative)) {
    response.writeHead(403);
    response.end("Acesso negado");
    return;
  }

  fs.readFile(target, (error, data) => {
    if (error) {
      response.writeHead(error.code === "ENOENT" ? 404 : 500, { "Content-Type": "text/plain; charset=utf-8" });
      response.end(error.code === "ENOENT" ? "Arquivo não encontrado" : "Erro interno");
      return;
    }
    response.writeHead(200, {
      "Content-Type": mimeTypes[path.extname(target)] || "application/octet-stream",
      "Cache-Control": "no-store",
      "X-Content-Type-Options": "nosniff",
      "Referrer-Policy": "no-referrer",
    });
    response.end(request.method === "HEAD" ? undefined : data);
  });
}

async function handleRequest(request, response) {
  let url;
  try {
    url = new URL(request.url, "http://localhost");
  } catch {
    response.writeHead(400);
    response.end("Endereço inválido");
    return;
  }

  try {
    if (url.pathname === "/api/join" && request.method === "POST") {
      joinRoom(await readJson(request), response);
    } else if (url.pathname === "/api/signal" && request.method === "POST") {
      await relaySignal(await readJson(request), response);
    } else if (url.pathname === "/api/poll" && request.method === "GET") {
      const client = clients.get(url.searchParams.get("clientId"));
      if (!client) {
        json(response, 404, { message: "A sessão não está mais ativa." });
        return;
      }
      const messages = client.queue.splice(0, client.queue.length);
      json(response, 200, { messages });
    } else if (url.pathname === "/api/leave" && request.method === "POST") {
      const payload = await readJson(request);
      removeClient(payload.clientId);
      json(response, 200, { ok: true });
    } else if (url.pathname.startsWith("/api/")) {
      json(response, 404, { message: "Rota não encontrada." });
    } else {
      let pathname;
      try {
        pathname = decodeURIComponent(url.pathname);
      } catch {
        response.writeHead(400);
        response.end("Endereço inválido");
        return;
      }
      serveStatic(request, response, pathname);
    }
  } catch (error) {
    if (!response.headersSent) json(response, error.status || 500, { message: error.message || "Erro interno." });
    else response.destroy();
  }
}

const server = http.createServer(handleRequest);
server.listen(PORT, "0.0.0.0", () => {
  console.log(`StreamSala disponível em http://localhost:${PORT}`);
});

function shutdown() {
  for (const clientId of clients.keys()) removeClient(clientId);
  server.close(() => process.exit(0));
}

process.on("SIGINT", shutdown);
process.on("SIGTERM", shutdown);
