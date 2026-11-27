// Crop table used by the config and crops endpoints. Bundled with the Functions code,
// so no request-derived URL is ever fetched.
// Values are starter thresholds, NOT verified against a published dataset.
// Soil % uses the firmware probe scale (0 = dry in air, 100 = wet).
// Temperatures can be checked against FAO ECOCROP: https://ecocrop.apps.fao.org/ecocrop/srv/en/home
// airMax is in raw MQ-135 units and is uncalibrated.

export const CROPS = [
  { name: "tomato", soilMin: 40, tMin: 18, tMax: 30, hMin: 50, hMax: 80, airMax: 400, scanMin: 5 },
  { name: "chilli", soilMin: 35, tMin: 20, tMax: 32, hMin: 50, hMax: 75, airMax: 400, scanMin: 5 },
  { name: "lettuce", soilMin: 45, tMin: 10, tMax: 24, hMin: 50, hMax: 85, airMax: 400, scanMin: 5 },
];

const RANGES = {
  soilMin: [0, 100],
  tMin: [-20, 60],
  tMax: [-20, 60],
  hMin: [0, 100],
  hMax: [0, 100],
  airMax: [0, 1023],
  scanMin: [1, 120],
};

// Returns the crop row if every numeric field is finite and in range, otherwise null.
export function findCrop(name) {
  const crop = CROPS.find((c) => c.name === name);
  if (!crop) return null;
  for (const [key, [low, high]] of Object.entries(RANGES)) {
    const value = crop[key];
    if (!Number.isFinite(value) || value < low || value > high) return null;
  }
  return crop;
}
