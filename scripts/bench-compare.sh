#!/usr/bin/env bash
# Сравнение двух бенчмарк-CSV: p50/p95 времени тика и RSS.
# Использование: scripts/bench-compare.sh old.csv new.csv [threshold_percent]
set -euo pipefail

old="${1:?usage: bench-compare.sh old.csv new.csv [threshold_percent]}"
new="${2:?usage: bench-compare.sh old.csv new.csv [threshold_percent]}"
threshold="${3:-10}"

python3 - "$old" "$new" "$threshold" <<'PY'
import csv
import sys

old_path, new_path, threshold = sys.argv[1], sys.argv[2], float(sys.argv[3])


def load(path):
    with open(path, newline="", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        raise SystemExit(f"empty csv: {path}")
    return rows


def column(rows, needle):
    for key in rows[0].keys():
        if needle in key.lower():
            return key
    return None


def stats(rows, key):
    vals = sorted(float(r[key]) for r in rows if r.get(key) not in (None, ""))
    if not vals:
        return None
    n = len(vals)
    p50 = vals[n // 2]
    p95 = vals[min(n - 1, int(n * 0.95))]
    return p50, p95


def compare(name, key, old_rows, new_rows):
    if key is None:
        print(f"{name}: column not found, skipped")
        return 0.0
    a = stats(old_rows, key)
    b = stats(new_rows, key)
    if a is None or b is None:
        print(f"{name}: no data, skipped")
        return 0.0
    d50 = (b[0] - a[0]) / a[0] * 100 if a[0] else 0.0
    d95 = (b[1] - a[1]) / a[1] * 100 if a[1] else 0.0
    print(f"{name}: p50 {a[0]:.3f} -> {b[0]:.3f} ({d50:+.1f}%), "
          f"p95 {a[1]:.3f} -> {b[1]:.3f} ({d95:+.1f}%)")
    return max(d50, d95)


old_rows = load(old_path)
new_rows = load(new_path)

regressions = []
for name, needle in (("tick_ms", "tick"), ("rss_mb", "rss")):
    key = column(old_rows, needle) or column(new_rows, needle)
    if key is None:
        print(f"{name}: column not found, skipped")
        continue
    delta = compare(name, key, old_rows, new_rows)
    if delta > threshold:
        regressions.append((name, delta))

if regressions:
    print(f"REGRESSION > {threshold:.0f}%:", file=sys.stderr)
    for name, delta in regressions:
        print(f" - {name}: {delta:+.1f}%", file=sys.stderr)
    sys.exit(1)

print("no significant regression")
PY
