#!/usr/bin/env python3
"""Reference implementation of an EmulationStation addon.

An addon is a headless program.  It never draws anything and never touches the
screen: EmulationStation spawns it with pipes on its stdin and stdout, the addon
asks for screens by writing one JSON object per line to stdout, and ES reports
what the user did by writing one JSON object per line to the addon's stdin.  The
whole protocol is in ADDONS.md at the root of the ES source tree.

Two rules make an addon well behaved:

  * flush every line (``print(..., flush=True)``), because ES reads whole lines
    and a buffered line is a screen that never appears;
  * blocking while waiting for an event is fine.  ES polls the pipe once a frame
    and never waits for the addon, so only ES has to stay non-blocking.

Anything written to stderr lands wherever ES's own stderr goes, which makes it
the place for debugging noise.

This stub exercises every command in the protocol.  Copy the directory to
``~/.emulationstation/addons/stub/`` and "ADDON STUB" appears in the main menu.
"""

import json
import os
import select
import sys
import time

# which screen we last asked ES for - it is what decides what "back" means
screen = "none"

# input arrives as a byte stream, not as messages: a read can hand back half a
# line, or two lines at once, so the tail is kept until its newline turns up
pending = b""


def send(**command):
	"""Ask ES for a screen.  One JSON object, one line, flushed immediately."""
	print(json.dumps(command), flush=True)


def log(message):
	sys.stderr.write("stub addon: %s\n" % message)
	sys.stderr.flush()


def read_event(timeout=None):
	"""Next event from ES, or None if timeout (in seconds) ran out first.

	Raises EOFError once ES has closed our stdin, which is how an addon learns
	that ES is gone and it should stop.
	"""
	global pending

	deadline = None if timeout is None else time.monotonic() + timeout

	while True:
		newline = pending.find(b"\n")
		if newline >= 0:
			line = pending[:newline]
			pending = pending[newline + 1:]

			line = line.decode("utf-8", "replace").strip()
			if not line:
				continue

			try:
				return json.loads(line)
			except ValueError:
				log("could not parse %r" % line)
				continue

		remaining = None
		if deadline is not None:
			remaining = deadline - time.monotonic()
			if remaining <= 0:
				return None

		ready, _, _ = select.select([sys.stdin.fileno()], [], [], remaining)
		if not ready:
			return None

		chunk = os.read(sys.stdin.fileno(), 4096)
		if not chunk:
			raise EOFError("ES closed our stdin")

		pending += chunk


def show_main_list():
	global screen

	send(
		cmd="list",
		title="ADDON STUB",
		items=[
			{"id": "message", "label": "Show a message"},
			{"id": "confirm", "label": "Ask a question"},
			{"id": "input", "label": "Text input"},
			{"id": "progress", "label": "Fake progress", "detail": "5 seconds"},
			{"id": "exit", "label": "Exit"},
		],
	)

	screen = "list"


def fake_progress():
	"""Five seconds of progress updates, ignoring the user while they run.

	ES keeps delivering "back" while a progress screen is up, and the addon is
	free to ignore it - but the events still have to be read, or they would be
	picked up later and mistaken for input on whichever screen came next.
	"""
	global screen

	screen = "progress"

	for step in range(1, 6):
		send(cmd="progress", title="SCANNING", text="Looking for devices... (%d/5)" % step)

		end = time.monotonic() + 1.0
		while True:
			remaining = end - time.monotonic()
			if remaining <= 0:
				break
			if read_event(remaining) is None:
				break

	send(cmd="message", title="DONE", text="Found nothing at all, which was the plan.")
	screen = "message"


def on_select(item_id):
	global screen

	if item_id == "message":
		send(cmd="message", title="DONE", text="This is a message. There is one way out of it.")
		screen = "message"

	elif item_id == "confirm":
		send(cmd="confirm", title="PAIR?", text="Pretend to pair with a controller?")
		screen = "confirm"

	elif item_id == "input":
		send(cmd="input", title="PASSPHRASE", text="Enter anything you like", value="")
		screen = "input"

	elif item_id == "progress":
		fake_progress()

	elif item_id == "exit":
		send(cmd="close")
		sys.exit(0)

	else:
		log("unknown item id %r" % item_id)
		show_main_list()


def on_confirm(value):
	global screen

	if screen == "confirm":
		# the answer to a question of ours - report it, then back to the list
		send(cmd="message", title="RESULT", text="You said %s." % ("yes" if value else "no"))
		screen = "message"
	else:
		# the OK of a message screen: there is nothing to say about it
		show_main_list()


def on_text(value):
	global screen

	send(cmd="message", title="YOU TYPED", text=value if value else "(nothing)")
	screen = "message"


def on_back():
	# The addon owns navigation.  Backing out of the top level list means we are
	# done with it; backing out of anything else returns to that list.
	if screen == "list":
		send(cmd="close")
		sys.exit(0)

	show_main_list()


def main():
	while True:
		try:
			event = read_event()

			if event is None:
				continue

			name = event.get("event")

			if name == "start":
				show_main_list()
			elif name == "select":
				on_select(event.get("id", ""))
			elif name == "confirm":
				on_confirm(bool(event.get("value")))
			elif name == "text":
				on_text(event.get("value", ""))
			elif name == "back":
				on_back()
			else:
				log("unknown event %r" % name)

		except EOFError:
			# ES has gone away, and every screen we could ask for went with it
			return 0


if __name__ == "__main__":
	sys.exit(main())
