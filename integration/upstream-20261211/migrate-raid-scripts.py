"""Migrate explicitly selected transport raid sections without touching repair actions."""

import argparse
from pathlib import Path
import re


def migrate(data: bytes, sections: list[str]) -> bytes:
    header = re.compile(rb"(?m)^[ \t]*(?:\xef\xbb\xbf)?\[([^]\r\n]+)\][^\r\n]*(?:\r?\n|$)")
    headers = list(header.finditer(data))
    selected = {name.encode("ascii").lower() for name in sections}
    changes = []
    found = set()
    for i, match in enumerate(headers):
        name = match[1].strip().lower()
        if name not in selected:
            continue
        if name in found:
            raise ValueError("Duplicate target section")
        found.add(name)
        start = match.end()
        end = headers[i + 1].start() if i + 1 < len(headers) else len(data)
        body = data[start:end]
        # Both halves must exist; never reinterpret a standalone upstream repair.
        actions = re.compile(rb"(?m)^([ \t]*\d+[ \t]*=[ \t]*)(10105|10106|20002|20003)([ \t]*,[ \t]*0[ \t]*(?:;[^\r\n]*)?\r?$)")
        ids = [int(action[2]) for action in actions.finditer(body)]
        if ids == [20002, 20003]:
            continue
        if ids != [10105, 10106]:
            raise ValueError("Target must contain the ordered raid pair 10105,0 / 10106,0")
        body = actions.sub(lambda action: action[1] + {b"10105": b"20002", b"10106": b"20003"}[action[2]] + action[3], body)
        changes.append((start, end, body))
    if found != selected:
        raise ValueError("Target section not found")
    for start, end, body in reversed(changes):
        data = data[:start] + body + data[end:]
    return data


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--section", action="append", help="Exact ScriptType section to migrate; default WODRAIDSC")
    parser.add_argument("--apply", action="store_true", help="Write changes; otherwise report only")
    args = parser.parse_args()
    sections = args.section or ["WODRAIDSC"]
    # Validate every input before writing any files.
    pending = []
    for path in args.files:
        before = path.read_bytes()
        after = migrate(before, sections)
        if before != after:
            pending.append((path, after))
    for path, after in pending:
        if args.apply:
            path.write_bytes(after)
        print(f"{'Updated' if args.apply else 'Would update'}: {path.name}")
    if not pending:
        print("Already migrated")


if __name__ == "__main__":
    main()
