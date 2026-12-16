# Critic report — `M43-BODY-01`

- task: `M43-BODY-01`
- commit: `e85e656..3d8cf55` (`3d8cf55e1a7d7fcabc83f090ae54fbde21975af1`, HEAD содержит более поздние задачи; дерево чистое)
- zone: `src/entities/body/**`, `tests/entities/body/**`
- date: `2026-12-16`
- critic: `critic`

Проверено по диффу `git show 3d8cf55` и текущему коду рабочего дерева
(коммит `3d8cf55` — предок HEAD; последующие коммиты `src/entities/body/**`
не меняли). Проверки заново не запускались: взяты evidence-логи; замечание по
доказательности бенч-лога — ниже.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | Condition/Scar: после healing глубокой раны создаётся шрам с part/severity | выполнено (в модуле) | `HealthSystem::heal` + `leaves_scar`/`add_scar`; тесты `deep wound heals into one permanent scar`, `fracture leaves a scar`, `medical erosion before heal does not erase the scar` (severity совпадает с контролем). В production `heal` по-прежнему не вызывается — это принятый follow-up по D-004 (см. code/design). |
| 2 | шрам снижает эффективность функций части, не убивает; лечение его не убирает | выполнено (по букве), противоречит D-004 | `part_efficiency = 1 - scar_penalty`, `death_cause` без шрамов, `heal` не трогает `state.scars`; тесты зелёные. Но сумма шрамов по-прежнему опускает эффективность до 0 (`scar_penalty` clamp01, `test_scars.cpp:237-269` прямо это фиксирует), а D-004 требует: полная потеря функции — только ампутация/некроз, не сумма шрамов. |
| 3 | 10k тиков/1000 тел в бюджете, тесты границ | частично | `test_body.cpp:424` — 1000 тел × 10 000 тиков, 0 аллокаций, p95 порог 1.0 мс в `NDEBUG`. Но evidence build-лог содержит `libCatch2d.a`/`libCatch2Maind.a` (похоже на Debug, где порог 20 мс), а bench-лог печатает только «All tests passed», без p95 и без конфигурации — доказательства бюджета 1.0 мс из `docs/PERFORMANCE.md:38` нет. Границы раненого тела покрыты; нет тестов на mismatch origins и merge-слот с эрозией. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 3 | Основной дефект (шрам от эродированной раны) закрыт снимком `WoundOrigin`; `heal` и `advance` согласованы с medical по `min_bleeding`; `part_destroyed` согласован с `effective_functions`. Но снимки — sidecar к `health.wounds`, и любое внешнее добавление/удаление раны (medical `amputate`, загрузка сейва, combat push) сбрасывает ВСЕ снимки тела; `heal(BodyState&)` аллоцирует вектор на вызов, вопреки комментарию «Аллокаций нет». |
| tests | 3 | Хорошие новые тесты: medical-эрозия→heal→шрам, естественный тромбоз до `min_bleeding`, порог `part_destroyed`, 10k×1000. Нет теста на рассинхрон/внешний push ран, на merge в занятый слот с эрозией; перф-тест не печатает p95 и прошёл, вероятно, в Debug-ветке (20 мс). |
| zone | 5 | `git show --stat`: только `src/entities/body/{health_system.hpp,cpp,body_factory.hpp,cpp}`, `tests/entities/body/{test_body.cpp,test_scars.cpp}` и `tasks/evidence/**`; контракты не тронуты. |
| need | 3 | SPEC §12.4 требует шрамы; в модуле механика есть, но до интеграции (main/save/medical/UI) игрок её не видит. D-004 фиксирует это как follow-up. |
| loop/balance | 2 | Необратимая потеря функции от суммы шрамов осталась и даже закреплена тестом «efficiency can reach zero» — прямое противоречие принятому D-004 и прошлому design-blocker. |
| ux/clarity | 3 | Комментарии подробные и честно описывают fallback; но в `heal_impl` устаревший комментарий «Аллокаций нет» при аллокации `compacted` в `heal(BodyState&)`, опечатка в шапке (`health_system.hpp:35` — незакрытая скобка), и сама семантика «снимок вне Wound» неочевидна интегратору. |

## code

```text
[blocker] design/code — D-004 не выполнен по балансу: src/entities/body/body_factory.cpp:226-234,
         286-294, tests/entities/body/test_scars.cpp:237-272 — `scar_penalty` суммирует
          severity с clamp01(1.0), `part_efficiency = 1 - penalty`, поэтому две глубокие
          раны одной руки (каждая ~0.69) дают эффективность 0 и безвозвратную потерю
          Grip/функций (`effective_functions` threshold 0.2). D-004 (accepted, обязателен
          для повторного ревью по D-005) прямо постановил: «полная потеря функции части —
          только ампутация/некроз, не сумма шрамов», а альтернатива «оставить кап
          эффективности до 0 от двух глубоких ран без протезов/реабилитации» —
          отклонена. Тест `one scar per part, efficiency can reach zero` закрепляет
          отклонённое поведение. Исправить в зоне: зажать штраф шрамов так, чтобы
          `part_efficiency` от шрамов не опускалась ниже порога потери функции
          (например, `efficiency = max(kScarFunctionLostEfficiency, 1 - penalty)` для
          живой неотделённой части; 0 — только `part_detached`/`part_destroyed`), и
          переписать тест на «две глубокие раны одной руки не отнимают функцию».

[major] src/entities/body/health_system.cpp:450-467, 341-343 — снимок геометрии
          хранится sidecar-вектором `BodyState::wound_origins` и при любом
          рассинхроне размера с `health.wounds` сбрасывается ЦЕЛИКОМ (`clear()`).
          Реальный сценарий интеграции: у жителя открытая глубокая резаная рана со
          снимком; медик ампутирует палец (`medical_system.cpp:486` делает
          `health.wounds.push_back`), размеры расходятся; следующий `heal` очищает
          снимки всех ран и судит о шраме по уже эродированной геометрии — глубокая
          рана закрывается без шрама. То же при загрузке сейва (`main.cpp:7540`
          resize wounds) и любом прямом push из combat. D-004 предлагал поле в Wound
          (contract_request) или общий `close_wound()`. Как минимум: не сбрасывать
          все снимки, а сопоставлять их с ранами по стабильному ключу
          (`created_tick`+`part`) или заставить medical добавлять раны через API
          BodyState; добавить тест «внешний push раны (ампутация) → heal сохраняет
          шрам от другой глубокой раны».

[major] tasks/evidence/M43-BODY-01.worktree.bench.log — не доказывает бюджет 1.0 мс:
          вывод содержит только «All tests passed (8503 assertions in 1 test case)»,
          без p95 и без конфигурации сборки; build-лог линкует `libCatch2d.a` /
          `libCatch2Maind.a` (признак Debug), где в тесте действует порог 20 мс
          (`test_body.cpp:484-486`). Добавить в тест/бенч печать p95 и конфигурации
          и снять evidence из release-сборки (`-DNDEBUG`), где реально проверяется
          `< 1.0 мс`.

[minor] src/entities/body/health_system.cpp:462-463 — `heal(BodyState&)` на каждый
          вызов создаёт `std::vector<WoundOrigin> compacted` и резервирует память;
          комментарий на :477 «Аллокаций нет» стал неверным. Либо компактизировать
          на месте (как wounds), либо переписать комментарий и не звать heal из
          горячего тика без нужды.

[minor] src/entities/body/health_system.cpp:117 vs src/entities/medical/medical_system.hpp:242 —
          `min_bleeding` теперь два независимых кноба с одинаковым дефолтом 1e-4.
          Если медицина настроит свой порог иначе, heal будет закрывать/откладывать
          раны не по правилу medical; зафиксировать общий дефолт/комментарий о
          синхронизации или передавать порог.

[minor] src/entities/body/health_system.cpp:352-355 — при дыре в снимках (внешний
          push в середину/несколько ран) `resize(wound_index)` + `push_back` кладёт
          origin в конец, а не по `wound_index`; сейчас спасает только то, что
          apply_damage всегда добавляет в конец. Заменить на resize до
          wounds_after и запись по индексу, чтобы не зависеть от этого инварианта.

[minor] src/entities/body/health_system.hpp:35 — незакрытая скобка в комментарии
          («(bleeding не выше min_bleeding)»); tasks/evidence/* названы `.worktree.`
          вместо `.3d8cf55.`, а в `tasks/M43/body_scars.yaml` нет полей `evidence`/
          `state` — помечает evidence как снятый с незакоммиченной работы, хотя он
          включён в коммит.

зона: ok — src/entities/body/**, tests/entities/body/** и tasks/evidence/**;
      include/contracts/entities.hpp не тронут.
тесты: новые сценарии хорошие; не хватает (1) внешний push/ампутация → heal
      сохраняет шрам, (2) merge в слот max_wounds после эрозии сохраняет origin,
      (3) release-бенч с печатью p95, (4) save/load round-trip (follow-up).
риски: sidecar-снимки ломаются при любом внешнем изменении списка ран — ровно
      на стыке с medical/integration, для которого фича и делалась; два разных
      порога min_bleeding разъедутся при настройке; heal(BodyState) аллоцирует.
```

## design

```text
[blocker] Сценарий: боец получает две глубокие раны в одну руку (или глубокую рану
  + перелом той же руки). Сумма severity упирается в 1.0, эффективность руки = 0,
  Grip/функции теряются навсегда: протезов и реабилитации нет, лечения шрама нет.
  При 1000 жителях и случайных стычках это фабрика необратимых калек. D-004 уже
  принял решение против этого («полная потеря функции части — только ампутация/
  некроз, не сумма шрамов»), но код и тест `efficiency can reach zero` его
  воспроизводят. Альтернатива: зажать штраф шрамов выше порога потери функции
  (эффективность живой части от шрамов >= kScarFunctionLostEfficiency), а полную
  потерю функции оставить только отделению/некрозу; переписать тест на две раны
  одной руки.

[major] Интеграция в main/save остаётся follow-up по D-004 — для этой задачи
  приемлемо как решение (зона `src/entities/body/**` не даёт тронуть main/medical,
  а D-004 явно отложил подключение heal к medical, сохранение и видимость шрамов
  в UI в отдельную задачу). Но в `tasks/` follow-up-задачи под шрамы ещё нет, а
  без неё механизм остаётся мёртвым кодом: игрок не увидит ни шрама, ни штрафа.
  Это не блокер диффа, если оркестратор заводит follow-up задачу сейчас.

[minor] Снимок геометрии как sidecar в BodyState — не то, что выбрал D-004
  (поле в Wound или общий close_wound). Для интеграции это плохой контракт:
  медицинский тик, ампутации и загрузка сейва работают с `Health`, а не с
  `BodyState`, и будут молча обнулять снимки. Предпочтительнее запросить
  контрактное поле/close_wound сейчас, чем тащить хрупкий параллельный вектор
  в save-формат и medical.

нужность: средняя — SPEC §12.4 требует шрамы, но польза для игрока появится
  только после follow-up интеграции (heal из medical, сейв, статус).
игровой цикл: усиливает шаг «защити» (цена боя — постоянный дебафф) и «добудь»
  (нужна медицина); пока дублирует медицинское заживление, т.к. heal не вызван.
баланс: перекос в необратимость не устранён (см. design blocker); нет
  альтернативы «жить со шрамом» и контрмеры.
фан: решения «перевязать сейчас или рискнуть инфекцией» станут значимее, когда
  шрам будет виден и влиять на работу; сейчас решений в минуту не добавляет.
упростить: до первого потребителя достаточно Scar + heal(BodyState) со снимком +
  part_efficiency; перегрузки function_efficiency/function_count/part_destroyed
  со шрамами можно не расширять дальше.
выбросить: sidecar-вектор снимков в пользу контрактного поля в Wound или
  общего close_wound(), если архитектор согласует; саму механику не выбрасывать.
```

## verdict

`needs work`

## actions

1. Исправить баланс по D-004 в `src/entities/body/body_factory.cpp`: зажать штраф шрамов так, чтобы `part_efficiency` живой неотделённой части не опускалась ниже `kScarFunctionLostEfficiency` (полная потеря функции — только `part_detached`/`part_destroyed`/некроз), и переписать `tests/entities/body/test_scars.cpp:237-272` на тест «две глубокие раны одной руки не отнимают Grip/функцию».
2. Убрать хрупкий сброс снимков: завести `contract_request` архитектору на поле origin в `Wound` или общий `close_wound()` (как в D-004), либо сопоставлять `wound_origins` с ранами по ключу `created_tick`+`part` без `clear()` всего вектора; добавить тест `scar: external wound push (amputate) does not drop other wound's origin` и убрать аллокацию `compacted` в `heal(BodyState&)`.
3. Снять доказательный release-бенч: печатать p95 и конфигурацию в перф-тесте/бенче и приложить лог с `rc: 0` из `-DNDEBUG`-сборки (порог 1.0 мс, `docs/PERFORMANCE.md` §2); параллельно завести follow-up-задачу на интеграцию шрамов (вызов `heal` из medical-тика, `wound_origins`/`scars` в save, вывод штрафа в статус).

## evidence

- `tasks/evidence/M43-BODY-01.worktree.build.log` — `rc: 0`, чистая пересборка `entities_body` и `entities_body_tests`, но в логе `libCatch2d.a`/`libCatch2Maind.a` (признак Debug).
- `tasks/evidence/M43-BODY-01.worktree.test.log` — `rc: 0`, `entities_body` passed (21.17 s).
- `tasks/evidence/M43-BODY-01.worktree.bench.log` — `rc: 0`, фильтр `*10k*`, 8503 assertions, но без p95 и без типа сборки.
- `git show --stat 3d8cf55` — 9 файлов: 4 в `src/entities/body/**`, 2 в `tests/entities/body/**`, 3 evidence; контракты не тронуты.
- `src/entities/body/health_system.cpp:333-368, 450-525` — снимок/erase/fallback; `:527-557` — порог тромбоза.
- `src/entities/body/body_factory.cpp:226-353` — `scar_penalty`, `part_efficiency`, `part_destroyed` и сохраняющийся кап до 0.
- `tests/entities/body/test_body.cpp:424-504`, `tests/entities/body/test_scars.cpp:390-520` — перф 10k и новые тесты.
- `docs/design/DECISIONS.md:62-70` — D-004: фиксация на момент ранения, владение температурой, сейв/видимость follow-up, полная потеря функции только ампутация/некроз; `:72-89` — D-005: D-001–D-004 обязательны для повторного ревью.
- `src/entities/medical/medical_system.cpp:486` — внешний `health.wounds.push_back` (ампутация), ломающий индекс-в-индекс снимков; `src/main.cpp:7540` — resize ран при загрузке сейва.
