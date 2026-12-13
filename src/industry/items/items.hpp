#pragma once

// ---------------------------------------------------------------------------
// src/industry/items/items.hpp — операции над ItemStack, качество, износ и
// порча органики (M6-ITEMS-01).
//
// Зона: src/industry/items/** (AGENTS.md §2). Контракты:
// contracts/data.hpp (ItemStack, ItemDef, FoodDef), contracts/entities.hpp
// (Item) и contracts/core.hpp (единицы температуры). Контракты не меняются.
//
// Модель:
//   * split/merge работают с ItemStack по значению полей. Совместимы стеки
//     одного вида: def/material/quality/durability/record. Сумма count при
//     split/merge сохраняется; полностью опустевший стек приводится к
//     каноническому пустому (все поля нули), поэтому «нулевых» стеков
//     (def != 0, count == 0) после операций не остаётся;
//   * ёмкость стека ограничена 255 (ItemStack::count) и может быть уже —
//     параметром stack_max (ItemDef::stack_max). Лишние единицы остаются в
//     источнике: потерь нет;
//   * качество — 5 уровней 0..4. quality_clamp отбрасывает значения вне
//     диапазона (для double — NaN/±inf тоже); имена уровней стабильны, это
//     идентификаторы для save/логов, а не локализованный текст;
//   * износ (durability) клампится в 0..max_durability. max_durability == 0
//     означает «износ не отслеживается» (контракт data.hpp) и всегда даёт 0;
//   * порча: у ItemStack нет поля свежести (docs/CONTRACTS.md §17.4), поэтому
//     свежесть — side-table запись вызывающей стороны (float: 1 = свежий,
//     0 = испорчен). spoilage_tick только продвигает её и сообщает, испорчен
//     ли стек; count не меняется — удаление испорченных единиц решает
//     вызывающая система;
//   * органика — ItemDef с FoodDef и spoilage_s > 0. Неорганика (и еда с
//     нулевым/NaN сроком) не портится ни при какой температуре;
//   * скорость порчи детерминирована от температуры: Q10 = 2 (каждые +10 K
//     удваивают скорость), ниже комнатной — замедление с полом
//     kSpoilageFrozenRate. kInvalidTemperatureDk трактуется как комнатная.
//
// Глобального состояния нет: все функции чистые либо меняют только переданные
// аргументы. Ошибки возвращаются значением (bool/0), исключений нет.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {
namespace items {

// --- Качество --------------------------------------------------------------

inline constexpr std::uint8_t kMinQuality = 0;
inline constexpr std::uint8_t kMaxQuality = 4;
inline constexpr std::uint8_t kQualityLevels = 5; // 0..4 включительно

// Зажимает качество в 0..4. Целое вне диапазона обрезается; double
// округляется к ближайшему уровню, NaN и -inf дают 0, +inf даёт 4.
std::uint8_t quality_clamp(int value) noexcept;
std::uint8_t quality_clamp(double value) noexcept;

// Стабильное имя уровня: "awful", "poor", "normal", "good", "masterwork".
// Значение вне 0..4 зажимается. Строка статическая; это идентификатор, а не
// локализованный текст.
const char* quality_name(std::uint8_t quality) noexcept;

// Обратный разбор стабильного имени (граница UI/save). std::nullopt — имени
// нет; регистр учитывается.
std::optional<std::uint8_t> quality_from_name(std::string_view name) noexcept;

// --- Износ -----------------------------------------------------------------

// «Износ не отслеживается» (ItemDef::max_durability == 0).
inline constexpr std::uint16_t kNoDurabilityLimit = 0;

// Кламп износа в 0..max_durability. max_durability == 0 => 0. Для double
// NaN/-inf дают 0, +inf даёт max_durability; дробное округляется.
std::uint16_t durability_clamp(int value, std::uint16_t max_durability) noexcept;
std::uint16_t durability_clamp(double value, std::uint16_t max_durability) noexcept;

// Доля оставшегося износа 0..1. max_durability == 0 (не отслеживается) => 1.0.
// Деления на ноль и NaN нет.
float durability_fraction(std::uint16_t durability, std::uint16_t max_durability) noexcept;

// Приводит стек в согласованный вид: quality в 0..4, durability в
// 0..max_durability; count == 0 или def == 0 превращают стек в канонический
// пустой (все поля нули). max_durability == 0 оставляет durability нулевым.
void normalize_stack(ItemStack& stack, std::uint16_t max_durability) noexcept;

// --- Стеки -----------------------------------------------------------------

// Максимум единиц в одном ItemStack (ItemStack::count — uint8).
inline constexpr std::uint16_t kMaxStackCount = 255;

// Занятый слот: def != 0 и count != 0 (согласовано с belts/mining).
bool occupied(const ItemStack& stack) noexcept;

// Совместимость для слияния: def/material/quality/durability/record равны.
// Стеки с разным износом или историей не сливаются: иначе пропала бы разница,
// которую видит игрок.
bool stacks_compatible(const ItemStack& a, const ItemStack& b) noexcept;

// Эффективная ёмкость стека: ItemDef::stack_max, зажатая в 1..255.
// 0 (значение не задано) трактуется как kMaxStackCount.
std::uint16_t effective_stack_max(std::uint16_t stack_max) noexcept;

// Отделяет `units` единиц из source в out. true — out заполнен.
// false (аргументы не меняются, out канонически пуст): source пуст,
// units == 0, units > source.count, либо source и out — один объект.
// Если units == source.count, source становится канонически пустым.
bool split_stack(ItemStack& source, std::uint8_t units, ItemStack& out) noexcept;

// Сливает source в target до ёмкости stack_max. Возвращает перенесённые
// единицы (0 при несовместимости или полном target). Неперенесённый остаток
// остаётся в source; опустевший source становится канонически пустым.
// Сумма count сохраняется всегда.
std::uint8_t merge_stacks(ItemStack& target, ItemStack& source,
                          std::uint16_t stack_max = kMaxStackCount) noexcept;

// Схлопывает совместимые стеки и удаляет пустые записи. Сумма count
// сохраняется, ёмкость соблюдается (count > stack_max разбивается на
// несколько стеков). Порядок результата детерминирован: группы идут в порядке
// первого появления, внутри группы — в порядке добавления. Возвращает число
// удалённых пустых записей.
std::size_t compact_stacks(std::vector<ItemStack>& stacks,
                           std::uint16_t stack_max = kMaxStackCount);

// --- Порча -----------------------------------------------------------------

// Органический профиль порчи. `shelf_life_s` — время до полной порчи при
// комнатной температуре; должен быть конечным и > 0, иначе стек не портится.
struct SpoilageProfile {
  bool organic = false;
  float shelf_life_s = 0.0f;
};

// Профиль из дефа: органика — FoodDef с положительным конечным spoilage_s.
SpoilageProfile spoilage_profile(const ItemDef& def) noexcept;
bool is_perishable(const ItemDef& def) noexcept;

// Опорная температура скорости порчи (20 °C).
inline constexpr std::uint16_t kSpoilageReferenceDk = kRoomTemperatureDk;
// Удвоение скорости на каждые +10 K (100 дК).
inline constexpr float kSpoilageQ10 = 2.0f;
// Сколько деци-кельвин приходится на один шаг Q10 (+10 K).
inline constexpr float kSpoilageDkPerQ10 = 100.0f;
// Пол скорости: даже в мороз порча не останавливается полностью.
inline constexpr float kSpoilageFrozenRate = 0.1f;
// Потолок скорости: защита от переполнения на «печке».
inline constexpr float kSpoilageMaxRate = 64.0f;

// Множитель скорости порчи от температуры. 1.0 при комнатной; каждые +10 K
// удваивают; ниже — замедляют до kSpoilageFrozenRate. kInvalidTemperatureDk
// трактуется как комнатная. Результат всегда конечный и > 0.
float spoilage_rate_multiplier(std::uint16_t temperature_dk) noexcept;

// Прирост порчи за dt_seconds в единицах свежести. 0 — стек не портится
// (неорганика, нулевой/NaN срок, пустой стек, dt <= 0 или NaN). За один тик
// значение может превысить 1 — это нормально: свежесть просто упирается в 0.
float spoilage_progress(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                        const SpoilageProfile& profile) noexcept;

// Продвигает свежесть: freshness = clamp(freshness - progress, 0, 1).
// true — стек полностью испорчен (freshness == 0) после тика. NaN/±inf на
// входе для портящегося стека трактуются как 0 (испорчено): повреждённая
// запись не сохраняет еду свежей навсегда. Для непортящегося стека свежесть
// не трогается (NaN приводится к 1) и возвращается false. `stack` не меняется.
bool spoilage_tick(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                   const SpoilageProfile& profile, float& freshness) noexcept;

// То же с профилем, выведенным из дефа.
bool spoilage_tick(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                   const ItemDef& def, float& freshness) noexcept;

} // namespace items
} // namespace nd
