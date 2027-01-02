# Key bindings (KEYBIND-1 to KEYBIND-5, issue #259)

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
  or `KEY_PAUSE` (this file's own name for the Pause key, which
  `CommandMap.ini` cannot name), optionally after `CTRL+`, `SHIFT+` and
  `ALT+`, or `NONE` (no key).
- Names are not case sensitive. `;` or `#` starts a comment.
- The keys are positions on the keyboard (DirectInput scan codes), as in
  `CommandMap.ini`: `KEY_W` is the key right of Q on any layout.

| Action | Default | What it does |
|---|---|---|
| `CameraScrollUp`, `CameraScrollDown`, `CameraScrollLeft`, `CameraScrollRight` | `KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT` | scroll the camera while held (retail's arrow keys) |
| `CameraRotateLeft`, `CameraRotateRight` | `KEY_KP4`, `KEY_KP6` | turn the camera while held (retail's numpad 4 / 6) |
| `CameraZoomIn`, `CameraZoomOut` | `KEY_KP8`, `KEY_KP2` | zoom while held (retail's numpad 8 / 2) |
| `ToggleFreeCamera` | `CTRL+KEY_Z` | the free camera on / off (OpenBFME's option) |
| `ObserveNextPlayer`, `ObservePreviousPlayer` | `KEY_TAB`, `SHIFT+KEY_TAB` | the next / previous player's view while watching a network game |
| `PauseNetworkGame` | `KEY_PAUSE` | pause or resume a network game for every player (OpenBFME's addition) |

The camera keys are held keys and act whatever modifier is down, as in
retail, so they take no modifier. `ToggleFreeCamera` acts only with exactly
its modifiers. The watch and pause keys also act with more modifiers down, as
before (Ctrl+Tab is the next player too). When two of them are on one key,
the one with more modifiers down takes the press: Shift+Tab is the previous
player, not the next.

## In the Options screen

The OpenBFME screen's Controls tab lists every action under the
`CommandMap.ini` hot keys, with its key as the game will use it (the file
checked against the same `CommandMap.ini`). A moved key shows its default.
When the file has lines the game does not use, the tab counts them and the
log names each one. Double-clicking an OpenBFME key enters key capture
(Esc cancels, Backspace clears to `NONE`), validates the candidate against
`CommandMap.ini` and the other OpenBFME actions, and saves `OpenBFMEKeys.ini`
on ACCEPT (CANCEL restores the opening bindings, RESET TO DEFAULTS resets them).

## Refused lines

The game logs every changed key and every refused line
(`GAME key bindings: ...`). A refused line leaves its action on the key it
had. A line is refused when:

- the action or the key is unknown, or the line has no `=`;
- a camera key is given a modifier;
- another action has the key already, so that one press would act twice. Two
  watch or pause keys may share a key when one's modifiers are within the
  other's, as `KEY_TAB` and `SHIFT+KEY_TAB`;
- the loaded `CommandMap.ini` has a record on the key. For a camera key any
  record on that key counts, whatever its modifiers, because the scroll would
  run beside the command. For `ToggleFreeCamera` only a record with the same
  modifiers counts. For a watch or pause key a record with the same
  modifiers or more counts. A line that names an action's default is never refused
  for this: the defaults are the keys the game always read.

## Not covered yet

- The ping wheel's key (`Options.ini` `OpenBFMEPingKey`).
- A check against the command buttons' hotkeys, which change with the
  selection.

The code is `engine/src/GameClient/KeyBindings.h`; the tests are
`engine/tests/test_keybind1.cpp`, `engine/tests/test_keybind2.cpp`,
`engine/tests/test_keybind3.cpp` and `engine/tests/test_keybind5.cpp`.
