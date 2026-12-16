export async function onRequestGet({ request, env }) {
  const url = new URL(request.url);
  const deviceId = url.searchParams.get('deviceId') || 'crop-monitor-01';
  const latest = await env.CROP_KV.get(`latest:${deviceId}`, 'json');
  const history = await env.CROP_KV.get(`history:${deviceId}`, 'json') || [];
  return Response.json({ latest, history });
}
