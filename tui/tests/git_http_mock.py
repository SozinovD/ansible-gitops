#!/usr/bin/env python3
"""Git HTTP server with Basic auth for tests: serves a directory read-only
(smart HTTP is not supported, git falls back to the dumb protocol, so run
`git update-server-info` in the bare repository).

usage: git_http_mock.py PORT DIRECTORY USER PASSWORD
"""
import base64
import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def make(root, auth):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            supplied = self.headers.get("Authorization", "").split(" ")[-1]
            try:
                if base64.b64decode(supplied).decode() != auth:
                    raise ValueError
            except (ValueError, UnicodeDecodeError):
                self.send_response(401)
                self.send_header("WWW-Authenticate", "Basic realm=\"git\"")
                self.end_headers()
                return
            path = os.path.normpath(os.path.join(root, self.path.split("?")[0].lstrip("/")))
            if not path.startswith(root) or not os.path.isfile(path):
                self.send_response(404)
                self.end_headers()
                return
            with open(path, "rb") as fh:
                body = fh.read()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    return Handler


if __name__ == "__main__":
    port, directory, user, password = sys.argv[1:]
    ThreadingHTTPServer(("127.0.0.1", int(port)), make(directory, f"{user}:{password}")).serve_forever()
