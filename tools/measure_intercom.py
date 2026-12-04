#!/usr/bin/env python3
"""Collect non-identifying AI Passport status for battery/reconnection trials.

The input is the device's read-only /api/status endpoint. No settings, room
codes, SSIDs, IP addresses, or device identifiers are stored in the CSV.
"""

import argparse
import csv
import json
import time
from datetime import datetime, timezone
from pathlib import Path
from urllib.error import URLError
from urllib.request import urlopen

FIELDS = (
    "time_utc", "elapsed_s", "reachable", "battery", "mode", "wifi",
    "radio", "audio", "room_result", "room_members", "online", "tx", "rx",
    "rx_packets", "rx_lost_estimate", "underrun_samples", "drops", "wifi_reconnects",
    "last_reconnect_ms", "free_heap", "largest_heap",
)
STATUS_KEYS = {
    "battery": "battery", "mode": "mode", "wifi": "wifi", "radio": "radio",
    "audio": "audio", "room_result": "roomResult",
    "room_members": "roomMembers", "online": "online", "tx": "tx", "rx": "rx",
    "rx_packets": "rxPackets", "rx_lost_estimate": "rxLost",
    "underrun_samples": "underrunSamples", "drops": "drops",
    "wifi_reconnects": "wifiReconnects",
    "last_reconnect_ms": "lastReconnectMs", "free_heap": "freeHeap",
    "largest_heap": "largestHeap",
}


def sample(url, elapsed):
    row = {key: "" for key in FIELDS}
    row["time_utc"] = datetime.now(timezone.utc).isoformat(timespec="seconds")
    row["elapsed_s"] = round(elapsed, 2)
    try:
        with urlopen(url.rstrip("/") + "/api/status", timeout=3) as response:
            status = json.load(response)
        if not isinstance(status, dict):
            raise ValueError("status response is not an object")
        row["reachable"] = 1
        for key, source in STATUS_KEYS.items():
            value = status.get(source, "")
            if isinstance(value, (bool, int, float)):
                row[key] = int(value) if isinstance(value, bool) else value
    except (URLError, TimeoutError, OSError, ValueError, json.JSONDecodeError):
        row["reachable"] = 0
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", default="http://192.168.4.1")
    parser.add_argument("--minutes", type=float, default=10)
    parser.add_argument("--interval", type=float, default=2)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not 0 < args.minutes <= 1440 or not 0.5 <= args.interval <= 60:
        parser.error("minutes must be 0–1440 and interval 0.5–60 seconds")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    deadline = start + args.minutes * 60
    count = failures = 0
    with args.output.open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=FIELDS)
        writer.writeheader()
        while True:
            row = sample(args.url, time.monotonic() - start)
            writer.writerow(row)
            output.flush()
            count += 1
            failures += not row["reachable"]
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            time.sleep(min(args.interval, remaining))
    print(f"Saved {count} samples ({failures} unreachable) to {args.output}")
    print("Shared sequence gaps are an estimate, not an audio-only loss rate.")


if __name__ == "__main__":
    main()
