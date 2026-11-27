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
from collections import deque
import urllib.error
import urllib.request

import serial

POLL_CONFIG_S = 60
FAILURE_ALARM_EVERY = 10   # repeat the loud error every N consecutive failures on one endpoint
OUTBOX_MAX = 2000          # undelivered readings and events kept in memory during an outage
MAX_BACKOFF_S = 300.0      # cap for exponential backoff per endpoint
# Streaks and retry times are tracked per endpoint path, so ingest and config never share state.
FAILURES: dict[str, int] = {}
NEXT_TRY: dict[str, float] = {}
OUTBOX: deque[dict[str, object]] = deque()
OUTBOX_DROPS: dict[str, int] = {"count": 0}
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


def record_failure(path: str) -> None:
    """Count a failure on this endpoint, back off exponentially (capped), alarm loudly on streaks."""
    streak = FAILURES.get(path, 0) + 1
    FAILURES[path] = streak
    NEXT_TRY[path] = time.time() + min(MAX_BACKOFF_S, 2.0 ** min(streak, 9))
    if streak == 1 or streak % FAILURE_ALARM_EVERY == 0:
        print(
            f"ERROR: {streak} consecutive failures on {path}. Data is NOT reaching the site. "
            "Check CROP_SITE, INGEST_TOKEN and the network. Bridge keeps retrying.",
            file=sys.stderr,
        )


def record_success(path: str) -> None:
    FAILURES[path] = 0
    NEXT_TRY[path] = 0.0


def post_json(site: str, path: str, payload: dict[str, object], headers: dict[str, str] | None = None) -> dict[str, object] | None:
    """POST a JSON body to a Floot endpoint. Returns the parsed response or None on failure or backoff."""
    if NEXT_TRY.get(path, 0.0) > time.time():
        return None  # still backing off on this endpoint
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
    except urllib.error.HTTPError as exc:
        print(f"{path} rejected: HTTP {exc.code}", file=sys.stderr)
        record_failure(path)
        return None
    except (urllib.error.URLError, TimeoutError, ValueError) as exc:
        print(f"{path} failed: {exc}", file=sys.stderr)
        record_failure(path)
        return None
    body = wrapped.get("json") if isinstance(wrapped, dict) else None
    if not isinstance(body, dict) or "error" in body:
        print(f"{path} returned an unexpected response", file=sys.stderr)
        record_failure(path)
        return None
    record_success(path)
    return body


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
    if "t" in msg:
        enqueue_ingest({"type": "reading", "reading": reading_from(msg)})
    elif msg.get("evt") == "alert" and isinstance(msg.get("msg"), str):
        enqueue_ingest({"type": "event", "event": {"msg": msg["msg"][:64]}})


def enqueue_ingest(payload: dict[str, object]) -> None:
    """Queue a reading or event. Oldest item is dropped only when the outbox is full, and that is reported."""
    if len(OUTBOX) >= OUTBOX_MAX:
        OUTBOX.popleft()
        OUTBOX_DROPS["count"] += 1
        if OUTBOX_DROPS["count"] % FAILURE_ALARM_EVERY == 1:
            print(f"ERROR: outbox full, dropped {OUTBOX_DROPS['count']} oldest items so far.", file=sys.stderr)
    OUTBOX.append(payload)


def flush_outbox(site: str, token: str) -> None:
    """Send queued items oldest first. Stops at the first failure and keeps the rest for the next attempt."""
    while OUTBOX:
        result = post_json(site, "/_api/ingest", OUTBOX[0], {"X-Ingest-Token": token})
        if result is None:
            return
        OUTBOX.popleft()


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
        flush_outbox(site, token)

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
