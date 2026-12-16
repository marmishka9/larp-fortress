extends SceneTree
## M42-INT-01: headless-проба витрины для ревью содержания культуры и выпаса.
##
## Гоняет главный символ (NeonDepths) по 1200 тиков = одни игровые сутки и раз в
## сутки печатает строку с pop/food/starving/sc_grazed/sc_culture_upkeep/
## sc_herders. По умолчанию 50 суток = 60000 тиков (порог из ревью
## M42-INT-01.6a9b264, action 1).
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
	for day in range(1, days + 1):
		sim.call("tick", TICKS_PER_DAY)
		var status: Dictionary = sim.call("get_status")
		print("[probe] day=%d tick=%d pop=%d food=%d starving=%d grazed=%d upkeep=%s herders=%d" % [
			day,
			int(status["tick"]),
			int(status["sc_population"]),
			int(status["sc_food"]),
			int(status["sc_starving"]),
			int(status["sc_grazed"]),
			str(status["sc_culture_upkeep"]),
			int(status["sc_herders"]),
		])
	quit(0)
