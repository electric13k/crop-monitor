"""PC bridge: Arduino Uno (USB serial) <-> Floot app.

The Uno has no Wi-Fi, so this script runs on a PC or Raspberry Pi that is
plugged into the Uno by USB. It:
  * forwards each JSON report to POST /_api/ingest as a reading
  * forwards alert lines to POST /_api/ingest as events
  * polls POST /_api/config (action "get") and pushes thresholds (CFG line)
    and tank refills (REFILL line) to the Uno

Setup:
  pip install pyserial
  set CROP_SITE=https://<your-floot-app>
  set INGEST_TOKEN=<same value as the INGEST_TOKEN secret in Floot>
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
MAX_CONSECUTIVE_FAILURES = 10
FAILURES: dict[str, int] = {"consecutive": 0}
CONFIG_KEYS = ["soilMin", "tMin", "tMax", "hMin", "hMax", "airMax", "scanMin"]
READING_KEYS = ["t", "h", "s1", "s2", "air", "height", "motion", "tank", "alerts"]

LIMITS: dict[str, tuple[float, float]] = {
    "soilMin": (0, 100),
    "tMin": (-20, 60),
    "tMax": (-20, 60),
    "hMin": (0, 100),
    "hMax": (0, 100),
    "airMax": (0, 1023),
    "scanMin": (1, 120),
}


def post_json(site: str, path: str, payload: dict[str, object], headers: dict[str, str] | None = None) -> dict[str, object] | None:
    """POST a JSON body to a Floot endpoint. Returns the parsed response or None on failure."""
    all_headers = {"Content-Type": "application/json"}
    if headers:
        all_headers.update(headers)
    # Floot endpoints speak superjson: bodies and responses are wrapped in {"json": ...}.
    req = urllib.request.Request(
        f"{site}{path}",
        data=json.dumps({"json": payload}).encode(),
        headers=all_headers,
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=15) as resp:
            wrapped = json.loads(resp.read().decode())
            body = wrapped.get("json") if isinstance(wrapped, dict) else None
            FAILURES["consecutive"] = 0
            return body if isinstance(body, dict) else None
    except urllib.error.HTTPError as exc:
        print(f"{path} rejected: HTTP {exc.code}", file=sys.stderr)
    except (urllib.error.URLError, TimeoutError, ValueError) as exc:
        print(f"{path} failed: {exc}", file=sys.stderr)
    FAILURES["consecutive"] += 1
    if FAILURES["consecutive"] >= MAX_CONSECUTIVE_FAILURES:
        sys.exit(
            f"ERROR: {FAILURES['consecutive']} requests in a row failed. "
            "Check CROP_SITE, INGEST_TOKEN and network. Readings are NOT reaching the site."
        )
    return None


def reading_from(msg: dict[str, object]) -> dict[str, object]:
    """Map the Uno report to the ingest reading shape. Negative height means no reading."""
    reading = {key: msg.get(key) for key in READING_KEYS}
    height = reading.get("height")
    if isinstance(height, (int, float)) and height < 0:
        reading["height"] = None
    return reading


def handle_line(line: str, site: str, token: str) -> None:
    line = line.strip()
    if not line.startswith("{"):
        return
    try:
        msg = json.loads(line)
    except json.JSONDecodeError:
        return
    headers = {"X-Ingest-Token": token}
    if "t" in msg:
        post_json(site, "/_api/ingest", {"type": "reading", "reading": reading_from(msg)}, headers)
    elif msg.get("evt") == "alert" and isinstance(msg.get("msg"), str):
        post_json(site, "/_api/ingest", {"type": "event", "event": {"msg": msg["msg"][:64]}}, headers)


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

    last_thresholds: dict[str, object] | None = None
    last_refill_seq: int | None = None
    next_poll = 0.0

    while True:
        raw = ser.readline().decode(errors="ignore")
        if raw:
            handle_line(raw, site, token)

        if time.time() >= next_poll:
            next_poll = time.time() + POLL_CONFIG_S
            cfg = post_json(site, "/_api/config", {"action": "get"})
            if cfg is None:
                continue
            thresholds = cfg.get("thresholds")
            if isinstance(thresholds, dict) and thresholds != last_thresholds:
                line = config_line(thresholds)
                if line is None:
                    print("rejected invalid thresholds from site", file=sys.stderr)
                else:
                    ser.write((line + "\n").encode())
                    last_thresholds = thresholds
            seq = cfg.get("refillSeq")
            if isinstance(seq, int):
                if last_refill_seq is not None and seq > last_refill_seq:
                    ser.write(b"REFILL\n")
                last_refill_seq = seq


if __name__ == "__main__":
    main()
