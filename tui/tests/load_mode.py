#!/usr/bin/env python3
"""Load-mode check of the local.yml pre_tasks: layered repositories, the role
list and the variable precedence. Nothing is applied: only the pre_tasks run
(gitops_repos syncs into a temp directory), then the facts are printed.

The real device paths are overridden with extra vars; the run refuses the
defaults so it can never touch /etc/ansible-gitops of the host it runs on.
"""
import json
import grp
import os
import pwd
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vault_mock

import yaml

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HOST = os.uname().nodename.split(".")[0]


def git(*args, cwd=None):
    subprocess.run(["git", *args], cwd=cwd, check=True, capture_output=True)


def make_repo(path, files):
    os.makedirs(path)
    git("init", "-q", "-b", "main", path)
    for name, text in files.items():
        full = os.path.join(path, name)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        open(full, "w").write(text)
    git("add", "-A", cwd=path)
    git("-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "init", cwd=path)
    return "file://" + path


def main():
    work = tempfile.mkdtemp(prefix="gitops-load-")
    try:
        return run(work)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def run(work):
    checkout, conf = os.path.join(work, "checkout"), os.path.join(work, "etc")
    os.makedirs(conf)
    os.makedirs(checkout)
    shutil.copy(os.path.join(REPO, "local.yml"), checkout)
    shutil.copytree(os.path.join(REPO, "includes"), os.path.join(checkout, "includes"))
    os.symlink(os.path.join(REPO, "roles"), os.path.join(checkout, "roles"))
    roles = os.path.join(work, "work", "roles", "demo")
    url = make_repo(os.path.join(work, "work"), {
        "roles/demo/tasks/main.yml": "---\n- ansible.builtin.debug:\n    msg: demo\n",
        "roles/demo/meta/main.yml": "---\ngalaxy_info:\n  description: Demo role of the layered repository\n",
        "group_vars/all.yml": "layer_all: from-layer-all\nk: from-layer-all\n",
        "group_vars/servers.yml": "extra_roles: [demo]\nlayer_group: from-layer-group\n",
        f"host_vars/{HOST}.yml": "k: from-layer-host\nextra_roles: [demo]\n",
    })
    single = make_repo(os.path.join(work, "single"), {"tasks/main.yml": "---\n- ansible.builtin.debug:\n    msg: single\n"})
    secrets = make_repo(os.path.join(work, "priv"), {f"host_vars/{HOST}.yml": "vault_less: from-secrets-repo\nk: from-secrets-repo\n"})
    private = make_repo(os.path.join(work, "private"), {"tasks/main.yml": "---\n- ansible.builtin.debug:\n    msg: private\n"})
    bare = os.path.join(work, "http", "private.git")
    git("clone", "--bare", "-q", os.path.join(work, "private"), bare)
    git("update-server-info", cwd=bare)
    auth = ("x-access-token", "tok123")

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            supplied = self.headers.get("Authorization", "").split(" ") [-1]
            import base64
            if base64.b64decode(supplied).decode() != "%s:%s" % auth:
                self.send_response(401)
                self.send_header("WWW-Authenticate", "Basic realm=\"git\"")
                self.end_headers()
                return
            path = os.path.normpath(os.path.join(work, "http", self.path.split("?")[0].lstrip("/")))
            if not path.startswith(os.path.join(work, "http")) or not os.path.isfile(path):
                self.send_response(404)
                self.end_headers()
                return
            body = open(path, "rb").read()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    http_url = f"http://127.0.0.1:{server.server_address[1]}/private.git"

    repos = [
        {"name": "work", "url": url, "version": "main", "alias": "work"},
        {"name": "single", "url": single, "version": "main", "alias": "one"},
        {"name": "priv", "url": secrets, "version": "main", "alias": "priv", "secrets": True},
        {"name": "private", "url": http_url, "version": "main", "alias": "corp"},
    ]
    cfg = {
        "config_repo": {"url": "https://git.example.com/me/gitops.git", "version": "dev", "credential": "git"},
        "repos": repos,
        "credentials": {"git": {"kind": "https"}, "local": {"kind": "https"}},
    }
    cfg["repos"][-1]["credential"] = "local"
    open(os.path.join(conf, "repos.yml"), "w").write(yaml.safe_dump(cfg))
    open(os.path.join(conf, "roles.yml"), "w").write("extra_roles: [common, work.demo]\nk: from-roles\n")
    open(os.path.join(conf, "vars.yml"), "w").write("k: from-vars\nvars_token: secret\n")
    os.makedirs(os.path.join(checkout, "group_vars"))
    open(os.path.join(checkout, "group_vars", "all.yml"), "w").write("extra_roles: [docker]\nrepo_all: from-repo\n")
    open(os.path.join(checkout, "group_vars", "servers.yml"), "w").write("extra_roles: [swap]\n")
    os.makedirs(os.path.join(checkout, "host_vars"))
    open(os.path.join(checkout, "host_vars", HOST + ".yml"), "w").write("extra_roles: [common]\nrepo_host: from-repo\n")

    play = yaml.safe_load(open(os.path.join(REPO, "local.yml")))[0]
    report = {"extra_roles": "{{ extra_roles }}", "k": "{{ k }}", "vars_token": "{{ vars_token }}",
              "repo_host": "{{ repo_host | default('') }}", "layer_all": "{{ layer_all | default('') }}",
              "layer_group": "{{ layer_group | default('') }}", "vault_less": "{{ vault_less | default('') }}",
              "synced": "{{ gitops_repos_synced | map(attribute='name') | list }}",
              "pull_url": "{{ ansible_pull_repo_url }}", "pull_checkout": "{{ ansible_pull_checkout }}",
              "askpass": "{{ ansible_pull_git_askpass | default('') }}", "vault_secret": "{{ vault_secret | default('') }}",
              "pull_inventory": "{{ ansible_pull_inventory | default('') }}"}
    play["vars"] = dict(play.get("vars") or {}, report=report)
    report_file = os.path.join(work, "report.json")
    play["tasks"] = [{"name": "report", "ansible.builtin.copy": {"content": "{{ report | to_json }}", "dest": report_file, "mode": "0600"}}]
    play.pop("post_tasks", None)
    del play["become"]
    del play["roles"]
    yaml.safe_dump([play], open(os.path.join(checkout, "load.yml"), "w"), sort_keys=False)

    state = os.path.join(work, "state")
    os.makedirs(os.path.join(state, "creds"))
    open(os.path.join(state, "creds", "git"), "w").write("x-access-token\nremote-token\n")
    open(os.path.join(state, "creds", "local"), "w").write("x-access-token\ntok123\n")
    overrides = {
        "gitops_conf_dir": conf,
        "gitops_repos_file": os.path.join(conf, "repos.yml"),
        "gitops_repos_dir": os.path.join(state, "repos"),
        "gitops_repos_roles_dir": os.path.join(state, "roles"),
        "gitops_repos_creds_dir": os.path.join(state, "creds"),
        "gitops_repos_askpass": os.path.join(state, "askpass"),
        "gitops_repos_owner": pwd.getpwuid(os.getuid()).pw_name,
        "gitops_repos_group": grp.getgrgid(os.getgid()).gr_name,
    }
    defaults = yaml.safe_load(open(os.path.join(REPO, "roles", "gitops_repos", "defaults", "main.yml")))
    missing = [key for key in defaults if key not in overrides and key != "gitops_repos_ssh_opts"]
    if missing or any(v.startswith(("/etc/", "/var/")) for v in overrides.values()):
        raise SystemExit(f"refusing to run: device paths are not overridden: {missing}")

    def execute():
        if os.path.exists(report_file):
            os.unlink(report_file)
        env = dict(os.environ, ANSIBLE_ROLES_PATH=os.path.join(checkout, "roles"), ANSIBLE_FORCE_COLOR="0")
        inventory = os.path.join(work, "inventory")
        open(inventory, "w").write(f"[servers]\n{HOST}\n")
        cmd = ["ansible-playbook", "-i", inventory, "-c", "local"]
        for key, value in overrides.items():
            cmd += ["-e", f"{key}={value}"]
        return subprocess.run(cmd + ["load.yml"], cwd=checkout, env=env, capture_output=True, text=True)

    fails = []
    proc = execute()
    if "-v" in sys.argv:
        print("\n".join(l for l in proc.stdout.splitlines() if "private" in l or "fatal" in l or "not updated" in l or "Failed" in l)[:4000])
    if proc.returncode or not os.path.exists(report_file):
        print(proc.stdout[-3000:], proc.stderr[-1500:])
        return 1
    result = json.load(open(report_file))
    expect = {
        "extra_roles": ["docker", "swap", "common", "work.demo"],
        "k": "from-secrets-repo",
        "vars_token": "secret",
        "repo_host": "from-repo",
        "layer_all": "from-layer-all",
        "vault_less": "from-secrets-repo",
        "layer_group": "from-layer-group",
        "synced": ["work", "single", "priv", "private"],
        "pull_url": "https://git.example.com/me/gitops.git",
        "pull_checkout": "dev",
        "askpass": overrides["gitops_repos_askpass"],
        "pull_inventory": os.path.join(conf, "inventory"),
    }
    for key, value in expect.items():
        print(("ok    " if result.get(key) == value else "FAIL  ") + f"{key} = {result.get(key)}")
        if result.get(key) != value:
            fails.append(key)
    links = sorted(os.listdir(overrides["gitops_repos_roles_dir"]))
    good = ["corp.private", "one.single", "work.demo"]
    print(("ok    " if links == good else "FAIL  ") + f"links = {links}")
    if links != good:
        fails.append("links")
    helper = open(overrides["gitops_repos_askpass"]).read()
    leaked = "tok123" in helper
    print(("FAIL  " if leaked else "ok    ") + "askpass helper reads the token from the credential file")
    if leaked:
        fails.append("askpass")

    good_cfg = yaml.safe_dump(cfg)
    cfg["credentials"]["local2"] = {"kind": "https"}
    cfg["repos"].append({"name": "conflict", "url": http_url, "version": "main", "alias": "cf", "credential": "local2"})
    open(os.path.join(state, "creds", "local2"), "w").write("x-access-token\nother\n")
    open(os.path.join(conf, "repos.yml"), "w").write(yaml.safe_dump(cfg))
    proc = execute()
    refused = proc.returncode != 0 and "single HTTPS credential" in proc.stdout
    print(("ok    " if refused else "FAIL  ") + "two HTTPS credentials for one git host are refused")
    if not refused:
        print(proc.stdout[-1500:])
        fails.append("validation")
    server.shutdown()

    # Vault: KV v2 with a login, KV v1 with a token, a refused login
    open(os.path.join(conf, "repos.yml"), "w").write(good_cfg)
    vault_state = os.path.join(work, "vault.json")
    json.dump({"ansible/" + HOST: {"vault_secret": "from-vault", "k": "from-vault"}}, open(vault_state, "w"))
    _, vport = vault_mock.serve(vault_state)
    base = {"backend": "vault", "url": f"http://127.0.0.1:{vport}", "path": "ansible/" + HOST}
    scenarios = [
        ("userpass, KV v2", dict(base, auth="userpass", username="alice", password="pw", mount="secret"), "from-vault"),
        ("token, KV v1", dict(base, auth="token", token="root", mount="kv1"), None),
        ("token, wrong token, not required", dict(base, auth="token", token="bad", mount="secret", required=False), ""),
    ]
    for title, secrets_cfg, expected in scenarios:
        open(os.path.join(conf, "vault.yml"), "w").write(yaml.safe_dump(secrets_cfg))
        proc = execute()
        got = json.load(open(report_file)).get("vault_secret") if os.path.exists(report_file) else None
        good = proc.returncode == 0 and got == expected
        print(("ok    " if good else "FAIL  ") + f"vault: {title} -> vault_secret = {got}")
        if not good:
            print("\n".join(l for l in proc.stdout.splitlines() if "msg" in l or "failed" in l or "fatal" in l)[:1500])
            fails.append(title)
    open(os.path.join(conf, "vault.yml"), "w").write(yaml.safe_dump(dict(base, auth="userpass", username="alice", password="wrong", mount="secret")))
    proc = execute()
    refused = proc.returncode != 0 and "could not be read" in proc.stdout and "Nothing was changed" in proc.stdout
    print(("ok    " if refused else "FAIL  ") + "vault: a refused login fails the run before anything changes")
    if not refused:
        fails.append("vault refused")
    print("load mode:", "ok" if not fails else f"{len(fails)} failed: {fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
