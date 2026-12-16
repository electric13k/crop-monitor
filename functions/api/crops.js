const crops = [
  ['CUSTOM', 35, 15, 32, 40, 85], ['TOMATO', 45, 18, 30, 50, 80],
  ['PEPPER', 40, 18, 30, 45, 80], ['CUCUMBER', 55, 18, 30, 60, 90],
  ['LETTUCE', 40, 10, 24, 50, 80], ['SPINACH', 40, 10, 24, 50, 80],
  ['BASIL', 45, 18, 30, 45, 80], ['MINT', 50, 15, 28, 50, 85],
  ['STRAWBERRY', 45, 15, 26, 55, 85], ['BEAN', 45, 18, 30, 50, 80],
  ['RADISH', 40, 10, 24, 45, 75], ['MARIGOLD', 35, 18, 30, 40, 75],
  ['POTATO', 45, 12, 26, 55, 85], ['CARROT', 40, 10, 24, 45, 75],
  ['ONION', 35, 12, 28, 40, 75], ['GARLIC', 35, 10, 25, 40, 75],
  ['CORN', 50, 18, 32, 50, 85], ['PEA', 45, 12, 24, 50, 80],
  ['OKRA', 45, 22, 35, 45, 80], ['EGGPLANT', 45, 20, 32, 50, 80],
  ['ROSE', 40, 15, 30, 45, 80], ['SUNFLOWER', 40, 18, 32, 40, 75]
].map(([name, soilMin, tempMin, tempMax, humMin, humMax]) => ({ name, soilMin, tempMin, tempMax, humMin, humMax }));

export function onRequestGet() {
  return Response.json({ crops });
}
