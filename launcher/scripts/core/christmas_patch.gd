## The Christmas models in one click. The finished models contain data of the game, so they are never offered for download: the launcher
## downloads a patch with only the mod's own shapes and textures (tools/christmas_w3d/make_patch.py, which describes the format) and
## builds the pack from the player's own game files.
##   * the patch's size and SHA-256 are compiled in here, so the signed launcher decides which patch it accepts;
##   * every model read from the game and every file written is checked by SHA-256;
##   * the pack is built in a new folder beside the installed one and swapped in when complete, so an error or a cancel leaves the old
##     one as it was;
##   * only files this script or the builder made are removed: a folder with anything else in it is left alone.
extends RefCounted

const GameOptions := preload("res://scripts/core/game_options.gd")
const Log := preload("res://scripts/core/launcher_log.gd")
const Mods := preload("res://scripts/presentation_mods.gd")
const OpenBFMEMods := preload("res://scripts/core/openbfme_mods.gd")
const Paths := preload("res://scripts/ui/paths.gd")
const L10n := preload("res://scripts/l10n/l10n.gd")

const TAG := "christmas-mod-1"
const ASSET := {"name": "christmas-rotwk.obpatch", "size": 23033410,
	"sha256": "04b2046d1a7e922b45a9830221d5ddfb9a723cc798540261bfa917c10934d472"}
const URL := "https://github.com/Open-BFME/openbfme-godot/releases/download/%s/%s"

const MAGIC := "openbfme.christmas-patch 1\n"
const EDITION := "rotwk"
const MAX_BLOCK := 512 << 20
const NEEDED_SPACE := 700 << 20
const PACK_DIR := "openbfme-mod-packs"
const NEW := ".christmas-new"
const OLD := ".christmas-old"
const JUNK := [".DS_Store", "Thumbs.db", "desktop.ini"]  # file managers leave these in any folder they show

var updater
var user_dir := GameOptions.game_user_dir()


func _init(u) -> void:
	updater = u


static func _fail(why: String, kind := "failed") -> Dictionary:
	return {"ok": false, "kind": kind, "error": why}


func _cancelled() -> bool:
	return updater != null and updater.http.cancelled


func _report(text: String, done := -1, total := -1) -> void:
	if updater != null:
		updater._report(text, done, total)


static func megabytes() -> int:
	return roundi(ASSET.size / 1e6)


func _game_runs() -> bool:
	return updater != null and not updater.running().is_empty()


## Download, build and switch on. Blocking: the window runs it on its worker thread. {ok, kind: "" | "stopped" | "failed", error, files}
func install() -> Dictionary:
	if Mods.edition() != EDITION:
		return _fail(L10n.t("launcher.christmas.edition"))
	var root := user_dir.path_join("openbfme-mods")
	var why := OpenBFMEMods.problem("christmas", root)
	if not why.is_empty():
		return _fail(why)
	var games := Paths.game_folders(user_dir)
	if not games.found:
		return _fail(L10n.t("launcher.christmas.no_games"))
	if _game_runs():
		return _fail(L10n.t("launcher.christmas.in_use"))
	# Pause can also stop the build: then the checked download is still there.
	var patch: String = updater.data_dir.path_join("downloads").path_join(ASSET.name + ".part")
	if not FileAccess.file_exists(patch) or FileAccess.get_size(patch) != ASSET.size or FileAccess.get_sha256(patch) != ASSET.sha256:
		var got: Dictionary = updater.fetch_asset({"tag": TAG, "assets": {ASSET.name: {"url": URL % [TAG, ASSET.name], "size": ASSET.size}}}, ASSET)
		if not got.ok:
			return _fail(L10n.t("launcher.christmas.stopped"), "stopped") if _cancelled() else _fail(got.error)
		patch = got.path
	var r := build(patch, [games.rotwk, games.bfme2], Mods.save.bind(root, "christmas", true))
	if r.ok:
		DirAccess.remove_absolute(patch)
	return r


## Build the pack of the checked patch file `patch` from the game folders and put it in place. `switch_on` (optional) runs last and
## returns "" or why not: then the previous pack comes back.
func build(patch: String, folders: Array, switch_on := Callable()) -> Dictionary:
	var packs := user_dir.path_join(PACK_DIR)
	var dest := packs.path_join("christmas")
	for path in [packs, dest]:
		if Mods.linked(path):
			return _fail(L10n.t("launcher.christmas.link", {"path": path}))
	if DirAccess.make_dir_recursive_absolute(packs) != OK or DirAccess.open(packs) == null:
		return _fail(L10n.t("launcher.christmas.unwritable", {"path": packs}))
	_recover(packs, dest)
	if not _ours(dest):
		return _fail(L10n.t("launcher.christmas.foreign", {"path": dest}))
	var p := _read_patch(patch)
	if not p.ok:
		return p
	var space := DirAccess.open(packs).get_space_left()
	if space > 0 and space < NEEDED_SPACE:
		return _fail(L10n.t("launcher.christmas.space", {"megabytes": NEEDED_SPACE >> 20}))
	# Always a folder that did not exist: nothing can be in it that is not ours, no link either.
	var stamp := "-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var part := packs.path_join(NEW + stamp)
	var old := packs.path_join(OLD + stamp)
	if DirAccess.make_dir_absolute(part) != OK:
		return _fail(L10n.t("launcher.christmas.unwritable", {"path": packs}))
	var r := _write(p, folders, part)
	if r.ok:
		var why := Mods.pack_problem(part, EDITION)
		if not why.is_empty():
			r = _fail(why)
		elif _cancelled():
			r = _fail(L10n.t("launcher.christmas.stopped"), "stopped")
		elif _game_runs():
			r = _fail(L10n.t("launcher.christmas.in_use"))
		elif not _ours(dest):
			r = _fail(L10n.t("launcher.christmas.foreign", {"path": dest}))
	if not r.ok:
		_clean(part)
		return r
	var had := DirAccess.dir_exists_absolute(dest)
	if had and DirAccess.rename_absolute(dest, old) != OK:
		_clean(part)
		return _fail(L10n.t("launcher.christmas.in_use"))
	var why := "" if DirAccess.rename_absolute(part, dest) == OK else L10n.t("launcher.christmas.in_use")
	if why.is_empty() and switch_on.is_valid():
		why = switch_on.call()
		if not why.is_empty():
			DirAccess.rename_absolute(dest, part)
	if not why.is_empty():
		if had:
			DirAccess.rename_absolute(old, dest)
		_clean(part)
		return _fail(why)
	_clean(old)
	Log.line("LAUNCHER CHRISTMAS built %d files in %s" % [p.files.size(), dest])
	return {"ok": true, "kind": "", "error": "", "files": p.files.size()}


## What a crash left: a pack set aside between the two renames goes back, everything else of ours goes away.
static func _recover(packs: String, dest: String) -> void:
	var d := DirAccess.open(packs)
	d.include_hidden = true
	for name in d.get_directories():
		if d.is_link(name) or not (name.begins_with(NEW) or name.begins_with(OLD)):
			continue
		var path := packs.path_join(name)
		if name.begins_with(OLD) and not DirAccess.dir_exists_absolute(dest) and FileAccess.file_exists(path.path_join(Mods.MARKER)) and _ours(path):
			DirAccess.rename_absolute(path, dest)
		else:
			_clean(path)


## Only nothing at all, an empty folder or a pack of our tools with nothing else in it is ever replaced.
static func _ours(dest: String) -> bool:
	if FileAccess.file_exists(dest):
		return false
	var d := DirAccess.open(dest)
	if d == null:
		return not DirAccess.dir_exists_absolute(dest)
	d.include_hidden = true
	if d.get_files().is_empty() and d.get_directories().is_empty():
		return true
	var marker := dest.path_join(Mods.MARKER)
	if d.is_link(Mods.MARKER) or not FileAccess.file_exists(marker):
		return false
	var info = JSON.parse_string(FileAccess.get_file_as_string(marker))
	if not info is Dictionary or not str(info.get("format")).begins_with("openbfme.christmas-pack ") or not info.get("files") is Dictionary:
		return false
	for file in d.get_files():
		if d.is_link(file) or not (file in [Mods.MARKER, "README.txt"] or file in JUNK):
			return false
	for sub in d.get_directories():
		var s := DirAccess.open(dest.path_join(sub))
		if d.is_link(sub) or not sub in ["models", "textures"] or s == null:
			return false
		s.include_hidden = true
		if not s.get_directories().is_empty():
			return false
		for file in s.get_files():
			if s.is_link(file) or not (info.files.has(sub + "/" + file) or file in JUNK):
				return false
	return true


## {ok, files, ops, fresh}
func _read_patch(path: String) -> Dictionary:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null or f.get_buffer(MAGIC.length()) != MAGIC.to_ascii_buffer():
		return _fail(L10n.t("launcher.christmas.bad_patch"))
	var sizes := []
	for i in 6:
		sizes.append(f.get_32())
	if sizes.any(func(n): return n <= 0 or n > MAX_BLOCK) or f.get_length() != f.get_position() + sizes[0] + sizes[2] + sizes[4]:
		return _fail(L10n.t("launcher.christmas.bad_patch"))
	var blocks := []
	var mode := FileAccess.COMPRESSION_DEFLATE  # the index; it names the mode of the other two
	var index := {}
	for i in 3:
		var raw := f.get_buffer(sizes[i * 2]).decompress(sizes[i * 2 + 1], mode)
		if raw.size() != sizes[i * 2 + 1]:
			return _fail(L10n.t("launcher.christmas.bad_patch"))
		blocks.append(raw)
		if i == 0:
			var parsed = JSON.parse_string(raw.get_string_from_utf8())
			if not parsed is Dictionary or parsed.get("format") != MAGIC.strip_edges() or parsed.get("edition") != EDITION or not parsed.get("files") is Array:
				return _fail(L10n.t("launcher.christmas.bad_patch"))
			index = parsed
			mode = FileAccess.COMPRESSION_ZSTD if index.get("compression") == "zstd" else FileAccess.COMPRESSION_DEFLATE
	var seen := {}
	for row in index.files:
		if not row is Dictionary or not _safe(str(row.get("path"))) or seen.has(row.path):
			return _fail(L10n.t("launcher.christmas.bad_patch"))
		seen[row.path] = true
	return {"ok": true, "files": index.files, "ops": blocks[1].to_int32_array(), "fresh": blocks[2]}


static func _safe(path: String) -> bool:
	if path in [Mods.MARKER, "README.txt"]:
		return true
	var name := path.get_file()
	return path in ["models/" + name, "textures/" + name] and name.is_valid_filename() and not name.begins_with(".") \
		and name.get_extension() == ("w3d" if path.begins_with("models/") else "png")


func _write(p: Dictionary, folders: Array, part: String) -> Dictionary:
	_report(L10n.t("launcher.christmas.reading"))
	var wanted := {}
	for row in p.files:
		if row.has("source"):
			wanted[String(row.source)] = true
	var found := _index(folders, wanted)
	if not found.ok:
		return found
	for sub in ["models", "textures"]:
		if DirAccess.make_dir_recursive_absolute(part.path_join(sub)) != OK:
			return _fail(L10n.t("launcher.christmas.unwritable", {"path": part}))
	var archives := {}
	var ops: PackedInt32Array = p.ops
	var fresh: PackedByteArray = p.fresh
	var op := 0
	var at := 0
	var done := 0
	var total := 0
	for row in p.files:
		total += int(row.size)
	for i in p.files.size():
		if _cancelled():
			return _fail(L10n.t("launcher.christmas.stopped"), "stopped")
		var row: Dictionary = p.files[i]
		var source := PackedByteArray()
		if row.has("source"):
			source = _source(row, found.entries.get(row.source, []), archives)
			if source.is_empty():
				return _fail(L10n.t("launcher.christmas.game_file", {"name": String(row.source).get_file()}))
		var out := PackedByteArray()
		var last := op + int(row.ops) * 3
		if last > ops.size():
			return _fail(L10n.t("launcher.christmas.bad_patch"))
		while op < last:
			var add := ops[op]
			var from := ops[op + 1]
			var copy := ops[op + 2]
			op += 3
			if add < 0 or from < 0 or copy < 0 or at + add > fresh.size() or from + copy > source.size():
				return _fail(L10n.t("launcher.christmas.bad_patch"))
			if add > 0:
				out.append_array(fresh.slice(at, at + add))
				at += add
			if copy > 0:
				out.append_array(source.slice(from, from + copy))
		if out.size() != int(row.size) or _sha256(out) != row.sha256:
			return _fail(L10n.t("launcher.christmas.bad_result", {"name": row.path}))
		var f := FileAccess.open(part.path_join(row.path), FileAccess.WRITE)
		if f == null or not f.store_buffer(out):
			return _fail(L10n.t("launcher.christmas.unwritable", {"path": part}))
		f.flush()
		if f.get_error() != OK:
			return _fail(L10n.t("launcher.christmas.unwritable", {"path": part}))
		f.close()
		done += out.size()
		_report(L10n.t("launcher.christmas.building"), done, total)
	return {"ok": true, "kind": "", "error": ""}


static func _sha256(data: PackedByteArray) -> String:
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(data)
	return h.finish().hex_encode()


## The game's own version of a model: patches and languages can hold several, so its SHA-256 picks it. Empty when none fits.
static func _source(row: Dictionary, entries: Array, archives: Dictionary) -> PackedByteArray:
	for e in entries:
		if e.size != int(row.source_size):
			continue
		if not archives.has(e.archive):
			archives[e.archive] = FileAccess.open(e.archive, FileAccess.READ)
		var f: FileAccess = archives[e.archive]
		if f == null:
			continue
		f.seek(e.offset)
		var data := f.get_buffer(e.size)
		if data.size() == e.size and _sha256(data) == row.source_sha256:
			return data
	return PackedByteArray()


## {ok, entries: name in the archive (lower case, backslashes) -> [{archive, offset, size}]} of the .big files directly in the folders
func _index(folders: Array, wanted: Dictionary) -> Dictionary:
	var entries := {}
	for folder in folders:
		var names := DirAccess.get_files_at(folder)
		if names.is_empty():
			return _fail(L10n.t("launcher.christmas.no_games"))
		for name in names:
			if name.get_extension().to_lower() != "big":
				continue
			if _cancelled():
				return _fail(L10n.t("launcher.christmas.stopped"), "stopped")
			_index_big(String(folder).path_join(name), wanted, entries)
	return {"ok": true, "entries": entries}


## The table of one archive: big-endian count and table size, then (offset, size, name\0) rows. A damaged archive adds what can be read;
## a model that is then missing is reported by name.
static func _index_big(path: String, wanted: Dictionary, entries: Dictionary) -> void:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null or not f.get_buffer(4).get_string_from_ascii() in ["BIGF", "BIG4"]:
		return
	f.get_32()
	f.big_endian = true
	var count := f.get_32()
	var start := f.get_32()
	if start < 16 or start > f.get_length():
		return
	var table := f.get_buffer(start - 16)
	var pos := 0
	for i in count:
		var end := table.find(0, pos + 8)
		if end < 0:
			return
		var name := table.slice(pos + 8, end).get_string_from_ascii().replace("/", "\\").to_lower()
		if wanted.has(name):
			var offset := _u32(table, pos)
			var size := _u32(table, pos + 4)
			if offset >= start and offset + size <= f.get_length():
				if not entries.has(name):
					entries[name] = []
				entries[name].append({"archive": path, "offset": offset, "size": size})
		pos = end + 1


static func _u32(b: PackedByteArray, at: int) -> int:
	return b[at] << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3]


## Remove a pack or a half-built one: only the kinds of files it consists of. Anything else, links included, stays and so does its folder.
static func _clean(path: String) -> void:
	for sub in ["models", "textures", ""]:
		var folder := path.path_join(sub) if sub != "" else path
		var d := DirAccess.open(folder)
		if d == null or Mods.linked(folder):
			continue
		d.include_hidden = true
		for file in d.get_files():
			var known: bool = file in JUNK or (file in [Mods.MARKER, "README.txt"] if sub == "" else file.get_extension() == ("w3d" if sub == "models" else "png"))
			if known and not d.is_link(file):
				d.remove(file)
		d = null
		DirAccess.remove_absolute(folder)
