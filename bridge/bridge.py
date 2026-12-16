"""PC bridge: Arduino Uno (USB serial) <-> Floot app.

The Uno has no Wi-Fi, so this script runs on a PC or Raspberry Pi that is
plugged into the Uno by USB. It:
  * validates each JSON report and alert line, then queues them for POST /_api/ingest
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
import math
import os
import re
import sys
import time
from collections import deque
import urllib.error
import urllib.request

import serial

POLL_CONFIG_S = 60
REQUEST_TIMEOUT_S = 8
MIN_REQUEST_TIMEOUT_S = 0.5  # below this, a flush stops rather than start a request it cannot finish
FLUSH_MAX_ITEMS = 5          # items sent per loop iteration, so serial reads are never starved
FLUSH_BUDGET_S = 2.0         # wall-clock budget per loop iteration for sending
FAILURE_ALARM_EVERY = 10     # repeat the loud error every N consecutive failures on one endpoint
OUTBOX_MAX_ITEMS = 2000      # undelivered items kept in memory during an outage
OUTBOX_MAX_BYTES = 2_000_000 # total serialized size cap for the outbox
MAX_BACKOFF_S = 300.0        # cap for exponential backoff per endpoint
# Streaks and retry times are tracked per endpoint path, so ingest and config never share state.
FAILURES: dict[str, int] = {}
NEXT_TRY: dict[str, float] = {}
OUTBOX: deque[tuple[dict[str, object], int]] = deque()   # (payload, serialized size)
OUTBOX_BYTES: dict[str, int] = {"total": 0}
OUTBOX_DROPS: dict[str, int] = {"count": 0}
REJECTIONS: dict[str, int] = {"count": 0}
CONFIG_KEYS = ["soilMin", "tMin", "tMax", "hMin", "hMax", "airMax", "scanMin"]

LIMITS: dict[str, tuple[float, float]] = {
    "soilMin": (0, 100),
    "tMin": (-20, 60),
    "tMax": (-20, 60),
    "hMin": (0, 100),
    "hMax": (0, 100),
    "airMax": (0, 1023),
    "scanMin": (1, 120),
}

# Reading fields: (min, max, is_integer, nullable). Matches the Floot ingest schema.
READING_FIELDS: dict[str, tuple[float, float, bool, bool]] = {
    "t": (-40, 85, False, True),
    "h": (0, 100, False, True),
    "s1": (0, 100, True, False),
    "s2": (0, 100, True, False),
    "air": (0, 1023, True, False),
    "height": (0, 300, False, True),
    "motion": (0, 1_000_000, True, False),
    "tank": (0, 1000, True, False),
    "alerts": (0, 63, True, False),
}

CONTROL_CHARS = re.compile(r"[\x00-\x1f\x7f]")


def record_failure(path: str) -> None:
    """Count a failure on this endpoint, back off exponentially (capped), alarm on the first and every Nth."""
    streak = FAILURES.get(path, 0) + 1
    FAILURES[path] = streak
    NEXT_TRY[path] = time.time() + min(MAX_BACKOFF_S, 2.0 ** min(streak, 9))
    if streak == 1 or streak % FAILURE_ALARM_EVERY == 0:
        print(
            f"ERROR: {streak} consecutive failures on {path}. Data is NOT reaching the site. "
            "Check CROP_SITE, INGEST_TOKEN and the network. Bridge keeps retrying.",
            file=sys.stderr,
        )


def record_rejection(path: str, payload: dict[str, object]) -> None:
    """Count and alarm on every server-side rejection. The item is dropped, so the alarm must be visible."""
    REJECTIONS["count"] += 1
    kind = payload.get("type", "unknown")
    if REJECTIONS["count"] == 1 or REJECTIONS["count"] % FAILURE_ALARM_EVERY == 0:
        print(
            f"ERROR: {REJECTIONS['count']} {kind} item(s) rejected by {path} as malformed and dropped. "
            "Check the device output format and the Floot ingest schema.",
            file=sys.stderr,
        )


def record_success(path: str) -> None:
    FAILURES[path] = 0
    NEXT_TRY[path] = 0.0


def post_json(
    site: str,
    path: str,
    payload: dict[str, object],
    headers: dict[str, str] | None = None,
    timeout: float = REQUEST_TIMEOUT_S,
) -> tuple[str, dict[str, object] | None]:
    """POST a JSON body to a Floot endpoint.

    Returns (status, body):
      "ok"        body parsed, expected shape
      "rejected"  the server refused this payload itself (HTTP 400); retrying will not help
      "transient" network, auth, server or rate-limit problem; keep the payload and retry later
      "deferred"  still in backoff on this endpoint; nothing was sent
    """
    if NEXT_TRY.get(path, 0.0) > time.time():
        return "deferred", None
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
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            wrapped = json.loads(resp.read().decode())
    except urllib.error.HTTPError as exc:
        print(f"{path} rejected: HTTP {exc.code}", file=sys.stderr)
        if exc.code == 400:
            record_rejection(path, payload)
            return "rejected", None
        record_failure(path)
        return "transient", None
    except (urllib.error.URLError, TimeoutError, ValueError) as exc:
        print(f"{path} failed: {exc}", file=sys.stderr)
        record_failure(path)
        return "transient", None
    body = wrapped.get("json") if isinstance(wrapped, dict) else None
    if not isinstance(body, dict) or "error" in body:
        print(f"{path} returned an unexpected response", file=sys.stderr)
        record_failure(path)
        return "transient", None
    record_success(path)
    return "ok", body


def clean_number(value: object, low: float, high: float, is_int: bool) -> float | int | None:
    """Return a finite number inside [low, high], or None if the value is not usable."""
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    number = float(value)
    if not math.isfinite(number) or number < low or number > high:
        return None
    return int(number) if is_int else round(number, 2)


def reading_from(msg: dict[str, object]) -> dict[str, object] | None:
    """Validate and map a device report to the ingest reading shape. Returns None if any field is invalid."""
    reading: dict[str, object] = {}
    for key, (low, high, is_int, nullable) in READING_FIELDS.items():
        raw = msg.get(key)
        if key == "height" and isinstance(raw, (int, float)) and raw < 0:
            raw = None  # firmware sends -1 when there is no valid echo
        if raw is None and nullable:
            reading[key] = None
            continue
        value = clean_number(raw, low, high, is_int)
        if value is None:
            return None
        reading[key] = value
    return reading


def handle_line(line: str) -> None:
    line = line.strip()
    if not line.startswith("{"):
        return
    try:
        msg = json.loads(line)
    except json.JSONDecodeError:
        return
    if not isinstance(msg, dict):
        return
    if "t" in msg:
        reading = reading_from(msg)
        if reading is None:
            print("dropped invalid reading from device", file=sys.stderr)
            return
        enqueue_ingest({"type": "reading", "reading": reading})
    elif msg.get("evt") == "alert" and isinstance(msg.get("msg"), str):
        text = CONTROL_CHARS.sub("", msg["msg"])[:64]
        if text:
            enqueue_ingest({"type": "event", "event": {"msg": text}})


def enqueue_ingest(payload: dict[str, object]) -> None:
    """Queue a validated item. Oldest items are dropped only when a cap is hit, and that is reported."""
    size = len(json.dumps(payload))
    while OUTBOX and (len(OUTBOX) >= OUTBOX_MAX_ITEMS or OUTBOX_BYTES["total"] + size > OUTBOX_MAX_BYTES):
        _, old_size = OUTBOX.popleft()
        OUTBOX_BYTES["total"] -= old_size
        OUTBOX_DROPS["count"] += 1
        if OUTBOX_DROPS["count"] % FAILURE_ALARM_EVERY == 1:
            print(f"ERROR: outbox cap reached, dropped {OUTBOX_DROPS['count']} oldest items so far.", file=sys.stderr)
    OUTBOX.append((payload, size))
    OUTBOX_BYTES["total"] += size


def flush_outbox(site: str, token: str) -> None:
    """Send queued items oldest first, within an item and time budget. Stops at the first transient failure."""
    started = time.time()
    sent = 0
    while OUTBOX and sent < FLUSH_MAX_ITEMS:
        remaining = FLUSH_BUDGET_S - (time.time() - started)
        if remaining < MIN_REQUEST_TIMEOUT_S:
            return  # budget spent; the rest waits for the next loop
        payload, size = OUTBOX[0]
        timeout = min(REQUEST_TIMEOUT_S, remaining)
        status, _ = post_json(site, "/_api/ingest", payload, {"X-Ingest-Token": token}, timeout=timeout)
        if status in ("transient", "deferred"):
            return  # keep this item and everything after it for the next attempt
        OUTBOX.popleft()
        OUTBOX_BYTES["total"] -= size
        sent += 1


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
        if not math.isfinite(value):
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
            handle_line(raw)
        flush_outbox(site, token)

        if time.time() >= next_poll:
            next_poll = time.time() + POLL_CONFIG_S
            status, cfg = post_json(site, "/_api/config", {"action": "get"})
            if status != "ok" or cfg is None:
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
