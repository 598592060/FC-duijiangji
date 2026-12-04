#!/usr/bin/env python3
"""Verify captures from the real LVGL host executable against reviewed native UI."""
import hashlib
import json
import sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
captures=Path(sys.argv[1]) if len(sys.argv)>1 else root/'build/ui-preview'
expected=json.loads((root/'tests/ui_host/expected_native_frames.json').read_text())
for name,digest in expected.items():
    actual=hashlib.sha256((captures/name).read_bytes()).hexdigest()
    if actual!=digest:
        raise SystemExit(f'Native UI mismatch: {name}')
print(f'Native display frame consistency: PASS ({len(expected)} real LVGL frames)')
