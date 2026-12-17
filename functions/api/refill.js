export async function onRequestPost({ request, env }) {
  const body = await request.json().catch(() => ({}));
  const deviceId = String(body.deviceId || 'crop-monitor-01');
  const current = await env.CROP_KV.get(`config:${deviceId}`, 'json') || { refillSeq: 0 };
  current.refillSeq = Number(current.refillSeq || 0) + 1;
  await env.CROP_KV.put(`config:${deviceId}`, JSON.stringify(current));
  return Response.json({ ok: true, refillSeq: current.refillSeq });
}
