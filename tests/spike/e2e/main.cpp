// tests/spike/e2e/main.cpp — вход e2e-теста (SPK-E2E-01).
//
// Зона: tests/spike/e2e/** (tester, AGENTS.md §2).
//
// Путь к бинарнику spike приходит аргументом argv[1] (CTest передаёт
// $<TARGET_FILE:spike>). Свой main нужен в обоих режимах: Catch2::Catch2WithMain
// не даёт перехватить argv, а путь к бинарнику нельзя отдавать парсеру Catch2 —
// он принял бы его за test spec и отфильтровал все тесты.
//
// Без бинарника тесты бессмысленны, поэтому явная ошибка вместо «зелёного»
// прогона вхолостую.

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include "support.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_session.hpp>
#else
#include "mini_test.hpp"
#endif

int main(int argc, char** argv) {
  nd_e2e::set_spike_path(argc > 1 ? std::string(argv[1]) : std::string());

  if (nd_e2e::spike_path().empty()) {
    std::fprintf(stderr, "spike_e2e: ожидается путь к бинарнику spike аргументом\n");
    return 1;
  }

  std::error_code ignored;
  if (!std::filesystem::exists(nd_e2e::spike_path(), ignored)) {
    std::fprintf(stderr, "spike_e2e: бинарник не найден: %s\n", nd_e2e::spike_path().c_str());
    return 1;
  }

#if defined(NEON_TESTS_USE_CATCH2)
  Catch::Session session;
  const char* catch_argv[] = {argv[0]};
  session.applyCommandLine(1, catch_argv);
  return session.run();
#else
  return ndtest::run_all();
#endif
}
