#pragma once

// ---------------------------------------------------------------------------
// src/sim/justice/justice.hpp — правосудие: преступления, следствие и приговор
// (M5-JUSTICE-01).
//
// Зона: src/sim/justice/** (AGENTS.md §2). Контракты: include/contracts/core.hpp
// (EntityId, DefId, Tick, kNoEntity, kInvalidDef). Чужих заголовков модуль не
// включает: правосудие не знает про ECS, предметы и граф отношений — оно
// принимает участников как EntityId и возвращает чистые последствия
// (docs/SPEC.md §6.5: «Правосудие: кражи, драки, убийства, наказания, тюрьма,
// изгнание; справедливость влияет на стресс и репутацию»).
//
// Модель:
//   1. Преступление (CrimeRecord) фиксирует тип, обвиняемого, жертву,
//      свидетелей, улики и тик события. Запись валидируется при сохранении
//      (record_crime): невалидные участники, дубликаты и переполнение
//      kMaxWitnesses / kMaxEvidence отвергаются целиком.
//   2. Следствие (investigate_crime) — чистая функция от записи: вес типа
//      преступления + вес каждого свидетеля и каждой улики, зажатый в
//      0..kMaxSuspicion. Подозрение ниже kGuiltThreshold означает
//      InvestigationOutcome::Insufficient.
//   3. Приговор (Verdict) имеет стабильный порядок строгости
//      Acquit < Fine < Beating < Prison < Exile. Рекомендуемый приговор
//      (recommended_verdict) детерминированно выводится из типа преступления и
//      результата следствия; при нехватке улик — только Acquit.
//   4. Последствия (VerdictEffects) — мнение обвиняемого о колонии,
//      длительность заключения, урон от порки, штраф и сдвиг мнения колонии о
//      самом приговоре. Несправедливый приговор (не совпал с рекомендованным)
//      снижает мнение колонии: сильнее всего — осуждение невиновного.
//
// Детерминизм: никакого RNG, скрытых таймеров и адресно-зависимых обходов.
// Одинаковые входы дают побайтово одинаковый CaseResult. Собственная память
// модуля — список дел и индекс дедупликации restore_case() (M34-JUSTICE-05);
// следствие и приговор аллоцируют 0 байт, поэтому 1000 дел укладываются в
// бюджет 2 мс Debug (acceptance задачи).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// Сколько свидетелей и улик допускает одно дело. Лимит держит CrimeRecord
// компактным и не даёт «делу века» из сотни записей раздувать следствие.
// kMaxEvidence — жёсткий предел для всех типов, включая Theft (M44-JUSTICE-07):
// запись с большим числом улик невалидна и не сохраняется. Для Theft повторы
// DefId разрешены в пределах этого лимита. Повторы считаются отдельными
// уликами (каждое вхождение), а не сворачиваются в количество предметов (qty):
// это принятое решение D-003, источник краж D-016 передаёт ровно 1 улику.
// kMaxEvidence = 8 согласован с sidecar v11, где evidence_count пишется как u8
// (D-003/D-017): поднимать предел без u16 counts и новой версии sidecar нельзя.
inline constexpr std::size_t kMaxWitnesses = 8;
inline constexpr std::size_t kMaxEvidence = 8;
static_assert(kMaxEvidence <= 255,
              "sidecar v11 stores evidence_count as u8; raising kMaxEvidence requires "
              "u16 counts and a new sidecar version (D-003, D-017)");

// Шкала подозрения 0..100 (как opinion в контрактах). Порог вины — 50:
// ниже следствие считает доказательств недостаточными.
inline constexpr int kMaxSuspicion = 100;
inline constexpr int kGuiltThreshold = 50;
// С этого подозрения тяжкое преступление (Assault) заслуживает изгнания.
inline constexpr int kExileSuspicion = 90;
// Нападение с уроном не меньше этой доли здоровья жертвы (0..1) тоже тянет
// на изгнание, даже если свидетелей/улик хватило только на порог вины.
inline constexpr float kExileDamage = 0.5f;
inline constexpr int kWitnessWeight = 12;  // вклад одного свидетеля
inline constexpr int kEvidenceWeight = 20; // вклад одной улики
// Свидетель кражи — прямой очевидец: одного показания достаточно, чтобы
// перевести кражу через порог вины (15 + 35 = 50). Для прочих типов действует
// общий kWitnessWeight; вес улики kEvidenceWeight един для всех типов.
// Менять kTheftWitnessWeight можно только новой записью D-0NN (D-003).
inline constexpr int kTheftWitnessWeight = 35;

// Тип преступления. Значения стабильны для save/replay: добавлять перед
// Count, не перенумеровывать.
enum class CrimeType : std::uint8_t {
  Assault = 0,      // драка/нападение
  Theft = 1,        // кража
  Trespass = 2,     // проникновение / порча чужого
  Disobedience = 3, // неподчинение приказу
  Murder = 4,       // убийство (жертва мертва, damage = 1.0)
  Count = 5,
};

constexpr bool is_valid_crime_type(CrimeType type) noexcept {
  return static_cast<std::uint8_t>(type) < static_cast<std::uint8_t>(CrimeType::Count);
}

// Стабильные имена для отладки/логов. Порядок совпадает с CrimeType.
constexpr const char* crime_type_name(CrimeType type) noexcept {
  switch (type) {
  case CrimeType::Assault:
    return "assault";
  case CrimeType::Theft:
    return "theft";
  case CrimeType::Trespass:
    return "trespass";
  case CrimeType::Disobedience:
    return "disobedience";
  case CrimeType::Murder:
    return "murder";
  case CrimeType::Count:
    break;
  }
  return "unknown";
}

// Базовая тяжесть преступления (1..3): множитель штрафа, срока и урона.
// Убийство — максимальная тяжесть (3), как самое тяжкое из преступлений.
constexpr std::uint8_t crime_severity(CrimeType type) noexcept {
  switch (type) {
  case CrimeType::Murder:
  case CrimeType::Assault:
    return 3;
  case CrimeType::Theft:
    return 2;
  case CrimeType::Trespass:
  case CrimeType::Disobedience:
    return 1;
  case CrimeType::Count:
    break;
  }
  return 1;
}

// Одно зафиксированное дело. `witnesses` и `evidence` — прямые участники и
// предметные улики; `evidence` хранит DefId ItemDef'ов (оружие, украденное
// имущество), 0 недопустим. Список улик укладывается в kMaxEvidence для всех
// типов. Для Theft повторы DefId в `evidence` допустимы: каждое вхождение
// считается отдельной уликой. Для остальных типов улики обязаны быть
// уникальными. `damage`
// — зафиксированный урон жертве как доля здоровья 0..1 (только для нападений;
// 0 у прочих дел). `tick` — детерминированная метка события, её передаёт
// вызывающая сторона.
struct CrimeRecord {
  CrimeType type = CrimeType::Disobedience;
  EntityId accused = kNoEntity;
  EntityId victim = kNoEntity;
  std::vector<EntityId> witnesses;
  std::vector<DefId> evidence;
  float damage = 0.0f;
  Tick tick = 0;
};

// Идентификатор дела внутри JusticeSystem (0-based). Неизвестный/отклонённый
// номер — JusticeSystem::kNoCase.
using CaseId = std::uint32_t;

// Итог следствия. `witness_count`/`evidence_count` — сколько валидных записей
// реально учтено (дубликаты и мусор не считаются).
enum class InvestigationOutcome : std::uint8_t {
  Guilty = 0,
  Insufficient = 1,
  Count = 2,
};

constexpr const char* investigation_outcome_name(InvestigationOutcome outcome) noexcept {
  switch (outcome) {
  case InvestigationOutcome::Guilty:
    return "guilty";
  case InvestigationOutcome::Insufficient:
    return "insufficient";
  case InvestigationOutcome::Count:
    break;
  }
  return "insufficient";
}

struct Investigation {
  std::uint8_t suspicion = 0; // 0..100
  std::uint8_t witness_count = 0;
  std::uint8_t evidence_count = 0;
  InvestigationOutcome outcome = InvestigationOutcome::Insufficient;
};

// Приговор. Порядок значений НЕ порядок строгости: его задаёт
// verdict_severity(), чтобы save-формат не зависел от тяжести наказания.
enum class Verdict : std::uint8_t {
  Fine = 0,
  Prison = 1,
  Beating = 2,
  Exile = 3,
  Acquit = 4,
  Count = 5,
};

constexpr bool is_valid_verdict(Verdict verdict) noexcept {
  return static_cast<std::uint8_t>(verdict) < static_cast<std::uint8_t>(Verdict::Count);
}

constexpr const char* verdict_name(Verdict verdict) noexcept {
  switch (verdict) {
  case Verdict::Fine:
    return "fine";
  case Verdict::Prison:
    return "prison";
  case Verdict::Beating:
    return "beating";
  case Verdict::Exile:
    return "exile";
  case Verdict::Acquit:
    return "acquit";
  case Verdict::Count:
    break;
  }
  return "acquit";
}

// Строгость приговора: Acquit 0, Fine 1, Beating 2, Prison 3, Exile 4.
constexpr std::uint8_t verdict_severity(Verdict verdict) noexcept {
  switch (verdict) {
  case Verdict::Acquit:
    return 0;
  case Verdict::Fine:
    return 1;
  case Verdict::Beating:
    return 2;
  case Verdict::Prison:
    return 3;
  case Verdict::Exile:
    return 4;
  case Verdict::Count:
    break;
  }
  return 0;
}

// --- таблица последствий ---------------------------------------------------
// Базовый сдвиг мнения обвиняемого о колонии по приговору.
inline constexpr int kOpinionAcquit = 5;
inline constexpr int kOpinionFine = -5;
inline constexpr int kOpinionBeating = -10;
inline constexpr int kOpinionPrison = -15;
inline constexpr int kOpinionExile = -40;
// Штраф и срок растут с тяжестью преступления.
inline constexpr std::uint32_t kFinePerSeverity = 120;     // единиц ценности
inline constexpr std::uint16_t kPrisonDaysPerSeverity = 4; // игровых дней
inline constexpr float kBeatingDamagePerSeverity = 0.06f;  // доля здоровья 0..1
// Сдвиг мнения колонии о приговоре. Справедливый приговор укрепляет доверие.
inline constexpr int kJustColonyOpinion = 5;
inline constexpr int kUnjustColonyOpinionHarsh = -20;    // строже рекомендованного
inline constexpr int kUnjustColonyOpinionLenient = -10;  // мягче рекомендованного
inline constexpr int kUnjustColonyOpinionInnocent = -30; // осуждён невиновный
// Убийство потрясает колонию сильнее любого другого дела: даже справедливое
// изгнание убийцы оставляет горький след в мнении колонии о приговоре.
inline constexpr int kMurderColonyShock = -25;
// Обида обвиняемого за несправедливый приговор добавляется к его мнению.
inline constexpr int kUnjustGrievance = -10;

// Последствия приговора. Не применяются к миру напрямую: sim/relations и
// потребности читают поля и решают, куда их записать (мнение, Health, тюрьма).
struct VerdictEffects {
  std::int16_t opinion_delta = 0;        // мнение обвиняемого о колонии, -100..100
  std::uint16_t prison_days = 0;         // 0 = без заключения
  float health_damage = 0.0f;            // 0..1, урон от порки
  std::uint32_t fine_value = 0;          // штраф в абстрактных единицах ценности
  std::int16_t colony_opinion_delta = 0; // мнение колонии о самом приговоре
};

// Результат разбора дела. `judged` = false, пока приговор не вынесен (или если
// передан невалидный Verdict). `just` — приговор совпал с рекомендованным.
struct CaseResult {
  Investigation investigation;
  Verdict verdict = Verdict::Acquit;
  VerdictEffects effects;
  bool judged = false;
  bool just = false;
};

// Валидна ли запись как дело: известный тип, обвиняемый и жертва заданы и
// различны, свидетели в пределах kMaxWitnesses без невалидных значений и
// дубликатов. Улики: kInvalidDef недопустим всегда; список ограничен
// kMaxEvidence для всех типов; для Theft повторы разрешены в пределах лимита,
// для остальных типов улики обязаны быть уникальными. Пустой список
// свидетелей/улик допустим (следствие решит, что доказательств мало).
bool is_valid_crime(const CrimeRecord& crime) noexcept;

// Следствие: чистая функция от записи. Невалидная запись даёт подозрение 0 и
// Insufficient. Учитываются только валидные свидетели и не больше kMaxEvidence
// записей улик. Для Theft каждое вхождение улики считается (повторы), для
// остальных типов повтор не считается дважды.
Investigation investigate_crime(const CrimeRecord& crime) noexcept;

// Рекомендованный приговор: при Insufficient — Acquit; иначе Murder -> Exile,
// Assault -> Exile при suspicion >= kExileSuspicion, иначе Beating;
// Theft/Trespass -> Fine; Disobedience -> Prison.
Verdict recommended_verdict(CrimeType type, const Investigation& investigation) noexcept;

// То же, но с учётом урона: доказанное нападение с damage >= kExileDamage
// заслуживает Exile независимо от подозрения. Для остальных типов damage
// игнорируется. damage == 0 даёт результат 2-аргументной версии.
Verdict recommended_verdict(CrimeType type, const Investigation& investigation,
                            float damage) noexcept;

// Рекомендованный приговор по записанному делу: следствие по crime плюс
// тяжесть/урон из записи. Чистая функция, идёт в auto_trial().
Verdict recommended_verdict(const CrimeRecord& crime) noexcept;

// Полный разбор дела: следствие, сверка приговора с рекомендованным и
// последствия. Чистая функция; невалидный Verdict даёт judged = false и
// нулевые последствия. Справедливость приговора считается до применения
// последствий, чтобы несправедливый приговор всегда оставлял след в мнении.
CaseResult evaluate_case(const CrimeRecord& crime, Verdict verdict) noexcept;

// Система правосудия поселения: хранит дела и их приговоры.
//
// Владение: JusticeSystem владеет записями и результатами. Указатели из
// crime()/result() заимствованные и живут до следующего record_crime()/
// restore_case()/clear(). apply_verdict() перезаписывает результат дела;
// повторный приговор разрешён (апелляция) и детерминирован — он не зависит от
// истории.
class JusticeSystem {
public:
  static constexpr std::uint32_t kNoCase = 0xFFFFFFFFu;

  // Сохраняет дело. Возвращает его номер (0-based) или kNoCase, если запись
  // невалидна или дел уже kNoCase штук (переполнение номера).
  std::uint32_t record_crime(CrimeRecord crime);

  std::size_t case_count() const noexcept {
    return cases_.size();
  }

  // Возвращает nullptr для неизвестного номера.
  const CrimeRecord* crime(std::uint32_t case_id) const;
  const CaseResult* result(std::uint32_t case_id) const;

  // Следствие по сохранённому делу; неизвестный номер — пустое Insufficient.
  Investigation investigate(std::uint32_t case_id) const;

  // Выносит приговор, сохраняет и возвращает результат. Неизвестный номер —
  // CaseResult с judged = false и нулевыми последствиями.
  CaseResult apply_verdict(std::uint32_t case_id, Verdict verdict);

  // Регистрирует нападение как дело типа Assault. Участники, свидетели и
  // улики проверяются record_crime(); невалидная запись (нет участников,
  // дубликаты, переполнение лимитов) возвращает kNoCase и не сохраняется.
  // damage зажимается в 0..1 (NaN/отрицательный -> 0).
  CaseId report_assault(EntityId attacker, EntityId victim, std::vector<EntityId> witnesses,
                        std::vector<DefId> evidence, float damage, Tick tick);

  // Регистрирует убийство как дело типа Murder. Жертва мертва, поэтому урон
  // фиксируется максимальным (damage = 1.0), а приговор при доказанной вине —
  // изгнание. Участники, свидетели и улики проверяются record_crime();
  // невалидная запись возвращает kNoCase и не сохраняется.
  CaseId report_murder(EntityId attacker, EntityId victim, std::vector<EntityId> witnesses,
                       std::vector<DefId> evidence, Tick tick);

  // Регистрирует кражу как дело типа Theft (M41-JUSTICE-06, M44-JUSTICE-07).
  // Кража — имущественное преступление без телесного урона: damage всегда 0,
  // а свидетели и улики (украденное имущество) передаются вызывающей стороной.
  // Для Theft улики могут повторяться (каждое вхождение считается), но их
  // число, как и для остальных типов, не должно превышать kMaxEvidence;
  // kInvalidDef по-прежнему недопустим. Участники и прочие правила проверяются
  // record_crime(); невалидная запись (нет участников, совпадение обвиняемого и
  // жертвы, дубликаты/переполнение свидетелей, переполнение улик, kInvalidDef
  // в уликах) возвращает kNoCase и не сохраняется.
  CaseId report_theft(EntityId thief, EntityId victim, std::vector<EntityId> witnesses,
                      std::vector<DefId> evidence, Tick tick);

  // Автоматический суд по сохранённому делу: следствие + рекомендованный
  // приговор. Осуждённому выносит Fine/Prison/Beating/Exile, при недостатке
  // улик или невиновности — Acquit. Результат сохраняется (result()) и
  // возвращается; неизвестный номер — CaseResult с judged = false.
  CaseResult auto_trial(CaseId case_id);

  // Автоматически судит все ещё не разобранные дела в порядке регистрации.
  // Возвращает число вынесенных приговоров; уже вынесенные (включая
  // апелляции) не пересматривает. Детерминирован.
  std::size_t tribunal();

  // Восстанавливает дело из сохранения вместе с уже вынесенным приговором
  // (M34-JUSTICE-05). Валидирует запись (is_valid_crime) и приговор
  // (is_valid_verdict); невалидный вход возвращает kNoCase и ничего не меняет.
  // Для валидного входа сохраняет crime как есть (без санитизации damage: сейв
  // обязан пережить round-trip) и result = evaluate_case(crime, verdict) с
  // judged = true.
  //
  // Не дублирует дела: если точно такое же дело (все поля CrimeRecord) уже
  // сохранено, новый номер не создаётся.
  //   * уже разобрано тем же приговором — возвращается существующий CaseId;
  //   * уже разобрано другим приговором — kNoCase (конфликт сейва, запись не
  //     перезаписывается);
  //   * ещё не разобрано — ему выносится verdict, возвращается его CaseId.
  // Перечисление для сейва: case_count() и crime(id)/result(id) по номерам
  // 0..case_count()-1; result(id) == nullptr означает «ещё не разобрано».
  CaseId restore_case(const CrimeRecord& crime, Verdict verdict);

  void clear() noexcept {
    cases_.clear();
    duplicate_index_.clear();
  }

private:
  struct Case {
    CrimeRecord crime;
    CaseResult result;
  };

  Case* find_case(std::uint32_t case_id) noexcept;
  const Case* find_case(std::uint32_t case_id) const noexcept;

  // Индекс дедупликации restore_case(): хеш CrimeRecord -> номера дел с таким
  // хешем. Точное совпадение проверяется по самим полям, коллизии безопасны.
  // Нужен, чтобы 1000 восстановленных дел укладывались в бюджет 2 мс Debug без
  // квадратичного перебора уже сохранённых дел.
  void index_case(CaseId case_id);

  std::vector<Case> cases_;
  std::unordered_map<std::uint64_t, std::vector<CaseId>> duplicate_index_;
};

} // namespace nd
