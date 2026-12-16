extends SceneTree
## M42-INT-01 / M47-MAIN-UPKEEP (D-020): headless-проба витрины для ревью
## содержания культуры и выпаса.
##
## Гоняет главный символ (NeonDepths) по 1200 тиков = одни игровые сутки и раз в
## сутки печатает строку с pop/food/starving/sc_grazed/sc_culture_upkeep/
## sc_herders + deaths/migrants/raids/sc_tamed (атрибуция колебаний населения,
## action 1 ревью M42-INT-01.8480ed5) и закрытием/открытием мест культуры
## (счётчики sc_culture_opened/sc_culture_closed + строки event_log).
## По умолчанию 50 суток = 60000 тиков. Печатает полный вывод без фильтров;
## при одинаковом --seed прогон детерминирован.
##
## Запуск:
##   godot --headless --path godot --script "$PWD/scripts/probe_m42_culture.gd"
##   ... -- --days=60 --seed=20261213

const TICKS_PER_DAY := 1200
const DEFAULT_DAYS := 50
const DEFAULT_SEED := 20261213

func _initialize() -> void:
	var days := DEFAULT_DAYS
	var seed_value := DEFAULT_SEED
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--days="):
			days = int(arg.substr("--days=".length()))
		elif arg.begins_with("--seed="):
			seed_value = int(arg.substr("--seed=".length()))
	if days <= 0:
		print("probe: --days must be > 0")
		quit(2)
		return
	var sim: Variant = ClassDB.instantiate("NeonDepths")
	if sim == null:
		print("probe: NeonDepths class is not registered")
		quit(1)
		return
	sim.call("start_demo", seed_value)
	var prev_closed := 0
	var prev_opened := 0
	for day in range(1, days + 1):
		sim.call("tick", TICKS_PER_DAY)
		var status: Dictionary = sim.call("get_status")
		var closed := int(status.get("sc_culture_closed", 0))
		var opened := int(status.get("sc_culture_opened", 0))
		print("[probe] day=%d tick=%d pop=%d food=%d starving=%d grazed=%d upkeep=%s herders=%d deaths=%d migrants=%d raids=%d sc_tamed=%d active=%d debt=%d opened=%d closed=%d" % [
			day,
			int(status["tick"]),
			int(status["sc_population"]),
			int(status["sc_food"]),
			int(status["sc_starving"]),
			int(status["sc_grazed"]),
			str(status["sc_culture_upkeep"]),
			int(status["sc_herders"]),
			int(status["sc_deaths"]),
			int(status["sc_migrants"]),
			int(status["sc_raid_survived"]),
			int(status["sc_tamed"]),
			int(status.get("sc_culture_active", 0)),
			int(status.get("sc_culture_upkeep_debt", 0)),
			opened,
			closed,
		])
		if closed > prev_closed or opened > prev_opened:
			var log: Variant = status.get("event_log", [])
			if log is Array:
				for line in log:
					var text := str(line)
					if text.find("культура:") >= 0:
						print("[probe] day=%d venue: %s" % [day, text])
		prev_closed = closed
		prev_opened = opened
	quit(0)
