#!/usr/bin/env python3
"""Keeps a WebSocket session of the PiKVM open: its streamer captures only
while a client is connected, so the snapshots of tests/kvm_e2e.sh need one.
Sends a ping every 3 seconds and drops everything the server sends.

usage: kvm_ws.py HOST PORT   (PIKVM_USER and PIKVM_PASS from the environment)
"""
import base64
import json
import os
import socket
import ssl
import sys


def frame(text):
    data = text.encode()
    mask = os.urandom(4)
    return bytes([0x81, 0x80 | len(data)]) + mask + bytes(value ^ mask[index % 4] for index, value in enumerate(data))


def main():
    host, port = sys.argv[1:]
    connection = ssl.create_default_context()
    connection.check_hostname = False
    connection.verify_mode = ssl.CERT_NONE
    sock = connection.wrap_socket(socket.create_connection((host, int(port)), timeout=15), server_hostname=host)
    auth = base64.b64encode(f"{os.environ['PIKVM_USER']}:{os.environ['PIKVM_PASS']}".encode()).decode()
    sock.sendall((
        f"GET /api/ws HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        f"Sec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\nSec-WebSocket-Version: 13\r\n"
        f"Authorization: Basic {auth}\r\n\r\n"
    ).encode())
    answer = b""
    while b"\r\n\r\n" not in answer:
        chunk = sock.recv(4096)
        if not chunk:
            sys.exit("kvm_ws: the PiKVM closed the connection")
        answer += chunk
    status = answer.split(b"\r\n")[0].decode(errors="replace")
    if " 101 " not in status:
        sys.exit(f"kvm_ws: {status}")
    print("open", flush=True)
    sock.settimeout(3)
    while True:
        sock.sendall(frame(json.dumps({"event_type": "ping", "event": {}})))
        try:
            while sock.recv(65536):
                pass
            sys.exit("kvm_ws: the PiKVM closed the connection")
        except socket.timeout:
            pass


if __name__ == "__main__":
    main()
