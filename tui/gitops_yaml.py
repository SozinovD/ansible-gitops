#!/usr/bin/env python3
"""YAML helper of the TUI (command line, see yaml_edit.py for the edits).

usage: gitops_yaml.py COMMAND FILE [ARGS]
  get [PATH]        JSON of the document or of a dotted path (rc 3 when missing)
  valid             rc 2 when the file is not YAML
  top               "key<TAB>json" per top-level key
  comments          "key<TAB>comment" per top-level key
  rows KEY FIELDS...  one tab-separated line per mapping of a list
  keys KEY          names of a mapping-valued key
  set KEY VALUE     VALUE: "@file", "json:<json>", "-" (stdin as YAML) or a string
  sety KEY [TEXT]   TEXT or stdin parsed as YAML; empty deletes the key
  delete KEY
  list-add | list-remove KEY ITEM   edit a list of names
  set-item KEY MATCH VALUE   add or update a mapping of a list (MATCH, VALUE: JSON)
  del-item KEY MATCH         remove the mappings that contain MATCH
  set-map KEY NAME VALUE     set one entry of a mapping-valued key
  del-map KEY NAME           delete one entry of a mapping-valued key
  tojson / toyaml            stdin conversion
"""
import json
import os
import re
import sys

import yaml

from yaml_edit import Fail, at, dump, load, parse_value, write_key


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
    if cmd == "set":
        write_key(path, argv[2], parse_value(argv[3], sys.stdin.read() if argv[3] == "-" else ""))
        return 0
    if cmd == "sety":
        raw = sys.stdin.read() if argv[3] == "-" else argv[3]
        if not raw.strip():
            write_key(path, argv[2], remove=True)
            return 0
        try:
            value = yaml.safe_load(raw)
        except yaml.YAMLError as exc:
            raise Fail(f"not YAML: {exc}")
        write_key(path, argv[2], value)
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
            value.update(parse_value(argv[4], sys.stdin.read() if argv[4] == "-" else ""))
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
            mapping[argv[3]] = parse_value(argv[4], sys.stdin.read() if argv[4] == "-" else "")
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
