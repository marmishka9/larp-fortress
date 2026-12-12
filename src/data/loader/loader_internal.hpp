#pragma once

// ---------------------------------------------------------------------------
// src/data/loader/loader_internal.hpp — внутренние типы загрузчика M2-LOAD-01.
//
// Зона: src/data/loader/**. Заголовок видят только TU загрузчика: simdjson,
// промежуточные индексы id и общие парсеры полей.
//
// Ссылки разрешаются по индексу, который строится до сборки дефов и совпадает
// с DefId, назначаемыми RegistryStore::finalize() (сортировка по полному ключу,
// id = индекс + 1). Это позволяет заполнять DefId-поля сразу, не трогая
// контракт и не переписывая дефы после finalize.
// ---------------------------------------------------------------------------

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <simdjson.h>

#include "def_loader.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::data::loader_detail {

inline constexpr std::size_t kKindCount = static_cast<std::size_t>(DefKind::Count);

// ---------------------------------------------------------------------------
// Обёртка над JSON-объектом с накоплением ошибок "файл:поле".
//
// Семантика методов чтения: false возвращается только если ошибка записана.
// Отсутствующее необязательное поле — это true (значение не меняется).
// ---------------------------------------------------------------------------
class JsonFields {
public:
  JsonFields(std::string file, const simdjson::dom::object& object, std::vector<LoadIssue>& errors,
             std::vector<LoadIssue>& warnings, std::string prefix = {});

  [[nodiscard]] const std::string& file() const noexcept {
    return file_;
  }

  // Полный путь поля с учётом префикса вложенности.
  [[nodiscard]] std::string path(std::string_view name) const;

  [[nodiscard]] bool has(std::string_view name) const;

  void error(std::string_view field, std::string message);
  void warn(std::string_view field, std::string message);

  bool string(std::string_view name, std::string& out, bool required = false);
  bool number(std::string_view name, float& out, bool required = false);
  bool integer(std::string_view name, std::int64_t& out, bool required = false);
  bool boolean(std::string_view name, bool& out, bool required = false);
  bool array(std::string_view name, simdjson::dom::array& out, bool required = false);
  bool object(std::string_view name, simdjson::dom::object& out, bool required = false);
  bool color(std::string_view name, std::uint32_t& out, bool required = false);

  [[nodiscard]] JsonFields child(std::string_view name, const simdjson::dom::object& object) const;
  [[nodiscard]] JsonFields indexed(std::string_view name, std::size_t index,
                                   const simdjson::dom::object& object) const;

private:
  bool element(std::string_view name, simdjson::dom::element& out) const;

  const std::string file_;
  const simdjson::dom::object& object_;
  std::vector<LoadIssue>& errors_;
  std::vector<LoadIssue>& warnings_;
  std::string prefix_;
};

// ---------------------------------------------------------------------------
// Индекс id и локальные интернеры.
// ---------------------------------------------------------------------------

// Локальное пространство uint16-id для строк, у которых в контракте нет
// собственного DefKind (reaction_class, ethic, value, job, bioma, context,
// категория/тип части тела, tissue template, trait). 0 = нет значения.
struct InternTable {
  std::uint16_t intern(std::string_view key);
  [[nodiscard]] std::uint16_t find(std::string_view key) const;
  [[nodiscard]] std::size_t size() const noexcept {
    return names.size();
  }

  std::map<std::string, std::uint16_t, std::less<>> ids;
  std::vector<std::string> names;
};

// Полные ключи дефов, сгруппированные по DefKind, и вычисленные DefId.
struct IdIndex {
  std::array<std::vector<std::string>, kKindCount> keys;
  std::map<std::string, DefId, std::less<>> ids; // "material:steel" -> DefId

  [[nodiscard]] DefId find(std::string_view full_key) const;
};

struct LoadContext {
  LoadContext(const IdIndex& index, TagTable& tag_table) : ids(index), tags(tag_table) {}

  const IdIndex& ids;
  TagTable& tags;
  InternTable reaction_classes;
  InternTable ethics;
  InternTable values;
  InternTable jobs;
  InternTable classes;
  InternTable contexts;
  InternTable biomes;
  InternTable religions;
  InternTable body_categories;
  InternTable body_types;
  InternTable tissue_templates;
  InternTable traits;
  bool fail_on_unresolved_reference = false;
};

struct ParseSink {
  RegistryStore& store;
  LoadContext& ctx;
  const std::string& file;
  LoadResult& result;
};

// ---------------------------------------------------------------------------
// Общие чтения полей (loader_util.cpp).
// ---------------------------------------------------------------------------

bool read_tags(JsonFields& fields, TagTable& tags, std::string_view name, std::vector<TagId>& out,
               bool required);

bool read_string_array(JsonFields& fields, std::string_view name, std::vector<std::string>& out,
                       bool required = false);

bool read_interned(JsonFields& fields, std::string_view name, InternTable& table,
                   std::vector<std::uint16_t>& out, bool required = false);

bool read_def_refs(JsonFields& fields, const IdIndex& ids, std::string_view name, DefKind kind,
                   std::vector<DefId>& out, bool required = false, bool fail_on_unresolved = false);

DefId read_def_ref(JsonFields& fields, const IdIndex& ids, std::string_view name, DefKind kind,
                   bool required = false, bool fail_on_unresolved = false);

DefId resolve_ref(JsonFields& fields, const IdIndex& ids, std::string_view field,
                  std::string_view full_key, std::optional<DefKind> kind, bool fail_on_unresolved);

bool read_vec3i(JsonFields& fields, std::string_view name, Vec3i& out, bool required);

bool read_recipe_stack(JsonFields& fields, const IdIndex& ids, RecipeStack& out,
                       bool fail_on_unresolved);
bool read_recipe_stacks(JsonFields& fields, const IdIndex& ids, std::string_view name,
                        std::vector<RecipeStack>& out, bool required = false,
                        bool fail_on_unresolved = false);

bool read_body_selector(JsonFields& fields, LoadContext& context, std::string_view name,
                        BodyPartSelector& out);

// Приведение целых к полям дефа: значения вне диапазона типа зажимаются, чтобы
// не было UB; диапазоны проверяет JSON-схема (M2-CONTENT-01).
std::uint8_t as_u8(std::int64_t value);
std::uint16_t as_u16(std::int64_t value);
std::uint32_t as_u32(std::int64_t value);
std::int16_t as_i16(std::int64_t value);

// ---------------------------------------------------------------------------
// Разбор перечислений из строк формата. nullopt = неизвестное значение.
// ---------------------------------------------------------------------------

std::optional<ItemCategory> parse_item_category(std::string_view value);
std::optional<Diet> parse_diet(std::string_view value);
std::optional<NeedKind> parse_need_kind(std::string_view value); // "none" -> Count
std::optional<ConditionKind> parse_condition_kind(std::string_view value);
std::optional<EventCategory> parse_event_category(std::string_view value);
std::optional<MaterialState> parse_material_state(std::string_view value);
std::optional<BodyPartSide> parse_body_part_side(std::string_view value);
std::optional<BodyPartPosition> parse_body_part_position(std::string_view value);
std::optional<TissueShape> parse_tissue_shape(std::string_view value);
std::optional<BodySelectorBy> parse_body_selector(std::string_view value);
std::optional<AttackPriority> parse_attack_priority(std::string_view value);
std::optional<GaitKind> parse_gait_kind(std::string_view value);
std::optional<CreatureAbility> parse_creature_ability(std::string_view value);
std::optional<BreathMedium> parse_breath_medium(std::string_view value);
std::optional<FactionSuccession> parse_faction_succession(std::string_view value);
std::optional<ProductUnits> parse_product_units(std::string_view value);
std::optional<MachinePortKind> parse_machine_port_kind(std::string_view value);
std::optional<InteractionSource> parse_interaction_source(std::string_view value);
std::optional<InteractionEffect> parse_interaction_effect(std::string_view value);

BodyPartRelationMask parse_body_relation(std::string_view value);
TissueFlagMask parse_tissue_flag(std::string_view value);
BodyFunction parse_body_function(std::string_view value);
AttackFlagMask parse_attack_flag(std::string_view value);
FactionResponsibilityMask parse_faction_responsibility(std::string_view value);
SyndromeRouteMask parse_syndrome_route(std::string_view value);
SeasonMask parse_season(std::string_view value);

// ---------------------------------------------------------------------------
// Парсеры одного def'а. Возвращают false только при фатальной ошибке полей
// (id/name_key/обязательный вложенный объект); любые записанные ошибки делают
// весь LoadResult неуспешным.
// ---------------------------------------------------------------------------

bool parse_material(ParseSink& sink, const simdjson::dom::object& object);
bool parse_item(ParseSink& sink, const simdjson::dom::object& object);
bool parse_recipe(ParseSink& sink, const simdjson::dom::object& object);
bool parse_machine(ParseSink& sink, const simdjson::dom::object& object);
bool parse_condition(ParseSink& sink, const simdjson::dom::object& object);
bool parse_thought(ParseSink& sink, const simdjson::dom::object& object);
bool parse_skill(ParseSink& sink, const simdjson::dom::object& object);
bool parse_fluid(ParseSink& sink, const simdjson::dom::object& object);
bool parse_gas(ParseSink& sink, const simdjson::dom::object& object);
bool parse_tool(ParseSink& sink, const simdjson::dom::object& object);
bool parse_event(ParseSink& sink, const simdjson::dom::object& object);
bool parse_creature(ParseSink& sink, const simdjson::dom::object& object);
bool parse_body_plan(ParseSink& sink, const simdjson::dom::object& object);
bool parse_faction(ParseSink& sink, const simdjson::dom::object& object);
bool parse_syndrome(ParseSink& sink, const simdjson::dom::object& object);
bool parse_interaction(ParseSink& sink, const simdjson::dom::object& object);
bool parse_plant(ParseSink& sink, const simdjson::dom::object& object);

} // namespace nd::data::loader_detail
