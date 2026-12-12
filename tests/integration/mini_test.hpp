#pragma once

// ---------------------------------------------------------------------------
// tests/integration/mini_test.hpp — минимальный fallback-раннер (T0.11).
//
// Зачем: Catch2 ставится из системы или через FetchContent; если сети нет и
// Catch2 не установлен, тесты всё равно должны собираться и запускаться.
// Здесь повторено узкое подмножество Catch2, которым пользуются тесты зоны
// tester: TEST_CASE + REQUIRE/CHECK + REQUIRE_FALSE/CHECK_FALSE.
//
// Не расширять без нужды: основной фреймворк — Catch2. Всё, что здесь
// появится, должно совпадать по смыслу с Catch2, иначе тесты начнут вести
// себя по-разному в двух режимах.
//
// Зона: tests/integration/** (tester, AGENTS.md §2).
// ---------------------------------------------------------------------------

#include <cstdio>
#include <exception>
#include <string>
#include <vector>

namespace ndtest {

struct Failure {
  std::string message;
};

struct TestCase {
  const char* name = nullptr;
  void (*fn)() = nullptr;
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> cases;
  return cases;
}

inline int& check_failures() {
  static int failures = 0;
  return failures;
}

struct Registrar {
  Registrar(const char* name, void (*fn)()) {
    registry().push_back(TestCase{name, fn});
  }
};

// Одна проверка. `fatal` (REQUIRE) бросает Failure и обрывает текущий тест,
// нефатальная (CHECK) продолжает выполнение.
inline void check(bool value, const char* expression, const char* file, int line, bool fatal) {
  if (value) {
    return;
  }
  ++check_failures();
  std::string message = std::string(file);
  message += ':';
  message += std::to_string(line);
  message += ": проверка не прошла: ";
  message += expression;
  if (fatal) {
    throw Failure{message};
  }
  std::fprintf(stderr, "  %s\n", message.c_str());
}

inline int run_all() {
  int failed_cases = 0;
  for (const TestCase& test : registry()) {
    check_failures() = 0;
    try {
      test.fn();
    } catch (const Failure& failure) {
      std::fprintf(stderr, "  %s\n", failure.message.c_str());
    } catch (const std::exception& error) {
      ++check_failures();
      std::fprintf(stderr, "  исключение: %s\n", error.what());
    } catch (...) {
      ++check_failures();
      std::fprintf(stderr, "  неизвестное исключение\n");
    }

    if (check_failures() == 0) {
      std::printf("[ ok ] %s\n", test.name);
    } else {
      std::printf("[fail] %s (%d проверок)\n", test.name, check_failures());
      ++failed_cases;
    }
  }

  const auto total = static_cast<int>(registry().size());
  if (failed_cases == 0) {
    std::printf("все тесты прошли: %d\n", total);
    return 0;
  }
  std::printf("провалено тестов: %d из %d\n", failed_cases, total);
  return 1;
}

} // namespace ndtest

#define ND_TEST_CONCAT_INNER(a, b) a##b
#define ND_TEST_CONCAT(a, b) ND_TEST_CONCAT_INNER(a, b)

// TEST_CASE("имя", "[теги]") — теги игнорируются, имя сохраняется.
#define TEST_CASE(name, ...)                                                                       \
  static void ND_TEST_CONCAT(nd_test_fn_, __LINE__)();                                             \
  static ::ndtest::Registrar ND_TEST_CONCAT(nd_test_reg_, __LINE__)(                               \
      name, &ND_TEST_CONCAT(nd_test_fn_, __LINE__));                                               \
  static void ND_TEST_CONCAT(nd_test_fn_, __LINE__)()

#define REQUIRE(expression) ::ndtest::check((expression), #expression, __FILE__, __LINE__, true)
#define CHECK(expression) ::ndtest::check((expression), #expression, __FILE__, __LINE__, false)
#define REQUIRE_FALSE(expression)                                                                  \
  ::ndtest::check(!(expression), "!(" #expression ")", __FILE__, __LINE__, true)
#define CHECK_FALSE(expression)                                                                    \
  ::ndtest::check(!(expression), "!(" #expression ")", __FILE__, __LINE__, false)
