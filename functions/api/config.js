const DEFAULT_CONFIG = {
  crop: 'CUSTOM',
  customName: 'CUSTOM',
  soilMin: 35,
  tempMin: 15,
  tempMax: 32,
  humMin: 40,
  humMax: 85,
  targetHeightCm: 30,
  refillSeq: 0
};

export async function onRequestGet({ request, env }) {
  const deviceId = new URL(request.url).searchParams.get('deviceId') || 'crop-monitor-01';
  const config = await env.CROP_KV.get(`config:${deviceId}`, 'json') || DEFAULT_CONFIG;
  return Response.json(config);
}

export async function onRequestPost({ request, env }) {
  const token = request.headers.get('X-Admin-Token') || '';
  if (!env.ADMIN_TOKEN || token !== env.ADMIN_TOKEN) {
    return Response.json({ error: 'unauthorized' }, { status: 401 });
  }
  const body = await request.json().catch(() => null);
  if (!body || typeof body !== 'object') return Response.json({ error: 'invalid_payload' }, { status: 400 });
  const deviceId = String(body.deviceId || 'crop-monitor-01');
  const config = {
    crop: String(body.crop || 'CUSTOM').slice(0, 32),
    customName: String(body.customName || 'CUSTOM').slice(0, 32),
    soilMin: Math.max(0, Math.min(100, Number(body.soilMin ?? 35))),
    tempMin: Math.max(-20, Math.min(60, Number(body.tempMin ?? 15))),
    tempMax: Math.max(-20, Math.min(60, Number(body.tempMax ?? 32))),
    humMin: Math.max(0, Math.min(100, Number(body.humMin ?? 40))),
    humMax: Math.max(0, Math.min(100, Number(body.humMax ?? 85))),
    targetHeightCm: Math.max(10, Math.min(150, Number(body.targetHeightCm ?? 30))),
    refillSeq: Number(body.refillSeq || 0)
  };
  await env.CROP_KV.put(`config:${deviceId}`, JSON.stringify(config));
  return Response.json({ ok: true, config });
}
