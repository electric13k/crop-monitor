async function storeReading(env, deviceId, reading) {
  const item = { deviceId: String(deviceId), ts: Date.now(), reading };
  await env.CROP_KV.put(`latest:${item.deviceId}`, JSON.stringify(item));
  const historyKey = `history:${item.deviceId}`;
  const old = await env.CROP_KV.get(historyKey, 'json') || [];
  old.unshift(item);
  old.splice(100);
  await env.CROP_KV.put(historyKey, JSON.stringify(old));
  return item;
}

export async function onRequestPost({ request, env }) {
  const token = request.headers.get('X-Ingest-Token') || '';
  if (!env.INGEST_TOKEN || token !== env.INGEST_TOKEN) {
    return Response.json({ error: 'unauthorized' }, { status: 401 });
  }
  const body = await request.json().catch(() => null);
  if (!body || !body.deviceId || (!body.reading && !Array.isArray(body.readings))) {
    return Response.json({ error: 'invalid_payload' }, { status: 400 });
  }
  const readings = Array.isArray(body.readings) ? body.readings.slice(-20) : [body.reading];
  const stored = [];
  for (const reading of readings) {
    if (!reading || typeof reading !== 'object') continue;
    stored.push(await storeReading(env, body.deviceId, reading));
  }
  if (!stored.length) return Response.json({ error: 'empty_readings' }, { status: 400 });
  return Response.json({ ok: true, count: stored.length, latest: stored[stored.length - 1] });
}
