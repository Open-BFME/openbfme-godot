extends SceneTree
## tests/child_output.gd: the text of a child process has the same lines on every system. Synthetic lines and Godot's own --version; no game files.

const ChildOutput := preload("res://tests/child_output.gd")

var _failures := 0


func _initialize() -> void:
	var lines := ChildOutput.text(["OPTS2 check: ok\r\nOPTS2 RESULT: 3 ok, ", "0 failed\r\n"]).split("\n")
	_check(lines == PackedStringArray(["OPTS2 check: ok", "OPTS2 RESULT: 3 ok, 0 failed", ""]), "lines that end as on Windows: %s" % [lines])
	lines = ChildOutput.text(["a: ok\nb: 0 failed\n"]).split("\n")
	_check(lines == PackedStringArray(["a: ok", "b: 0 failed", ""]), "lines that end as on Linux and macOS: %s" % [lines])
	_check(ChildOutput.text(["10 %\r20 %\n"]) == "10 %\r20 %\n", "a carriage return inside a line stays")
	_check(ChildOutput.text([]) == "", "a child that printed nothing")
	var output: Array = []
	var code := OS.execute(OS.get_executable_path(), ["--version"], output, true)
	var version := ChildOutput.text(output)
	_check(code == 0 and version.ends_with("\n") and not version.contains("\r"), "a real child's line end: exit %d, %s" % [code, var_to_str(version)])
	print("CHILD OUTPUT ", "PASS" if _failures == 0 else "FAIL")
	quit(0 if _failures == 0 else 1)


func _check(ok: bool, what: String) -> void:
	print("  ", "ok   " if ok else "FAIL ", what)
	if not ok:
		_failures += 1
