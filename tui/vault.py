#!/usr/bin/env python3
"""HashiCorp Vault KV (v1 and v2) for the TUI, standard library only.

usage: vault.py CONFIG test | list | get KEY | putmany FILE | delete KEY
CONFIG is the device vault.yml; FILE is a YAML or JSON mapping of values.
putmany merges the mapping into the secret (read, update, write back).
"""
import json
import os
import re
import sys
import urllib.error
import urllib.request

import yaml


class Fail(Exception):
    pass


def load_config(path):
    try:
        with open(path) as fh:
            cfg = yaml.safe_load(fh) or {}
    except FileNotFoundError:
        raise Fail("хранилище секретов не настроено")
    except (OSError, yaml.YAMLError) as exc:
        raise Fail(f"{path}: {exc}")
    for key in ("url", "mount", "path"):
        if not cfg.get(key):
            raise Fail(f"в vault.yml нет {key}")
    return cfg


class Vault:
    def __init__(self, cfg):
        self.cfg = cfg
        self.url = cfg["url"].rstrip("/")
        self.headers = {"X-Vault-Token": cfg.get("token", "")}
        self.context = None
        if cfg.get("insecure"):
            import ssl
            self.context = ssl._create_unverified_context()

    def request(self, method, path, body=None):
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(self.url + path, data=data, method=method, headers=self.headers)
        if data is not None:
            req.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(req, timeout=20, context=self.context) as resp:
                return resp.status, json.loads(resp.read() or b"{}")
        except urllib.error.HTTPError as exc:
            try:
                payload = json.loads(exc.read() or b"{}")
            except ValueError:
                payload = {}
            return exc.code, payload
        except (urllib.error.URLError, OSError, ValueError) as exc:
            raise Fail(f"Vault недоступен по {self.url}: {exc.__class__.__name__}")

    def login(self):
        auth = self.cfg.get("auth", "token")
        if auth == "token":
            if not self.headers["X-Vault-Token"]:
                raise Fail("не задан token")
            return
        mount = self.cfg.get("auth_mount") or auth
        url = f"/v1/auth/{mount}/login"
        body = {}
        if auth == "userpass":
            url += "/" + urllib.parse.quote(self.cfg.get("username", ""), safe="")
            body = {"password": self.cfg.get("password", "")}
        elif auth == "approle":
            body = {"role_id": self.cfg.get("role_id", ""), "secret_id": self.cfg.get("secret_id", "")}
        else:
            raise Fail(f"неизвестный способ входа {auth}")
        status, payload = self.request("POST", url, body)
        token = (payload.get("auth") or {}).get("client_token")
        if status != 200 or not token:
            raise Fail(f"вход {auth} в Vault не удался: HTTP {status}")
        self.headers["X-Vault-Token"] = token

    def read(self):
        """(version, data or None): KV v2 first, KV v1 on 404."""
        base, path = urllib.parse.quote(self.cfg["mount"], safe=""), urllib.parse.quote(self.cfg["path"], safe="/")
        status, payload = self.request("GET", f"/v1/{base}/data/{path}")
        if status == 200:
            return 2, (payload.get("data") or {}).get("data")
        if status == 403:
            raise Fail("Vault отказал в доступе (403)")
        if status != 404:
            raise Fail(f"Vault: HTTP {status} {payload.get('errors', '')}")
        status, payload = self.request("GET", f"/v1/{base}/{path}")
        if status == 200:
            return 1, payload.get("data")
        if status == 403:
            raise Fail("Vault отказал в доступе (403)")
        if status == 404:
            return 2, None
        raise Fail(f"Vault: HTTP {status} {payload.get('errors', '')}")

    def write(self, data):
        base, path = urllib.parse.quote(self.cfg["mount"], safe=""), urllib.parse.quote(self.cfg["path"], safe="/")
        body = {"data": data} if self.version == 2 else data
        prefix = f"/v1/{base}/data/{path}" if self.version == 2 else f"/v1/{base}/{path}"
        status, payload = self.request("POST", prefix, body)
        if status not in (200, 204):
            raise Fail(f"запись в Vault не удалась: HTTP {status} {payload.get('errors', '')}")

    def load(self):
        self.login()
        self.version, self.data = self.read()


def main(argv):
    cfg = load_config(argv[0])
    vault = Vault(cfg)
    cmd = argv[1]
    vault.load()
    data = vault.data or {}
    if cmd == "test":
        print(f"ok: Vault {cfg['url']}, KV v{vault.version}, {cfg['mount']}/{cfg['path']}, ключей: {len(data)}")
        return 0
    if cmd == "list":
        print("\n".join(sorted(data)))
        return 0
    if cmd == "get":
        if argv[2] not in data:
            raise Fail(f"ключа {argv[2]} нет в {cfg['path']}")
        value = data[argv[2]]
        print(value if isinstance(value, str) else json.dumps(value))
        return 0
    if cmd == "putmany":
        with open(argv[2]) as fh:
            new = yaml.safe_load(fh) or {}
        merged = dict(data, **new)
        vault.write(merged)
        print(f"записано ключей: {len(new)}")
        return 0
    if cmd == "delete":
        if argv[2] not in data:
            return 0
        del data[argv[2]]
        vault.write(data)
        return 0
    raise Fail(f"неизвестная команда {cmd}")


if __name__ == "__main__":
    try:
        import urllib.parse
        sys.exit(main(sys.argv[1:]))
    except Fail as exc:
        print(f"vault: {exc}", file=sys.stderr)
        sys.exit(2)
    except (OSError, yaml.YAMLError, IndexError) as exc:
        print(f"vault: {exc}", file=sys.stderr)
        sys.exit(2)
