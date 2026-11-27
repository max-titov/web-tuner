#!/usr/bin/env python3
"""Serve the staging site locally and run the LAN relay until Ctrl-C."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from ipaddress import IPv4Address
import os
from pathlib import Path
import subprocess
import sys
from threading import Thread

ROOT = Path(__file__).resolve().parent


def default_address():
    route = subprocess.check_output(["/sbin/route", "-n", "get", "default"], text=True)
    interface = next(line.split()[-1] for line in route.splitlines() if line.strip().startswith("interface:"))
    return subprocess.check_output(["/usr/sbin/ipconfig", "getifaddr", interface], text=True).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ip", type=IPv4Address, help="Mac address on the tuner's Wi-Fi network")
    args = parser.parse_args()
    try:
        address = args.ip or IPv4Address(default_address())
    except (OSError, ValueError, StopIteration, subprocess.CalledProcessError):
        parser.exit(2, "Could not detect the Mac LAN IP. Run again with --ip followed by its Wi-Fi IPv4 address.\n")
    port = int(os.environ.get("STAGING_PORT", "8805"))
    handler = partial(SimpleHTTPRequestHandler, directory=str(ROOT / "staging"))
    with ThreadingHTTPServer(("127.0.0.1", port), handler) as site:
        Thread(target=site.serve_forever, daemon=True).start()
        print(f"Staging: http://127.0.0.1:{port}/\nEnter this Mac relay IP on the tuner: {address}", flush=True)
        return subprocess.call(["node", "relay.cjs", str(address)], cwd=ROOT / "relay")


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
    except OSError as error:
        sys.exit(str(error))
