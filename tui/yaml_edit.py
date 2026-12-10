#!/usr/bin/env python3
"""Text-preserving edits of the top-level keys of a YAML file (core of the TUI
YAML helper): set or delete rewrites only the block of the key, so comments,
the order of the other keys and the hand-written layout survive."""
import json
import os
import re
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


def parse_value(raw, stdin=""):
    """A value from the command line: "@file" and "-" as YAML, "json:<json>" or a string."""
    if raw == "-":
        raw = stdin
    if raw.startswith("@"):
        with open(raw[1:]) as fh:
            return yaml.safe_load(fh)
    if raw.startswith("json:"):
        return json.loads(raw[5:])
    return raw


def at(doc, path):
    """A value of a document by a dotted path."""
    for part in path.split("."):
        doc = doc[int(part)] if isinstance(doc, list) else doc[part]
    return doc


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
