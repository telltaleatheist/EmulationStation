# EmulationStation addons

An addon is a small headless program that borrows EmulationStation's screen.

ES spawns it with pipes on its stdin and stdout and renders whatever it asks for
using ES's own components, so an addon gets the real menu look, the real fonts and
the real controller navigation without linking against anything. ES never exits,
never switches away from its renderer and never blocks: the pipes are non-blocking
and are polled once per frame from the addon GUI's `update()`.

Addons are a Linux/POSIX feature. On Windows the menu entries do not appear and
nothing is spawned.

## Installing an addon

Addons live one directory each under `~/.emulationstation/addons/`:

```
~/.emulationstation/addons/
└── stub/
    ├── addon.json
    └── stub.py      (executable, with a #! line)
```

The example addon in this repository is installed by copying it there:

```sh
mkdir -p ~/.emulationstation/addons
cp -r addons-examples/stub ~/.emulationstation/addons/stub
chmod +x ~/.emulationstation/addons/stub/stub.py
```

"ADDON STUB" then appears in the main menu, under CONFIGURE INPUT. The directory is
rescanned every time the menu is built, so a newly installed addon only costs a trip
out of the menu and back in.

If the addons directory does not exist — the normal case — ES behaves exactly as it
always has.

## addon.json

```json
{
	"name": "stub",
	"title": "ADDON STUB",
	"type": "menu",
	"mount": "main-menu",
	"exec": "stub.py"
}
```

| key | meaning |
|-----|---------|
| `name` | short identifier, used in ES's log. Defaults to the directory name. |
| `title` | the menu entry, and the default title of any screen that does not name one. Defaults to `name`. |
| `type` | `menu` is the only type this version of ES implements. |
| `mount` | where the entry goes. `main-menu` is the only mount point this version of ES implements. |
| `exec` | the program to run, relative to the addon's directory (an absolute path also works). It is spawned with the addon's directory as its working directory. |

A `type` or `mount` ES does not recognise is skipped in silence — they belong to a
newer ES. A manifest that will not parse, or that has no usable `exec`, is skipped
with a `LogWarning` in `es_log.txt`. Neither is ever fatal.

## The protocol

One JSON object per line, in both directions. Lines the addon writes to **stderr**
are left alone and end up wherever ES's own stderr goes, which makes stderr the
place for debugging output.

### Addon → ES (stdout)

**`list`** — replace the screen with a scrollable menu.

```json
{"cmd":"list","title":"BLUETOOTH","items":[{"id":"dev1","label":"Pro Controller","detail":"AA:BB:.."}]}
```

`detail` is optional and is drawn small and right-aligned. `label` defaults to `id`.
Choosing a row sends `select`.

**`progress`** — a busy screen with a spinner.

```json
{"cmd":"progress","title":"SCANNING","text":"Looking for devices..."}
```

Sending `progress` again while a progress screen is up rewrites its title and text
in place rather than rebuilding the screen.

**`message`** — a message with a single OK button.

```json
{"cmd":"message","title":"DONE","text":"Paired successfully."}
```

OK (or B, which is OK's accelerator on a one-button box) sends
`{"event":"confirm","value":true}`.

**`confirm`** — a yes/no question.

```json
{"cmd":"confirm","title":"PAIR?","text":"Pair with Pro Controller?"}
```

Sends `{"event":"confirm","value":true}` or `false`. B is NO.

**`input`** — text entry, using ES's own text-edit popup.

```json
{"cmd":"input","title":"PASSPHRASE","text":"Enter the wifi password","value":""}
```

`value` pre-fills the field. Accepting sends `{"event":"text","value":"..."}`;
cancelling sends `{"event":"back"}`.

**`close`** — ES closes the addon GUI and reaps the process.

```json
{"cmd":"close"}
```

### ES → Addon (stdin)

| event | when |
|-------|------|
| `{"event":"start"}` | once, immediately after the spawn |
| `{"event":"select","id":"dev1"}` | a list row was chosen |
| `{"event":"back"}` | B was pressed on the current screen, or a modal was dismissed without answering |
| `{"event":"confirm","value":true}` | a `message` was acknowledged, or a `confirm` was answered |
| `{"event":"text","value":"..."}` | an `input` was accepted |

**The addon owns navigation.** B never pops anything by itself: ES reports it and
waits. The addon replies with a previous screen, or with `close`. `back` is
delivered on the progress screen too — an addon is free to ignore it or to treat it
as a cancel, but it must still *read* it (see the stub's `fake_progress`), or the
event will be picked up later and mistaken for input on a different screen.

## What ES does when things go wrong

* **Unknown `cmd`** — logged as a warning and ignored.
* **A line that is not a JSON object** — logged as a warning and ignored.
* **The process exits, or closes its stdout** — ES closes the addon GUI. If the
  exit status was non-zero, a "ADDON EXITED UNEXPECTEDLY" message box is shown
  first. An addon ES stopped itself never counts as an unexpected exit.
* **Nothing arrives within 10 seconds of the spawn and no screen is up** — ES puts
  up its own progress screen ("Starting *title*...") so the user is never looking at
  a dead menu.
* **Closing the addon GUI** — the child gets SIGTERM, and SIGKILL if it is still
  there two seconds later. Its stdin is closed at the same time, which is the other
  half of telling a well behaved addon to stop.
* **START** is ES's own way out, for an addon that has stopped answering. It closes
  the addon GUI whatever the addon thinks.

## Writing an addon

`addons-examples/stub/stub.py` is the reference implementation and exercises every
command above. Two rules matter:

* **Flush every line.** ES reads whole lines; a line still sitting in the addon's
  buffer is a screen that never appears. In Python that is `print(..., flush=True)`.
* **Blocking is fine on the addon's side.** ES polls the pipe once a frame and never
  waits for the addon, so an addon parked in a blocking read costs nothing. Only ES
  has to stay non-blocking.

Note that while a `message`, `confirm` or `input` box is up, that box — not the
addon GUI — is the top of ES's stack, so ES is not reading the pipe. Anything the
addon writes then is read as soon as the box is answered. This is why every modal
answers with exactly one event.

## Limitations of this version

* `main-menu` is the only mount point and `menu` the only addon type.
* `input`'s `text` is not displayed: ES's text-edit popup has room for a title and
  nothing else. It is written to the log at debug level.
* `message` and `confirm` have no separate title line of their own, so the `title`
  is rendered upper-cased as the first line of the box.
