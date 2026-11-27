const ALERT_LABELS = {
  temp: "Temperature out of range",
  humidity: "Humidity out of range",
  air: "Air quality above limit",
  soil_dry_no_water: "Soil dry and tank empty",
  probe_mismatch: "Soil probes disagree",
  tank_low: "Tank below one shot, refill",
};
const ALERT_BITS = Object.keys(ALERT_LABELS);

function decodeAlerts(mask) {
  return ALERT_BITS.filter((_, i) => mask & (1 << i)).map((k) => ALERT_LABELS[k]);
}

function setText(id, value) {
  document.getElementById(id).textContent = value ?? "–";
}

function drawSoil(readings) {
  const canvas = document.getElementById("chart");
  const ctx = canvas.getContext("2d");
  const w = (canvas.width = canvas.clientWidth);
  const h = (canvas.height = 180);
  ctx.clearRect(0, 0, w, h);
  if (readings.length < 2) return;
  const series = [
    { key: "s1", color: "#2f7d4f" },
    { key: "s2", color: "#8a5a2b" },
  ];
  for (const s of series) {
    ctx.beginPath();
    ctx.strokeStyle = s.color;
    readings.forEach((r, i) => {
      const x = (i / (readings.length - 1)) * (w - 10) + 5;
      const y = h - 5 - ((r[s.key] ?? 0) / 100) * (h - 10);
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    });
    ctx.stroke();
  }
}

function renderEvents(events) {
  const list = document.getElementById("events");
  list.textContent = "";
  if (!events.length) {
    const li = document.createElement("li");
    li.textContent = "No alerts yet.";
    list.appendChild(li);
    return;
  }
  for (const e of events.slice().reverse()) {
    const li = document.createElement("li");
    const when = new Date(e.ts * 1000).toLocaleString();
    li.textContent = `${when}: ${ALERT_LABELS[e.msg] ?? e.msg}`;
    list.appendChild(li);
  }
}

async function refresh() {
  try {
    const [dataRes, cfgRes] = await Promise.all([
      fetch("/api/readings?limit=300"),
      fetch("/api/config"),
    ]);
    const { readings, events } = await dataRes.json();
    const cfg = await cfgRes.json();
    const last = readings[readings.length - 1];
    if (last) {
      setText("temp", last.t != null ? `${last.t} °C` : null);
      setText("hum", last.h != null ? `${last.h} %` : null);
      setText("soil", `${last.s1} / ${last.s2} %`);
      setText("air", last.air);
      setText("height", last.height != null ? `${last.height} cm` : null);
      setText("tank", `${last.tank} mL`);
      setText("motion", last.motion);
      const active = decodeAlerts(last.alerts ?? 0);
      document.getElementById("status").textContent =
        active.length ? `Active: ${active.join("; ")}` : "No active alerts.";
    }
    setText("crop", cfg.crop || "not set");
    drawSoil(readings);
    renderEvents(events);
  } catch (err) {
    document.getElementById("status").textContent = `Load failed: ${err}`;
  }
}

refresh();
setInterval(refresh, 30000);
