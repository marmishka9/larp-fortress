#pragma once

// ---------------------------------------------------------------------------
// src/sim/animals/animals.hpp — животные: приручение, голод и охрана
// (M31-ANIMALS-01).
//
// Зона: src/sim/animals/** (AGENTS.md §2). Контракты не меняются: модуль
// использует только EntityId/Vec3i из include/contracts/core.hpp. Контракт
// include/contracts/entities.hpp (Rng/Tick/Mood/Health) прочитан для сверки
// типов, но собственный Animal — это плоская запись зоны sim, а не ECS-
// компонент entities: так система остаётся независимой от ECS-адаптера.
//
// Модель:
//   * Animal — одна запись животного. health01/hunger01/tameness01/pasture01 —
//     доли 0..1. hunger01 растёт от голода и падает от кормления и выпаса
//     (выпас применяется в tick_day), tameness01 растёт
//     только от кормления; `tame` ставится один раз при достижении
//     AnimalParams::tame_threshold и больше не снимается. `guarding` — флаг
//     активной охраны (домашняя собака).
//   * AnimalSystem хранит вектор животных и не имеет глобального состояния.
//     add/remove/find — регистрация и поиск; feed — насыщение и приручение;
//     tick_day — голод, потеря здоровья, удаление погибших, спад кулдауна
//     разведения и продукция (молоко коз / яйца кур); breed — потомок пары
//     домашних животных одного вида; guard_alert — ближайший хищник в радиусе
//     охраны.
//   * Продукция (M33-ANIMALS-04, M47-ANIMALS-01): за один полный игровой
//     день коза даёт единицу молока, курица — единицу яйца; собаки и волки не
//     дают ничего. Производящее животное должно быть приручённым и кормлённым
//     в эти сутки (tame && fed_today), сытым (hunger01 < 0.8) и здоровым
//     (health01 > 0.3), а также покрытым пастухами (covered, D-013). feed()
//     выставляет fed_today, tick_day сбрасывает его после выдачи продукции у
//     каждого животного. 1 корм = 1 продукт (стадо food-neutral); без
//     кормления продукции 0. Дробный день единиц не даёт (units = floor(days)).
//   * Покрытие пастухами и корм стада (M47-ANIMALS-01, D-012/D-013):
//     coverage(herders, animals_per_herder = 8) детерминированно (первые по
//     сырому EntityId) покрывает min(livestock, herders * 8) голов скота
//     (собаки не входят в livestock); пасутся, размножаются и дают продукцию
//     только покрытые; непокрытый скот ест 0.5/голову/сутки при hunger_per_day
//     0.25 и не даёт молока/яиц. herd_feed_units_per_day() — оценка
//     ceil(Σ max(0, hunger_per_day - graze_hunger_per_day * pasture01) /
//     feed_hunger_reduction) по текущему стаду и параметрам.
//   * Выпас и загон (M41-ANIMALS-05, переработано в M44-ANIMALS-06): выпас —
//     это ДНЕВНАЯ ставка, а не мгновенное вычитание за каждый вызов.
//     graze(id, p) и graze_all(p) только УСТАНАВЛИВАЮТ доступное пастбище
//     (Animal::pasture01, доля 0..1) и ничего не меняют в голоде; сама
//     редукция применяется один раз за игровой день внутри tick_day как
//     graze_hunger_per_day * pasture01. Пасти можно только скот
//     (role == Livestock и вид Goat/Chicken); собаки, волки и не-скот
//     возвращают false и сохраняют pasture01 == 0.
//     AnimalParams::graze_hunger_per_day санитизируется до >= hunger_per_day:
//     полное пастбище (pasture01 == 1) как минимум покрывает дневной голод,
//     поэтому скот на полном пастбище живёт без корма, а без пастбища голодает.
//     AnimalPen (min/max включительно, перевёрнутые границы — пустой загон)
//     ограничивает пастбище: вызовы с загоном назначают его скоту внутри, а
//     скоту вне границ ОТЗЫВАЮТ pasture01 в 0 (rev M44-ANIMALS-06-review),
//     чтобы вынесенное из загона животное не продолжало пастись в tick_day.
//     graze_all — O(n)-проход без аллокаций: путь для бюджета «1000 животных
//     < 2 мс»; graze(id) — точечный вызов.
//     pasture01 транзиентный: в sidecar/сейв v10 он не входит (main.cpp
//     пересчитывает пастбище до tick_day), «держится между днями» только
//     внутри сессии.
//   * Детерминизм: случайности нет, Rng не нужен. Порядок обхода — порядок
//     добавления (вектор), при равной дистанции guard_alert выбирает меньший
//     сырой EntityId. Никаких хеш-таблиц и адресов памяти.
//   * Бюджет (docs/PERFORMANCE.md §2, «растения и животные»): tick_day для
//     1000 животных не аллоцирует и укладывается в < 2 мс Debug
//     (tests/sim/animals/test_animals.cpp). Вектор не имеет жёсткого потолка;
//     500 животных — оценка памяти из docs/PERFORMANCE.md §4.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// Вид животного. Значения стабильны, только дописывать перед Count.
enum class AnimalKind : std::uint8_t {
  Goat = 0,
  Chicken = 1,
  Dog = 2,
  Wolf = 3,
  Count = 4,
};

// Роль в хозяйстве: скот, охранник двора или дикий зверь.
enum class AnimalRole : std::uint8_t {
  Livestock = 0,
  Guard = 1,
  Wild = 2,
};

// Настройки животноводства. Все поля неотрицательные и санитизируются в
// AnimalSystem::set_params: NaN/отрицательные доли становятся 0 (см.
// исключение для tame_threshold ниже). Радиус охраны — в ТАЙЛАХ, евклидово
// расстояние по Vec3i.
struct AnimalParams {
  float hunger_per_day = 0.5f; // +доля голода за игровой день
  // Сколько долей голода снимает ПОЛНОЕ пастбище (pasture01 == 1) за игровой
  // день (M44-ANIMALS-06). Санитизация: отрицательное/NaN → 0, затем
  // поднимается до hunger_per_day, чтобы полное пастбище никогда не было
  // слабее дневного голода (иначе «сытый на пастбище» скот голодал бы).
  // Значение применяется один раз за день в tick_day, а не в graze.
  float graze_hunger_per_day = 0.6f;
  float health_loss_hungry = 0.25f; // -доля здоровья за день полного голода
  float feed_tameness_gain = 0.25f; // +доля приручения за единицу корма
  // -доля голода за единицу корма: feed снижает hunger01 на amount * это.
  float feed_hunger_reduction = 0.5f;
  // Порог, после которого tame = true. Санитизация (M32-ANIMALS-03):
  //   * NaN или <= 0 — порог сбрасывается в kDefaultTameThreshold (0.5),
  //     иначе 0/NaN делали бы всех животных ручными сразу;
  //   * 0 < value < kMinTameThreshold — поднимается до kMinTameThreshold;
  //   * > 1 — зажимается в 1.0.
  float tame_threshold = 1.0f;
  float guard_radius = 12.0f; // радиус охраны, тайлы
  // Разведение (M33-ANIMALS-04). Пара домашних животных одного вида даёт
  // потомка, если оба сыты (hunger01 <= breed_hunger_max) и их кулдаун
  // (Animal::breed_cooldown_days) равен нулю. После успешного breed оба
  // родителя получают кулдаун breed_cooldown_days, который спадает в tick_day.
  float breed_cooldown_days = 3.0f;
  float breed_hunger_max = 0.5f; // максимальный hunger01 родителя
  // Потолок стада. 0 — разведение запрещено. По умолчанию 500: оценка памяти
  // из docs/PERFORMANCE.md §4 («животные: 500 × 2 КБ»).
  std::uint32_t max_animals = 500;
};

// Одна запись животного. Поля расположены в порядке задачи: id/kind/role
// первыми, затем изменяемое состояние и позиция.
struct Animal {
  EntityId id = kNoEntity;
  AnimalKind kind = AnimalKind::Goat;
  AnimalRole role = AnimalRole::Livestock;
  float health01 = 1.0f;
  float hunger01 = 0.0f;
  // Доступное пастбище, доля 0..1 (M44-ANIMALS-06). 0 — выпаса нет. Поле
  // задаётся graze()/graze_all() и зажимается в 0..1; tick_day снимает
  // graze_hunger_per_day * pasture01 голода один раз за день. Держится между
  // днями внутри сессии, пока вызывающий не сбросит его (graze(id, 0) или
  // вызов с загоном вне границ) — это позволяет стаду пастись без ежедневного
  // пересчёта. В сейв/sidecar v10 поле не входит (транзиентное).
  float pasture01 = 0.0f;
  float tameness01 = 0.0f;
  // Остаток кулдауна разведения в игровых днях. > 0 — животное не участвует
  // в breed; tick_day уменьшает значение до нуля.
  float breed_cooldown_days = 0.0f;
  bool tame = false;
  bool guarding = false;
  // M47-ANIMALS-01: кормление в текущие игровые сутки. feed() выставляет
  // флаг, tick_day сбрасывает после выдачи продукции; транзиентный — в
  // sidecar/save не входит.
  bool fed_today = false;
  // Покрытие пастухами (D-013). Транзиентный флаг: выставляется coverage();
  // только покрытый скот пасётся, размножается и даёт молоко/яйца. У не-скота
  // всегда false; у скота по умолчанию true (животное, добавленное до первого
  // coverage(), не теряет выпас/продукцию).
  bool covered = true;
  Vec3i pos{};
};

// Простой прямоугольный загон в тайловых координатах (M41-ANIMALS-05).
// Границы включительные: тайл на границе принадлежит загону. Перевёрнутые
// границы НЕ нормализуются: если min > max хотя бы по одной оси, загон пуст
// (empty() == true) и contains() всегда false — это дешевле и не скрывает
// ошибку конфигурации «молчаливым» разворотом. Вырожденный загон (min == max) —
// ровно один тайл.
struct AnimalPen {
  Vec3i min{};
  Vec3i max{};

  bool empty() const noexcept {
    return min.x > max.x || min.y > max.y || min.z > max.z;
  }

  bool contains(Vec3i pos) const noexcept {
    return !empty() && pos.x >= min.x && pos.x <= max.x && pos.y >= min.y && pos.y <= max.y &&
           pos.z >= min.z && pos.z <= max.z;
  }
};

// Свободная форма проверки границ (M41-ANIMALS-05): то же, что
// AnimalPen::contains, для читаемых вызовов в системах и тестах.
bool in_pen(Vec3i pos, const AnimalPen& pen) noexcept;

// Итог игрового дня. feed/breed меняют состояние сразу, поэтому tick_day
// возвращает только продукцию за прошедшие дни. `births` зарезервировано под
// детерминированное разведение внутри tick_day; текущая реализация разводит
// только явным breed(), поэтому поле остаётся нулевым.
struct AnimalDayResult {
  std::uint32_t milk = 0;
  std::uint32_t eggs = 0;
  std::uint32_t births = 0;

  friend bool operator==(const AnimalDayResult&, const AnimalDayResult&) = default;
};

// Полное голодное состояние: при hunger01 >= этого значения здоровье
// убывает на AnimalParams::health_loss_hungry за игровой день.
inline constexpr float kAnimalStarvingHunger01 = 1.0f;

// Минимальный допустимый порог приручения: tiny, но > 0, чтобы животное с
// нулевым tameness не считалось ручным «по ошибке конфигурации».
inline constexpr float kMinTameThreshold = 0.05f;

// Куда сбрасывается невалидный (NaN или <= 0) tame_threshold. Это безопасный
// дефолт, а не минимум: при tameness01 = 0 животное остаётся диким.
inline constexpr float kDefaultTameThreshold = 0.5f;

// Пороги продукции (M33-ANIMALS-04): животное даёт молоко/яйца только пока
// оно сытое (hunger01 < 0.8) и достаточно здоровое (health01 > 0.3).
inline constexpr float kAnimalProduceHunger01 = 0.8f;
inline constexpr float kAnimalProduceHealth01 = 0.3f;

// Начальная доля приручения у потомка, полученного через breed().
inline constexpr float kAnimalChildTameness01 = 0.2f;

// Сколько голов скота покрывает один пастух (D-013, кноб витрины
// herders_animals_per_worker_count = 8). Собаки в livestock не входят.
inline constexpr std::uint32_t kHerdAnimalsPerHerder = 8;

// Сырое значение EntityId: сравнение и tie-break идут по стабильному uint32.
inline constexpr std::uint32_t animal_raw_id(EntityId id) noexcept {
  return static_cast<std::uint32_t>(id);
}

// Состояние животных колонии. Значимый value-type, глобального состояния нет.
class AnimalSystem {
public:
  AnimalSystem() = default;
  explicit AnimalSystem(AnimalParams params) noexcept;

  const AnimalParams& params() const noexcept {
    return params_;
  }
  // Настройки санитизируются: отрицательные/NaN доли становятся 0;
  // feed_hunger_reduction — тоже >= 0; tame_threshold поднимается до
  // kMinTameThreshold, а NaN/<= 0 сбрасывается в kDefaultTameThreshold;
  // graze_hunger_per_day поднимается до hunger_per_day (M44-ANIMALS-06).
  void set_params(AnimalParams params) noexcept;

  // --- регистрация -------------------------------------------------------
  // false: kNoEntity, kind == AnimalKind::Count или такой id уже есть.
  // Доли health01/hunger01/tameness01/pasture01 зажимаются в 0..1 (pasture01
  // у не-скота обнуляется, чтобы собака/волк не «паслись» случайно); если
  // tameness01 уже достиг порога, tame выставляется сразу. Указатель из
  // find() валиден до следующей мутации animals().
  bool add(const Animal& animal);
  // false, если животного с таким id нет.
  bool remove(EntityId id);

  const Animal* find(EntityId id) const noexcept;
  Animal* find(EntityId id) noexcept;

  // --- кормление и приручение -------------------------------------------
  // amount > 0 — единицы корма. hunger01 -= amount * feed_hunger_reduction,
  // tameness01 += amount * feed_tameness_gain; оба зажимаются в 0..1, поэтому
  // насыщение не уходит ниже 0, а tameness не выше 1. При достижении
  // tame_threshold ставится tame = true (один раз, назад не снимается).
  // Успешное кормление выставляет Animal::fed_today = true (M47-ANIMALS-01).
  // false: нет животного или amount <= 0.
  bool feed(EntityId id, float amount);

  // --- выпас (M41-ANIMALS-05, семантика M44-ANIMALS-06) ------------------
  // Устанавливает доступное пастбище животного: pasture01 = clamp(p, 0, 1)
  // (NaN/отрицательное → 0, > 1 → 1). Голод НЕ меняется — выпас применяется
  // один раз за день в tick_day как graze_hunger_per_day * pasture01.
  // false: животного нет, это не скот (роль не Livestock либо вид Dog/Wolf;
  // пасти можно только Goat/Chicken) или скот не покрыт пастухами (D-013).
  // При false у не-скота/непокрытого скота pasture01 обнуляется (отзыв
  // пастбища). p == 0 допустим и сбрасывает пастбище (скот перестаёт пастись).
  bool graze(EntityId id, float pasture01);

  // То же, но животное должно находиться в загоне `pen` (границы
  // включительно). Животное вне загона не получает пастбища: false, а его
  // pasture01 ОБНУЛЯЕТСЯ (отзыв пастбища при отказе загона). Не-скот и
  // непокрытый скот — false и pasture01 == 0. Пустой (перевёрнутый) загон
  // отказывает и отзывает пастбище всем. Нет животного — false без изменений.
  bool graze(EntityId id, float pasture01, const AnimalPen& pen);

  // Устанавливает пастбище всему стаду одним проходом (M44-ANIMALS-06): тот же
  // эффект, что graze() для каждого животного, но O(n) и без аллокаций —
  // бюджеты docs/PERFORMANCE.md §2 требуют < 2 мс на 1000 животных.
  // Пастбище получает только покрытый скот; непокрытому скоту pasture01
  // обнуляется (отзыв). Возвращает число животных, которым пастбище назначено;
  // graze_all(0) возвращает число обойдённого скота и сбрасывает pasture01 в 0.
  // Перегрузка с загоном назначает пастбище скоту внутри границ, а скоту вне
  // границ обнуляет pasture01 (отзыв), не считая его в возвращаемом числе.
  std::uint32_t graze_all(float pasture01);
  std::uint32_t graze_all(float pasture01, const AnimalPen& pen);

  // --- покрытие пастухами и корм стада (M47-ANIMALS-01, D-013) -----------
  // Обновляет покрытие стада: livestock — только скот (role Livestock, вид
  // Goat/Chicken; собаки/волки не входят). Детерминированно выбирает первые
  // min(livestock, herders * animals_per_herder) голов по сырому EntityId и
  // выставляет им covered = true; остальному скоту — covered = false и
  // pasture01 = 0 (отзыв пастбища). Не-скот всегда covered = false.
  // Возвращает covered_livestock (число покрытых голов). herders == 0 или
  // animals_per_herder == 0 — никто не покрыт. Вызов раз в игровые сутки,
  // аллокация O(n) (индексы под сортировку) допустима.
  std::uint32_t coverage(std::uint32_t herders,
                         std::uint32_t animals_per_herder = kHerdAnimalsPerHerder);

  // Оценка корма стада в единицах еды в сутки (D-012): по текущим animals() и
  // params() ceil(Σ_animal max(0, hunger_per_day - graze_hunger_per_day *
  // pasture01) / feed_hunger_reduction). pasture01 учитывается только у
  // покрытого скота; собаки/волки и непокрытый скот платят
  // max(0, hunger_per_day) / feed_hunger_reduction (0.5/сутки при дефолтных
  // 0.25/0.5). Пустое стадо, NaN/отрицательные/нулевые доли
  // (feed_hunger_reduction <= 0, hunger_per_day <= 0, нечисловые параметры) —
  // 0; сумма насыщается потолком uint32. Без аллокаций.
  std::uint32_t herd_feed_units_per_day() const noexcept;

  // --- игровой день ------------------------------------------------------
  // days <= 0/NaN — zero result и no-op. Каждому животному за день:
  //   * выпас (M44-ANIMALS-06): у покрытого скота (covered) hunger01 -=
  //     graze_hunger_per_day * pasture01 * days;
  //   * затем голод: hunger01 += hunger_per_day * days;
  //   обе поправки применяются одной суммой с зажимом в 0..1, чтобы потеря от
  //   выпаса не «сгорала» на нижней границе и полное пастбище (после
  //   санитизации graze_hunger_per_day >= hunger_per_day) действительно
  //   держало скот сытым. При полном голоде health01 падает на
  //   health_loss_hungry * days; breed_cooldown_days спадает до нуля.
  // pasture01 между днями сохраняется и не сбрасывается в tick_day.
  // Животные с health01 <= 0 удаляются (порядок оставшихся сохраняется).
  // Возвращает продукцию за tick: коза даёт floor(days) единиц молока, курица
  // — floor(days) яиц, если после обновления tame && fed_today && covered &&
  // hunger01 < 0.8 && health01 > 0.3; собаки и волки не дают. После выдачи
  // (после проверки продукции) fed_today сбрасывается в false у всех
  // животных; days <= 0/NaN — no-op без сброса. Аллокаций нет.
  AnimalDayResult tick_day(float days);

  // --- разведение --------------------------------------------------------
  // Пара домашних животных одного вида (не Wolf) даёт потомка с
  // child_id, если:
  //   * a != b, оба id валидны и существуют, child_id свободен;
  //   * оба tame, один и тот же AnimalKind, вид != Wolf;
  //   * каждый родитель-скот (Goat/Chicken) покрыт пастухами (covered, D-013);
  //   * hunger01 <= breed_hunger_max у обоих;
  //   * breed_cooldown_days == 0 у обоих;
  //   * animals().size() < max_animals.
  // Потомок получает kind родителей, tameness01 = kAnimalChildTameness01,
  // полное здоровье, нулевой голод и позицию parent a; роль — Guard для Dog,
  // иначе Livestock; covered = false до ближайшего coverage(). После успеха
  // оба родителя получают кулдаун breed_cooldown_days. false — любой из
  // пунктов не выполнен.
  bool breed(EntityId a, EntityId b, EntityId child_id);

  // --- охрана ------------------------------------------------------------
  // Домашняя собака-охранник: найдено, role == Guard, tame, guarding,
  // health01 > 0.
  bool is_guard(EntityId id) const noexcept;

  // Ближайший хищник из `predators` в радиусе AnimalParams::guard_radius
  // вокруг позиции охранника. Все элементы spans считаются кандидатами;
  // сам охранник, kNoEntity и мёртвые (health01 <= 0) пропускаются. При
  // равной дистанции побеждает меньший сырой EntityId. kNoEntity — если
  // охранник невалиден, радиус <= 0 или хищников в радиусе нет.
  EntityId guard_alert(EntityId guard, std::span<const Animal> predators) const noexcept;

  // --- чтение ------------------------------------------------------------
  const std::vector<Animal>& animals() const noexcept {
    return animals_;
  }
  std::size_t size() const noexcept {
    return animals_.size();
  }
  bool empty() const noexcept {
    return animals_.empty();
  }

  void clear() noexcept {
    animals_.clear();
  }

  // Оценка owned-памяти (ёмкость вектора), байты.
  std::size_t memory_bytes() const noexcept;

private:
  AnimalParams params_{};
  std::vector<Animal> animals_;
};

} // namespace nd
