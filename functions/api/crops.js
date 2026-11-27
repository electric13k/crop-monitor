// GET /api/crops — public list of crop names and thresholds for the setup page.
// Data comes from functions/lib/crops.js.

import { CROPS } from "../lib/crops.js";

export function onRequestGet() {
  return new Response(JSON.stringify({ crops: CROPS }), {
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}
