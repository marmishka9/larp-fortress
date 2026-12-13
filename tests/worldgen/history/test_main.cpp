// tests/worldgen/history/test_main.cpp — fallback-main для зоны
// tests/worldgen/history/**.
//
// Компилируется только без Catch2 (встроенный mini-раннер), см.
// tests/worldgen/history/CMakeLists.txt. При наличии Catch2 main даёт
// Catch2::Catch2WithMain, а этот файл в цели не используется.

#if defined(NEON_TESTS_MINI_RUNNER) && !defined(NEON_TESTS_USE_CATCH2)

#include "mini_test.hpp"

int main() {
  return ndtest::run_all();
}

#endif
