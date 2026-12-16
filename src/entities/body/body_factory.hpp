#pragma once

// ---------------------------------------------------------------------------
// src/entities/body/body_factory.hpp — построение Body из BodyPlanDef
// (задача M5-BODY-01).
//
// Зона: src/entities/body/** (AGENTS.md §2). Контракты
// include/contracts/entities.hpp и data.hpp не меняются: фабрика заполняет
// ровно те поля, которые в них объявлены.
//
// Правила построения:
//   * runtime BodyPart хранит только изменяемое состояние (id, parent, size,
//     слои, functions, vital); таксономия (category/type/side/position/
//     relations и шаблоны тканей) остаётся в BodyPartDef и резолвится через
//     Body.plan. Поэтому дублировать её в BodyPart нельзя;
//   * id частей сохраняются как в плане: Wound::part и
//     DamageEvent::part указывают на BodyPart::id, а не на индекс в
//     Body::parts. Ноль — корневой parent, часть с id 0 отклоняется;
//   * `has_fast_tissues` — быстрый путь стандартного человекоподобного плана:
//     шесть толщин (кожа, жир, мышца, фасция, хрящ, кость) копируются из
//     fast_tissue_thickness_m БЕЗ масштабирования, потому что они уже в
//     метрах;
//   * иначе слои строятся из tissues[] в порядке order (снаружи внутрь):
//     thickness_m = thickness_relative * relative_size *
//     kRelativeTissueScaleM. Относительная толщина из контракта умножается на
//     относительный размер части; kRelativeTissueScaleM = 1 м переводит
//     «долю тела» в метры и остаётся единственной ручкой масштаба v0.2;
//   * capacity слоёв — kMaxTissueLayers (8), живой префикс — tissue_count.
//     План с большим числом слоёв обязан отклонить data-loader; фабрика не
//     обрезает молча: она строит префикс и оставляет report.ok = false;
//   * дубли id и неизвестные parent — ошибка плана (report.ok = false), но
//     тело остаётся пригодным: дубль пропускается, битый parent становится
//     корнем.
//
// Проверка «какие функции у тела остались» живёт здесь же: severed-рана
// отключает функции части и всех её потомков, а не только самой части.
//
// Шрамы (M43-BODY-01). Зажившая глубокая рана или перелом оставляет
// постоянный шрам: Scar живёт рядом с Body/Health (BodyState::scars), потому
// что контрактный Condition не привязан к части, а Wound обязан оставаться
// неизменным (save-format). Шрам не лечится: HealthSystem::heal его не удаляет
// и не уменьшает. Сумма severity шрамов и scar_penalty капаются в
// kScarMaxPenalty = 0.5 (D-015, кноб scar_max_penalty01): эффективность живой
// неотделённой части >= 0.5 > kScarFunctionLostEfficiency = 0.2, поэтому
// функции части от суммы шрамов не теряются (D-004: полная потеря функции —
// только ампутация/некроз). Шрам снижает эффективность функций, но сам по
// себе не убивает (death_cause считает только ткани и кровь).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "contracts/data.hpp"
#include "contracts/entities.hpp"

namespace nd::body {

// «Все части» для запросов по телу. 0 — валидный parent (корень), поэтому
// сигнатура «все части» занимает верхнее значение BodyPartId.
inline constexpr BodyPartId kAllBodyParts = 0xFFFFu;

// Результат поиска индекса в Body::parts.
inline constexpr std::size_t kInvalidPartIndex = static_cast<std::size_t>(-1);

// Масштаб относительных тканей из BodyPartDef::tissues в метры. Быстрый путь
// (has_fast_tissues) его не использует.
inline constexpr float kRelativeTissueScaleM = 1.0f;

// Слой считается разрушенным при integrity не выше этого порога. Порог нужен
// и фабрике (функции), и health-системе (смерть жизненно важной части).
inline constexpr float kLayerDestroyedIntegrity = 0.15f;

// Постоянный шрам на части тела (M43-BODY-01): последствие зажившей глубокой
// раны или перелома. Один шрам на часть: повторная глубокая рана усиливает
// severity существующего, а не плодит записи.
//
// `severity` — 0..kScarMaxPenalty (0.5), вклад в потерю функции части
// (эффективность части = max(1 - kScarMaxPenalty, 1 - сумма severity), см.
// part_efficiency). `tissue_layer` — самый глубокий задетый слой на момент
// закрытия раны, `source` — тип раны. `permanent` документирует, что шрам не
// лечится; heal() его не трогает.
struct Scar {
  BodyPartId part = 0;
  float severity = 0.0f;                      // 0..kScarMaxPenalty
  std::uint8_t tissue_layer = kNoTissueLayer; // index into BodyPart::tissues
  WoundType source = WoundType::Blunt;
  bool permanent = true;
};

// Пороги «зажившая рана оставляет шрам». Доли — от BodyPart::size (depth/size
// раны уже в метрах, см. контракт Wound). Рана, дошедшая до структурного
// (последнего) слоя части, считается переломом и оставляет шрам независимо от
// долей. `severity_floor` — минимальная тяжесть шрама, `min_severity` — ниже
// этого порога шрам не создаётся (царапина).
struct ScarRules {
  float depth_fraction = 0.5f;
  float size_fraction = 0.25f;
  float severity_floor = 0.35f;
  float min_severity = 0.05f;
};

// Ниже этой эффективности функция части считается потерянной для
// effective_functions()/function_count() со шрамами. Сумма шрамов до этого
// порога не доходит: кап kScarMaxPenalty = 0.5 даёт part_efficiency >= 0.5,
// поэтому полная потеря функции только у отделённой (ампутация) или
// разрушенной (некроз) части (D-004/D-015).
inline constexpr float kScarFunctionLostEfficiency = 0.2f;

// Максимальный суммарный штраф шрамов части (D-015, §2.1 A; кноб
// scar_max_penalty01): сумма severity, scar_penalty() и severity одного
// Scar капаются в это значение, поэтому живая неотделённая часть от шрамов
// имеет part_efficiency >= 1 - kScarMaxPenalty = 0.5 (>= порога потери
// функции 0.2), и функции Grip/Movement не теряются. Полную потерю (0) дают
// только part_detached/part_destroyed (ампутация/некроз). Допустимый
// диапазон по спеке 0..0.8: > 0.8 опускает эффективность ниже 0.2.
inline constexpr float kScarMaxPenalty = 0.5f;

// Диагностика сборки. `ok = false` означает, что план противоречив; тело при
// этом всё равно собрано по возможности.
struct BodyBuildReport {
  bool ok = true;
  std::uint32_t parts = 0;
  std::uint32_t duplicate_parts = 0;
  std::uint32_t unknown_parents = 0;
  std::uint32_t overfull_tissues = 0;
  std::uint32_t empty_tissues = 0;
};

// Строит runtime-тело. План только читается; тело владеет своими частями.
Body build_body(const BodyPlanDef& plan, BodyBuildReport* report = nullptr);

// Поиск части по BodyPart::id. Линейный: план человека — десятки частей, и
// отдельная карта id->index в контракте отсутствует. Возвращает nullptr,
// если части нет.
const BodyPart* find_part(const Body& body, BodyPartId id) noexcept;
BodyPart* find_part(Body& body, BodyPartId id) noexcept;

// Индекс части в Body::parts или kInvalidPartIndex.
std::size_t find_part_index(const Body& body, BodyPartId id) noexcept;

// true, если `layer` входит в живой префикс [0, tissue_count).
bool tissue_layer_valid(const BodyPart& part, std::uint8_t layer) noexcept;

// true, если на части есть severed-рана.
bool part_severed(const Health& health, BodyPartId id) noexcept;

// true, если часть отделена сама или отделён любой её предок. Цикл в parent
// (битый план) ограничен глубиной Body::parts.size() и трактуется как «нет».
bool part_detached(const Body& body, const Health& health, BodyPartId id) noexcept;

// true, если часть разрушена: отделена или все её слои имеют integrity не выше
// `destroyed_integrity`. Часть без слоёв (орган) разрушенной не считается,
// пока не отделена.
bool part_destroyed(const Body& body, const Health& health, BodyPartId id,
                    float destroyed_integrity = kLayerDestroyedIntegrity) noexcept;

// Маска функций всех неотделённых и неразрушенных частей.
std::uint32_t effective_functions(const Body& body, const Health& health) noexcept;

// Сколько частей с данной функцией ещё работают. Позволяет проверить
// «хват -1» после отделения пальца (две руки -> одна и т.п.).
int function_count(const Body& body, const Health& health, BodyFunction function) noexcept;

// --- Шрамы (M43-BODY-01) ---------------------------------------------------
// Все функции ниже читают список шрамов явно (BodyState::scars), поэтому
// старые вызовы без шрамов сохраняют прежний смысл.

// Шрам на части или nullptr.
const Scar* find_scar(std::span<const Scar> scars, BodyPartId part) noexcept;

// Суммарная потеря функции части от шрамов: 0..kScarMaxPenalty (кап 0.5).
float scar_penalty(std::span<const Scar> scars, BodyPartId part) noexcept;

// true, если зажившая рана оставляет шрам: глубина/ширина не ниже порогов или
// рана дошла до структурного слоя. Отделённая часть шрама не оставляет.
bool leaves_scar(const Body& body, const Wound& wound, const ScarRules& rules) noexcept;

// Тяжесть шрама 0..1 от долей depth/size раны (0 для неизвестной части).
float scar_severity(const Body& body, const Wound& wound, const ScarRules& rules) noexcept;

// Добавляет шрам или усиливает существующий на той же части; severity
// капается в kScarMaxPenalty (0.5). Возвращает true, если шрам создан впервые
// (false — усилен существующий).
bool add_scar(std::vector<Scar>& scars, BodyPartId part, float severity, WoundType source,
              std::uint8_t tissue_layer);

// Эффективность функций части: max(1 - kScarMaxPenalty, 1 - scar_penalty) >=
// 0.5; 0 — только у отделённой (ампутация) или разрушенной (некроз) части.
// Шрам не может сделать часть «разрушенной» сам по себе.
float part_efficiency(const Body& body, const Health& health, std::span<const Scar> scars,
                      BodyPartId id) noexcept;

// Эффективность лучшей работающей части с данной функцией (0 — функции нет).
// Шрам на одной из двух рук не мешает второй: считаем максимум, а не сумму.
float function_efficiency(const Body& body, const Health& health, std::span<const Scar> scars,
                          BodyFunction function) noexcept;

// Как effective_functions, но часть с эффективностью ниже min_efficiency
// считается потерявшей функции.
std::uint32_t effective_functions(const Body& body, const Health& health,
                                  std::span<const Scar> scars,
                                  float min_efficiency = kScarFunctionLostEfficiency) noexcept;

// Как function_count, но со шрамами.
int function_count(const Body& body, const Health& health, std::span<const Scar> scars,
                   BodyFunction function,
                   float min_efficiency = kScarFunctionLostEfficiency) noexcept;

// Как part_destroyed, но часть с потерянной функцией (эффективность ниже
// lost_efficiency; порог по умолчанию совпадает с kScarFunctionLostEfficiency,
// т.е. с effective_functions) тоже считается нерабочей. Часть с нулевой
// эффективностью нерабочая всегда, даже при lost_efficiency == 0. Живая
// неотделённая часть от шрамов не опускается ниже 1 - kScarMaxPenalty (0.5),
// поэтому сумма шрамов её не «разрушает»; нулевую эффективность дают только
// отделение/некроз. Смерть использует версию без шрамов: сам шрам не убивает.
bool part_destroyed(const Body& body, const Health& health, std::span<const Scar> scars,
                    BodyPartId id, float destroyed_integrity = kLayerDestroyedIntegrity,
                    float lost_efficiency = kScarFunctionLostEfficiency) noexcept;

// Перелом v0.2: тупая/раздавливающая рана дошла до внутреннего (структурного)
// слоя части, т.е. до кости в порядке v0.1. Отдельного ConditionDef
// FractureId без реестра нет, поэтому проверка живёт здесь.
bool has_fracture(const Body& body, const Health& health, BodyPartId id) noexcept;

} // namespace nd::body
