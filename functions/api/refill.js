// POST /api/refill — marks the tank as refilled. bridge.py sends REFILL to the Uno
// when refillSeq increases. Requires X-Admin-Token (ADMIN_TOKEN secret).
// Binding: CROP_KV (KV namespace).

export async function onRequestPost({ request, env }) {
  if (!env.ADMIN_TOKEN || request.headers.get("X-Admin-Token") !== env.ADMIN_TOKEN) {
    return new Response(JSON.stringify({ error: "unauthorized" }), {
      status: 401,
      headers: { "Content-Type": "application/json" },
    });
  }
  const seq = Number((await env.CROP_KV.get("refillSeq")) ?? 0) + 1;
  await env.CROP_KV.put("refillSeq", String(seq));
  return new Response(JSON.stringify({ ok: true, refillSeq: seq }), {
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}
