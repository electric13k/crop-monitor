// GET /api/readings?limit=200 — latest readings and events for the dashboard.
// Binding: CROP_KV (KV namespace).

export async function onRequestGet({ request, env }) {
  const url = new URL(request.url);
  const limit = Math.min(Math.max(Number(url.searchParams.get("limit")) || 200, 1), 1000);
  const readings = ((await env.CROP_KV.get("readings", "json")) ?? []).slice(-limit);
  const events = ((await env.CROP_KV.get("events", "json")) ?? []).slice(-50);
  return new Response(JSON.stringify({ readings, events }), {
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}
