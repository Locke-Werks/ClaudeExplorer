<div align="center">

<img src="assets/claudeexplorer.ico" width="96" alt="Claude Explorer">

# Claude Explorer

**Every Claude Code session on this machine, drawn as the shape of the work.**

[![release](https://img.shields.io/github/v/release/Locke-Werks/ClaudeExplorer?style=flat-square&color=d6262a)](https://github.com/Locke-Werks/ClaudeExplorer/releases)
[![license](https://img.shields.io/badge/license-GPLv3-d6262a?style=flat-square)](LICENSE)
[![platform](https://img.shields.io/badge/platform-Windows%2011-d6262a?style=flat-square)](#requirements)

</div>

---

This repository ships two programs. **Claude Explorer** is the window described
below: [download](https://github.com/Locke-Werks/ClaudeExplorer/releases/latest).
**Wetware** is a live wallpaper of the same sessions, behind your desktop icons:
[release](https://github.com/Locke-Werks/ClaudeExplorer/releases/tag/wetware-v1.2.0),
[installer](https://github.com/Locke-Werks/ClaudeExplorer/releases/download/wetware-v1.2.0/Wetware-Setup.exe),
[what it is](#wetware).

[![Claude Explorer demo](https://img.youtube.com/vi/eFZSu8pUQnI/maxresdefault.jpg)](https://www.youtube.com/watch?v=eFZSu8pUQnI)

*Demo: every Claude Code session on one canvas (1:14)*

You have four Claude Code sessions open. One is running a workflow that spawned
eleven subagents. One is sitting on a permission prompt you have not noticed.
One finished twenty minutes ago and you have not gone back to it. One is
grinding through a task list you wrote an hour ago and can no longer remember.

Your terminal shows you one of them at a time, and only the last few lines of
it. `Ctrl+Tab` through the others and you are reconstructing the state of your
own machine from scrollback.

Claude Explorer puts the whole thing on one canvas. Every live session is a
node. Every workflow run and subagent under it is a smaller node on a link. The
boxes hanging off a session are what it is *doing* right now: the shell that is
still writing, the monitor that is still armed, the tool call in flight, the
task list, the plan it wrote. The whole thing settles under repulsion and link
tension, work pops in when it starts and pops out when it ends, and the camera
zooms itself to keep all of it in frame.

```
                          Explore
                             o
                              \
             CLAUDE-EXPLORER   O ---- o Explore
                              / \
                   Explore   o   [#] > Porting the GUI
                                       Make the icon
                                       Wire CI
```

It is a view and nothing else. There is no panning, no zoom control, no
selection and no menu, because there is nothing here to act on: the session is
where work gets done, and a viewer that let you poke at it from the side would
be a worse terminal. It answers one question, which is the one a terminal
cannot: what is the shape of what is running.

## Wetware

<img src="assets/wetware-cortex.webp" alt="Wetware in the look Cortex, drawn from invented sessions">

*The look Cortex, drawn from invented sessions.*

Wetware is a live wallpaper that draws every Claude Code session on this machine
behind the desktop icons: sessions, subagents, terminals, tool calls, task lists
and the messages between sessions. Every text, number, link and pulse comes from
a real session. Only the scenery, such as haze, water or an unlit city, is there
for its own sake.

**It puts real session text on your desktop:** prompts, commands, file paths,
terminal output, messages. Press `Ctrl+Alt+W` before you share your screen. The
wallpaper then stays hidden, also after a restart, until you show it again.

Get it from the
[Wetware 1.2.0 release](https://github.com/Locke-Werks/ClaudeExplorer/releases/tag/wetware-v1.2.0).
It is not marked as the latest release of this repository, because that is
always Claude Explorer. The two install, update and uninstall separately, and
each works with or without the other. Both can run at the same time.

There are eighteen looks:

| | |
|---|---|
| Cortex | nerve cells in a dark fluid, a filament for each call of the last hour |
| Substrate | an amber circuit board, each session a chip |
| Orrery | dials in ice white and gold, the last hour around the edge |
| Cerebrum | one holographic brain, each session a region of it |
| Arcology | a city at night, each session a tower, each call a lit window |
| Slipstream | the view down a tunnel, each session a lane that runs back an hour |
| Ridgeline | mountain ranges, as high as the calls were dense |
| Abyss | deep water, each session a glowing medusa |
| Classic | the canvas of Claude Explorer: discs, boxes and links on black |
| Datum | gray metal plates over a sheet, each session a plate, higher when it needs you |
| Kiln | a potter's bench, each session a pot with a ridge for each minute of the hour |
| Quipu | wool cords on a beam, each session a cord with the last hour in its knots |
| Intaglio | wet clay, each session a steel seal that rolls the last hour into it |
| Firn | ice cores in a cold dark room, the last hour frozen in as layers |
| Meniscus | drops of black ferrofluid on a pale plate, the calls standing up as spikes |
| Counterpoise | a mobile of painted sheet metal, each session a plate over a row of weights |
| Catalogue | a card cabinet, each session an open drawer with a card for each minute |
| Telex | rolls of paper tape in deep space, punched with the last hour |

In all of them red means a session is waiting for you, and the newest tool calls
run at the top.

Everything else is in the tray icon. Its menu hides the wallpaper, picks the
look, and can change the look by itself, every 30 minutes unless you set another
interval. "Dim what is quiet" in the same menu lowers the light of everything but
working sessions, new calls, messages in flight and sessions that wait for you.
The settings window chooses the monitors, limits the frame rate to 30,
changes the shortcut and starts Wetware with Windows.

It stops drawing on a monitor whose desktop is covered by windows, and on all of
them while the session is locked, the display is off or the machine sleeps.
Messages delivered meanwhile are shown when you are back: up to eight from the
last hour, oldest first, marked `earlier` with the time of delivery.

Wetware brings hooks of its own, registered by `wethook.exe` and tagged
`"_wetware": true`, so it and Claude Explorer leave each other's entries alone.
The installer offers them, ticked by default, and the settings window can
install them later. If only Claude Explorer's hooks are registered, Wetware reads
their log. With neither there are no tool calls, messages or last hour, only what
can be read straight off disk. Nothing leaves the machine.

The sections from here to [Requirements](#requirements) are about Claude
Explorer.

## Reading it

Two shapes and no more, because a legend nobody is shown has to be learnable by
looking at it once. **A disc is something that thinks. A box is work being
done.** Press `K` if you want the key on screen; it is on by default.

| | |
|---|---|
| large disc | a live session |
| medium disc | a workflow run, ringed with one segment per agent it has started and its count, `8/11`, inside; a failed agent's segment is dashed red |
| small disc | a subagent |
| `>` box | a background shell, still writing |
| `~` box | a Monitor watch, still armed |
| `.` box | the tool call in flight this instant, its mark saying which kind |
| `#` box | the session's task list, drawn as a block beside it |
| `=` box | the plan document it wrote |
| red dashed edge, creeping | two sessions wrote the same file in the last 15 minutes, named at its middle |
| grey dotted edge | two sessions writing in the same repository, different files |
| arc inside a session's rim | how full its context window is |
| dim, breathing rim | a session marked running that has gone quiet |
| grey dashed rim on a session | its turn is over and it is waiting on its own background work, named under it |
| green dot travelling along a line | a message one session sent another, once it was delivered |
| dashed outline | a session that finished in the last three minutes |

**A solid rim means something is executing this instant. A broken rim means
armed or inert.** A monitor between two events is waiting, not working, and a
plan is a document that was written once. That is the only state those carry,
which is what lets one glance separate the things that are happening from the
things that are merely there.

A run's ring fills a segment as each agent comes back, so how far through it is
reads without counting. A segment whose agent is still out carries a faint
light travelling along it; a finished agent's disc leaves the canvas but its
segment stays solid, because the run's journal still counts it.

The tool box's mark is the family, not the tool: a prompt for a shell, a pencil
for an edit, an eye for a read, a lens for a search, a globe for the web, a
disc throwing off a smaller one for a subagent, a plug for anything over MCP,
and the plain dot for the rest. The label beside it names the exact tool.

A session with two hairline rings around it has stopped and is waiting for you.
One that ended its turn while its own subagents, shells, monitors or a scheduled
wakeup still run is not: it gets a grey dashed rim and a line saying what it
waits for, and raises no alert. A question or a permission prompt always counts
as waiting for you, whatever runs beside it, and so does a session that has had
nothing but a background shell to wait for in the past hour.

A green dot goes from one session to another when a message between them has
arrived. It is drawn only when the sender's transcript confirms the delivery and
the recipient is certainly one session on the canvas: when two share the name,
nothing is drawn.

The only other red on the canvas is an edge between two sessions that are both
writing the same file, which neither of them can see and which ends with one
silently overwriting the other. Its dashes creep and the rings never move, so
the two do not read alike. It pulls the pair gently together and lets go once
fifteen minutes pass without either touching the file again. Subagents count
as their session, and two worktrees of one repository count as two trees.

The task list is drawn as one block rather than as a node per item, which is a
deliberate reversal. A node per item is the shape the data has and it read
badly: ten items became ten boxes scattered around the session by a force
layout with no reason to keep them in order, and the one thing a task list is
read for, what is being worked on and what is left, took longer to find than it
would have in a terminal. The dependency edges survive as indentation, so a
blocked item still sits under the thing blocking it and costs one glyph instead
of an edge the eye has to trace.

The thin arc just inside a session's rim is how full its context window is,
read from the last turn's usage in its transcript, against 200k tokens or 1M
once the session has gone past 200k. It is grey while there is room and turns
amber past about 80%, where a session is close to compacting.

A session marked running that has produced nothing for ten minutes, no hook
event, no shell output, no transcript write, is stalled. Its rim drops to the
caption grey and breathes slowly, and its name carries how long it has been
silent: `idle 14m`. It is not red. Stalled is something to look at when you get
to it; red is for a session that cannot continue without you.

A session that finishes leaves a dashed hairline outline where it was, with its
name, for three minutes, fading to nothing. Its subagents and work go at once.
The outline weighs less than a live session in the layout and in the camera's
framing, so it gives way to work that is still running.

Text is terrain. Labels, task blocks and terminal panes are drawn at a fixed
size on screen, and the layout keeps every node out from under text that is not
its own: a new node comes out of its parent on the clearest side, and one that
drifts under a label is eased back out of it.

## Keys

| | |
|---|---|
| `F11` | fullscreen on and off |
| `Esc` | leave fullscreen |
| `K` | show or hide the key |
| `T` | terminal panes on and off |
| `N` | notifications on and off |
| `[` `]` | step back or forward 30 seconds; held, it speeds up to 10 minutes a step |
| `P` or `\` | play or pause the replay at 20x; from live, plays the last hour |
| `L` or `Backspace` | back to live |

There is no mouse input of any kind.

## Notifications

When a session stops to wait on you, its disc throws off one red ripple. If the
window is not in front, the taskbar button flashes and Windows shows a toast
naming the session; several stopping within two seconds share one toast. The
tray icon exists only to carry those toasts, and clicking it brings the window
forward. `N` turns all of it off except the ripple, and the choice is
remembered.

## Replay

The hook log is a timeline, so the last hour can be played back. Press `[` and
the canvas steps back in time; a hairline bar along the bottom edge shows where
the playhead sits, the five-minute marks, and how busy each stretch was. The
live view keeps reading underneath, and `L` puts it straight back.

A replayed board goes through the same graph as a live one, so it looks the
same. It is rebuilt from the log: which sessions were open, what each was
running, the subagents and their state, the tool call in flight, shells and
monitors with their commands, and which sessions were waiting on you or on their
own background work. Without the hooks there is nothing to replay.

Messages between sessions travel while the replay plays forward, confirmed from
the transcripts as they are live. One to a session that has closed since is left
out, and so is one whose recipient the names of today cannot settle.

Some things leave no history and are left off rather than drawn from the
present: task lists, plans, workflow progress, terminal output, and the
background daemon's sessions. A session that went quiet for half an hour
without the registry still knowing it is taken to be gone, since the log cannot
tell idle from killed.

## Where the data comes from

Claude Explorer writes nothing to Claude Code's own files. It reads eight
sources, and what each one can and cannot say decides what ends up on screen.

| Source | What it owns |
|---|---|
| `~/.claude/sessions/<pid>.json` | Claude Code's live registry. The only thing that knows a session exists, and the only thing still true after one is killed without warning |
| `~/.claude/projects/<slug>/<id>/` | a subagent's type and description, and which workflow run and phase it belongs to |
| `~/.claude/projects/<slug>/<id>.jsonl` | the transcript. Only its tail is read, and only when it has changed: the context used by the last turn, when the session last wrote anything, and whether a message it sent was delivered |
| `%TEMP%\claude\<slug>\<id>\tasks\` | one file per background shell and monitor, holding its output as it arrives |
| `~/.claude/tasks/<id>/` | the task list, with real `blocks` / `blockedBy` edges between items |
| `~/.claude/jobs/`, `~/.claude/daemon/` | sessions running headless under the background daemon, which never write a registry file |
| `~/.claude/plans/` | plan documents |
| `%LOCALAPPDATA%\ClaudeExplorer\agents\events.jsonl` | what the hooks recorded: see below |

None of these is documented and none is stable. Every field is treated as
optional and every unrecognised value as information rather than as an error, so
a Claude Code that changes one of them costs a detail rather than the window.

Two of those sources answer a question the others cannot. A background shell
holds its output file open for exactly as long as it runs, so an exclusive open
says precisely whether it is still going. A monitor never holds the file at all,
so the only thing on the machine that says when one stops is the timeout it
declared when it started, which is why that number is carried through the hook
log.

The view does not poll on a timer. Two directory watches do the waking, with a
five second ceiling behind them in case the kernel drops a notification, and a
150ms debounce so one action costs one rebuild rather than six. Once the graph
has settled the canvas stops repainting entirely: a still picture costs nothing,
which matters for a window that lives on a second monitor for days. The two
exceptions are a stalled session breathing and a finished session fading, which
repaint ten times a second without waking the simulation, and stop when they
are gone.

## The hooks

The installer offers to register nine Claude Code hooks, and the checkbox is
ticked by default. They write one line per event to
`%LOCALAPPDATA%\ClaudeExplorer\agents\events.jsonl`, capped at 4 MB with one
back-file.

Declining them leaves a working view that says less. Sessions, subagents,
workflow runs, task lists, background jobs and the shells themselves are all
read straight off disk and do not need the hooks. What does need them:

- the tool call in flight
- a shell's command, as opposed to the fact that a shell is running
- a monitor's expiry, and therefore whether it is still armed
- telling a subagent's tool call apart from its parent session's
- joining a plan document to the session that wrote it
- which files a session wrote, and therefore every edge between two sessions
- messages between sessions

You can change your mind later. `cxhook install` and `cxhook uninstall` are on
PATH once the product is installed, and `cxhook status` says what is currently
registered.

Both are idempotent and neither is destructive. Entries are tagged
`"_claudeexplorer": true`, so uninstall removes exactly what install wrote and
leaves everyone else's hooks, matchers and settings untouched. An install that
finds the registration already correct writes nothing at all: no rewrite, no
backup, not even a touched timestamp. An install that finds it wrong, pointing
at an old path, carrying a broken timeout, or doubled up by a hand edit, repairs
it in place rather than adding a second copy beside it.

The receiver always exits 0, whatever it is handed. Claude Code reads a non-zero
exit from a `PreToolUse` hook as *block this tool call* and hands the hook's
stderr to the model, so a logger that failed loudly would stop your work over a
log line.

## Requirements

Claude Explorer: Windows 11. Nothing else: the installer carries its own Qt
runtime, and there is no configuration file, no account and no network access of
any kind.

Wetware: Windows 11 24H2 (build 26100) or newer, and a graphics card with
Direct3D 11. It uses no Qt. Before 24H2 Windows keeps the desktop icons in a
different window, where Wetware does not look for them. The installer refuses an
older build before it writes anything.

Claude Explorer and ProjectMan can be installed together. They keep separate
logs and tag their hook entries differently, so neither disturbs the other's
registration.

## Building

```
cmake --preset vs -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64
cmake --build --preset vs
```

Qt 6.5 or newer, MSVC, x64. There is no third-party dependency to fetch and no
network step in the build. This builds both programs.

Wetware alone builds without Qt:

```
cmake -S . -B build/wetware -DCX_BUILD_GUI=OFF -DCX_BUILD_TESTS=ON -DCX_HARDENING=ON
cmake --build build/wetware --config Release --parallel
```

`ctest --test-dir build/vs -C Debug` runs the tests of both, on made-up sessions
and without opening a window. For the build without Qt it is
`ctest --test-dir build/wetware -C Release -R wetware`.

`scripts/test-hooks.ps1` exercises install, repair, the receiver and uninstall
against a scratch settings file, for Wetware's receiver with `-Product Wetware`.
It runs under `CX_HOOK_ROOT`, which moves both the settings path and the event
log into a temporary directory, so it cannot reach the real
`~/.claude/settings.json`.

## License

GPLv3. See [LICENSE](LICENSE).

Chakra Petch and Outfit are bundled under the SIL Open Font License 1.1; see
[assets/fonts](assets/fonts).
