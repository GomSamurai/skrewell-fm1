#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Serve web/ locally for AudioWorklet auditioning on http://127.0.0.1:8765"""
import functools
import http.server
import socketserver
from pathlib import Path

WEB_DIR = Path(__file__).resolve().parents[1] / "web"
PORT = 8765


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".js": "application/javascript; charset=utf-8",
        ".mjs": "application/javascript; charset=utf-8",
        ".html": "text/html; charset=utf-8",
    }


def main():
    handler = functools.partial(Handler, directory=str(WEB_DIR))
    with socketserver.TCPServer(("127.0.0.1", PORT), handler) as httpd:
        print(f"Skrewell-FM1 simulator -> http://127.0.0.1:{PORT}/")
        httpd.serve_forever()


if __name__ == "__main__":
    main()

