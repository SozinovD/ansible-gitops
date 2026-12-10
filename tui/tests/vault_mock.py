#!/usr/bin/env python3
"""Mock of HashiCorp Vault KV for tests: KV v2 under /v1/secret, KV v1 under
/v1/kv1, userpass login at /v1/auth/userpass/login/<user> (password "pw").
Token "root" is accepted, anything else gets 403.

usage: vault_mock.py PORT STATE_FILE   (data kept in STATE_FILE as JSON)
"""
import json
import os
import sys
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def make(state_file):
    def load():
        try:
            return json.load(open(state_file))
        except (OSError, ValueError):
            return {}

    class Handler(BaseHTTPRequestHandler):
        def state(self):
            return load()

        def answer(self, code, payload=None):
            body = json.dumps(payload or {}).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            length = int(self.headers.get("Content-Length") or 0)
            body = json.loads(self.rfile.read(length) or b"{}")
            path = urllib.parse.unquote(self.path)
            if path.startswith("/v1/auth/userpass/login/"):
                user = path.rsplit("/", 1)[1]
                return self.answer(200 if user == "alice" and body.get("password") == "pw" else 400,
                                   {"auth": {"client_token": "root"}})
            if self.headers.get("X-Vault-Token") != "root":
                return self.answer(403, {"errors": ["permission denied"]})
            state = self.state()
            if path.startswith("/v1/secret/data/"):
                state[path[len("/v1/secret/data/"):]] = body["data"]
            elif path.startswith("/v1/kv1/"):
                state[path[len("/v1/kv1/"):]] = body
            else:
                return self.answer(404, {"errors": []})
            json.dump(state, open(state_file, "w"))
            self.answer(200)

        def do_GET(self):
            path = urllib.parse.unquote(self.path)
            if self.headers.get("X-Vault-Token") != "root":
                return self.answer(403, {"errors": ["permission denied"]})
            state = self.state()
            if path.startswith("/v1/secret/data/") and path[len("/v1/secret/data/"):] in state:
                return self.answer(200, {"data": {"data": state[path[len("/v1/secret/data/"):]]}})
            if path.startswith("/v1/kv1/") and path[len("/v1/kv1/"):] in state:
                return self.answer(200, {"data": state[path[len("/v1/kv1/"):]]})
            self.answer(404, {"errors": []})

        def log_message(self, *args):
            pass

    return Handler


def serve(state_file):
    """Starts the mock on a free port, returns (server, port)."""
    server = ThreadingHTTPServer(("127.0.0.1", 0), make(state_file))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, server.server_address[1]


if __name__ == "__main__":
    server, port = serve(sys.argv[2])
    print(port, flush=True)
    server.serve_forever()
