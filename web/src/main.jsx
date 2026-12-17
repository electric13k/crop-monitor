import React, { useEffect, useMemo, useState } from 'react';
import { createRoot } from 'react-dom/client';
import { Button, Card, Chip, Input, Label, ListBox, Select, Separator } from '@heroui/react';
import '@heroui/styles';
import './styles.css';

const deviceId = 'crop-monitor-01';
const emptyConfig = { crop: 'CUSTOM', customName: '', soilMin: 35, tempMin: 15, tempMax: 32, humMin: 40, humMax: 85, targetHeightCm: 30 };

function cropLabel(name) {
  return String(name || '').toLowerCase().replace(/\b\w/g, letter => letter.toUpperCase());
}

function Metric({ label, value, unit, warning }) {
  return <Card className={`metric ${warning ? 'metric-warning' : ''}`}><p className="metric-label">{label}</p><p className="metric-value">{value ?? '--'}<span>{unit}</span></p></Card>;
}

function App() {
  const [latest, setLatest] = useState(null);
  const [history, setHistory] = useState([]);
  const [crops, setCrops] = useState([]);
  const [cropSearch, setCropSearch] = useState('');
  const [config, setConfig] = useState(emptyConfig);
  const [message, setMessage] = useState('Waiting for device…');
  const [online, setOnline] = useState(false);
  const [streamState, setStreamState] = useState('connecting');

  const loadReadings = async () => {
    try {
      const response = await fetch(`/api/readings?deviceId=${encodeURIComponent(deviceId)}`, { cache: 'no-store' });
      const data = await response.json();
      setLatest(data.latest?.reading || null);
      setHistory(data.history || []);
      setOnline(Boolean(data.latest));
    } catch {
      setOnline(false);
    }
  };

  useEffect(() => {
    (async () => {
      const cropResponse = await fetch('/api/crops');
      if (cropResponse.ok) setCrops((await cropResponse.json()).crops || []);
      const configResponse = await fetch(`/api/config?deviceId=${deviceId}`);
      if (configResponse.ok) setConfig({ ...emptyConfig, ...(await configResponse.json()) });
      await loadReadings();
    })();
  }, []);

  useEffect(() => {
    let source;
    let reconnect;
    const connect = () => {
      source = new EventSource(`/api/stream?deviceId=${encodeURIComponent(deviceId)}`);
      setStreamState('connecting');
      source.addEventListener('reading', async () => { setStreamState('live'); await loadReadings(); });
      source.onopen = () => setStreamState('live');
      source.onerror = () => { setStreamState('reconnecting'); source.close(); reconnect = setTimeout(connect, 3000); };
    };
    connect();
    const fallback = setInterval(loadReadings, 15000);
    return () => { source?.close(); clearTimeout(reconnect); clearInterval(fallback); };
  }, []);

  const alerts = Number(latest?.alerts || 0);
  const displayCrop = latest?.crop || config.customName || 'CUSTOM CROP';
  const streamLabel = streamState === 'live' ? 'LIVE STREAM' : streamState === 'reconnecting' ? 'RECONNECTING' : 'CONNECTING';
  const cropOptions = useMemo(() => crops
    .filter(crop => cropLabel(crop.name).toLowerCase().includes(cropSearch.trim().toLowerCase()))
    .map(crop => ({ key: crop.name, label: cropLabel(crop.name), values: crop })), [crops, cropSearch]);
  const selectedPreset = crops.find(crop => crop.name === config.crop);
  const previewOptions = cropOptions.slice(0, 8);

  const update = (key, value) => setConfig(current => ({ ...current, [key]: value }));
  const applyCropPreset = value => {
    const key = typeof value === 'string' ? value : value?.key || value?.currentKey || value?.target?.value || '';
    const selected = crops.find(crop => crop.name === key);
    if (!selected) return;
    setConfig(current => ({ ...current, crop: selected.name, soilMin: selected.soilMin, tempMin: selected.tempMin, tempMax: selected.tempMax, humMin: selected.humMin, humMax: selected.humMax }));
  };
  const saveProfile = async () => {
    const response = await fetch('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ deviceId, ...config, targetHeightCm: Number(config.targetHeightCm) }) });
    setMessage(response.ok ? 'Profile saved. ESP8266 will sync it within 60 seconds.' : 'Save failed.');
  };
  const acknowledgeRefill = async () => {
    const response = await fetch('/api/refill', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ deviceId }) });
    setMessage(response.ok ? 'Refill acknowledged. Pump remains automatic.' : 'Refill acknowledgement failed.');
  };

  return <main className="app-shell">
    <header className="topbar"><div><p className="kicker">CROP MONITOR / CLOUDFLARE</p><h1>Field dashboard</h1><p className="subtitle">Offline-first telemetry, automatic watering, and live device state.</p></div><Chip color={online ? 'success' : 'warning'} variant="flat">{online ? 'DEVICE ONLINE' : 'WAITING FOR DEVICE'}</Chip></header>
    <section className="hero-card"><div><p className="kicker">ACTIVE PROFILE</p><h2>{displayCrop}</h2><p className="hero-temperature">{latest?.t == null ? '--' : Number(latest.t).toFixed(1)}°C</p><p className="hero-meta">Humidity {latest?.h ?? '--'}% · Soil {latest?.s1 ?? '--'}% · {streamLabel}</p></div><div className="pulse-orb" aria-hidden="true" /></section>
    <section className="metrics-grid"><Metric label="Humidity" value={latest?.h} unit="%"/><Metric label="Soil moisture" value={latest?.s1} unit="%"/><Metric label="Plant height" value={latest?.plantHeight} unit=" cm"/><Metric label="Plant distance" value={latest?.plantDistance} unit=" cm"/><Metric label="Tank estimate" value={latest?.tank} unit=" mL" warning={alerts & 32}/><Metric label="Error code" value={alerts ? `E${String(alerts).padStart(2, '0')}` : 'OK'} unit={alerts ? ' check needed' : ' clear'} warning={alerts}/></section>
    <Card className="section-card"><div className="section-heading"><div><p className="kicker">CONTROL PROFILE</p><h2>Crop thresholds</h2></div><Button className="action-button" variant="primary" size="lg" onPress={saveProfile}>Save profile</Button></div><Separator/><div className="form-grid"><div className="hero-select-field"><Label>Crop preset</Label><Input aria-label="Search crop presets" value={cropSearch} onValueChange={setCropSearch} placeholder="Search 100+ crops…"/><Card className="preset-preview" aria-label="Crop preset search results"><div className="preset-preview-header"><span>{cropSearch ? `${cropOptions.length} matches` : 'Popular presets'}</span><Chip variant="flat">Click a crop</Chip></div>{previewOptions.length ? <div className="preset-results">{previewOptions.map(option => <Button key={option.key} className={`preset-result ${config.crop === option.key ? 'preset-result-selected' : ''}`} variant={config.crop === option.key ? 'secondary' : 'outline'} onPress={() => applyCropPreset(option.key)}><span className="preset-result-name">{option.label}</span><span className="preset-result-values">Soil ≥ {option.values.soilMin}% · Temp {option.values.tempMin}–{option.values.tempMax}°C · Humidity {option.values.humMin}–{option.values.humMax}%</span></Button>)}</div> : <p className="field-help">No crop matches. Try another name or choose Custom below.</p>}</Card><Select aria-label="Choose a crop preset" className="hero-select" value={config.crop} onChange={applyCropPreset}><Select.Trigger><Select.Value /></Select.Trigger><Select.Popover><ListBox>{cropOptions.length ? cropOptions.map(option => <ListBox.Item key={option.key} id={option.key}>{option.label}</ListBox.Item>) : <ListBox.Item id="no-results" isDisabled>No matching crops</ListBox.Item>}</ListBox></Select.Popover></Select><p className="field-help">Search results show every preset’s labels and thresholds. Choose Custom for your own values.</p></div>{config.crop === 'CUSTOM' && <><Input className="compact-number" label="Custom crop name" value={config.customName || ''} onValueChange={value => update('customName', value)} placeholder="My crop"/><Input className="compact-number" label="Soil minimum (%)" type="number" inputMode="numeric" value={String(config.soilMin)} onValueChange={value => update('soilMin', Number(value))}/><Input className="compact-number" label="Temperature minimum (°C)" type="number" inputMode="numeric" value={String(config.tempMin)} onValueChange={value => update('tempMin', Number(value))}/><Input className="compact-number" label="Temperature maximum (°C)" type="number" inputMode="numeric" value={String(config.tempMax)} onValueChange={value => update('tempMax', Number(value))}/><Input className="compact-number" label="Humidity minimum (%)" type="number" inputMode="numeric" value={String(config.humMin)} onValueChange={value => update('humMin', Number(value))}/><Input className="compact-number" label="Humidity maximum (%)" type="number" inputMode="numeric" value={String(config.humMax)} onValueChange={value => update('humMax', Number(value))}/></>}<Input className="compact-number" label="Plant target height (cm)" type="number" inputMode="numeric" value={String(config.targetHeightCm)} onValueChange={value => update('targetHeightCm', Number(value))}/></div>{selectedPreset && <div className="selected-preset-summary"><Chip color="success" variant="flat">Selected: {cropLabel(selectedPreset.name)}</Chip><span>Soil minimum: {selectedPreset.soilMin}%</span><span>Temperature: {selectedPreset.tempMin}–{selectedPreset.tempMax}°C</span><span>Humidity: {selectedPreset.humMin}–{selectedPreset.humMax}%</span></div>}<p className="helper">{message}</p></Card>
    <Card className="section-card"><div className="section-heading"><div><p className="kicker">TANK CONTROL</p><h2>Refill tracking</h2></div><Button className="action-button action-button-secondary" variant="secondary" size="lg" onPress={acknowledgeRefill}>Acknowledge refill</Button></div><p className="helper">Use this after physically filling the tank. It resets the estimate; it never manually starts the pump.</p></Card>
    <Card className="section-card"><div className="section-heading"><div><p className="kicker">RECENT EVENTS</p><h2>Device history</h2></div><Chip variant="flat">{history.length} stored</Chip></div><Separator/><div className="event-list">{history.slice(0, 8).map(item => <div className="event-row" key={`${item.ts}-${item.reading?.t}`}><span>{new Date(item.ts).toLocaleString()}</span><strong>{item.reading?.crop || 'device'}</strong><small>soil {item.reading?.s1 ?? '--'}% · temp {item.reading?.t ?? '--'}°C · alerts {item.reading?.alerts ?? 0}</small></div>)}</div></Card>
  </main>;
}

createRoot(document.getElementById('root')).render(<App />);
