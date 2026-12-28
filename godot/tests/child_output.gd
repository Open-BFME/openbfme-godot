extends RefCounted
## What a child process printed (OS.execute's output array) as one text whose lines end in "\n" alone. A Windows process ends them in "\r\n": split at
## "\n", every line kept a "\r", so a test that compares a whole line or its end ("... 0 failed", "...: ok") failed although the child had passed.


static func text(output: Array) -> String:
	return "".join(output).replace("\r\n", "\n")
