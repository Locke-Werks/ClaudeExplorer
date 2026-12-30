A live wallpaper that shows what every Claude Code session on this machine is
doing.

Sessions, subagents, terminals, tool calls, task lists and the messages between
sessions, drawn behind the desktop icons. Every text, number, link and pulse
comes from a real session.

Ten looks: Cortex, Substrate, Orrery, Cerebrum, Arcology, Slipstream, Ridgeline,
Abyss, Classic and Symbiont. The tray icon switches between them and hides the
wallpaper, and so does Ctrl+Alt+W for hiding.

It stops drawing on a monitor whose desktop is covered, and while the session is
locked or the display is off. Nothing leaves the machine.

New in 1.3.0:

- Symbiont, a new look: the inside of one alien body.
  - Each session is an organ in a chamber of its own. It beats while the session
    works, dims when it rests and turns red when it waits for you.
  - Each node on a stalk is one thing that happened: a tool call, a prompt, an
    answer, an error and more, each kind with its own shape. A failed call cracks.
    Older nodes sink into the skin around the organ and stay there for an hour.
  - Cords tie subagents to their session, as smaller organs. Messages run through
    the walls from one session to another.
- Wetware now also logs permission requests, the start of a compaction, questions
  from MCP servers, configuration changes and idle teammates. The setup registers
  the hooks for them if you leave that option on.
- The nine looks that came with 1.2.0 are gone: Datum, Kiln, Quipu, Intaglio, Firn,
  Meniscus, Counterpoise, Catalogue and Telex. If one of them was your look, Wetware
  starts with Cortex.

Works with or without Claude Explorer. Each installs, updates and uninstalls on
its own.

Requires Windows 11 24H2 (build 26100) or newer.
