"""PC bridge: Arduino Uno (USB serial) <-> Cloudflare Pages site.

The Uno has no Wi-Fi, so this script runs on a PC or Raspberry Pi that is
plugged into the Uno by USB. It:
  * forwards each JSON report and alert line to /api/ingest
  * polls /api/config and pushes thresholds (CFG line) and tank refills (REFILL)

Setup:
  pip install pyserial
  set CROP_SITE=https://<your-project>.pages.dev
  set INGEST_TOKEN=<same value as the INGEST_TOKEN Pages secret>
  python bridge.py --port COM3
"""

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request

import serial

POLL_CONFIG_S = 60
CONFIG_KEYS = ["soilMin", "tMin", "tMax", "hMin", "hMax", "airMax", "scanMin"]


def post_ingest(site: str, token: str, payload: dict[str, object]) -> bool:
    req = urllib.request.Request(
        f"{site}/api/ingest",
        data=json.dumps(payload).encode(),
        headers={"Content-Type": "application/json", "X-Ingest-Token": token},
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=15) as resp:
            return resp.status == 200
    except (urllib.error.URLError, TimeoutError) as exc:
        print(f"ingest failed: {exc}", file=sys.stderr)
        return False


def fetch_config(site: str) -> dict[str, object] | None:
    try:
        with urllib.request.urlopen(f"{site}/api/config", timeout=15) as resp:
            return json.loads(resp.read().decode())
    except (urllib.error.URLError, TimeoutError, ValueError) as exc:
        print(f"config fetch failed: {exc}", file=sys.stderr)
        return None


LIMITS: dict[str, tuple[float, float]] = {
    "soilMin": (0, 100),
    "tMin": (-20, 60),
    "tMax": (-20, 60),
    "hMin": (0, 100),
    "hMax": (0, 100),
    "airMax": (0, 1023),
    "scanMin": (1, 120),
}


def config_line(thresholds: dict[str, object]) -> str | None:
    """Build a CFG line from validated numbers only. Returns None if any value is bad."""
    parts: list[str] = []
    for key in CONFIG_KEYS:
        if key not in thresholds:
            continue
        try:
            value = float(thresholds[key])  # type: ignore[arg-type]
        except (TypeError, ValueError):
            return None
        low, high = LIMITS[key]
        if not (low <= value <= high):
            return None
        parts.append(f"{key}={value:.2f}")
    if not parts:
        return None
    return "CFG " + " ".join(parts)


def handle_line(line: str, site: str, token: str) -> None:
    line = line.strip()
    if not line.startswith("{"):
        return
    try:
        msg = json.loads(line)
    except json.JSONDecodeError:
        return
    if "t" in msg:
        post_ingest(site, token, {"type": "reading", "data": msg, "ts": int(time.time())})
    elif msg.get("evt") == "alert":
        post_ingest(site, token, {"type": "event", "data": msg, "ts": int(time.time())})


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", required=True, help="Serial port, e.g. COM3 or /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=9600)
    args = parser.parse_args()

    site = os.environ.get("CROP_SITE", "").rstrip("/")
    token = os.environ.get("INGEST_TOKEN", "")
    if not site.startswith("https://") or not token:
        sys.exit("Set CROP_SITE (https://...) and INGEST_TOKEN environment variables first.")

    ser = serial.Serial(args.port, args.baud, timeout=2)
    time.sleep(2)  # Uno resets when the port opens

    last_thresholds = None
    last_refill_seq = None
    next_poll = 0.0

    while True:
        raw = ser.readline().decode(errors="ignore")
        if raw:
            handle_line(raw, site, token)

        if time.time() >= next_poll:
            next_poll = time.time() + POLL_CONFIG_S
            cfg = fetch_config(site)
            if cfg is None:
                continue
            thresholds = cfg.get("thresholds", {})
            if thresholds and thresholds != last_thresholds:
                line = config_line(thresholds)
                if line is None:
                    print("rejected invalid thresholds from site", file=sys.stderr)
                else:
                    ser.write((line + "\n").encode())
                    last_thresholds = thresholds
            seq = cfg.get("refillSeq")
            if seq is not None:
                if last_refill_seq is not None and seq > last_refill_seq:
                    ser.write(b"REFILL\n")
                last_refill_seq = seq


if __name__ == "__main__":
    main()
