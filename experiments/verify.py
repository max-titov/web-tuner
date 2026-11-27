#!/usr/bin/env python3
"""Control a headless NativeTrial over native USB and save board-rendered PNGs."""
import argparse
import binascii
import html
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import secrets
import struct
from threading import Lock
import sys
import time
from urllib.parse import parse_qs
import zlib

import serial


def read_line(board, deadline, repeat=None):
    line = b""
    last_retry = time.monotonic()
    while time.monotonic() < deadline:
        segment = board.readline()
        if not segment and time.monotonic() - last_retry > 1:
            board.write(repeat or b"\n")
            last_retry = time.monotonic()
        line += segment
        if line.endswith(b"\n"):
            return line.strip().decode("utf-8", "replace")
    raise TimeoutError("Board response timed out")


def command(board, message, prefix, timeout=10):
    board.write(message.encode() + b"\n")
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = read_line(board, deadline, b"status\n" if message == "status" else None)
        if line.startswith(("Guru Meditation Error", "Stack smashing protect failure")):
            print(line, flush=True)
            for _ in range(30):
                detail = board.readline().decode(errors="replace").strip()
                if detail:
                    print(detail, flush=True)
                if detail.startswith("Rebooting"):
                    break
            raise RuntimeError("Board rebooted during request: " + line)
        if line.startswith(prefix):
            return line
        if line:
            print(line, flush=True)
    raise TimeoutError(prefix)


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data))


def save_png(path, raw):
    rows = bytearray()
    for y in range(240):
        rows.append(0)
        for x in range(240):
            p = struct.unpack_from("<H", raw, 2 * (y * 240 + x))[0]
            r, g, b = p >> 11, (p >> 5) & 63, p & 31
            rows.extend(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    ihdr = struct.pack(">IIBBBBB", 240, 240, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
                     chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))


def setup_wifi(board):
    token = secrets.token_urlsafe(20)
    host = "127.0.0.1"
    serial_lock = Lock()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def page(self, code, message):
            body = message.encode()
            self.send_response(code)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path != "/" or self.headers.get("Host") != address:
                return self.page(404, "Unknown page")
            self.page(200, f"""<!doctype html><meta name=viewport content="width=device-width,initial-scale=1">
<title>Web Tuner Wi-Fi</title><main style="max-width:25rem;margin:15vh auto;font:18px system-ui">
<h1>Connect the spare ESP</h1><p>Enter your 2.4 GHz network. This Mac sends the details over USB to the board.</p>
<form method=post><input type=hidden name=token value="{html.escape(token)}">
<label>Wi-Fi name<br><input required name=ssid maxlength=32></label><p>
<label>Wi-Fi password<br><input type=password name=password maxlength=63 autocomplete=off></label></p>
<button>Connect ESP</button></form></main>""")

        def do_POST(self):
            if (self.path != "/" or self.headers.get("Host") != address or
                    self.headers.get("Origin") != "http://" + address):
                return self.page(403, "Invalid request")
            try:
                size = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                return self.page(400, "Invalid form")
            if size <= 0 or size > 1024:
                return self.page(400, "Invalid form")
            fields = parse_qs(self.rfile.read(size).decode(), keep_blank_values=True)
            if fields.get("token") != [token]:
                return self.page(403, "Reload the form")
            cfg = {key: fields.get(key, [""])[0] for key in ("ssid", "password")}
            if not 0 < len(cfg["ssid"].encode()) <= 32 or len(cfg["password"].encode()) > 63:
                return self.page(400, "Check the network name and password, then go back")
            if not serial_lock.acquire(blocking=False):
                return self.page(409, "A connection attempt is in progress.")
            try:
                command(board, "wifi " + json.dumps(cfg, ensure_ascii=False), "WIFI joining")
                for _ in range(20):
                    time.sleep(1)
                    if "wifi=connected" in command(board, "status", "BOARD"):
                        self.page(200, "<h1>ESP connected</h1><p>You can close this tab.</p>")
                        self.server.shutdown()
                        return
                self.page(200, "<h1>Could not join</h1><p><a href='/'>Try again</a></p>")
            finally:
                serial_lock.release()

    with ThreadingHTTPServer((host, 0), Handler) as server:
        address = f"{host}:{server.server_port}"
        print(f"Open http://{address}/ on this Mac to send Wi-Fi details to the board.", flush=True)
        server.serve_forever()


def capture(board, expected, out):
    line = command(board, "frame", "FRAME ", timeout=150)
    _, name, size, crc = line.split()
    if (expected and name != expected) or int(size) != 240 * 240 * 2:
        sys.exit("Unexpected frame header")
    raw = bytearray()
    deadline = time.monotonic() + 20
    while len(raw) < int(size) and time.monotonic() < deadline:
        raw.extend(board.read(min(4096, int(size) - len(raw))))
    if len(raw) != int(size) or binascii.crc32(raw) != int(crc, 16):
        sys.exit("Incomplete frame or CRC mismatch")
    out = out or Path(name + ".png")
    save_png(out, raw)
    print(f"Verified {len(raw)} bytes, CRC32 {crc}, saved {out}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("action", choices=["status", "wifi", "photo", "seismic", "camera", "albums", "edits", "auto", "capture", "all", "motion", "watch"])
    parser.add_argument("--out", type=Path)
    parser.add_argument("--with-motion", action="store_true", help="include the optional H.264 burst in all")
    parser.add_argument("--frames", type=int, default=2, help="number of autonomous frames to verify in watch")
    parser.add_argument("--channel", choices=["off", "cycle", "seismic", "camera", "photo", "albums", "edits"],
                        help="mode to persist for auto")
    args = parser.parse_args()
    with serial.Serial(port=None, baudrate=115200, timeout=0.5, exclusive=True) as board:
        board.dtr = False
        board.rts = False
        board.port = args.port
        board.open()
        board.reset_input_buffer()
        if args.action == "wifi":
            return setup_wifi(board)
        board_status = command(board, "status", "BOARD", timeout=150)
        print(board_status, flush=True)
        if args.action == "status":
            return
        # Some macOS USB drivers briefly reset the S3 on serial open. Let saved Wi-Fi reconnect.
        until = time.monotonic() + 22
        while "wifi=connected" not in board_status and time.monotonic() < until:
            time.sleep(1)
            board_status = command(board, "status", "BOARD", timeout=150)
        if "wifi=connected" not in board_status:
            sys.exit("ESP has not joined Wi-Fi. Run the wifi setup helper.")
        if args.action == "watch":
            if "mode=off" in board_status or "mode=" not in board_status:
                sys.exit("Enable an autonomous mode first.")
            if args.frames < 1:
                parser.error("--frames must be positive")
            directory = args.out or Path.cwd()
            directory.mkdir(exist_ok=True, parents=True)
            for i in range(args.frames):
                deadline = time.monotonic() + 180
                while True:
                    line = read_line(board, deadline)
                    if line:
                        print(line, flush=True)
                    if line.startswith("RESULT ") and line.endswith(" frame"):
                        scene = line.split()[1]
                        break
                capture(board, scene, directory / f"{scene}-{i + 1}.png")
            return
        print(command(board, f"time {int(time.time())}", "TIME"), flush=True)
        if args.action == "auto":
            if not args.channel:
                parser.error("auto requires --channel")
            result = command(board, "auto " + args.channel, "AUTO", timeout=150)
            print(result, flush=True)
            sys.exit(0 if result == "AUTO " + args.channel else 1)
        if args.action == "all":
            directory = args.out or Path.cwd()
            directory.mkdir(exist_ok=True, parents=True)
            scenes = ["camera", "seismic", "photo", "edits", "albums"]
            if args.with_motion:
                scenes.insert(1, "motion")
            # Retry failed public feeds once after the others have had a turn.
            for _ in range(2):
                failed = []
                for scene in scenes:
                    result = command(board, "run " + scene, "RESULT", timeout=180)
                    print(result, flush=True)
                    if result != "RESULT " + scene + " frame":
                        failed.append(scene)
                        continue
                    capture(board, scene, directory / (scene + ".png"))
                if not failed:
                    break
                scenes = failed
            if failed:
                sys.exit("Failed channel(s): " + ", ".join(failed))
            return
        if args.action != "capture":
            result = command(board, "run " + args.action, "RESULT", timeout=150)
            print(result, flush=True)
            if result != "RESULT " + args.action + " frame":
                sys.exit(1)
        elif board_status.endswith("frame="):
            if "mode=off" in board_status:
                sys.exit("No frame after USB reset. Use a channel name for a single shot, or enable autonomous mode.")
            deadline = time.monotonic() + 180
            while True:
                event = read_line(board, deadline)
                if event.startswith("RESULT ") and event.endswith(" frame"):
                    break
        capture(board, None if args.action == "capture" else args.action, args.out)


if __name__ == "__main__":
    main()
