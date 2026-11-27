// POST /api/ingest — receives readings and alert events from bridge.py.
// Requires header X-Ingest-Token matching the INGEST_TOKEN secret.
// Bindings: CROP_KV (KV namespace), secret INGEST_TOKEN.

const MAX_READINGS = 1000;

export async function onRequestPost({ request, env }) {
  if (!env.INGEST_TOKEN || request.headers.get("X-Ingest-Token") !== env.INGEST_TOKEN) {
    return json({ error: "unauthorized" }, 401);
  }

  let body;
  try {
    body = await request.json();
  } catch {
    return json({ error: "invalid json" }, 400);
  }
  if (!body || (body.type !== "reading" && body.type !== "event") || typeof body.data !== "object") {
    return json({ error: "bad payload" }, 400);
  }

  const ts = Number.isFinite(body.ts) ? body.ts : Math.floor(Date.now() / 1000);
  const entry = { ts, ...body.data };

  if (body.type === "reading") {
    const readings = (await env.CROP_KV.get("readings", "json")) ?? [];
    readings.push(entry);
    await env.CROP_KV.put("readings", JSON.stringify(readings.slice(-MAX_READINGS)));
  } else {
    const events = (await env.CROP_KV.get("events", "json")) ?? [];
    events.push(entry);
    await env.CROP_KV.put("events", JSON.stringify(events.slice(-200)));
  }

  return json({ ok: true });
}

function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), {
    status,
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}
