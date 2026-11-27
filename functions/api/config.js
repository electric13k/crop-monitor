// GET  /api/config  — public. Returns selected crop, resolved thresholds, refillSeq.
// PUT  /api/config  — body {"crop":"tomato"}; requires X-Admin-Token (ADMIN_TOKEN secret).
// Bindings: CROP_KV (KV namespace), secrets ADMIN_TOKEN.
// Crop table lives in /crops.json (served as a static file).

export async function onRequestGet({ request, env }) {
  const cropName = (await env.CROP_KV.get("crop")) ?? "";
  const refillSeq = Number((await env.CROP_KV.get("refillSeq")) ?? 0);
  const thresholds = await resolveThresholds(request, cropName);
  return json({ crop: cropName, thresholds, refillSeq, defaults: thresholds === null });
}

export async function onRequestPut({ request, env }) {
  if (!env.ADMIN_TOKEN || request.headers.get("X-Admin-Token") !== env.ADMIN_TOKEN) {
    return json({ error: "unauthorized" }, 401);
  }
  let body;
  try {
    body = await request.json();
  } catch {
    return json({ error: "invalid json" }, 400);
  }
  const crop = String(body?.crop ?? "").slice(0, 64);
  const table = await loadCrops(request);
  if (!table.crops.find((c) => c.name === crop)) {
    return json({ error: "unknown crop" }, 400);
  }
  await env.CROP_KV.put("crop", crop);
  return json({ ok: true, crop });
}

async function loadCrops(request) {
  const url = new URL("/crops.json", request.url);
  const res = await fetch(url);
  return res.json();
}

async function resolveThresholds(request, cropName) {
  if (!cropName) return null;
  const table = await loadCrops(request);
  const crop = table.crops.find((c) => c.name === cropName);
  if (!crop) return null;
  return {
    soilMin: crop.soilMin,
    tMin: crop.tMin,
    tMax: crop.tMax,
    hMin: crop.hMin,
    hMax: crop.hMax,
    airMax: crop.airMax,
    scanMin: crop.scanMin ?? 5,
  };
}

function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), {
    status,
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}
