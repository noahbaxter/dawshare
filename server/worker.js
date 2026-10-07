/**
 * DawShare relay.
 *
 *   GET /pub/:secret[?p=password]   plugin's socket, sends audio frames
 *   GET /sub/:room                  listener's socket, receives the same frames
 *   GET /s/:room                    serves the listener page
 *
 * One Durable Object per room. The plugin sends one copy of the audio here and
 * the room copies it to every listener, so the broadcaster's uplink carries a
 * single stream however many people are listening.
 *
 * There is no session table. The plugin invents a secret and the room id is a
 * hash of it: whoever holds the secret can publish to that room, whoever holds
 * the link can only listen, and neither needs anything stored to prove it.
 *
 * Bindings:
 *   ROOM    Durable Object namespace (Room)
 *   ASSETS  the listener page
 */

// No 0/O/1/I/l, because these get read aloud and retyped from a chat message.
const ALPHABET = '23456789abcdefghjkmnpqrstuvwxyz';
const ROOM_LENGTH = 10;

async function roomFor(secret) {
  const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(secret));
  return Array.from(new Uint8Array(digest).slice(0, ROOM_LENGTH),
                    b => ALPHABET[b % ALPHABET.length]).join('');
}

export default {
  async fetch(request, env) {
    const { pathname, search } = new URL(request.url);

    const socket = pathname.match(/^\/(pub|sub)\/([\w-]{8,64})$/);
    if (socket) {
      if (request.headers.get('upgrade') !== 'websocket') {
        return new Response('expected websocket', { status: 426 });
      }

      const [, role, name] = socket;
      const room = role === 'pub' ? await roomFor(name) : name;
      const password = role === 'pub' ? search : '';
      return env.ROOM.get(env.ROOM.idFromName(room)).fetch(`https://room/${role}/${room}${password}`, request);
    }

    // Asks for '/' and not '/index.html': the assets binding answers the
    // explicit filename with a redirect to '/', which drops the room id.
    if (/^\/s\/[\w-]+$/.test(pathname)) {
      return env.ASSETS.fetch(new Request(new URL('/', request.url), request));
    }

    return env.ASSETS.fetch(request);
  },
};

export class Room {
  constructor() {
    this.publisher = null;

    // Set by the publisher each time it joins, never stored. With nobody
    // publishing there is nothing to protect, so a listener may wait in the
    // room unchecked and is only judged once a broadcast starts.
    this.password = '';

    // socket -> { password, admitted }. Audio goes only to the admitted.
    this.listeners = new Map();
  }

  fetch(request) {
    const url = new URL(request.url);
    const [, role, room] = url.pathname.split('/');
    const [client, server] = Object.values(new WebSocketPair());
    server.accept();

    if (role === 'pub') this.addPublisher(server, room, url.searchParams.get('p') || '');
    else this.addListener(server);

    return new Response(null, { status: 101, webSocket: client });
  }

  addPublisher(socket, room, password) {
    // A reconnecting plugin wins, otherwise a half-dead socket would lock the
    // room until it timed out.
    const previous = this.publisher;
    this.publisher = socket;
    this.password = password;
    previous?.close(1000, 'replaced');

    // The default is Blob, and sending a Blob on stringifies it.
    socket.binaryType = 'arraybuffer';

    socket.addEventListener('message', event => {
      if (typeof event.data === 'string') return;

      for (const [listener, state] of this.listeners) {
        if (!state.admitted) continue;

        try {
          listener.send(event.data);
        } catch {
          this.dropListener(listener);
        }
      }
    });

    const gone = () => {
      if (this.publisher !== socket) return;
      this.publisher = null;
      this.password = '';
      this.judgeAll();
    };

    socket.addEventListener('close', gone);
    socket.addEventListener('error', gone);

    this.judgeAll(room);
  }

  addListener(socket) {
    this.listeners.set(socket, { password: '', admitted: false });

    socket.addEventListener('message', event => {
      if (typeof event.data !== 'string') return;

      let message;
      try { message = JSON.parse(event.data); } catch { return; }

      const state = this.listeners.get(socket);
      if (!state || typeof message.password !== 'string') return;

      state.password = message.password;
      this.judge(socket);
      this.tellPublisher();
    });

    const gone = () => this.dropListener(socket);
    socket.addEventListener('close', gone);
    socket.addEventListener('error', gone);

    this.judge(socket);
    this.tellPublisher();
  }

  /** Decides whether one listener gets audio, and tells them where they stand. */
  judge(socket) {
    const state = this.listeners.get(socket);
    if (!state) return;

    const live = this.publisher !== null;
    const locked = live && this.password !== '' && state.password !== this.password;
    state.admitted = live && !locked;

    try {
      // wrong only once they have actually tried one, so the page can tell
      // "needs a password" from "that was not it".
      socket.send(JSON.stringify({ live, locked, wrong: locked && state.password !== '' }));
    } catch {
      this.dropListener(socket);
    }
  }

  judgeAll(room) {
    for (const socket of this.listeners.keys()) this.judge(socket);
    this.tellPublisher(room);
  }

  dropListener(socket) {
    if (!this.listeners.delete(socket)) return;
    try { socket.close(); } catch { /* already gone */ }
    this.tellPublisher();
  }

  tellPublisher(room) {
    let listeners = 0;
    for (const state of this.listeners.values()) if (state.admitted) listeners++;

    try {
      this.publisher?.send(JSON.stringify({ room, listeners }));
    } catch {
      // Its close handler does the cleanup.
    }
  }
}
