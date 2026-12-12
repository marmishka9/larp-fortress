// tests/modding/lua/test_lua_mod_host.cpp — тесты задачи M10-LUA-01.
//
// Зона: tests/modding/lua/** (AGENTS.md §2). Моды пишутся во временный каталог
// (std::filesystem::temp_directory_path), наружу ничего не уходит.
//
// Покрытие:
//   * temp-мод (init.lua) с on_tick/on_event: повторный вызов видит накопленное
//     состояние мода, аргументы LuaValue (nil/bool/int/float/string) доходят;
//   * ошибка хука логируется и не роняет процесс (last_error, следующий вызов
//     снова работает);
//   * sandbox: io/os/package/debug/dofile/loadfile/require = nil, base/
//     string/table/math/utf8/coroutine доступны, load не выпускает из песочницы;
//   * os.execute из мода не выполняется (маркер-файл не появляется);
//   * бесконечный цикл прерывается по бюджету инструкций и не вешает тест,
//     бюджет на следующий вызов взводится заново;
//   * синтаксическая ошибка -> load_mod false и непустой last_error();
//   * отсутствующий путь -> false; загрузка одиночного .lua-файла работает.
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-LUA-01 --target modding_lua modding_lua_tests -j
//   ctest --test-dir build/tasks/M10-LUA-01 -R modding_lua --output-on-failure

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "lua_mod_host.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

namespace fs = std::filesystem;

// Временный каталог мода; убирается в деструкторе даже после REQUIRE-провала.
struct TempModDir {
  fs::path path;

  explicit TempModDir(std::string_view name) {
    path = fs::temp_directory_path() / (std::string("neon_modding_lua_") + std::string(name));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }

  ~TempModDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }

  TempModDir(const TempModDir&) = delete;
  TempModDir& operator=(const TempModDir&) = delete;
};

void write_file(const fs::path& path, std::string_view text) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << text;
}

nd::LuaValue value_of(nd::LuaValue::Scalar scalar) {
  nd::LuaValue value;
  value.value = std::move(scalar);
  return value;
}

nd::LuaValue integer(std::int64_t number) {
  return value_of(number);
}

// Инструкция бюджета: мод не должен вешать тест дольше этого предела.
using SteadyClock = std::chrono::steady_clock;

} // namespace

TEST_CASE("modding lua: hooks accumulate state and convert arguments", "[modding][lua]") {
  TempModDir directory("hooks");
  write_file(directory.path / "init.lua", R"LUA(
calls = 0
function on_tick(step)
  calls = calls + step
end
function on_event(kind, flag, ratio, label)
  if kind ~= "build" then error("string arg: " .. tostring(kind)) end
  if flag ~= true then error("bool arg") end
  if ratio ~= 0.5 then error("float arg: " .. tostring(ratio)) end
  if label ~= "abc" then error("label arg: " .. tostring(label)) end
  if calls ~= 3 then error("counter: " .. tostring(calls)) end
end
function on_job(missing)
  if missing ~= nil then error("nil arg is not nil") end
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  REQUIRE(host.last_error().empty());

  host.call_hook("on_tick", {integer(1)});
  REQUIRE(host.last_error().empty());

  const nd::LuaArgs event_args = {value_of(std::string("build")), value_of(true), value_of(0.5),
                                  value_of(std::string("abc"))};

  // calls == 1, а on_event ждёт 3: ошибка мода изолирована, хост жив.
  host.call_hook("on_event", event_args);
  CHECK_FALSE(host.last_error().empty());

  // Состояние мода накопилось между вызовами: 1 + 2 == 3.
  host.call_hook("on_tick", {integer(2)});
  CHECK(host.last_error().empty());
  host.call_hook("on_event", event_args);
  CHECK(host.last_error().empty());

  // nil-аргумент доходит как nil.
  host.call_hook("on_job", {nd::LuaValue{}});
  CHECK(host.last_error().empty());
}

TEST_CASE("modding lua: sandbox hides io/os/package/debug and keeps libraries", "[modding][lua]") {
  TempModDir directory("sandbox");
  const std::string marker = (directory.path / "os_execute_ran").string();
  // Маркер вставляется long-bracket строкой Lua: temp-путь не содержит "]]".
  const std::string script_head = R"LUA(
function on_event()
  if io ~= nil then error("io is visible") end
  if os ~= nil then error("os is visible") end
  if package ~= nil then error("package is visible") end
  if debug ~= nil then error("debug is visible") end
  if dofile ~= nil then error("dofile is visible") end
  if loadfile ~= nil then error("loadfile is visible") end
  if require ~= nil then error("require is visible") end
  if _G ~= _ENV then error("_G is not the sandbox env") end
  local marker = [[)LUA";
  const std::string script_tail = R"LUA(]]
  if os ~= nil and os.execute ~= nil then
    os.execute("touch " .. marker)
  end
end
function on_tick()
  for _, name in ipairs({"string", "table", "math", "utf8", "coroutine"}) do
    if _ENV[name] == nil then error("missing library: " .. name) end
  end
  local chunk = load("if io ~= nil then error('io via load') end return 42")
  if chunk == nil then error("load returned nil") end
  if chunk() ~= 42 then error("load escaped the sandbox") end
end
)LUA";
  write_file(directory.path / "init.lua", script_head + marker + script_tail);

  std::error_code ec;
  REQUIRE_FALSE(fs::exists(marker, ec));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  REQUIRE(host.last_error().empty());

  host.call_hook("on_event", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());

  // os.execute не выполнился: до выполнения просто не дошло (os == nil).
  CHECK_FALSE(fs::exists(marker, ec));
}

TEST_CASE("modding lua: instruction budget aborts an infinite hook", "[modding][lua]") {
  TempModDir directory("budget");
  write_file(directory.path / "init.lua", R"LUA(
work = 0
function on_tick()
  for i = 1, 2000 do
    work = work + 1
  end
end
function on_event()
  while true do end
end
function on_job()
  if work ~= 4000 then error("work: " .. tostring(work)) end
end
)LUA");

  nd::LuaModHost host;
  const std::int64_t budget = 1000;
  host.set_instruction_budget(static_cast<std::uint64_t>(budget));
  REQUIRE(host.load_mod(directory.path.string()));

  const SteadyClock::time_point started = SteadyClock::now();
  host.call_hook("on_event", {});
  const auto elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - started).count();
  CHECK_FALSE(host.last_error().empty());
  CHECK(host.last_error().find("instruction budget") != std::string::npos);
  CHECK(elapsed_ms < 5000);

  // Бюджет взводится заново: после снятия лимита конечный хук снова работает,
  // а прежний маленький бюджет не «доъедает» следующий вызов.
  host.set_instruction_budget(1'000'000);
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_job", {});
  CHECK(host.last_error().empty());
}

TEST_CASE("modding lua: syntax error and missing path fail cleanly", "[modding][lua]") {
  TempModDir directory("broken");
  write_file(directory.path / "init.lua", "function on_tick( end\n");

  nd::LuaModHost host;
  CHECK_FALSE(host.load_mod(directory.path.string()));
  CHECK_FALSE(host.last_error().empty());

  CHECK_FALSE(host.load_mod((directory.path / "absent").string()));
  CHECK_FALSE(host.last_error().empty());

  CHECK_FALSE(host.load_mod(std::string_view{}));
  CHECK_FALSE(host.last_error().empty());
}

TEST_CASE("modding lua: a single .lua file is a valid mod", "[modding][lua]") {
  TempModDir directory("file");
  const fs::path mod_file = directory.path / "standalone.lua";
  write_file(mod_file, R"LUA(
events = 0
function on_event()
  events = events + 1
end
function on_job()
  if events ~= 2 then error("events: " .. tostring(events)) end
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(mod_file.string()));
  REQUIRE(host.last_error().empty());

  host.call_hook("on_event", {});
  host.call_hook("on_event", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_job", {});
  CHECK(host.last_error().empty());
}
