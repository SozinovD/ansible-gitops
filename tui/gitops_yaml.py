#!/usr/bin/env python3
"""YAML helper of the TUI: reads documents and edits top-level keys in place.

set/delete rewrite only the block of the key, so comments, the order of the
other keys and hand-written layout survive. Values: "@file", "json:<json>"
or a plain string. set-item/del-item edit a list of mappings by a match,
set-map/del-map edit a mapping-valued key, rows/keys read them back.
"""
import json
import os
import re
import sys
import tempfile

import yaml


class Fail(Exception):
    pass


def load(path):
    try:
        with open(path) as fh:
            return yaml.safe_load(fh) or {}
    except FileNotFoundError:
        return {}
    except (OSError, yaml.YAMLError) as exc:
        raise Fail(f"{path}: {exc}")


def dump(value):
    if isinstance(value, str):
        return json.dumps(value)
    return yaml.safe_dump(value, default_flow_style=False, sort_keys=False).rstrip("\n")


def parse_value(raw):
    if raw == "-":
        raw = sys.stdin.read()
    if raw.startswith("@"):
        with open(raw[1:]) as fh:
            return yaml.safe_load(fh)
    if raw.startswith("json:"):
        return json.loads(raw[5:])
    return raw


def render(key, value):
    if isinstance(value, str) and "\n" not in value:
        return [f"{key}: {json.dumps(value)}"]
    multi = isinstance(value, str) and "\n" in value
    literal = multi and value.endswith("\n") and not any(line != line.rstrip() for line in value.splitlines())
    style = "|" if literal else None
    text = yaml.safe_dump({key: value}, default_flow_style=False, sort_keys=False, default_style=style)
    return text.rstrip("\n").split("\n")


def block(lines, key):
    pattern = re.compile(r"^%s:(\s|$)" % re.escape(key))
    start = next((i for i, line in enumerate(lines) if pattern.match(line)), None)
    if start is None:
        return None
    head = lines[start].split(":", 1)[1].strip()
    end = start + 1
    while end < len(lines):
        line = lines[end]
        nested = not line.strip() or line[0] in " \t" or line.lstrip().startswith("#")
        items = (not head or head.startswith("#")) and line.startswith("- ")
        if not (nested or items):
            break
        end += 1
    while end > start + 1 and (not lines[end - 1].strip() or lines[end - 1].lstrip().startswith("#")):
        end -= 1
    return start, end


def save(path, lines):
    directory = os.path.dirname(path) or "."
    os.makedirs(directory, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=directory)
    try:
        with os.fdopen(fd, "w") as fh:
            fh.write("\n".join(lines) + "\n")
        os.chmod(tmp, 0o600)
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


def write_key(path, key, value=None, remove=False):
    data = load(path)
    if remove:
        if key not in data:
            return
        del data[key]
    else:
        data[key] = value
    try:
        yaml.safe_dump(data)
    except yaml.YAMLError as exc:
        raise Fail(f"value is not representable: {exc}")
    if not os.path.exists(path):
        with open(path, "w"):
            pass
        os.chmod(path, 0o600)
    with open(path) as fh:
        text = fh.read()
    lines = text.split("\n")[:-1] if text else []
    span = block(lines, key)
    if span:
        start = span[0]
        if remove:
            while start > 0 and lines[start - 1].startswith("#"):
                start -= 1
        lines[start:span[1]] = [] if remove else render(key, value)
    elif not remove:
        new = render(key, value)
        if lines and lines[-1].strip():
            new = [""] + new
        lines += new
    save(path, lines)


def at(doc, path):
    for part in path.split("."):
        doc = doc[int(part)] if isinstance(doc, list) else doc[part]
    return doc


def main(argv):
    cmd, path = argv[0], argv[1]
    if cmd == "valid":
        load(path)
        return 0
    if cmd == "get":
        try:
            value = load(path) if len(argv) < 3 else at(load(path), argv[2])
        except (KeyError, IndexError, TypeError, ValueError):
            return 3
        print(json.dumps(value))
        return 0
    if cmd == "top":
        for key, value in load(path).items():
            print(f"{key}\t{json.dumps(value)}")
        return 0
    if cmd == "rows":
        data = load(path).get(argv[2]) or []
        for item in data if isinstance(data, list) else []:
            print("\t".join(json.dumps(item.get(f), sort_keys=True) if isinstance(item, dict) and f in item else "" for f in argv[3:]))
        return 0
    if cmd == "keys":
        data = load(path).get(argv[2]) or {}
        for key in data if isinstance(data, dict) else []:
            print(key)
        return 0
    if cmd == "comments":
        comments, current = {}, []
        pattern = re.compile(r"^([A-Za-z0-9_.-]+):(\s|$)")
        for line in open(path) if os.path.exists(path) else []:
            if line.startswith("#"):
                current.append(line[1:].strip())
            elif pattern.match(line):
                comments[pattern.match(line).group(1)] = "\n".join(current)
                current = []
            elif line.strip():
                current = []
        for key, text in comments.items():
            print(f"{key}\t{json.dumps(text)}")
        return 0
    if cmd == "set":
        write_key(path, argv[2], parse_value(argv[3]))
        return 0
    if cmd == "delete":
        write_key(path, argv[2], remove=True)
        return 0
    if cmd in ("list-add", "list-remove"):
        items = load(path).get(argv[2]) or []
        if not isinstance(items, list):
            raise Fail(f"{argv[2]} is not a list")
        if cmd == "list-add" and argv[3] not in items:
            items.append(argv[3])
        if cmd == "list-remove" and argv[3] in items:
            items.remove(argv[3])
        write_key(path, argv[2], items)
        return 0
    if cmd in ("set-item", "del-item"):
        match = json.loads(argv[3])
        items = [item for item in load(path).get(argv[2]) or [] if isinstance(item, dict)]
        hits = [item for item in items if all(item.get(k) == v for k, v in match.items())]
        if cmd == "set-item":
            value = dict(hits[0]) if hits else dict(match)
            value.update(parse_value(argv[4]))
            items = [value if item in hits else item for item in items]
            if not hits:
                items.append(value)
        else:
            items = [item for item in items if item not in hits]
        write_key(path, argv[2], items)
        return 0
    if cmd in ("set-map", "del-map"):
        mapping = dict((load(path).get(argv[2]) or {}))
        if cmd == "set-map":
            mapping[argv[3]] = parse_value(argv[4])
        else:
            mapping.pop(argv[3], None)
        write_key(path, argv[2], mapping)
        return 0
    if cmd == "tojson":
        print(json.dumps(yaml.safe_load(sys.stdin)))
        return 0
    if cmd == "toyaml":
        print(dump(json.load(sys.stdin)))
        return 0
    raise Fail(f"unknown command {cmd}")


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except Fail as exc:
        print(f"yaml: {exc}", file=sys.stderr)
        sys.exit(2)
    except (OSError, ValueError, yaml.YAMLError, IndexError) as exc:
        print(f"yaml: {exc}", file=sys.stderr)
        sys.exit(2)
