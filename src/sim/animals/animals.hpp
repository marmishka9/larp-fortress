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
//   * Animal — одна запись животного. health01/hunger01/tameness01 — доли
//     0..1. hunger01 растёт от голода и падает от кормления, tameness01 растёт
//     только от кормления; `tame` ставится один раз при достижении
//     AnimalParams::tame_threshold и больше не снимается. `guarding` — флаг
//     активной охраны (домашняя собака).
//   * AnimalSystem хранит вектор животных и не имеет глобального состояния.
//     add/remove/find — регистрация и поиск; feed — насыщение и приручение;
//     tick_day — голод, потеря здоровья, удаление погибших, спад кулдауна
//     разведения и продукция (молоко коз / яйца кур); breed — потомок пары
//     домашних животных одного вида; guard_alert — ближайший хищник в радиусе
//     охраны.
//   * Продукция (M33-ANIMALS-04): за один полный игровой день коза даёт
//     единицу молока, курица — единицу яйца; собаки и волки не дают ничего.
//     Производящее животное должно быть сытым (hunger01 < 0.8) и здоровым
//     (health01 > 0.3). Дробный день единиц не даёт (units = floor(days)).
//   * Выпас и загон (M41-ANIMALS-05): graze снижает голод ТОЛЬКО у скота
//     (role == Livestock и вид Goat/Chicken); собаки, волки и не-скот
//     возвращают false и не меняются. pasture01 — доля пастбища 0..1,
//     hunger01 -= pasture01 * kGrazingHungerReduction, но не ниже 0.
//     AnimalPen (min/max включительно) ограничивает выпас: перегрузка graze
//     с загоном отказывает животному вне границ, не меняя его состояние.
//     graze_all пасёт всё стадо одним O(n)-проходом без аллокаций — это путь
//     для бюджета «1000 животных < 2 мс»; graze(id) — точечный вызов.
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
  float hunger_per_day = 0.5f;      // +доля голода за игровой день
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
  float tameness01 = 0.0f;
  // Остаток кулдауна разведения в игровых днях. > 0 — животное не участвует
  // в breed; tick_day уменьшает значение до нуля.
  float breed_cooldown_days = 0.0f;
  bool tame = false;
  bool guarding = false;
  Vec3i pos{};
};

// Простой прямоугольный загон в тайловых координатах (M41-ANIMALS-05).
// Границы включительные: тайл на границе принадлежит загону. Если min > max
// хотя бы по одной оси, загон пуст и contains() всегда false. Вырожденный
// загон (min == max) — ровно один тайл.
struct AnimalPen {
  Vec3i min{};
  Vec3i max{};

  bool contains(Vec3i pos) const noexcept {
    return pos.x >= min.x && pos.x <= max.x && pos.y >= min.y && pos.y <= max.y && pos.z >= min.z &&
           pos.z <= max.z;
  }
};

// Свободная форма проверки границ (M41-ANIMALS-05): то же, что
// AnimalPen::contains, для читаемых вызовов в системах и тестах.
bool in_pen(Vec3i pos, const AnimalPen& pen) noexcept;

// Во сколько долей снижается hunger01 при выпасе на полностью доступном
// пастбище (pasture01 == 1). Значение подобрано как заметное, но не
// обнуляющее голод за один вызов.
inline constexpr float kGrazingHungerReduction = 0.2f;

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
  // kMinTameThreshold, а NaN/<= 0 сбрасывается в kDefaultTameThreshold.
  void set_params(AnimalParams params) noexcept;

  // --- регистрация -------------------------------------------------------
  // false: kNoEntity, kind == AnimalKind::Count или такой id уже есть.
  // Доли health01/hunger01/tameness01 зажимаются в 0..1; если tameness01 уже
  // достиг порога, tame выставляется сразу. Указатель из find() валиден до
  // следующей мутации animals().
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
  // false: нет животного или amount <= 0.
  bool feed(EntityId id, float amount);

  // --- выпас (M41-ANIMALS-05) --------------------------------------------
  // Выпас снижает hunger01 у скота: hunger01 -= pasture01 *
  // kGrazingHungerReduction, результат зажимается в 0..1 (ниже 0 не уходит).
  // pasture01 зажимается в 0..1 (NaN/отрицательное → 0). false: животного
  // нет, pasture01 после зажима == 0, или это не скот (роль не Livestock либо
  // вид Dog/Wolf; пасти можно только Goat/Chicken). Состояние при false не
  // меняется.
  bool graze(EntityId id, float pasture01);

  // То же, но животное должно находиться в загоне `pen` (границы
  // включительно). Животное вне загона не пасётся: false, состояние не
  // меняется.
  bool graze(EntityId id, float pasture01, const AnimalPen& pen);

  // Выпас всего стада одним проходом (M41-ANIMALS-05): тот же эффект, что
  // graze() для каждого животного, но O(n) и без аллокаций — бюджеты
  // docs/PERFORMANCE.md §2 требуют < 2 мс на 1000 животных. Возвращает число
  // выпасенных животных (только скот; при pasture01 == 0 — ноль).
  // Перегрузка с загоном пасёт только животных внутри границ.
  std::uint32_t graze_all(float pasture01);
  std::uint32_t graze_all(float pasture01, const AnimalPen& pen);

  // --- игровой день ------------------------------------------------------
  // days <= 0/NaN — zero result и no-op. Каждому животному: hunger01 растёт
  // на hunger_per_day * days; при полном голоде health01 падает на
  // health_loss_hungry * days; breed_cooldown_days спадает до нуля.
  // Животные с health01 <= 0 удаляются (порядок оставшихся сохраняется).
  // Возвращает продукцию за tick: коза даёт floor(days) единиц молока, курица
  // — floor(days) яиц, если после обновления hunger01 < 0.8 и health01 > 0.3;
  // собаки и волки не дают. Аллокаций нет.
  AnimalDayResult tick_day(float days);

  // --- разведение --------------------------------------------------------
  // Пара домашних животных одного вида (не Wolf) даёт потомка с
  // child_id, если:
  //   * a != b, оба id валидны и существуют, child_id свободен;
  //   * оба tame, один и тот же AnimalKind, вид != Wolf;
  //   * hunger01 <= breed_hunger_max у обоих;
  //   * breed_cooldown_days == 0 у обоих;
  //   * animals().size() < max_animals.
  // Потомок получает kind родителей, tameness01 = kAnimalChildTameness01,
  // полное здоровье, нулевой голод и позицию parent a; роль — Guard для Dog,
  // иначе Livestock. После успеха оба родителя получают кулдаун
  // breed_cooldown_days. false — любой из пунктов не выполнен.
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
