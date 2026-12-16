#!/usr/bin/env bash
# Базовая валидация JSON-дефов: синтаксис, обязательные поля, уникальные id,
# ссылочная целостность. Полная JSON Schema-валидация подключается на Этапе 2.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

if ! command -v python3 >/dev/null 2>&1; then
  echo "python3 not found; skipped" >&2
  exit 0
fi

python3 - <<'PY'
import json
import pathlib
import sys

root = pathlib.Path("data")
skip_dirs = {"schema"}

# Пространства, ссылки на которые обязаны разрешаться.
CHECK_PREFIXES = {
    "item", "material", "ammo", "machine", "recipe", "faction",
    "body", "skill", "tool", "fluid", "gas",
}

errors = []
defs = []          # (path, def)
ids = {}

for path in sorted(root.rglob("*.json")):
    if any(part in skip_dirs for part in path.parts):
        continue
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        errors.append(f"{path}: JSON parse error: {exc}")
        continue

    items = doc if isinstance(doc, list) else [doc]
    for d in items:
        if not isinstance(d, dict):
            errors.append(f"{path}: top-level item is not an object")
            continue
        did = d.get("id")
        if not did or not isinstance(did, str) or ":" not in did:
            errors.append(f"{path}: missing or invalid id")
            continue
        if did in ids:
            errors.append(f"{path}: duplicate id {did} (also in {ids[did]})")
        ids[did] = str(path)
        if "schema_version" not in d:
            errors.append(f"{path}: {did}: missing schema_version")
        # M42: каждое растение обязано быть либо диким (tag:wild), либо
        # культурным (tag:farm) — теги лежат в top-level "tags": ["tag:..."].
        if did.startswith("plant:"):
            tags = d.get("tags")
            if not isinstance(tags, list):
                tags = []
            if "tag:wild" not in tags and "tag:farm" not in tags:
                errors.append(
                    f"{path}: {did}: plant must have tag:wild or tag:farm (tags={tags!r})"
                )
        defs.append((path, d))


def walk(value):
    if isinstance(value, dict):
        for v in value.values():
            yield from walk(v)
    elif isinstance(value, list):
        for v in value:
            yield from walk(v)
    elif isinstance(value, str):
        yield value


for path, d in defs:
    did = d.get("id", "?")
    for ref in walk(d):
        if ":" not in ref:
            continue
        prefix = ref.split(":", 1)[0]
        if prefix in CHECK_PREFIXES and ref not in ids:
            errors.append(f"{path}: {did}: unresolved reference {ref}")

if errors:
    print("data validation failed:", file=sys.stderr)
    for e in errors:
        print(" -", e, file=sys.stderr)
    sys.exit(1)

print(f"data ok: {len(ids)} defs")
PY
