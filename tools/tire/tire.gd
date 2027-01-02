extends SceneTree
# One picture of the car in a model package for the tire card: from behind and above, on nothing.
var config
var car
var cam

func _init():
	var f = File.new()
	f.open("res://config.json", File.READ)
	config = parse_json(f.get_as_text())
	f.close()
	var root = get_root()
	root.transparent_bg = true
	root.msaa = Viewport.MSAA_8X
	car = load("res://Ego/3/Model_3.tscn").instance()
	root.add_child(car)
	for id in ["LF", "LR", "RF", "RR"]:
		car.get_node("Spatials/Wheel_" + id + "_Spatial").add_child(load(config.prefix + "Wheel.tscn").instance())
		car.get_node("Spatials/Brakes_" + id + "_Spatial").add_child(load(config.prefix + "Brakes_" + id.substr(1, 1) + ".tscn").instance())
	for kind in ["Body", "Glass", "Glow", "Lamp", "Shadow"]:
		var m = load(config.prefix + kind + ".tres")
		if m is ShaderMaterial:
			m.set_shader_param("night_mix", 0.0)
	cam = Camera.new()
	cam.current = true
	cam.near = 1.0
	cam.far = 80.0
	cam.fov = config.fov
	root.add_child(cam)
	call_deferred("run")

func run():
	VisualServer.render_loop_enabled = false
	yield(create_timer(.3), "timeout")
	var at = Vector3(config.at[0], config.at[1], config.at[2])
	var p = deg2rad(config.pitch)
	cam.look_at_from_position(at + config.distance * Vector3(sin(deg2rad(config.yaw)) * cos(p), sin(p), cos(deg2rad(config.yaw)) * cos(p)), at, Vector3.UP)
	for i in range(3):
		yield(self, "idle_frame")
	VisualServer.force_draw()
	VisualServer.force_draw()
	var im = get_root().get_texture().get_data()
	im.flip_y()
	im.convert(Image.FORMAT_RGBA8)
	im.save_png(config.out)
	print("TIRE_OK ", im.get_size(), " ", OS.get_video_driver_name(OS.get_current_video_driver()))
	quit()
