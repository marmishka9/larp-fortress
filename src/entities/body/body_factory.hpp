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
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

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

// Перелом v0.2: тупая/раздавливающая рана дошла до внутреннего (структурного)
// слоя части, т.е. до кости в порядке v0.1. Отдельного ConditionDef
// FractureId без реестра нет, поэтому проверка живёт здесь.
bool has_fracture(const Body& body, const Health& health, BodyPartId id) noexcept;

} // namespace nd::body
