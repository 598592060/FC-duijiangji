"""The field recorder must never retain identifiers or room/network names."""

import json
import sys
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from measure_intercom import sample  # noqa: E402


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(json.dumps({
            "battery": 74, "wifi": True, "rxPackets": 40, "rxLost": 2,
            "ssid": "private-network", "room": "123456", "self": 12345,
        }).encode())

    def log_message(self, *args):
        pass


class RecorderTest(unittest.TestCase):
    def test_redacts_identity_and_room(self):
        server = HTTPServer(("127.0.0.1", 0), Handler)
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            row = sample(f"http://127.0.0.1:{server.server_port}", 1.0)
            self.assertEqual(row["battery"], 74)
            self.assertEqual(row["rx_lost_estimate"], 2)
            self.assertNotIn("private-network", str(row))
            self.assertNotIn("123456", str(row))
            self.assertNotIn("self", row)
        finally:
            server.shutdown()
            server.server_close()


if __name__ == "__main__":
    unittest.main()
