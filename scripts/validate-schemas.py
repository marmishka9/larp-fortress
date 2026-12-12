#!/usr/bin/env python3
"""JSON Schema-валидация данных «Глубины».

Две проверки:

1. Meta-валидация: каждый data/schema/*.schema.json — корректная JSON Schema
   draft 2020-12 (check_schema). Ловит опечатки в ключах, битые $ref и
   невалидные `type`.
2. Примеры: data/<dir>/*.json валидируются против соответствующей схемы
   (data/materials/*.json → material.schema.json, data/items → item, и т.д.).
   Схемы и примеры принадлежат architect/content; скрипт их только читает.

Зависимость — jsonschema. Если её нет, скрипт завершается с кодом 2 и
подсказкой, а не «молчаливым skip»: в CI это должно быть красным.

Использование:
    python3 scripts/validate-schemas.py
"""

from __future__ import annotations

import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCHEMA_DIR = ROOT / "data" / "schema"
DATA_DIR = ROOT / "data"

# Каталог данных → имя схемы. Только существующие каталоги проверяются;
# отсутствие каталога — не ошибка (контент появляется по этапам).
EXAMPLE_SCHEMAS = {
    "materials": "material.schema.json",
    "items": "item.schema.json",
    "machines": "machine.schema.json",
    "recipes": "recipe.schema.json",
    "creatures": "creature.schema.json",
    "factions": "faction.schema.json",
    "bodies": "body.schema.json",
    "conditions": "condition.schema.json",
    "thoughts": "thought.schema.json",
    "skills": "skill.schema.json",
    "fluids": "fluid.schema.json",
    "gases": "gas.schema.json",
    "tools": "tool.schema.json",
    "events": "event.schema.json",
    "syndromes": "syndrome.schema.json",
    "interactions": "interaction.schema.json",
    "plants": "plant.schema.json",
}


def fail(message: str, code: int = 1) -> "NoReturn":
    print(f"validate-schemas: {message}", file=sys.stderr)
    raise SystemExit(code)


def load_jsonschema():
    try:
        import jsonschema
    except ImportError:
        fail(
            "модуль 'jsonschema' не установлен.\n"
            "  python3 -m pip install -r requirements-dev.txt\n"
            "  (или активируйте venv, где он установлен)",
            code=2,
        )
    return jsonschema


def load_json(path: pathlib.Path) -> object:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        fail(f"{path.relative_to(ROOT)}: JSON parse error: {exc}")


def main() -> int:
    jsonschema = load_jsonschema()
    validator_cls = jsonschema.Draft202012Validator

    if not SCHEMA_DIR.is_dir():
        fail(f"нет каталога схем: {SCHEMA_DIR.relative_to(ROOT)}")

    schema_files = sorted(SCHEMA_DIR.glob("*.schema.json"))
    if not schema_files:
        fail("в data/schema нет *.schema.json")

    errors: list[str] = []
    schemas: dict[str, object] = {}

    # 1. Meta-валидация схем.
    for path in schema_files:
        doc = load_json(path)
        rel = path.relative_to(ROOT)
        try:
            validator_cls.check_schema(doc)
        except jsonschema.SchemaError as exc:
            errors.append(f"{rel}: невалидная JSON Schema: {exc.message}")
            continue
        schemas[path.name] = doc

    # 2. Примеры против схем.
    checked_examples = 0
    for folder, schema_name in sorted(EXAMPLE_SCHEMAS.items()):
        data_folder = DATA_DIR / folder
        if not data_folder.is_dir():
            continue
        schema = schemas.get(schema_name)
        if schema is None:
            errors.append(
                f"data/{folder}: нет схемы data/schema/{schema_name} "
                f"для примеров"
            )
            continue
        validator = validator_cls(schema)
        for path in sorted(data_folder.glob("*.json")):
            doc = load_json(path)
            rel = path.relative_to(ROOT)
            for error in sorted(validator.iter_errors(doc), key=str):
                location = "/".join(str(p) for p in error.absolute_path) or "<root>"
                errors.append(f"{rel}: {location}: {error.message}")
            checked_examples += 1

    if errors:
        print("validate-schemas: FAILED", file=sys.stderr)
        for err in errors:
            print(f" - {err}", file=sys.stderr)
        return 1

    print(
        f"validate-schemas: ok "
        f"({len(schemas)} схем, {checked_examples} примеров)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
