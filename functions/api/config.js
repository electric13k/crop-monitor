const DEFAULT_CONFIG = {
  crop: 'CUSTOM',
  customName: 'CUSTOM',
  soilMin: 35,
  tempMin: 15,
  tempMax: 32,
  humMin: 40,
  humMax: 85,
  targetHeightCm: 30,
  refillSeq: 0,
  calibration: { seq: 0, action: 'IDLE', cropCount: 1, cropIndex: 0, crop: 'CUSTOM', delta: 0 }
};

export async function onRequestGet({ request, env }) {
  const deviceId = new URL(request.url).searchParams.get('deviceId') || 'crop-monitor-01';
  const config = await env.CROP_KV.get(`config:${deviceId}`, 'json') || DEFAULT_CONFIG;
  return Response.json(config);
}

export async function onRequestPost({ request, env }) {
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
    refillSeq: Number(body.refillSeq || 0),
    calibration: {
      seq: Number(body.calibration?.seq || 0),
      action: String(body.calibration?.action || 'IDLE').slice(0, 16),
      cropCount: Math.max(1, Math.min(8, Number(body.calibration?.cropCount || 1))),
      cropIndex: Math.max(0, Math.min(7, Number(body.calibration?.cropIndex || 0))),
      crop: String(body.calibration?.crop || body.crop || 'CUSTOM').slice(0, 32),
      delta: Math.max(-30, Math.min(30, Number(body.calibration?.delta || 0))),
      targetHeightCm: Math.max(10, Math.min(150, Number(body.calibration?.targetHeightCm ?? body.targetHeightCm ?? 30)))
    }
  };
  await env.CROP_KV.put(`config:${deviceId}`, JSON.stringify(config));
  return Response.json({ ok: true, config });
}
