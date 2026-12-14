#pragma once

// ---------------------------------------------------------------------------
// src/sim/family/family.hpp — семьи: пары, брак, дети и смерть родителя
// (M5-FAMILY-01).
//
// Зона: src/sim/family/** (AGENTS.md §2). Контракты не меняются:
//   * include/contracts/core.hpp  — EntityId/Tick/Rng (время и детерминизм);
//   * include/contracts/sim.hpp   — Mood (горе семьи).
// Мнение о другом жителе — источник истины графа отношений M5-REL-01/02
// (src/sim/relations/relationship_graph.hpp, внутренний API модуля sim:
// «этот заголовок — внутренний API модуля sim для социальных подсистем»).
// Навыки ребёнка — SkillSystem из src/sim/skills/skills.hpp (M5-SKILLS-01):
// своя копия таксономии 38 навыков не дублируется.
//
// Модель (docs/SPEC.md §4.1, §4.3, §6):
//   * ПАРА образуется только при ВЗАИМНОМ мнении >= tuning.pair_opinion.
//     Односторонняя симпатия, мнение ниже порога и уже занятые жители пару не
//     создают. form_pairs() — детерминированный жадный проход: жители
//     сортируются по сырому EntityId, для каждого свободного выбирается
//     взаимный кандидат с максимальным min(opinion(a,b), opinion(b,a)); при
//     равенстве — меньший сырой id. Повторный вызов не дублирует браки и не
//     разбивает существующие.
//   * БРАК — запись Marriage (пара нормализована: a — меньший сырой id).
//     Пол в v0.1 не моделируется: ребёнка вынашивает партнёр `a` (меньший
//     сырой id). Это правило стабильно и не зависит от порядка вызовов.
//   * БЕРЕМЕННОСТЬ РЕДКАЯ: один бросок Rng на пару за игровой день,
//     вероятность tuning.daily_pregnancy_chance (по умолчанию 1/200 ≈ 0.5%).
//     Порог 0 — зачатий нет (Rng не тратится), 1 — зачатие у каждой пары без
//     беременности. После tuning.gestation_days (по умолчанию 252 дня = 9
//     игровых месяцев) рождается ребёнок через FamilyChildSpawner: система не
//     создаёт ECS-сущности сама, id новорождённого выдаёт вызывающая сторона.
//   * РЕБЁНОК {age_days, growth, skills, adult}: возраст в игровых днях,
//     growth — доля взрослости 0..1 (age_days / tuning.child_growth_days),
//     навыки растут на tuning.child_xp_per_day в фокусном навыке до взросления
//     (tuning.adult_age_days, по умолчанию 16 игровых лет = 5376 дней).
//     Фокусный навык выбирается детерминированно из сырого id ребёнка.
//     M32-FAM-04: при достижении adult_age_days ребёнок один раз помечается
//     adult и перестаёт расти (age_days/growth/skills замораживаются), но
//     остаётся записью семьи как история. is_child() для взрослого — false,
//     поэтому form_pairs()/add_marriage() его допускают: второе поколение
//     вступает в пары.
//   * ЛИМИТ ДЕТЕЙ (M32-FAM-04): tuning.max_children ограничивает число записей
//     детей (включая взрослых). На лимите новые зачатия не регистрируются, а
//     начатая беременность на дне родов завершается без spawner/ребёнка. Иначе
//     население второго поколения росло бы бесконтрольно.
//   * СМЕРТЬ РОДИТЕЛЯ: on_death() распускает брак, помечает детей
//     mother_dead/father_dead и возвращает FamilyDeath с готовыми дельтами
//     настроения/стресса. Mood система не пишет: вызывающая сторона применяет
//     дельты через apply_family_grief() (Mood принадлежит контракту sim).
//   * СЕЙВ/ЗАГРУЗКА (M31-FAM-03): restore_marriage()/restore_child()
//     регистрируют записи без пересчёта прожитых дней, возраста, фокуса и
//     навыков; set_marriage_state() правит состояние существующего брака,
//     не создавая второго. adult и growth ребёнка — производные от age_days,
//     сохранённый adult-флаг не является источником истины (M33-FAM-05).
//     Валидация восстановления не слабее регистрации,
//     поэтому битый сейв не создаёт дубликатов, пар с собой и беременностей
//     без носителя.
//
// Детерминизм и отсутствие глобального состояния:
//   * всё состояние — поля FamilySystem; свободные функции чистые;
//   * нет std::unordered_map/std::hash в горячем пути: итерация всегда по
//     векторам в порядке добавления, пары — по возрастанию сырого EntityId;
//   * единственный источник случайности — переданный Rng; порядок бросков
//     фиксирован (пары в порядке marriages(), один бросок на небеременную
//     пару). При одинаковом seed и одинаковой истории результат повторяем.
//
// Бюджет (docs/PERFORMANCE.md §2): tick_day() для 1000 пар + 1000 детей не
// аллоцирует (без events) и укладывается в < 1 мс Debug (tests/sim/family
// test_perf.cpp). Векторы не имеют жёсткого потолка: 1000 — мягкий предел
// населения (docs/SPEC.md §4.3).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/sim.hpp"
#include "relationship_graph.hpp"
#include "skills.hpp"

namespace nd {

// Игровой год: 28 дней x 12 месяцев (docs/SPEC.md §3, Clock в core.hpp).
inline constexpr std::uint32_t kFamilyDaysPerYear = 28 * 12; // 336

// Порог взаимного мнения для пары. Выше порога дружбы relations (+25):
// семья — более сильная связь, чем приятельство (docs/SPEC.md §6.5).
inline constexpr int kFamilyPairOpinion = 50;

// Зачатие: вероятность на пару за игровой день. 1/200 даёт примерно одного
// ребёнка на пару за 1,5 игровых года с учётом беременности; мгновенного
// демографического взрыва нет.
inline constexpr float kFamilyDailyPregnancyChance = 1.0f / 200.0f;

// Беременность: 9 игровых месяцев по 28 дней.
inline constexpr std::uint32_t kFamilyGestationDays = 9 * 28; // 252

// Взросление: 16 игровых лет. До этого возраста ребёнок растёт и учится,
// после — growth == 1, adult == true и запись остаётся историей семьи
// (не удаляется).
inline constexpr std::uint32_t kFamilyAdultAgeDays = 16 * kFamilyDaysPerYear; // 5376

// Лимит записей детей (включая взрослых): мягкий потолок второго поколения.
// 512 при цели населения 1000 (docs/SPEC.md §4.3) оставляет место родителям.
inline constexpr std::uint32_t kFamilyMaxChildren = 512;

// Опыт фокусного навыка за игровой день роста.
inline constexpr std::uint32_t kFamilyChildXpPerDay = 2;

// Горе семьи (docs/SPEC.md §6.3: «убил друга» -40). Дельты возвращаются
// вызывающей стороне и применяются к Mood через apply_family_grief().
inline constexpr std::int16_t kFamilySpouseDeathMood = -40;
inline constexpr std::int16_t kFamilySpouseDeathStress = 35;
inline constexpr std::int16_t kFamilyParentDeathMood = -30;
inline constexpr std::int16_t kFamilyParentDeathStress = 25;

// Настройки семьи. Все значения санитизируются в конструкторе/set_tuning():
// пара не может выйти за -100..100, вероятность — за 0..1 (NaN -> 0),
// длительности — минимум 1 день. max_children беззнаковый (отрицательным не
// бывает), 0 — допустимое «детей больше не будет».
struct FamilyTuning {
  int pair_opinion = kFamilyPairOpinion;
  float daily_pregnancy_chance = kFamilyDailyPregnancyChance;
  std::uint32_t gestation_days = kFamilyGestationDays;
  std::uint32_t adult_age_days = kFamilyAdultAgeDays;
  // Возраст, к которому growth достигает 1. По умолчанию совпадает с
  // взрослением; отдельное поле нужно балансу/тестам.
  std::uint32_t child_growth_days = kFamilyAdultAgeDays;
  std::uint32_t child_xp_per_day = kFamilyChildXpPerDay;
  // Потолок числа записей детей (M32-FAM-04). Достигнут — зачатия не
  // регистрируются, начатые беременности на дне родов завершаются без ребёнка.
  std::uint32_t max_children = kFamilyMaxChildren;
};

// Один брак. Пара нормализована: raw(a) < raw(b). `days_married` растёт на
// 1 за каждый tick_day(). `expectant` — кто вынашивает (в v0.1 это `a`),
// kNoEntity — беременности нет; `pregnancy_days` — сколько дней она длится.
// `married_tick` — базовый тик заключения брака (для save/UI/логов).
struct Marriage {
  EntityId a = kNoEntity;
  EntityId b = kNoEntity;
  Tick married_tick = 0;
  std::uint32_t days_married = 0;
  EntityId expectant = kNoEntity;
  std::uint32_t pregnancy_days = 0;

  bool pregnant() const noexcept {
    return expectant != kNoEntity;
  }

  EntityId other(EntityId member) const noexcept {
    return member == a ? b : a;
  }
};

// Ребёнок семьи. `age_days` — игровые дни с рождения; `growth` — 0..1,
// вычисляется из возраста и tuning.child_growth_days; `skills` — растущие
// навыки (M5-SKILLS-01); `focus` — навык, который ребёнок осваивает.
// `adult` (M32-FAM-04) — ребёнок достиг adult_age_days: is_child() для него
// false, tick_day() больше не трогает age_days/growth/skills, но запись
// остаётся историей семьи и допускается в пары. Поле всегда производно от
// age_days и tuning.adult_age_days (add_child/restore_child/tick_day), сейв
// его не навязывает (M33-FAM-05). `mother_dead`/`father_dead`
// ставятся on_death() и переживают смерть родителя: ребёнок остаётся в семье
// как история (adult это не отменяет).
struct Child {
  EntityId id = kNoEntity;
  EntityId mother = kNoEntity;
  EntityId father = kNoEntity;
  std::uint32_t age_days = 0;
  float growth = 0.0f;
  bool adult = false;
  bool mother_dead = false;
  bool father_dead = false;
  Skill focus = Skill::Cooking;
  SkillSystem skills;
};

// События дня/формирования пар. Наполняются только если вызывающая сторона
// передала std::vector<FamilyEvent>*; порядок детерминирован. Нужны UI,
// сейвам и тестам, поэтому id участников лежат прямо в событии.
enum class FamilyEventKind : std::uint8_t {
  PairFormed = 0, // a, b: образована пара и заключён брак
  Pregnancy = 1,  // a, b: зачатие, вынашивает a
  Birth = 2,      // a, b: родился child
  Adulthood = 3,  // child: ребёнок достиг adult_age_days
  Count = 4,
};

struct FamilyEvent {
  FamilyEventKind kind = FamilyEventKind::PairFormed;
  EntityId a = kNoEntity;
  EntityId b = kNoEntity;
  EntityId child = kNoEntity;
  Tick tick = 0;
  std::uint32_t age_days = 0; // для Adulthood — возраст ребёнка
};

// Итог одного игрового дня. Счётчики, а не флаги: тестам и UI нужен масштаб.
// `children` считает только несовершеннолетних записей, которым день добавил
// возраст (adult-записи уже не растут и не входят в счётчик).
struct FamilyDayResult {
  std::uint32_t children = 0;    // несовершеннолетних детей обработано (возраст +1)
  std::uint32_t adults = 0;      // достигли взросления именно в этот день
  std::uint32_t conceptions = 0; // новых беременностей
  std::uint32_t births = 0;      // родов, для которых spawner выдал валидный id
};

// Последствия смерти жителя. `spouse_mood_delta`/`spouse_stress_delta`
// применяются к Mood пережившего партнёра, `child_*` — к каждому ребёнку,
// потерявшему родителя. Нули означают «никого не затронуло».
struct FamilyDeath {
  EntityId dead = kNoEntity;
  bool had_spouse = false;
  EntityId spouse = kNoEntity;
  std::uint32_t orphaned_children = 0;
  std::int16_t spouse_mood_delta = 0;
  std::int16_t spouse_stress_delta = 0;
  std::int16_t child_mood_delta = 0;
  std::int16_t child_stress_delta = 0;
};

// Вызывающая сторона создаёт ECS-сущность ребёнка и возвращает её id;
// kNoEntity — роды не регистрируются (нет сущности). Система не владеет ECS.
using FamilyChildSpawnFn = EntityId (*)(void* user, EntityId mother, EntityId father);

struct FamilyChildSpawner {
  FamilyChildSpawnFn fn = nullptr;
  void* user = nullptr;

  bool valid() const noexcept {
    return fn != nullptr;
  }
};

// Доля взрослости ребёнка: 0 при рождении, 1 при age_days >= growth_days.
// growth_days == 0 трактуется как 1 (защита от деления на ноль).
float family_growth_for_age(std::uint32_t age_days, std::uint32_t growth_days) noexcept;

// Применяет горе к Mood: mood зажимается в -100..100, stress — в 0..100.
// Дельты — знаковые; функция чистая и не аллоцирует.
void apply_family_grief(Mood& mood, std::int16_t mood_delta, std::int16_t stress_delta) noexcept;

// Состояние семей колонии. Значимый value-type: копируется/перемещается,
// глобального состояния не имеет. Все мутирующие методы детерминированы.
class FamilySystem {
public:
  FamilySystem() = default;
  explicit FamilySystem(FamilyTuning tuning) noexcept;

  const FamilyTuning& tuning() const noexcept {
    return tuning_;
  }
  // Настройки санитизируются (см. FamilyTuning).
  void set_tuning(FamilyTuning tuning) noexcept;

  // --- регистрация -------------------------------------------------------
  // Регистрирует брак. false: kNoEntity, a == b, кто-то уже в браке или
  // является ребёнком семьи. Пара нормализуется по сырому EntityId.
  bool add_marriage(EntityId a, EntityId b, Tick tick);

  // Регистрирует ребёнка (роды, загрузка сейва, тесты). false: kNoEntity или
  // такой ребёнок уже есть (запись любого возраста, включая adult). Родители
  // могут быть kNoEntity (неизвестны). adult выводится из age_days и
  // tuning.adult_age_days: зарегистрированный сразу взрослым ребёнок не растёт
  // и не эмитит Adulthood. Возвращаемый указатель валиден до следующей мутации
  // children().
  Child* add_child(EntityId id, EntityId mother, EntityId father, std::uint32_t age_days = 0);

  // --- восстановление из сейва (M31-FAM-03) ------------------------------
  // Регистрирует брак из сохранения, не пересчитывая прожитые дни и
  // беременность: married_tick, days_married, expectant и pregnancy_days
  // переносятся как есть. Валидация та же, что у add_marriage (kNoEntity,
  // a == b, занятый партнёр, ребёнок семьи), плюс согласованность
  // беременности: expectant — участник пары или kNoEntity, а при kNoEntity
  // pregnancy_days обязан быть 0. Пара нормализуется по сырому EntityId так
  // же, как в add_marriage. false — ничего не добавлено.
  bool restore_marriage(const Marriage& marriage);

  // Обновляет состояние уже существующего брака пары {a, b} (порядок
  // аргументов не важен, новой записи не появляется). false: брака нет,
  // expectant не участник пары и не kNoEntity, либо при expectant == kNoEntity
  // pregnancy_days != 0. Дни и тик перезаписываются ровно переданными
  // значениями — это восстановление, а не игровой день.
  bool set_marriage_state(EntityId a, EntityId b, std::uint32_t days_married, Tick married_tick,
                          EntityId expectant, std::uint32_t pregnancy_days);

  // Регистрирует ребёнка из сохранения: mother/father, флаги смерти
  // родителей, age_days, focus и skills переносятся как есть. growth и adult
  // не берутся из сейва, а выводятся из age_days (M33-FAM-05): сейв не может
  // сделать несовершеннолетнего взрослым и не может «не заметить» повзрослевшего
  // ребёнка без взросления (старые файлы без поля adult читаются корректно).
  // Индексы child_ids_/adult_ids_ обновляются синхронно, поэтому is_child() и
  // дедупликация согласованы с вычисленным adult.
  // false: kNoEntity или такой ребёнок уже есть (как add_child).
  // Возвращаемый указатель валиден до следующей мутации children().
  Child* restore_child(const Child& child);

  // --- отношения ---------------------------------------------------------
  // Формирует пары среди `residents` по графу отношений (см. шапку файла).
  // `residents` может быть в любом порядке и содержать дубликаты: порядок
  // нормализуется сортировкой. Несовершеннолетние дети (is_child()) и уже
  // женатые исключаются; взрослые дети — полноправные кандидаты. Возвращает
  // число новых браков; события (PairFormed) складываются в `events`.
  std::size_t form_pairs(const RelationshipGraph& graph, const std::vector<EntityId>& residents,
                         Tick tick, std::vector<FamilyEvent>* events = nullptr);

  // --- игровой день ------------------------------------------------------
  // Один день: 1) дети взрослеют/растут/учатся; 2) пары празднуют день
  // свадьбы, вынашивают или бросают Rng на зачатие. Порядок фиксирован:
  // сначала дети, потом пары, поэтому новорождённый получает age_days == 0.
  // Ребёнок, достигший tuning.adult_age_days, ровно один раз получает
  // Adulthood и adult=true; дальше его age_days/growth/skills не меняются.
  // Для родов нужен spawner; без него роды не регистрируются (беременность
  // завершается и обнуляется). При достигнутом лимите tuning.max_children
  // зачатия не регистрируются (бросок Rng при этом сохраняется, чтобы не
  // сдвигать поток), а беременность на дне родов завершается без spawner и
  // ребёнка. `events` очищается и наполняется событиями.
  FamilyDayResult tick_day(Rng& rng, const FamilyChildSpawner& spawner, Tick tick,
                           std::vector<FamilyEvent>* events = nullptr);

  // --- смерть ------------------------------------------------------------
  // Распускает брак умершего, помечает осиротевших детей и возвращает дельты
  // горя. Запись умершего ребёнка удаляется из children(). Повторный вызов
  // для того же id безопасен: брака уже нет, флаги уже стоят.
  FamilyDeath on_death(EntityId dead);

  // --- чтение ------------------------------------------------------------
  const std::vector<Marriage>& marriages() const noexcept {
    return marriages_;
  }
  const std::vector<Child>& children() const noexcept {
    return children_;
  }
  std::size_t married_count() const noexcept {
    return marriages_.size();
  }
  std::size_t child_count() const noexcept {
    return children_.size();
  }

  // Брак, в котором состоит житель, или nullptr. Линейный поиск: браки
  // меняются редко, а горячий путь tick_day() обходится без поиска.
  const Marriage* find_marriage(EntityId member) const noexcept;
  bool is_married(EntityId member) const noexcept;
  // true только для несовершеннолетней записи ребёнка. adult == true даёт
  // false (M32-FAM-04): такой житель может жениться и образовывать пару.
  bool is_child(EntityId id) const noexcept;

  // Запись ребёнка или nullptr; находит и взрослых (adult) — они остаются
  // историей семьи. Указатель валиден до следующей мутации.
  const Child* find_child(EntityId id) const noexcept;

  // Осиротевшие дети (потерян хотя бы один родитель), история семьи.
  std::size_t orphan_count() const noexcept;

  void clear() noexcept;

  // Оценка owned-памяти (ёмкости векторов), байты. Для тестов масштаба.
  std::size_t memory_bytes() const noexcept;

private:
  FamilyTuning tuning_{};
  std::vector<Marriage> marriages_;
  std::vector<Child> children_;
  // Индексы членства (M31-FAM-03, M32-FAM-04): is_married()/is_child()
  // вызываются и на холодном restore-пути, где линейный скан 1000 записей
  // Child (~0.5 КБ каждая) в Debug стоил бы миллисекунды. Идентификаторы
  // хранятся отсортированными по сырому id: бинарный поиск O(log n), вставка —
  // memmove холодного пути. married_members_ — по два id на брак; child_ids_ —
  // по одному на любую запись ребёнка (включая adult, чтобы find_child и
  // дедупликация видели историю); adult_ids_ — разреженное подмножество уже
  // выросших, поэтому restore несовершеннолетнего не платит за второй индекс,
  // а is_child() = «есть запись и нет в adult_ids_». Обновляются синхронно во
  // всех мутациях: add/restore/on_death/clear, а взросление в tick_day
  // добавляет id в adult_ids_. Порядок marriages_/children_ не меняется
  // (детерминизм tick_day/on_death сохраняется).
  std::vector<EntityId> married_members_;
  std::vector<EntityId> child_ids_;
  std::vector<EntityId> adult_ids_;
};

// Сырое значение EntityId (generation-биты EnTT входят в число; сравнение и
// сортировка идут по стабильному uint32, а не по структуре handle).
inline constexpr std::uint32_t family_raw_id(EntityId id) noexcept {
  return static_cast<std::uint32_t>(id);
}

} // namespace nd
