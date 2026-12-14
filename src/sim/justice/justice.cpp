// src/sim/justice/justice.cpp — реализация правосудия (M5-JUSTICE-01).
//
// Зона: src/sim/justice/**. Контракты: contracts/core.hpp. Устройство и
// инварианты — в justice.hpp.
//
// Почему всё чистыми функциями: следствие и приговор должны быть
// воспроизводимы в replay/save без скрытого состояния. JusticeSystem хранит
// только сами дела и уже вынесенные результаты; повторный разбор дела не
// зависит от предыдущего приговора (апелляция пересчитывает всё с нуля).
// Аллокаций в горячем пути нет: CaseResult — плоская структура, а списки
// свидетелей/улик обходятся без копирования.

#include "justice.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace nd {

namespace {

using RawEntity = std::uint32_t;

RawEntity raw_entity(EntityId entity) noexcept {
  return static_cast<RawEntity>(entity);
}

// FNV-1a по полям CrimeRecord. Хеш используется только как ключ индекса
// дедупликации: точное совпадение всё равно проверяется по полям, поэтому
// коллизии не влияют на результат.
std::uint64_t mix_hash(std::uint64_t hash, std::uint64_t value) noexcept {
  hash ^= value;
  hash *= 1099511628211ull; // FNV-1a prime
  return hash;
}

std::uint64_t crime_hash(const CrimeRecord& crime) noexcept {
  std::uint64_t hash = 1469598103934665603ull; // FNV-1a offset basis
  hash = mix_hash(hash, static_cast<std::uint64_t>(crime.type));
  hash = mix_hash(hash, raw_entity(crime.accused));
  hash = mix_hash(hash, raw_entity(crime.victim));
  hash = mix_hash(hash, std::bit_cast<std::uint32_t>(crime.damage));
  hash = mix_hash(hash, crime.tick);
  hash = mix_hash(hash, crime.witnesses.size());
  for (const EntityId witness : crime.witnesses) {
    hash = mix_hash(hash, raw_entity(witness));
  }
  hash = mix_hash(hash, crime.evidence.size());
  for (const DefId evidence : crime.evidence) {
    hash = mix_hash(hash, evidence);
  }
  return hash;
}

// Побайтово-эквивалентное сравнение дел для дедупликации restore_case().
// EntityId сравнивается по сырому значению, чтобы не зависеть от перегрузок
// entt; порядок свидетелей и улик значим, как и в CrimeRecord.
bool same_crime(const CrimeRecord& a, const CrimeRecord& b) noexcept {
  if (a.type != b.type || a.accused != b.accused || a.victim != b.victim || a.tick != b.tick ||
      a.damage != b.damage) {
    return false;
  }
  if (a.witnesses.size() != b.witnesses.size() || a.evidence.size() != b.evidence.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.witnesses.size(); ++i) {
    if (raw_entity(a.witnesses[i]) != raw_entity(b.witnesses[i])) {
      return false;
    }
  }
  for (std::size_t i = 0; i < a.evidence.size(); ++i) {
    if (a.evidence[i] != b.evidence[i]) {
      return false;
    }
  }
  return true;
}

int clamp_opinion(int value) noexcept {
  if (value < -100) {
    return -100;
  }
  if (value > 100) {
    return 100;
  }
  return value;
}

std::int16_t to_opinion(int value) noexcept {
  return static_cast<std::int16_t>(clamp_opinion(value));
}

// Урон жертве — доля здоровья 0..1. Мусор (NaN, отрицательное) не должен
// просачиваться в дело и менять приговор: он превращается в 0, избыток
// зажимается в 1.
float sanitize_damage(float damage) noexcept {
  if (!(damage > 0.0f)) { // true для NaN, отрицательных и нуля
    return 0.0f;
  }
  return damage > 1.0f ? 1.0f : damage;
}

// Свидетель учитывается, только если это заданная сущность, не обвиняемый, не
// жертва и не повтор. Ограничение O(n^2) безопасно: n <= kMaxWitnesses.
bool witness_is_countable(const CrimeRecord& crime, std::size_t index) noexcept {
  const EntityId witness = crime.witnesses[index];
  if (witness == kNoEntity || witness == crime.accused || witness == crime.victim) {
    return false;
  }
  const RawEntity raw = raw_entity(witness);
  for (std::size_t i = 0; i < index; ++i) {
    if (raw_entity(crime.witnesses[i]) == raw) {
      return false;
    }
  }
  return true;
}

// Улика — DefId ItemDef'а. 0 (kInvalidDef) не улика. Для Theft каждое
// вхождение считается отдельно (в краже повторы — это разные эпизоды/предметы
// одного DefId); для прочих типов повтор не считается дважды.
bool evidence_is_countable(const CrimeRecord& crime, std::size_t index) noexcept {
  const DefId evidence = crime.evidence[index];
  if (evidence == kInvalidDef) {
    return false;
  }
  if (crime.type == CrimeType::Theft) {
    return true;
  }
  for (std::size_t i = 0; i < index; ++i) {
    if (crime.evidence[i] == evidence) {
      return false;
    }
  }
  return true;
}

// Вес одного свидетеля зависит от типа: у кражи показание очевидца — прямое
// доказательство, у остальных типов действует общий kWitnessWeight.
int witness_weight(CrimeType type) noexcept {
  return type == CrimeType::Theft ? kTheftWitnessWeight : kWitnessWeight;
}

int base_suspicion(CrimeType type) noexcept {
  switch (type) {
  case CrimeType::Murder:
    return 25;
  case CrimeType::Assault:
    return 20;
  case CrimeType::Theft:
    return 15;
  case CrimeType::Trespass:
    return 10;
  case CrimeType::Disobedience:
    return 5;
  case CrimeType::Count:
    break;
  }
  return 0;
}

int base_opinion(Verdict verdict) noexcept {
  switch (verdict) {
  case Verdict::Acquit:
    return kOpinionAcquit;
  case Verdict::Fine:
    return kOpinionFine;
  case Verdict::Beating:
    return kOpinionBeating;
  case Verdict::Prison:
    return kOpinionPrison;
  case Verdict::Exile:
    return kOpinionExile;
  case Verdict::Count:
    break;
  }
  return 0;
}

// Мнение колонии о приговоре. Осуждение невиновного — худший случай: оно
// подрывает доверие к суду сильнее, чем избыточная или недостаточная строгость.
int colony_opinion(const Investigation& investigation, Verdict verdict,
                   Verdict recommended) noexcept {
  if (verdict == recommended) {
    return kJustColonyOpinion;
  }
  if (investigation.outcome == InvestigationOutcome::Insufficient && verdict != Verdict::Acquit) {
    return kUnjustColonyOpinionInnocent;
  }
  if (verdict_severity(verdict) > verdict_severity(recommended)) {
    return kUnjustColonyOpinionHarsh;
  }
  return kUnjustColonyOpinionLenient;
}

} // namespace

bool is_valid_crime(const CrimeRecord& crime) noexcept {
  if (!is_valid_crime_type(crime.type)) {
    return false;
  }
  if (crime.accused == kNoEntity || crime.victim == kNoEntity || crime.accused == crime.victim) {
    return false;
  }
  if (crime.witnesses.size() > kMaxWitnesses) {
    return false;
  }
  // Список улик ограничен kMaxEvidence для ВСЕХ типов: sidecar пишет
  // evidence_count как u8 и загрузчик отвергает > kMaxEvidence, иначе одно
  // дело с 9+ уликами теряло бы весь сейв. Для Theft при этом разрешены
  // повторы DefId в пределах этого лимита.
  if (crime.evidence.size() > kMaxEvidence) {
    return false;
  }
  for (std::size_t i = 0; i < crime.witnesses.size(); ++i) {
    if (!witness_is_countable(crime, i)) {
      return false;
    }
  }
  for (std::size_t i = 0; i < crime.evidence.size(); ++i) {
    if (!evidence_is_countable(crime, i)) {
      return false;
    }
  }
  return true;
}

Investigation investigate_crime(const CrimeRecord& crime) noexcept {
  Investigation investigation;
  if (!is_valid_crime_type(crime.type) || crime.accused == kNoEntity) {
    return investigation;
  }

  int witnesses = 0;
  for (std::size_t i = 0; i < crime.witnesses.size() && i < kMaxWitnesses; ++i) {
    if (witness_is_countable(crime, i)) {
      ++witnesses;
    }
  }
  // Свидетель не может быть жертвой, поэтому жертва должна быть задана, иначе
  // следствие бессмысленно: без неё нет потерпевшей стороны.
  if (crime.victim == kNoEntity) {
    witnesses = 0;
  }

  int evidence = 0;
  for (std::size_t i = 0; i < crime.evidence.size() && i < kMaxEvidence; ++i) {
    if (evidence_is_countable(crime, i)) {
      ++evidence;
    }
  }

  int suspicion = base_suspicion(crime.type) + witnesses * witness_weight(crime.type) +
                  evidence * kEvidenceWeight;
  if (suspicion > kMaxSuspicion) {
    suspicion = kMaxSuspicion;
  }
  if (suspicion < 0) {
    suspicion = 0;
  }

  investigation.suspicion = static_cast<std::uint8_t>(suspicion);
  investigation.witness_count = static_cast<std::uint8_t>(witnesses);
  investigation.evidence_count = static_cast<std::uint8_t>(evidence);
  investigation.outcome = suspicion >= kGuiltThreshold ? InvestigationOutcome::Guilty
                                                       : InvestigationOutcome::Insufficient;
  return investigation;
}

Verdict recommended_verdict(CrimeType type, const Investigation& investigation) noexcept {
  return recommended_verdict(type, investigation, 0.0f);
}

Verdict recommended_verdict(CrimeType type, const Investigation& investigation,
                            float damage) noexcept {
  if (investigation.outcome != InvestigationOutcome::Guilty) {
    return Verdict::Acquit;
  }
  switch (type) {
  case CrimeType::Murder:
    // Убийство: доказанная вина всегда заслуживает изгнания, независимо от
    // урона и подозрения сверх порога.
    return Verdict::Exile;
  case CrimeType::Assault:
    // Тяжёлое нападение: либо подозрение на потолке, либо серьёзный урон.
    if (investigation.suspicion >= kExileSuspicion || damage >= kExileDamage) {
      return Verdict::Exile;
    }
    return Verdict::Beating;
  case CrimeType::Theft:
  case CrimeType::Trespass:
    return Verdict::Fine;
  case CrimeType::Disobedience:
    return Verdict::Prison;
  case CrimeType::Count:
    break;
  }
  return Verdict::Acquit;
}

Verdict recommended_verdict(const CrimeRecord& crime) noexcept {
  return recommended_verdict(crime.type, investigate_crime(crime), crime.damage);
}

CaseResult evaluate_case(const CrimeRecord& crime, Verdict verdict) noexcept {
  CaseResult result;
  result.investigation = investigate_crime(crime);
  if (!is_valid_crime(crime) || !is_valid_verdict(verdict)) {
    return result;
  }

  const Verdict recommended = recommended_verdict(crime.type, result.investigation, crime.damage);
  result.verdict = verdict;
  result.judged = true;
  result.just = verdict == recommended;

  const int severity = crime_severity(crime.type);
  int opinion = base_opinion(verdict);
  switch (verdict) {
  case Verdict::Fine:
    result.effects.fine_value = kFinePerSeverity * static_cast<std::uint32_t>(severity);
    break;
  case Verdict::Prison:
    result.effects.prison_days =
        static_cast<std::uint16_t>(kPrisonDaysPerSeverity * static_cast<std::uint16_t>(severity));
    break;
  case Verdict::Beating:
    result.effects.health_damage = kBeatingDamagePerSeverity * static_cast<float>(severity);
    break;
  case Verdict::Acquit:
  case Verdict::Exile:
    break;
  case Verdict::Count:
    break;
  }

  // Убийство: жертва мертва, поэтому дело всегда несёт полный урон здоровью, а
  // изгнание заменяет тюремный срок. Оправдание обвиняемого ничего не наносит:
  // последствия остаются обычными для Acquit.
  const bool murder_conviction = crime.type == CrimeType::Murder && verdict != Verdict::Acquit;
  if (murder_conviction) {
    result.effects.health_damage = 1.0f;
    result.effects.prison_days = 0;
  }

  if (!result.just) {
    // Обида обвиняемого: несправедливый приговор бьёт по мнению сильнее самого
    // наказания. Колония тоже реагирует — см. colony_opinion().
    opinion += kUnjustGrievance;
  }
  result.effects.opinion_delta = to_opinion(opinion);

  int colony = colony_opinion(result.investigation, verdict, recommended);
  if (murder_conviction) {
    colony += kMurderColonyShock;
  }
  result.effects.colony_opinion_delta = to_opinion(colony);
  return result;
}

JusticeSystem::Case* JusticeSystem::find_case(std::uint32_t case_id) noexcept {
  if (case_id >= cases_.size()) {
    return nullptr;
  }
  return &cases_[case_id];
}

const JusticeSystem::Case* JusticeSystem::find_case(std::uint32_t case_id) const noexcept {
  if (case_id >= cases_.size()) {
    return nullptr;
  }
  return &cases_[case_id];
}

std::uint32_t JusticeSystem::record_crime(CrimeRecord crime) {
  if (!is_valid_crime(crime) || cases_.size() >= kNoCase) {
    return kNoCase;
  }
  const std::uint32_t case_id = static_cast<std::uint32_t>(cases_.size());
  cases_.push_back(Case{std::move(crime), CaseResult{}});
  index_case(case_id);
  return case_id;
}

void JusticeSystem::index_case(CaseId case_id) {
  duplicate_index_[crime_hash(cases_[case_id].crime)].push_back(case_id);
}

CaseId JusticeSystem::restore_case(const CrimeRecord& crime, Verdict verdict) {
  if (!is_valid_crime(crime) || !is_valid_verdict(verdict)) {
    return kNoCase;
  }

  // Дедупликация: точное совпадение CrimeRecord ищем только в ведре его хеша.
  const auto found = duplicate_index_.find(crime_hash(crime));
  if (found != duplicate_index_.end()) {
    for (const CaseId candidate : found->second) {
      Case& stored = cases_[candidate];
      if (!same_crime(stored.crime, crime)) {
        continue;
      }
      if (stored.result.judged) {
        // Идемпотентный повтор: то же дело и тот же приговор. Другой приговор —
        // конфликт сейва; восстановление не перезаписывает историю.
        return stored.result.verdict == verdict ? candidate : kNoCase;
      }
      // Дело уже есть, но не разобрано: восстановление выносит сохранённый
      // приговор, новой записи не появляется.
      stored.result = evaluate_case(stored.crime, verdict);
      return candidate;
    }
  }

  if (cases_.size() >= kNoCase) {
    return kNoCase;
  }
  const CaseId case_id = static_cast<CaseId>(cases_.size());
  cases_.push_back(Case{crime, evaluate_case(crime, verdict)});
  index_case(case_id);
  return case_id;
}

const CrimeRecord* JusticeSystem::crime(std::uint32_t case_id) const {
  const Case* stored = find_case(case_id);
  return stored != nullptr ? &stored->crime : nullptr;
}

const CaseResult* JusticeSystem::result(std::uint32_t case_id) const {
  const Case* stored = find_case(case_id);
  if (stored == nullptr || !stored->result.judged) {
    return nullptr;
  }
  return &stored->result;
}

Investigation JusticeSystem::investigate(std::uint32_t case_id) const {
  const Case* stored = find_case(case_id);
  if (stored == nullptr) {
    return Investigation{};
  }
  return investigate_crime(stored->crime);
}

CaseResult JusticeSystem::apply_verdict(std::uint32_t case_id, Verdict verdict) {
  Case* stored = find_case(case_id);
  if (stored == nullptr) {
    return CaseResult{};
  }
  stored->result = evaluate_case(stored->crime, verdict);
  return stored->result;
}

CaseId JusticeSystem::report_assault(EntityId attacker, EntityId victim,
                                     std::vector<EntityId> witnesses, std::vector<DefId> evidence,
                                     float damage, Tick tick) {
  CrimeRecord crime;
  crime.type = CrimeType::Assault;
  crime.accused = attacker;
  crime.victim = victim;
  crime.witnesses = std::move(witnesses);
  crime.evidence = std::move(evidence);
  crime.damage = sanitize_damage(damage);
  crime.tick = tick;
  return record_crime(std::move(crime));
}

CaseId JusticeSystem::report_murder(EntityId attacker, EntityId victim,
                                    std::vector<EntityId> witnesses, std::vector<DefId> evidence,
                                    Tick tick) {
  CrimeRecord crime;
  crime.type = CrimeType::Murder;
  crime.accused = attacker;
  crime.victim = victim;
  crime.witnesses = std::move(witnesses);
  crime.evidence = std::move(evidence);
  // Жертва мертва: урон фиксирован и не зависит от вызывающей стороны.
  crime.damage = 1.0f;
  crime.tick = tick;
  return record_crime(std::move(crime));
}

CaseId JusticeSystem::report_theft(EntityId thief, EntityId victim, std::vector<EntityId> witnesses,
                                   std::vector<DefId> evidence, Tick tick) {
  CrimeRecord crime;
  crime.type = CrimeType::Theft;
  crime.accused = thief;
  crime.victim = victim;
  crime.witnesses = std::move(witnesses);
  crime.evidence = std::move(evidence);
  // Кража не наносит телесного урона: damage фиксирован нулём.
  crime.damage = 0.0f;
  crime.tick = tick;
  return record_crime(std::move(crime));
}

CaseResult JusticeSystem::auto_trial(CaseId case_id) {
  Case* stored = find_case(case_id);
  if (stored == nullptr) {
    return CaseResult{};
  }
  stored->result = evaluate_case(stored->crime, recommended_verdict(stored->crime));
  return stored->result;
}

std::size_t JusticeSystem::tribunal() {
  std::size_t judged = 0;
  for (Case& stored : cases_) {
    if (stored.result.judged) {
      continue;
    }
    stored.result = evaluate_case(stored.crime, recommended_verdict(stored.crime));
    if (stored.result.judged) {
      ++judged;
    }
  }
  return judged;
}

} // namespace nd
