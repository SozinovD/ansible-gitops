#!/usr/bin/env python3
"""Role metadata for the TUI, read from the role directory.

usage: role_info.py card DIR [VARS_TSV]   human-readable card
       role_info.py vars DIR             name<TAB>default_json<TAB>description
VARS_TSV: name<TAB>source<TAB>value_json lines with the overrides in effect.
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
    except FileNotFoundError:
        return {}
    except yaml.YAMLError as exc:
        return {"!": f"invalid YAML: {exc}"}


def readme_table(path):
    found, header = {}, None
    try:
        lines = open(path).read().splitlines()
    except OSError:
        return found
    for line in lines:
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if not line.startswith("|") or len(cells) < 3:
            continue
        if set(cells[0]) <= set("-: "):
            continue
        header = cells if header is None else header
        if header[0].lower().startswith("variable"):
            found[cells[0].strip("`")] = cells[2]
    return found


def is_secret(name):
    return re.search(r"passw|secret|token|_key$|passphrase|api_key|_config$", name) is not None


def variables(directory):
    defaults = load(os.path.join(directory, "defaults", "main.yml"))
    comments = {}
    pending = []
    pattern = re.compile(r"^([A-Za-z0-9_]+):")
    try:
        for line in open(os.path.join(directory, "defaults", "main.yml")):
            if line.startswith("#"):
                pending.append(line[1:].strip())
            else:
                match = pattern.match(line)
                if match:
                    comments[match.group(1)] = " ".join(pending)
                if line.strip():
                    pending = []
    except OSError:
        pass
    table = readme_table(os.path.join(directory, "README.md"))
    for name, value in defaults.items():
        text = table.get(name) or comments.get(name) or ""
        yield name, value, text


def overrides(path):
    result = {}
    for line in open(path) if path and os.path.exists(path) else []:
        parts = line.rstrip("\n").split("\t")
        if len(parts) == 3:
            result[parts[0]] = (parts[1], parts[2])
    return result


def show(value):
    if value is None:
        return "—"
    if isinstance(value, str):
        return value if value else '""'
    return json.dumps(value, ensure_ascii=False)


def card(directory, vars_path=None):
    meta = load(os.path.join(directory, "meta", "main.yml")).get("galaxy_info", {})
    over = overrides(vars_path)
    lines = [f"Роль: {os.path.basename(directory)}", ""]
    lines.append(f"Назначение: {meta.get('description') or '—'}")
    platforms = [f"{p.get('name')} {', '.join(p.get('versions', []))}" for p in meta.get("platforms", [])]
    lines.append(f"Платформы: {', '.join(platforms) or '—'}")
    with open(os.path.join(directory, "meta", "main.yml")) as fh:
        raw = yaml.safe_load(fh) or {}
    deps = [d if isinstance(d, str) else d.get("role") for d in raw.get("dependencies", [])]
    lines.append(f"Зависимости: {', '.join(deps) or 'нет'}")
    lines.append(f"Удаление (tasks/remove.yml): {'есть' if os.path.exists(os.path.join(directory, 'tasks', 'remove.yml')) else 'нет'}")
    lines += ["", "Переменные (значение по умолчанию -> текущее):"]
    for name, value, text in variables(directory):
        source, current = over.get(name, (None, None))
        if source:
            current = json.loads(current) if current else None
            secret = is_secret(name) and source != "default"
            lines.append(f"  {name}: {show(value)} -> {show('*****' if secret else current)} [{source}]")
        else:
            lines.append(f"  {name}: {show(value)}")
        if text:
            lines.append(f"      {text}")
    return "\n".join(lines)


def scan(root, label, prefix):
    """Roles of a directory: a roles/ collection, role dirs at the root, or the single role at the root."""
    candidates = []
    if os.path.isdir(os.path.join(root, "roles")):
        candidates = [(d, os.path.join(root, "roles", d)) for d in sorted(os.listdir(os.path.join(root, "roles")))]
    elif os.path.exists(os.path.join(root, "tasks", "main.yml")):
        candidates = [(os.path.basename(root), root)]
    else:
        candidates = [(d, os.path.join(root, d)) for d in sorted(os.listdir(root))] if os.path.isdir(root) else []
    for name, path in candidates:
        if os.path.isdir(os.path.join(path, "tasks")):
            meta = load(os.path.join(path, "meta", "main.yml")).get("galaxy_info", {})
            print(f"{prefix}{name}\t{label}\t{path}\t{meta.get('description') or ''}")


def main(argv):
    if argv[0] == "card":
        print(card(argv[1], argv[2] if len(argv) > 2 else None))
        return 0
    if argv[0] == "vars":
        for name, value, text in variables(argv[1]):
            print(f"{name}\t{json.dumps(value, sort_keys=True)}\t{'!' if is_secret(name) else ''}{text}")
        return 0
    if argv[0] == "scan":
        for spec in argv[1:]:
            label, prefix, root = spec.split("=", 2)
            scan(root, label, prefix)
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
