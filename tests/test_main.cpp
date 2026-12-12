// tests/test_main.cpp — fallback-main для тестового каркаса (T0.11).
//
// Зона: tests/** (tester, AGENTS.md §2).
//
// Компилируется только когда Catch2 недоступен (NEON_TESTS_MINI_RUNNER):
// при наличии Catch2 main даёт Catch2::Catch2WithMain, а этот файл в
// `neon_tests` не добавляется (см. tests/CMakeLists.txt).
//
// Никакой логики тестов здесь нет: только запуск реестра mini-раннера.

#if defined(NEON_TESTS_MINI_RUNNER) && !defined(NEON_TESTS_USE_CATCH2)

#include "mini_test.hpp"

int main() {
  return ndtest::run_all();
}

#endif
