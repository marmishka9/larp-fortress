extends SceneTree
const TICKS_PER_DAY := 1200
func _initialize() -> void:
	var days := 40
	var farms := 59
	var seed_value := 20261213
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--days="): days = int(arg.substr(7))
		elif arg.begins_with("--farms="): farms = int(arg.substr(8))
		elif arg.begins_with("--seed="): seed_value = int(arg.substr(7))
	var sim: Variant = ClassDB.instantiate("NeonDepths")
	if sim == null:
		print("probe: no NeonDepths"); quit(1); return
	sim.call("start_demo", seed_value)
	var placed := 0
	var day_scan := 0
	var y_scan := 100
	while placed < farms and y_scan < 180:
		var x_scan := 100
		while x_scan < 180 and placed < farms:
			var n := int(sim.call("designate_rect", x_scan, y_scan, x_scan, y_scan, 160, 7))
			if n > 0:
				placed += n
			x_scan += 1
		y_scan += 1
	print("[probe] farms placed=%d requested=%d" % [placed, farms])
	var prev_deaths := 0
	var prev_log: Array = []
	var summaries: Dictionary = {}
	for day in range(1, days + 1):
		sim.call("tick", TICKS_PER_DAY)
		var st: Dictionary = sim.call("get_status")
		var keys := ["sc_population","sc_food","sc_food_fresh","sc_food_stored","sc_starving","sc_deaths","sc_water","sc_food_need","sc_food_prod_ema","sc_spoil_per_day","sc_migration_gate","sc_migration_gate_reason","sc_farms","sc_farmers_needed","sc_herders_needed","sc_herd_covered","sc_herd_feed_per_day","sc_culture_upkeep","sc_culture_active"]
		var parts := []
		for k in keys:
			parts.append("%s=%s" % [k, str(st.get(k, "?"))])
		print("[probe] day=%d %s" % [day, " ".join(parts)])
		var deaths := int(st.get("sc_deaths", 0))
		var log_now: Variant = st.get("event_log", [])
		if deaths != prev_deaths and log_now is Array:
			for line in log_now:
				var text := str(line)
				if not prev_log.has(text):
					print("[probe] day=%d death/event: %s" % [day, text])
			prev_deaths = deaths
			prev_log = log_now.duplicate()
		if day in [3, 20, 40]:
			summaries[day] = "pop=%d food=%d fresh=%d stored=%d starving=%d deaths=%d farms=%d gate=%s" % [int(st.get("sc_population", 0)), int(st.get("sc_food", 0)), int(st.get("sc_food_fresh", 0)), int(st.get("sc_food_stored", 0)), int(st.get("sc_starving", 0)), deaths, int(st.get("sc_farms", 0)), str(st.get("sc_migration_gate_reason", ""))]
	var final_st: Dictionary = sim.call("get_status")
	print("[probe] final placed=%d requested=%d farms=%d" % [placed, farms, int(final_st.get("sc_farms", 0))])
	for d in [3, 20, 40]:
		if summaries.has(d):
			print("[probe] final day=%d %s" % [d, str(summaries[d])])
	quit(0)
