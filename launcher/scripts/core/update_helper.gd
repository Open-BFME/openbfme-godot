## Lane LAUNCHRESTART-1: what the helper of an update of the launcher itself (SelfUpdate._helper, on a Mac MacOSUpdate._apply_locked) and
## the launcher that started it tell each other. The launcher ends only when its helper has said that it runs (SelfRestart.helper_started):
## the helper is the NEW launcher, and one that cannot start would otherwise leave the player without a window.
extends RefCounted

const UPDATE_WAITS := "--update-waits="  # the helper could not replace this launcher; <version> waits for the next start


## the helper's sign of life, a file with its process id. A file of its own: the journal is replaced while it is written, and only the
## helper writes it by then.
static func mark_path() -> String:
	return OS.get_user_data_dir().path_join("launcher-update.helper")


## before a helper is started: an older one's word does not count (a process id is used again)
static func clear() -> void:
	DirAccess.remove_absolute(mark_path())


## the helper runs, and changes nothing before the launcher that started it has ended. False when that could not be written.
static func say_it_runs() -> bool:
	var f := FileAccess.open(mark_path(), FileAccess.WRITE)
	if f != null:
		f.store_string(str(OS.get_process_id()))
		f.close()
	return runs(OS.get_process_id())


static func runs(pid: int) -> bool:
	return FileAccess.file_exists(mark_path()) and FileAccess.get_file_as_string(mark_path()).to_int() == pid
