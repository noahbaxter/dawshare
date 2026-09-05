/**
 * DawShare control plane.
 *
 * Three jobs, nothing more:
 *   POST /session          plugin asks for somewhere to publish
 *   GET  /api/session/:id  listener page asks where to pull from
 *   GET  /s/:id            serves the listener page
 *
 * The SFU (mediamtx, Cloudflare Realtime, anything speaking WHIP/WHEP) is
 * addressed only through SFU_BASE, so it can be swapped without touching the
 * plugin or the page.
 *
 * Bindings:
 *   SESSIONS     KV namespace
 *   SFU_BASE     e.g. https://sfu.example.com
 *   PUBLIC_BASE  e.g. https://listen.example.com
 *   PUBLISH_KEY  shared secret the plugin sends as a bearer token
 */

const SESSION_TTL_SECONDS = 60 * 60 * 8;

const json = (body, status = 200) =>
  new Response(JSON.stringify(body), {
    status,
    headers: { 'content-type': 'application/json', 'access-control-allow-origin': '*' },
  });

// Ambiguity-free alphabet: no 0/O/1/I/l, because these get read aloud and
// retyped from a chat message.
const ALPHABET = '23456789abcdefghjkmnpqrstuvwxyz';

function newId(length = 10) {
  const bytes = crypto.getRandomValues(new Uint8Array(length));
  return Array.from(bytes, b => ALPHABET[b % ALPHABET.length]).join('');
}

async function createSession(request, env) {
  if (env.PUBLISH_KEY) {
    const auth = request.headers.get('authorization') || '';
    if (auth !== `Bearer ${env.PUBLISH_KEY}`) return json({ error: 'unauthorized' }, 401);
  }

  const id = newId();
  const stream = `dawshare-${id}`;

  await env.SESSIONS.put(
    id,
    JSON.stringify({ stream, created: Date.now() }),
    { expirationTtl: SESSION_TTL_SECONDS }
  );

  return json({
    whip_url: `${env.SFU_BASE}/${stream}/whip`,
    token: env.PUBLISH_KEY || '',
    share_url: `${env.PUBLIC_BASE}/s/${id}`,
  });
}

async function lookupSession(id, env) {
  const raw = await env.SESSIONS.get(id);
  if (!raw) return json({ error: 'not found' }, 404);

  const { stream } = JSON.parse(raw);
  return json({ whep_url: `${env.SFU_BASE}/${stream}/whep` });
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const { pathname } = url;

    if (request.method === 'OPTIONS') {
      return new Response(null, {
        headers: {
          'access-control-allow-origin': '*',
          'access-control-allow-methods': 'GET, POST, OPTIONS',
          'access-control-allow-headers': 'content-type, authorization',
        },
      });
    }

    if (request.method === 'POST' && pathname === '/session') {
      return createSession(request, env);
    }

    const lookup = pathname.match(/^\/api\/session\/([\w-]+)$/);
    if (request.method === 'GET' && lookup) {
      return lookupSession(lookup[1], env);
    }

    // The listener page is a static asset; the session id stays in the URL for
    // the page's own JS to read.
    if (request.method === 'GET' && /^\/s\/[\w-]+$/.test(pathname)) {
      return env.ASSETS.fetch(new Request(new URL('/index.html', request.url), request));
    }

    return env.ASSETS.fetch(request);
  },
};
