// tests/industry/machines/test_main.cpp — fallback-main для зоны
// tests/industry/machines/**.
//
// Компилируется только без Catch2 (встроенный mini-раннер), см.
// tests/industry/machines/CMakeLists.txt. При наличии Catch2 main даёт
// Catch2::Catch2WithMain, а этот файл в цель не добавляется.

#if defined(NEON_TESTS_MINI_RUNNER) && !defined(NEON_TESTS_USE_CATCH2)

#include "mini_test.hpp"

int main() {
  return ndtest::run_all();
}

#endif
