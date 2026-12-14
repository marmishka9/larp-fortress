# Evidence — доказательства проверок

Здесь лежат сырые логи проверок задачи: сборка, тесты, бенч, zone-check,
валидация данных, CI. `critic` и `reviewer` читают эти файлы вместо повторного
запуска всего сами — повторный запуск допустим, только если evidence нет,
он устарел или противоречит диффу.

## Имя файла

```text
tasks/evidence/<task-id>.<short-sha>.<check>.log
```

- `<task-id>` — как в задаче, например `M44-ANIMALS-06`;
- `<short-sha>` — первые 8 символов коммита, на котором снят лог, или
  `worktree` для незакоммиченных изменений;
- `<check>` — `build` | `test` | `bench` | `zone` | `data` | `ci` | `godot`.

Один файл — одна команда. Не склеивай сборку и тесты в один лог.

## Формат

```text
task: M44-ANIMALS-06
check: test
command: ctest --test-dir build/tasks/M44-ANIMALS-06 -R animals --output-on-failure
cwd: /Users/dupper/Projects/neon-depths
date: 2026-12-14T16:40:12
rc: 0

## output (tail 40)
<последние ~40 строк вывода команды>
```

Обязательны: `task`, `check`, `command`, `rc`. `rc` — настоящий код возврата
команды, а не вывод `echo`. Хвост вывода — последние ~40 строк: этого хватает
для «зелёного» прогона и для первой ошибки красного.

## Как снимать

```bash
task=M44-ANIMALS-06
sha=$(git rev-parse --short=8 HEAD)
out="tasks/evidence/$task.$sha.test.log"
cmd="ctest --test-dir build/tasks/$task -R animals --output-on-failure"

{ printf 'task: %s\ncheck: test\ncommand: %s\ncwd: %s\ndate: %s\nrc: ' \
    "$task" "$cmd" "$PWD" "$(date +%FT%T)";
  bash -c "$cmd" >/tmp/neon-evidence.out 2>&1;
  printf '%s\n\n## output (tail 40)\n' "$?";
  tail -n 40 /tmp/neon-evidence.out; } > "$out"
```

## Правила

1. Evidence — часть Definition of Done (`AGENTS.md` §6). Задача без evidence
   не закрывается; `scripts/validate-tasks.sh --strict` это проверяет.
2. После правок evidence перегенерируется: старый лог с `rc: 0`, снятый до
   исправления, — ложное доказательство.
3. Не сюда: секреты, ключи, полные дампы данных, бинарники. Только текст.
4. Красный лог тоже кладётся: он объясняет `status: blocked` и что именно
   сломалось.
5. Evidence не редактируется «на зелёный» — только перезапуском команды.
