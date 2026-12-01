extends Node

# Smoke test: imports the .usda fixture through UsdStageLoader.load(). Exits
# nonzero on failure so CI (task 0.7) can assert on the process exit code, not
# just scrape output.
#
# The res:// path is deliberate. It exercises load()'s res:// handling, while
# tools/dump_stage.gd, run over the fixture corpus, covers absolute OS paths.
const FIXTURE_PATH := "res://fixtures/smoke.usda"

func _ready() -> void:
	var root: Node3D = UsdStageLoader.load(FIXTURE_PATH)
	if root == null:
		push_error("Smoke test FAILED: UsdStageLoader.load() returned null for " + FIXTURE_PATH)
		get_tree().quit(1)
		return
	add_child(root)
	print("Imported root: ", root.name, " (", root.get_child_count(), " children)")

	# Headless (CI) must exit so the run can be asserted on; a windowed run
	# (F5) stays open so the imported tree can be inspected in the Remote
	# scene dock — Node3Ds have no visual, so that dock is the only view of it.
	# Detect via DisplayServer, not OS.get_cmdline_args(): Godot strips
	# engine-consumed flags like --headless before scripts ever see them.
	if DisplayServer.get_name() == "headless":
		get_tree().quit(0)
