#!/usr/bin/env python3
"""What the device applies, read from its config the way local.yml does.

usage: role_state.py state ROOT CHECKOUT REPOS_DIR ROLES_FILE HOST GROUPS...
         prints the effective roles: name<TAB>source<TAB>remove
       role_state.py vars ROOT CHECKOUT REPOS_DIR ROLES_FILE HOST GROUPS... -- ROLE_DIR
         prints name<TAB>default_json<TAB>source<TAB>value_json<TAB>secret<TAB>text
ROOT is /etc/ansible-gitops, GROUPS the groups of the host in its inventory.
"""
import json
import os
import re
import sys

import yaml


def load(path):
    try:
        with open(path) as fh:
            return yaml.safe_load(fh) or {}
    except (OSError, yaml.YAMLError):
        return {}


def sources(root, checkout, repos_dir, host, groups):
    """(source, dict) in ascending precedence, mirroring local.yml."""
    out = [("репозиторий", load(os.path.join(checkout, "host_vars", host + ".yml")))]
    for group in groups:
        out.insert(0, ("группа " + group, load(os.path.join(checkout, "group_vars", group + ".yml"))))
    repos = load(os.path.join(root, "repos.yml")).get("repos") or []
    for mark in (False, True):
        for repo in repos:
            if not isinstance(repo, dict) or bool(repo.get("secrets")) != mark:
                continue
            base = os.path.join(repos_dir, repo.get("name", ""))
            files = [os.path.join(base, "group_vars", g + ".yml") for g in ["all"] + groups]
            files.append(os.path.join(base, "host_vars", host + ".yml"))
            label = "репозиторий " + repo.get("alias") or repo.get("name", "")
            for path in files:
                out.append((label, load(path)))
    out.append(("roles.yml", load(os.path.join(root, "roles.yml"))))
    out.append(("vars.yml", load(os.path.join(root, "vars.yml"))))
    return out


def is_secret(name):
    return re.search(r"passw|secret|token|_key$|passphrase|api_key|_config$", name) is not None


def table_vars(directory):
    names = []
    try:
        for line in open(os.path.join(directory, "README.md")):
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            if line.startswith("|") and cells and cells[0].startswith("`") and cells[0].endswith("`"):
                names.append((cells[0].strip("`"), cells[2] if len(cells) > 2 else ""))
    except OSError:
        pass
    return names


def main(argv):
    root, checkout, repos_dir, _, host = argv[1:6]
    groups = []
    rest = argv[6:]
    while rest and rest[0] != "--":
        groups.append(rest.pop(0))
    layers = sources(root, checkout, repos_dir, host, groups)
    if argv[0] == "state":
        roles, seen = [], set()
        for source, data in layers:
            for role in data.get("extra_roles") or []:
                if role not in seen:
                    seen.add(role)
                    roles.append((role, source))
        removing = set()
        for _, data in layers:
            removing.update(data.get("remove_roles") or [])
        for role, source in roles:
            print(f"{role}\t{source}\t{'yes' if role in removing else ''}")
        return 0
    directory = rest[1]
    values = {}
    for key in filter(None, os.environ.get("GITOPS_VAULT_KEYS", "").splitlines()):
        values[key] = ("Vault", "*****")
    for source, data in layers:
        for key, value in data.items():
            if key not in ("extra_roles", "remove_roles"):
                values[key] = (source, value)
    defaults = load(os.path.join(directory, "defaults", "main.yml"))
    variables = table_vars(directory)
    text = dict(variables)
    for name in dict.fromkeys([n for n, _ in variables] + list(defaults)):
        source, value = values.get(name, ("", None))
        flag = "!" if is_secret(name) else ""
        print("\t".join([name, json.dumps(defaults.get(name)), source, json.dumps(value), flag, text.get(name, "")]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
