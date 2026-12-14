#!/usr/bin/env bash
# Публикация main в GitHub. Единственный разрешённый путь push: агенты не
# запускают `git push` напрямую (AGENTS.md §9), а вызывают этот скрипт после
# зелёного CI. Скрипт проверяет, что дерево чистое и ветка main.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

branch="$(git symbolic-ref --short HEAD)"
if [[ "$branch" != "main" ]]; then
  echo "publish: only main is published (current: $branch)" >&2
  exit 1
fi
if [[ "${PUBLISH_ALLOW_DIRTY:-0}" != "1" && -n "$(git status --porcelain)" ]]; then
  echo "publish: working tree is dirty; commit or stash first (or PUBLISH_ALLOW_DIRTY=1)" >&2
  exit 1
fi
if [[ -z "$(git remote get-url origin 2>/dev/null || true)" ]]; then
  echo "publish: origin remote is not configured" >&2
  exit 1
fi
echo "publish: $(git log --oneline -1)"
git push origin main
