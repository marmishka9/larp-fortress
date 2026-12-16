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
	var x0 := 120
	var y0 := 120
	for i in range(farms):
		var x := x0 + (i % 10)
		var y := y0 + (i / 10)
		var n := int(sim.call("designate_rect", x, y, x, y, 160, 7))
		placed += n
	print("[probe] farms placed=%d requested=%d" % [placed, farms])
	for day in range(1, days + 1):
		sim.call("tick", TICKS_PER_DAY)
		var st: Dictionary = sim.call("get_status")
		var keys := ["sc_population","sc_food","sc_food_fresh","sc_food_stored","sc_starving","sc_deaths","sc_water","sc_food_need","sc_food_prod_ema","sc_spoil_per_day","sc_migration_gate","sc_migration_gate_reason","sc_farms","sc_farmers_needed","sc_herders_needed","sc_herd_covered","sc_herd_feed_per_day","sc_culture_upkeep","sc_culture_active"]
		var parts := []
		for k in keys:
			parts.append("%s=%s" % [k, str(st.get(k, "?"))])
		print("[probe] day=%d %s" % [day, " ".join(parts)])
	quit(0)
