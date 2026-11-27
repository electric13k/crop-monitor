const TOKEN_KEY = "cropAdminToken";

function storedToken() {
  try {
    return localStorage.getItem(TOKEN_KEY) ?? "";
  } catch {
    return "";
  }
}

function saveToken(value) {
  try {
    localStorage.setItem(TOKEN_KEY, value);
  } catch {
    /* storage blocked: token asked again next visit */
  }
}

function showStatus(msg) {
  document.getElementById("status").textContent = msg;
}

async function loadCrops() {
  const res = await fetch("/crops.json");
  const table = await res.json();
  const select = document.getElementById("crop");
  for (const c of table.crops) {
    const opt = document.createElement("option");
    opt.value = c.name;
    opt.textContent = c.name;
    select.appendChild(opt);
  }
  const cfgRes = await fetch("/api/config");
  const cfg = await cfgRes.json();
  if (cfg.crop) select.value = cfg.crop;
  showThresholds(cfg.thresholds);
  document.getElementById("token").value = storedToken();
}

function showThresholds(t) {
  const el = document.getElementById("thresholds");
  el.textContent = t
    ? `Watering starts below ${t.soilMin} % soil. Temp ${t.tMin} to ${t.tMax} °C, humidity ${t.hMin} to ${t.hMax} %.`
    : "No crop selected. Built-in default thresholds are used.";
}

document.getElementById("cropForm").addEventListener("submit", async (e) => {
  e.preventDefault();
  const token = document.getElementById("token").value;
  saveToken(token);
  const res = await fetch("/api/config", {
    method: "PUT",
    headers: { "Content-Type": "application/json", "X-Admin-Token": token },
    body: JSON.stringify({ crop: document.getElementById("crop").value }),
  });
  if (!res.ok) return showStatus(`Save failed: HTTP ${res.status}`);
  showStatus("Saved. The bridge applies it within about a minute.");
});

document.getElementById("refill").addEventListener("click", async () => {
  const token = document.getElementById("token").value;
  saveToken(token);
  const res = await fetch("/api/refill", {
    method: "POST",
    headers: { "X-Admin-Token": token },
  });
  if (!res.ok) return showStatus(`Refill failed: HTTP ${res.status}`);
  showStatus("Tank marked refilled.");
});

loadCrops().catch((err) => showStatus(`Load failed: ${err}`));
