# Key bindings (KEYBIND-1, issue #259)

Most keyboard commands come from the games' `CommandMap.ini` files. A few keys
were read directly by OpenBFME's code instead. KEYBIND-1 gives those keys
names, so a player can move them to other keys in a file of their own. The
file is OpenBFME's, not retail's: the games' files are never changed.

## The file

`OpenBFMEKeys.ini` in the user data folder, beside `Options.ini`. Without the
file every key is where it always was.

```ini
; OpenBFMEKeys.ini: one "Action = Key" line per binding
CameraScrollUp = KEY_W
CameraScrollDown = KEY_S
CameraScrollLeft = KEY_A
CameraScrollRight = KEY_D
ToggleFreeCamera = CTRL+SHIFT+KEY_F
CameraZoomOut = NONE
```

- A key is a `CommandMap.ini` key name (`KEY_A`, `KEY_KP4`, `KEY_UP`, ...),
  optionally after `CTRL+`, `SHIFT+` and `ALT+`, or `NONE` (no key).
- Names are not case sensitive. `;` or `#` starts a comment.
- The keys are positions on the keyboard (DirectInput scan codes), as in
  `CommandMap.ini`: `KEY_W` is the key right of Q on any layout.

| Action | Default | What it does |
|---|---|---|
| `CameraScrollUp`, `CameraScrollDown`, `CameraScrollLeft`, `CameraScrollRight` | `KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT` | scroll the camera while held (retail's arrow keys) |
| `CameraRotateLeft`, `CameraRotateRight` | `KEY_KP4`, `KEY_KP6` | turn the camera while held (retail's numpad 4 / 6) |
| `CameraZoomIn`, `CameraZoomOut` | `KEY_KP8`, `KEY_KP2` | zoom while held (retail's numpad 8 / 2) |
| `ToggleFreeCamera` | `CTRL+KEY_Z` | the free camera on / off (OpenBFME's option) |

The camera keys are held keys and act whatever modifier is down, as in
retail, so they take no modifier.

## Refused lines

The game logs every changed key and every refused line
(`GAME key bindings: ...`). A refused line leaves its action on the key it
had. A line is refused when:

- the action or the key is unknown, or the line has no `=`;
- a camera key is given a modifier;
- another action has the key already;
- the loaded `CommandMap.ini` has a record on the key. For a camera key any
  record on that key counts, whatever its modifiers, because the scroll would
  run beside the command. For `ToggleFreeCamera` only a record with the same
  modifiers counts. A line that names an action's default is never refused
  for this: the defaults are the keys the game always read.

## Not covered yet

- Tab / Shift+Tab (the next player while watching) and Pause of a network
  game.
- The ping wheel's key (`Options.ini` `OpenBFMEPingKey`).
- A check against the command buttons' hotkeys, which change with the
  selection.
- Editing the bindings in the Options screen's Controls tab.

The code is `engine/src/GameClient/KeyBindings.h`; the tests are
`engine/tests/test_keybind1.cpp`.
