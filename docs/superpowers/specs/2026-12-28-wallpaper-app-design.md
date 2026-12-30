# Wetware: design

Status: name and looks are settled by the user. The rest is for approval.

## Intent

A live wallpaper that shows what every Claude Code session on this machine is doing, as a dense science fiction picture: an AI brain at work. It is there to be looked at. Claude Explorer stays the tool to read and click in.

Wetware is its own app in this repository, with its own name, icon, settings and installer. It shares the code that reads sessions and draws with its own GPU renderer. It ships with ten looks: the first release had eight, then came Classic, the canvas of Claude Explorer, and Symbiont, described in `2026-12-30-wetware-symbiont.md`. Nine others were in 1.2.0 only, see `2026-12-29-wetware-new-looks.md`.

## Goals

- Ten looks that differ in structure, motion and material, not only in color.
- Everything that looks like information is information: each text, number, node, link, pulse and streak comes from a real session.
- Terminal boxes, task lists, tool calls, labels and rings stay. Messages between sessions are streaks of light. Symbiont shows bodies with titles instead of boxes.
- It runs all day beside games, a video encoder and local models on one RTX 4090 without anyone noticing its cost.
- It stops drawing when nobody can see it and comes back with the current picture.

**What would make it a failure even if it works:** invented activity, colliding boxes, a stutter in a game, a picture that is wrong after a resume, or private text on screen in a shared session with no fast way to hide it.

## Settled by the user

| Decision | Consequence |
|---|---|
| Separate app, same repository, shared session reading | New executable beside Claude Explorer |
| "The command stream up top can remain, but no legend/key." | The tool call stream is at the top of every look but Symbiont, which shows each call where it happened. There is no legend, not even behind a setting. Claude Explorer keeps its key |
| The app is called Wetware | See [Names](#names) |
| All eight looks ship: Cortex, Substrate, Orrery, Cerebrum, Arcology, Slipstream, Ridgeline, Abyss | Eight looks on one core. The first release waits for all of them |
| The look is picked in the tray menu | It switches live and is remembered |
| Full effect, also while the desktop is streamed | No calmer default and no reduced motion mode |
| Pausing behind maximized and full screen windows stays, and so does a GPU budget | See Pausing and Rendering |
| No notifications from the wallpaper | Claude Explorer keeps them |
| Wallpaper mode left Claude Explorer in 1.5.0 | Until this app ships there is no wallpaper. The old attach code is in the history at commit 9c18d68 |

## Constraints

- Windows 11 only, C++20, CMake, the warning and hardening flags of this repository.
- The desktop layer that a wallpaper sits in is undocumented and changes between Windows builds.
- The files Claude Code writes are undocumented. Every field is optional, as in the existing readers.
- Session text is private. It never leaves the machine and never goes into the repository, a log or a crash report.

## Approaches

### How to draw and show it

| | Qt Quick | QRhi in an own window | Direct3D 11 | Direct3D 12 |
|---|---|---|---|---|
| Showing it behind the icons | Qt owns the window. DirectComposition only for an alpha surface | Own window needed | Full control | Full control |
| HDR | Through QRhi | Built in, with SDR white helper | By hand | By hand |
| Pacing on a waitable swap chain | Built in | Built in | Direct | Direct |
| Lost device | Mostly handled | Rebuild everything on one signal | By hand, small | By hand, larger |
| Dense text and bloom | Needs custom nodes and passes | Own passes | Own passes | Own passes |
| Extra DLLs | About 30 MB | About 15 MB, private headers | None | None |
| Effort | Low start, high for this picture | Medium | Medium | High |

**Chosen: Direct3D 11**, with a swap chain bound through DirectComposition to a child window of the desktop. The picture is a few instanced draws and blur passes, which gives Direct3D 12 nothing to win. Qt would bring a scene graph the picture does not use and a window that the attach method has to work around. The app needs no Qt at all: tray menu and settings are small enough for plain Win32.

**Proof so far.** On a private, never shown desktop with a stand-in for Progman in another process, all 24 combinations of three formats (BGRA8, RGB10A2, FP16) and eight ways to bind the swap chain succeeded, on the software rasterizer and on the RTX 4090. The looks themselves were drawn by a throwaway Direct3D 11 prototype, offscreen.

**On the real desktop** (2026-12-28, build 26300, HDR on, RTX 4090) a test card of 800x450 was attached for 20 seconds with each of the three methods below. The screen captures show the full card and its change of picture with all three. Nothing was left behind. The undocumented message to Progman was not needed, because the desktop was already in the layered state. This also answers a [report](https://github.com/bagidea/bagidea-office/issues/73) that windows in that place are no longer composed on this build: it concerned older style windows without a flip model swap chain.

**Not proven:** a surface over the whole screen, several monitors, a restart of Explorer, a display that comes or goes, SDR, and running for hours. They belong to stage 3.

### How to attach

Three methods, tried in this order by the test. The app keeps all that work behind one interface, because the next Windows build may change the answer.

1. **Child of Progman without a redirection bitmap, DirectComposition.** Chosen.
2. **Layered child with alpha 255, DirectComposition.** On Windows 10 a similar setup [flashed above other windows](https://github.com/aliumutidiz/frame-rust/issues/30).
3. **Layered host with an ordinary swap chain on a plain child.** Closest to what Claude Explorer 1.4.0 did with Qt.

### How to build eight looks

| | Trade-off |
|---|---|
| One renderer per look | Free in everything, eight times the bugs in text, pausing and layout |
| One scene with eight color themes | Cheap, but the looks would differ only in color |
| **One core, looks as modules** | Chosen. A look decides where things are and what they are made of. Everything else exists once |

## Names

The user chose **Wetware**. Synapse was dropped because Razer's Windows tray program has that name. Afterimage, Nightshift, Undertow and Cortex Live were the other suggestions. A quick search found no Windows wallpaper or desktop product called Wetware. It did find US trademark applications for WETWARE (serial 98899743, marketing software) and WETWARE AI STUDIO (serial 99125661), and an Australian registration by Wetware Pty Ltd. The user knows this and decided to go ahead. This was not a legal clearance.

| What | Name |
|---|---|
| Product | Wetware |
| Executable | `Wetware.exe`, CMake target `Wetware` |
| Hook receiver | `wethook.exe`, CMake target `wethook` |
| Source | `src/wetware/`, looks in `src/wetware/looks/`, tests in `tests/wetware/` |
| Icon | `assets/wetware.ico` |
| Version file | `cmake/WetwareVersion.cmake` |
| Installer configuration | `installer-wetware.toml` |
| Install folder | `{ProgramFiles}\Locke Werks\Wetware` |
| Settings | `%LOCALAPPDATA%\Wetware\settings.json` |
| Hook log | `%LOCALAPPDATA%\Wetware\agents\events.jsonl`, rolled to `events.1.jsonl` |
| Start with Windows | Value `Wetware` in the user's own `Run` key, written by the settings window |
| Application id | `LockeWerks.Wetware` |
| Upgrade code | `a10b4a07-1ee9-47ed-8fcb-479dc2f9451b`, never changes |
| Release tags | `wetware-v1.0.0` and up |

The icon is made during the build (stage 7), unique to this product, in all seven sizes from 16 to 256 pixels.

## Architecture

```
cx_core       (exists)  JSON, strings, tool summaries
cx_sessions   (exists)  registry, hook log, transcripts, tasks, messages -> board
   |
   +-- cx_view, ClaudeExplorer            (exists, Qt)
   |
   +-- Wetware                            (new, no Qt)
         feed      one thread: watches files, builds the board, publishes snapshots
         scene     what is on screen, with stable identity and transitions
         layout    the collision rule, on the feed thread
         looks/    ten modules
         render    device, atlas, instance buffer, bloom, tone mapping
         host      windows per monitor, attach, swap chains, pausing
         shell     tray icon, settings, single instance, start with Windows
```

`cx_sessions` on master already has no Qt and no widgets, and says so in its build file, so the app links it as it is. Five things are missing there and get added in place, with tests:

- `LoggedCall` carries the session and agent it belongs to. Today it has only time, tool and text.
- The calls of the last 60 minutes per session, for the first picture after a start. `ReplayTimeline::callsBetween` already covers the hour, but without the session. After the start the app keeps the hour in memory.
- `conflict_edges.cpp`, which has no Qt in it but is built into `cx_view`, moves over.
- `eventLogPath` names Claude Explorer's folder. The folder becomes a parameter that each app sets, see [Living beside Claude Explorer](#living-beside-claude-explorer).
- A watcher without Qt. `BoardWatcher` is a `QObject`. Its loop moves into `cx_sessions` with a plain callback, and the Qt class becomes a thin wrapper, so both apps wake up on the same rules.

`AgentMessage` leaves out what was said, on purpose. The looks show the words. The app takes them from the sender's transcript by the same tool call id. The hook log has them too, but cut at 2,000 bytes. They stay inside the app, and `AgentMessage` stays as it is.

### Living beside Claude Explorer

Wetware and Claude Explorer install, update and uninstall on their own, and each works without the other. Session registry and transcripts belong to Claude Code, so both can read them freely. The hooks are the only thing they could fight over.

**The problem.** `cxhook install` first removes every entry in Claude Code's `settings.json` that is tagged `_claudeexplorer` or runs a program named `cxhook.exe`, then writes its own. If Wetware brought a second `cxhook.exe`, the app installed last would take over the hooks, and removing either app would remove them for both.

| Option | Trade-off |
|---|---|
| One shared hook in a common folder, removed with the last app | One process per event. Needs reference counting, a rule for which version wins, and a new Claude Explorer. Version 1.5.0 and older would still break it |
| Wetware reads Claude Explorer's log only | Nothing to build. Does not work alone |
| **Each app brings its own hook** | Chosen. Two processes per event if both are installed |

`wethook.exe` is built from the same source as `cxhook.exe` with three constants changed: program name, tag (`_wetware`) and log folder. The released Claude Explorer leaves such an entry alone, because neither its tag nor its program name matches, and Wetware leaves `cxhook.exe` alone for the same reason. No change to an installed Claude Explorer is needed.

**Cost of the second hook,** measured with a copy of `cxhook.exe` 1.5.0 over 100 runs each: one takes 16.3 ms (median, 95th percentile 19.7), two started at the same time take 16.3 ms together (95th percentile 20.1). Claude Code [runs matching hooks in parallel](https://code.claude.com/docs/en/hooks), so a tool call does not get longer in a way anyone would notice. The second log takes at most 8 MB.

- Declining the hooks in the installer is possible. Wetware then reads Claude Explorer's log if that is present, read only. With neither, it shows sessions, states and terminals, and the settings window offers to run `wethook install`.
- It never reads both logs at once, or every call would count twice. Its own registration wins.
- On the first start its own log is empty. If Claude Explorer's log is there, the last hour comes from it, and only calls after the first line of its own log come from its own.
- The test for this: install A, install B, update A, remove A, and the same with A and B swapped, each time comparing `settings.json` with what the remaining app expects. Entries by others must survive all of it.

### What a look may define, and what it takes from the core

| A look defines | A look takes from the core |
|---|---|
| Where sessions stand and the shape that stands for them | The scene: sessions, subagents, calls, tasks, messages, conflicts, and their times |
| How the last hour of calls is drawn (filaments, windows, ribs, beads) | Text: atlas, sizes, eliding, minimum size |
| The path a message takes | Message timing, its words, brightness, the arrival ring |
| Panel size, tilt, colors and border | Panel content and the order of rows |
| How "waiting for the user" looks, always in red, and how "waiting on background work" looks, never in red | Which session is in which state |
| Camera and slow drift | The clock, pausing, transitions |
| One background shader, lit by the real sessions | Bloom, tone mapping, HDR, dithering |
| | The tool call stream at the top |
| | The collision rule and its check |

A look is one C++ file with one function that turns a scene into instances, and at most one shader file. It has no access to files, windows, the device or the wall clock, and it cannot draw text that is not in the scene: the text call accepts scene strings and a short fixed list of words such as "working" and "waiting for you". That is how the data rule is enforced in code and not only by review.

### The layout rule

Dense is wanted, collisions are not. The rule is the same in all looks:

1. Every area with text (panel, name, the stream at the top) claims its outline on screen, after perspective.
2. Sessions are placed first, in proportion to what they have on screen. Their panels follow, largest first.
3. A panel takes the free place nearest to its session. Free means at least a 16 pixel gap to every other claim, and fully on screen.
4. If one panel finds no place, the whole scene shrinks by 5 percent and is placed again. Below the smallest text size, panels fold into their title line instead, in this order: finished tool boxes, panels of waiting and idle sessions, subagents that are done, task lists, then the terminals of working sessions from the one with the oldest call on. A session's name and state never fold.
5. Messages and links pass behind panels, and panels are nearly opaque to them. The words of a message start clear of the sender's name and are never upside down.
6. A new panel takes a free place without moving the others. A full new layout happens only when a session comes or goes or nothing fits, and then everything glides to its new place in 600 ms.

Rules 1, 3, 4 and 5 run in the prototype and are checked by a program that compares all claimed outlines on screen. The same check becomes a test in the build, for every look, on recorded scenes from 0 to 14 sessions. Rules 2 and 6 and the folding are design only.

## Data

All sources are read by `cx_sessions`. Claude Code's own files are only read, except for the hook entries in `settings.json`. Nothing is sent anywhere.

| What is on screen | Source |
|---|---|
| Session, name, folder, state | Session registry, joined with the hook log |
| Working, waiting for you, waiting on background work, idle | `AgentColumn` |
| Context use | Token counts in the transcript. The size of the window is inferred as in `transcript_usage`: 1,000,000 if the model name says so or the session went past 200,000, otherwise 200,000 |
| Terminal rows | End of the transcript, or of the task output file |
| Subagents and their state | Subagent files and hook events |
| Tool call boxes | `PreToolUse` in the hook log. Nothing records when an ordinary call ends, so a box stays for 12 seconds from its start, as in Claude Explorer. A result is shown if the transcript has it by then |
| Shell and monitor boxes | Background task ids from `PostToolUse`, and the task output files. They stay as long as the task runs |
| Stream at the top | The same `PreToolUse` lines, newest first |
| Last hour of calls | Times of those lines |
| Task list | Task files of the session |
| Message between two sessions | `SendMessage` in the hook log, once the sender's transcript confirms the delivery (`MessageFinder`) |
| Same file, or same repository with different files | `conflict_edges` |

**Measured on one day of this machine's log:** 257 `SendMessage` calls, 151 of them to another session. All 151 were matched in the receiving session's transcript. Never fewer than 2 sessions, at most 7 working at once, up to 14 subagents.

Rules that follow from the data:

- **A message is drawn when its delivery is confirmed**, not when it is sent. The finder looks twice a second while one is under way, so a streak starts at most about a second late. A message whose receiver is not certain is not drawn.
- **Only `SendMessage` counts as a message.** Sessions can also reach each other through other tools, for example an MCP server, but such a call names no receiving session. It shows up as a tool call.
- **Red means the user is needed.** A link between two sessions on the same file is orange, not red. `columnOf` in `agent_board.cpp` decides it, as of master 818b356. A session whose turn is over while its own subagents, commands or monitors still run is `Awaiting`. It is never red and has a calm state of its own in every look, see [Waiting on background work](#waiting-on-background-work). `NeedsYou` is red in all its cases, with the words from `attention`: a question, background commands that run too long (`overdue`), and Claude Code's own notice after a minute without input (`idleNotice`). So a finished session that nobody has answered is red here exactly when it is in Claude Explorer. An idle session without that notice is dim and has no red. The pictures were made before that state existed, so some sessions in them are red that would be calm in the app.
- **Without the hooks** there is no stream, no last hour and no tool boxes. Registry and transcripts still give sessions, states and terminals. See [Living beside Claude Explorer](#living-beside-claude-explorer).

**With no sessions** the picture is calm and nearly empty: the material of the look (haze, water, dark city, empty tunnel) in slow motion, without lights that stand for calls and without text. The stream at the top fades out with its last call. Nothing says "no sessions", because there is nothing to report.

## Effects

Each effect with the signal that drives it. Apart from the atmosphere, what is not in these tables does not move or light up. How it moves is in [Motion](#motion).

### In every look

| Effect | Real signal |
|---|---|
| Stream at the top moves one line and flashes | A new `PreToolUse` line |
| Streak with words, then a ring at the receiver | A confirmed message: sender, receiver, its text |
| Path stays warm for 60 seconds and cools. A faint link between the two stays for an hour | Time since that message. The app counts from its own start and does not bring back older ones |
| Session reacts for about a second | A new tool call of that session or one of its subagents |
| Bright or dim | `AgentColumn` working or not |
| Red shape and red name | `AgentColumn::NeedsYou` |
| Context arc or bar, in a warning color above 80 percent | Tokens used of the window |
| Panel appears, fills, goes | Tool call starts, its result reaches the transcript, 12 seconds after its start |
| Pulse on a link | A call by that subagent |
| Dashed orange line with a file name | Two sessions wrote the same file |
| Dashed thin line in the color of the look, with the name of the repository | Two sessions work in the same repository on different files |
| Light in the haze around a session | Position and state of that session |

### Waiting on background work

The signal is `AgentColumn::Awaiting`. In every look the session keeps the color of the look at about half brightness, its line of text is `awaits` ("waiting on background work: 2 agents, 1 monitor"), and the links to the work it waits for stay bright, so the eye goes to where something still happens. It has no red, no beacon and no pulse of its own. The shape is always dashed or open, as in Claude Explorer, which also tells it apart from an idle session.

| Look | Appearance |
|---|---|
| Cortex | The ring of the nucleus is dashed and turns slowly, filaments dimmed |
| Substrate | The chip outline is dashed, its header half lit |
| Orrery | The outer ring is broken into segments and turns slowly |
| Cerebrum | The border of the region is dashed, its points of light dimmed |
| Arcology | The tower outline is dashed, windows dimmed, roof sign without a glow |
| Slipstream | The rails of the lane are dashed, bars dimmed |
| Ridgeline | The crest line is dashed, no signal fire |
| Abyss | The rim is dotted, the bell strokes slowly and shallowly |
| Symbiont | The organ is half bright with a dashed ring of light, the stalks to its work stay lit |

None of these is in the pictures. Stage 2 designs the first one in Cortex, and each later look brings its own.

### Atmosphere

Never data: haze, water, dust, distant silhouettes, bloom, lens effects, slow camera drift. It has no letters, digits, bars, dots in rows or anything that turns on and off. Where a look has both, the atmosphere is dimmer and softer than any sign.

### Cortex

A neural space in depth, teal with amber and magenta. Sessions are glowing nuclei.

| Effect | Real signal |
|---|---|
| One filament per call. Longer and dimmer with age | Time of each call in the last hour |
| Size of the nucleus | Number of calls in the last hour |
| Shock ring | New call |
| Double red ring | Waiting for the user |

### Substrate

A circuit board in amber, seen at an angle. Sessions are chips, subagents and tools are parts mounted on them.

| Effect | Real signal |
|---|---|
| One bar per call along a 60 minute strip | Time of each call |
| Trace between two chips | These two exchanged messages |
| Light runs along the trace | A message |
| Header flash | New call |

### Orrery

Dials in ice white and gold on black.

| Effect | Real signal |
|---|---|
| One tick per call around a 60 minute dial, now at the top | Time of each call |
| Words running around the inner rings | The newest calls of that session |
| Size of the dial | Number of calls in the last hour |
| Ring running outward | New call |

### Cerebrum

One large holographic brain in phosphor green above a projector. Each session owns a region of its cortex, and its terminal stands at the side on a leader line.

| Effect | Real signal |
|---|---|
| Size of the region | Number of calls in the last hour |
| One point of light per call, dimmer with age | Time of each call |
| Gold ripple over the region, pulse along the leader line | New call |
| Region filled from below | Context use |
| Red region, beam and rings | Waiting for the user |
| Arc through the inside, then a fading fiber | A message |

Atmosphere: the cortex without an owner, brain stem, projector, floor grid, slow sway.

### Arcology

A neon city at night, seen from above. Each session is a tower with its name on the roof and its terminals as billboards.

| Effect | Real signal |
|---|---|
| Height and width of the tower | Number of calls in the last hour |
| One lit window per call. The storey is the minute, newest on top | Time of each call |
| Light band running up the tower | New call |
| Bar of light on the corner, amber above 80 percent | Context use |
| Red outline, beacon and column into the sky | Waiting for the user |
| Elevated road between two towers | These two exchanged messages |
| Light racing along the road with its words | A message |

Atmosphere: the unlit city, skyline, smog, wet ground.

### Slipstream

The view down a tunnel in ultraviolet. The mouth is now, the far end is an hour ago. Each session owns a lane.

| Effect | Real signal |
|---|---|
| One bar across the lane per call, drifting away and cooling | Time of each call, on a logarithmic scale |
| Flash at the mouth and a wave down the lane | New call |
| White bar at the edge of the lane | Context use |
| Red lane with a traveling pulse | Waiting for the user |
| Arc across the open middle | A message |

Atmosphere: fog, streaks, evenly spaced faint hoops, light at the far end.

### Ridgeline

Mountain ranges behind each other from violet to coral. Each session is a ridge and its calls are the peaks.

| Effect | Real signal |
|---|---|
| Height of the ridge at a point | Density of calls at that time. Now is at the right, five minutes ago in the middle, an hour ago at the left |
| One spark on the crest per call | Time of each call |
| A new summit rises at the right edge | New call |
| Length of the river below the ridge | Context use |
| Red crest and signal fire | Waiting for the user |
| Meteor between two ridges | A message |

Atmosphere: sky, aurora, mist, ripples on the water.

### Abyss

Deep water with glowing medusae. Each session is one animal, subagents are small ones on a cord.

| Effect | Real signal |
|---|---|
| Size of the bell | Number of calls in the last hour |
| One bead of light per call, sinking down the strands | Time of each call |
| Color from green over blue to coral | Calls in the last ten minutes |
| Hard stroke and rings in the water | New call |
| Lit part of the rim | Context use |
| Red animal with a slow pulse | Waiting for the user |
| Dart of light with ripples | A message |

Atmosphere: light from the surface, haze, soft plankton, current, the anatomy of the animals, which is the same for all.

### Symbiont

The inside of one alien body, solid, wet and lit. Each session is an organ in a chamber of its own. The full design, with the sign of every event and its course, is in `2026-12-30-wetware-symbiont.md`.

| Effect | Real signal |
|---|---|
| A body with a short title on a stalk | One call, prompt or other event of that session. Its form is its kind |
| Spores in the skin around the organ, the oldest at the rim | The events of the last hour |
| A bead that runs back along the stalk | The result of the call |
| A cracked body with a sulfur yellow rim | The call failed |
| A smaller organ that buds off | A subagent |
| Red organ with a slow beat | Waiting for the user |
| A glowing body that runs through the wall to another chamber | A message |

It has no panels and no stream at the top. Atmosphere: the tissue between the chambers, its veins and pores.

### Known weaknesses of the looks

They are design work for the build, not open questions.

- A quiet scene in which every session waits is almost entirely red. The new background work state removes most of these cases. For the rest, red stays on the session itself and leaves panels and surroundings in the color of the look.
- Words of a message are partly hidden where the path passes behind panels. The build picks the path with the least cover.
- Ridgeline hides some of its own peaks behind panels, and an old quiet scene has all peaks at the left.
- Subagents, task lists, conflicts and up to 12 sessions were only tested with copied records in Arcology, Slipstream, Ridgeline and Abyss, and not at all in Cerebrum. No recorded moment had a task list, so the pictures show none.
- Arcology needs up to 2 seconds to find its layout. The layout runs on the feed thread, so frames are not held up, but the search has to become faster.

## Motion

The user approved the still pictures and rejected the first live version: very little animation, no atmosphere, and no sign of what happens when a session or subagent appears. This section is the answer. There is no sound, but every event should look as if it had one.

Cortex and Cerebrum exist as moving prototypes, and their values come from there. The other six are written descriptions that follow the same rules and still have to be tried.

### Rules

1. **Attack, impact, ring-out.** An event reaches its peak in at most 60 ms, or it charges visibly first and then strikes. After that it rings out for 0.8 to 3 seconds. Nothing fades in and out evenly.
2. **The surroundings react.** An impact sends out a front that pushes shapes, letters, particles and haze as it passes.
3. **Loudness has an order.** Session appears or ends, message lands, starts waiting, subagent born or finished, compaction, wakes, tool call, result. A louder event dims or displaces a quieter one, never the other way round.
4. **Calm makes the hits.** Between events the picture is dark enough and quiet enough for the next one to count. Impacts get their strength from the contrast, not from more light.
5. **Working is always visible, waiting is always calm.** A working session moves all the time, unevenly. An idle one breathes once in about 7 seconds. "Waiting on background work" is half bright and dashed. Only "waiting for the user" is red.
6. **Only real events strike.** Every flash, front and burst has an entry in the event list of the scene. Continuous life may depend on a state, never on chance. The atmosphere is the one exception and never looks like data.
7. **Everything is a function of the clock.** Effects are computed from the time of their event, without state from frame to frame. A dropped frame changes nothing, and any moment can be rendered alone for a test. A live event reaches the picture later than the time in its log record, so motion counts from the moment the scene first had the event. Otherwise a strike of 60 ms would be over before its first frame.
8. **Energy lives in the structure.** An impact lights the material from its point outward, runs through it, bleeds into the neighbors and throws off sparks. No flat white discs: a white core is small and lasts 3 to 5 frames.
9. **Every kind of event has its own signature in every look,** recognizable without text and in a still picture. Rings do not stand for everything. Fronts follow the surface of the thing and push haze and dust. The core provides fronts, particles and timing, the look provides the shape.
10. **Nothing is replayed.** After a pause or a start, events from before do not strike. Their quiet traces are there.

### Never a still picture

The test: a scene without any event, two frames one second apart. Sessions, panels, haze and dust must visibly have moved. Targets for one second at a width of 2940 pixels, at any moment:

| Part | Movement in one second |
|---|---|
| Sessions and panels | 10 to 25 pixels, and against each other, because they stand at different depths |
| Haze | Banks move 60 pixels or more, in two layers and directions, and change their shape |
| Light shafts | 3 to 4 degrees |
| Dust | Near 150 pixels, middle 40 to 80, far 10 |

The camera runs on closed paths at an even speed, with a period of 25 to 40 seconds, and never stands still at a turning point. Text stays readable: no jitter and no sudden change of direction.

### Brightness

Set by the user on the HDR desktop. It holds for all looks.

- Steady light stays at about SDR white or below. Only short impacts go above it, to at most 1.6 times SDR white.
- Session names are readable at every moment, also under a flash.
- Calls of one session share their light: each is multiplied by `min(1, (120 / calls)^0.7)`. Every look has to pass with 600 calls in one session.
- Plain white areas last at most about 0.1 seconds. After that a flash shows structure: rays, sparks, folds.
- Check: the share of the picture above white, once a second over a recorded stretch. Its median is at most 0.5 percent.

### Comfort

The picture runs all day, so these are hard limits. The core enforces them, because a live day can bring bursts that no recording has.

- At most 3 large flashes in any second. Large means that 5 percent of the picture or more gets brighter by a tenth of white within 0.1 seconds.
- At most 0.5 percent of the picture flashes more than 3 times a second.
- The mean brightness of the picture changes by at most 0.05 of white in 0.1 seconds. The whole picture never goes dark before an impact, only the place around it.
- The torn picture in Cerebrum belongs to messages only and comes at most every 10 seconds.
- Check: all three values over a recorded stretch at the real size of the screen, in the same test as the collision check. A smaller picture undercounts: one Cortex build showed 4 large flashes at half size and 43 at full size.

### What the core provides

| Part | Use |
|---|---|
| Event list | Session appears, ends, waits, rests, wakes, compacts; subagent born, finished; call starts, result arrives; message charges, launches, lands |
| Fronts | At most 16 at a time, the strongest stay, at most 5 of them from calls. A point `q` moves away from the center by `power * exp(-age * decay) * exp(-((d - speed * age) / width)^2)`. Applied to shapes, particles and haze, and as a slight refraction in the last pass. Letters move as whole glyphs. Names and the stream at the top ignore them |
| Particles | Computed on the graphics card from an emitter and the time, at most 60,000 per frame |
| Volume | Haze marched in quarter size, with structure at several scales and dark lanes, lit by the positions and states of the sessions |
| Shafts | Light drawn outward from the brightest sessions, cut by what stands in the way |
| Depth | Moving camera, depth of field for shapes and dust. Text stays sharp |
| Panels | Open from a line, close to a line, grow with their rows. New rows type themselves in within 0.1 to 0.4 seconds behind a cursor, and older rows slide up |

The layout reserves room for the camera, see the values of each look. A place is kept free as long as a thing is visible, including its exit, so nothing jumps when something comes or goes.

### Timing shared by all looks

| Event | Course |
|---|---|
| Tool call | Peak within 60 ms, over in about 0.4 s, afterglow up to 3 s |
| Result | A light runs back to the session in about 0.4 s. Weaker than the call |
| Message | 0 to 0.6 s charge at the sender, 1.5 s flight with trail and words, impact at 2.1 s, ring-out until about 4.5 s. The words are gone 0.2 s after the impact |
| Session appears | 1.0 to 1.6 s gathering, ignition, name at about 2.0 s, terminal at about 2.3 s |
| Session ends | Panel closes first, light drains for about 1.2 to 1.6 s, last strike, remains drift for up to 4 s |
| Subagent born | Leaves its parent, arrives after 0.9 to 1.3 s, panel opens on impact |
| Subagent finishes | Panel folds in 0.4 s, travels back, arrives at the parent at about 1.0 to 1.2 s |
| Starts waiting | A short stop, red spreads in about 0.7 to 0.9 s, two heavy beats, then a slow pulse every 2.3 to 2.6 s |
| Wakes from waiting | The red breaks in one strike, the color of the look floods back within 0.8 to 1.5 s |
| Compaction | 0.75 s inward, a hold, opens again at about 1.55 s. The context display falls with the recorded value |

**When much happens at once.** One big event leads and is played fully, by the order in rule 3. Others that start within 1.2 seconds of it run at about 40 percent of light, particles and front, with an unchanged course. Calls during a big moment run at half. Calls closer together than 100 ms at the same session share one front. Switches between working and waiting on background work that last less than 400 ms are not shown, because the recorded state can flip several times a second.

### Cortex in motion

Camera at 2940 pixels: a circle of 88 pixels in 25 s, 24 pixels in depth and 0.0075 rad of roll in 31 s, 0.040 rad sideways and 0.030 rad up and down in 37 s. Each session rides its own circle of 17.5 pixels in 12.5 s, and its panels follow slightly behind.

| Event | Choreography |
|---|---|
| Always | Filaments sway, light runs inward along them. A working nucleus has a double beat every 1.9 s, mostly inside the nucleus. Banks of haze drift past each other and take the color of the nearest nucleus |
| Tool call | A filament whips out in 0.12 s and quivers, light runs to its tip, amber sparks burst there and nowhere else, the nucleus recoils. The call of a subagent flashes its panel first and runs down the link in 0.2 s |
| Result | A white spark runs down the filament of that call into the nucleus in 0.42 s |
| Message | The sender drains to a quarter of its light, recoils at launch, and the comet pushes the receiver away. It swings back, its filaments blow to the far side like hair, a torn front runs through the haze |
| Session appears | Haze and 1,500 particles spiral in to one point within 1.0 s, the place around it goes dark for a beat, ignition at 1.2 s, filaments grow in a cascade until 2.2 s |
| Session ends | Filaments are drawn in, the nucleus swells and collapses at 1.25 s, embers drift over a dark patch |
| Subagent born | The membrane bulges for 0.5 s, a drop tears off on a stretching bridge of light and opens into its panel at 1.25 s |
| Subagent finishes | The panel folds into a drop, flies back and is swallowed at 1.15 s. The membrane wobbles |
| Starts waiting | The session freezes for 0.15 s, red spreads from the core, two slow swells at 0.3 and 1.55 s run through the haze, then a pulse every 2.6 s |
| Wakes | A jagged white crack, red shards fly off, teal floods outward until 0.83 s |
| Compaction | All filaments are pressed into the nucleus, it shrinks to half and dims as it packs, trembles, and releases them at 1.55 s |

### Cerebrum in motion

Camera: a circle of 240 units in x and y in 25 s at even speed, without rotation. The lens shifts against it, so the brain keeps its place and everything else slides by its depth. The brain turns by 0.54 rad each way from two overlapping swings of 41 and 15.7 s and nods by 0.10 rad, so it never stands still. The panels do not turn.

| Event | Choreography |
|---|---|
| Always | Light flows along the folds of working regions. Shafts in the color of each region turn with the brain, dust falls through the projector cone, a slice travels through the brain. The projection ripples softly by a few percent |
| Tool call | A spark runs down the leader line and strikes the region after 0.16 s. Gold cracks run from that point along the folds, bleed into the neighboring regions and cool to dark orange in about 1.5 s |
| Result | A pale green thread follows the nearest fold from the call to the leader line in 0.34 s and reaches the terminal 0.22 s later, the new row types itself in |
| Message | The region of the sender gathers light, a bolt dives through the inside and lights the tissue it passes. Only the receiving region dims before the impact. Then the bolt breaks out with shards and sparks, the picture tears for 85 ms, and a wave travels over the curved surface of the whole brain and pushes the haze aside |
| Session appears | A spark hits a dark area, light fills the folds until 1.47 s, two small sparks close the border from 1.10 to 1.65 s, which throws off grains, the leader line shoots out, the terminal opens |
| Session ends | The leader line retracts, light drains to one point until 1.58 s, the border crumbles into grains that fall into the cone |
| Subagent born | A piece of light lifts off the region on a thread and bursts into its panel at 0.90 s |
| Subagent finishes | The panel collapses, the light runs back along the thread and soaks into the folds at 0.95 s |
| Starts waiting | The region dims for 0.3 s, red moves in from the border, at 1.2 s a beam slams into the ceiling, red light stands in the haze. Two heavy swells 0.85 s apart, then a soft one every 2.6 s, always from the border inward |
| Wakes | The beam breaks into pieces that turn green and fall, green sweeps the region in 1.5 s |
| Compaction | The points of light rush together within 0.75 s while the folds run inward, hold until 1.55 s, and flow apart again |

### Substrate in motion

Heavy, electric, mechanical. Camera: a slow glide over the board, as if on a rail.

| Event | Choreography |
|---|---|
| Always | Current creeps along the traces of working chips in uneven surges. Heat shimmers above them, dust lies in the light of the headers. Low light rakes across the board and throws long shadows |
| Tool call | A relay snaps: the bar on the strip slams up in 60 ms, the header flashes, an arc jumps between two pins, the chip dips by a few pixels |
| Result | A pulse runs back from the part into the pins |
| Message | Capacitors around the sender charge one after the other, the light races along the trace, throws sparks at every bend, and strikes the receiver. The board bends in a wave and parts rattle in their sockets |
| Session appears | Traces etch themselves toward an empty place, solder melts and glows, the chip drops from above and seats with a hard impact, pins light up in sequence |
| Session ends | The strip goes dark bar by bar, a fuse blows with one arc, the chip lifts out, smoke stays over the empty socket |
| Subagent born | A part breaks out of the edge of the chip, slides along a new trace and clicks into place |
| Subagent finishes | The part unlocks, is pulled back along its trace and is absorbed. The trace cools from white to amber to dark |
| Starts waiting | The current stops, a breaker trips with a red arc around the outline, two beats of red light through the board |
| Wakes | The breaker closes, amber current floods the traces outward |
| Compaction | All bars of the strip are pushed together into one block by a slider, it glows white, and the freed strip lights up again |

### Orrery in motion

Precise, cold, like large clockwork. Camera: a slow orbit around the fixed tilt.

| Event | Choreography |
|---|---|
| Always | Rings turn against each other in small steps, each with a hard stop. Ice dust hangs in depth and catches the light of the dials. Shafts fall between the rings |
| Tool call | The hand strikes the tick at the top, the tick flares gold, the ring jerks one step and swings back like a bell |
| Result | A glint runs around the ring back to the hub |
| Message | The rings of the sender align and wind up, the comet is slung off tangentially, and is caught by the outer ring of the receiver, which spins from the impact and slows down |
| Session appears | Fragments of rings fly in out of the dark, interlock from the outside in, the last one locks with a strike, the hub lights up |
| Session ends | The rings lose their rhythm, stop one after the other, tilt apart and drift away as splinters |
| Subagent born | A small ring is released from the hub, swings out on a widening orbit and locks at its place |
| Subagent finishes | Its orbit decays in a spiral into the hub, which rings |
| Starts waiting | All rings stop dead. One of them turns red, two strokes like a tower clock, then a slow red sweep |
| Wakes | The movement releases, all rings catch up with a fast run and settle into their beat |
| Compaction | The rings slide into each other to one thick white band, which opens again with fewer ticks |

### Arcology in motion

A city at night in rain and smog. Camera: a slow flight over the roofs.

| Event | Choreography |
|---|---|
| Always | Banks of smog drift between the towers and take their light, rain falls at several depths, wet streets mirror the signs. Signs of working towers hum unevenly |
| Tool call | A window slams on, a band of light shoots up the tower in 0.2 s, the roof sign flares, smog above it lights up |
| Result | Light falls down the elevator shaft back to the ground |
| Message | The tower pulls light up from its base, the bolt leaves the roof, races along the elevated road, pulls the rain behind it and hits the receiving tower. Windows around it flash in a ring that runs through the streets |
| Session appears | The ground breaks open with light, the frame of the tower rises storey by storey with impacts that get faster, the roof sign ignites last |
| Session ends | Power fails from the top down, storey by storey, the sign flickers once and dies, the dark tower sinks into the smog |
| Subagent born | A craft drops off the roof, draws a cable behind it, and hangs up its billboard at its place |
| Subagent finishes | The billboard folds, the craft returns and lands, the roof lights up in a ring |
| Starts waiting | The tower alone goes dark for 0.15 s, the red outline draws itself upward, the beacon fires a column into the clouds, two beats light the smog from below |
| Wakes | The column breaks off, the windows switch back on from the bottom up |
| Compaction | Lit windows fall down through the storeys and gather in the lobby, a white block of light, then the lowest storeys light up again |

### Slipstream in motion

Speed. Camera: the view leans into the bends of the tunnel, the vanishing point drifts.

| Event | Choreography |
|---|---|
| Always | The tunnel bends slowly, fog tears past in shreds, streaks at several speeds. Rails of working lanes vibrate |
| Tool call | A bar slams into the mouth of the lane and is ripped away into the depth, with a pressure wave down the lane |
| Result | A spark comes back out of the depth and strikes the mouth |
| Message | Air is sucked toward the sender, the bolt shoots across the open middle on a curve, its wake twists the fog, and on impact a ring of pressure races down the whole tunnel |
| Session appears | A point of light far away at the vanishing point rushes nearer, tears a new lane open behind it and stops at the mouth with a boom |
| Session ends | The lane tears loose at the mouth, whips once and is pulled into the depth until it is a point that goes out |
| Subagent born | A splinter peels off the lane, spirals around it once and locks in beside it |
| Subagent finishes | It is caught by the lane again, dives in, and a swelling runs down the rails |
| Starts waiting | The lane brakes hard: bars bunch up, sparks fly from the rails, everything turns red. Two pulses run into the depth |
| Wakes | The jam bursts, the bars shoot away all at once |
| Compaction | The bars of the lane collapse into one white ring that is fired into the depth |

### Ridgeline in motion

Slow and huge, thunder instead of clicks. Camera: a slow travel sideways, so that near ridges pass in front of far ones.

Each range stands on its own plane on one shared ground: the farther, the smaller towards the centre, the higher and the fainter. Faint rails for the minutes of the hour run over the ground from range to range and converge. The camera turns around a middle plane, so near ranges slide one way and far ones the other. The layout reserves the room that names and panels need for it. The air dims the land and not the text. A dark rim behind each crest keeps two ranges from running into one.

| Event | Choreography |
|---|---|
| Always | Mist flows through the valleys, light of the aurora falls in curtains and moves, snow drifts off the crests of working ridges, the water mirrors all of it |
| Tool call | The rock at the right edge is thrust up in 80 ms, a spark bursts on the summit, stones and light run down the slope |
| Result | A glimmer runs down the slope into the river |
| Message | Lightning gathers inside the ridge, a meteor rises, lights valleys and mist along its way and hits the other ridge. Light runs along the whole crest, mist is pushed aside, the water rises in rings |
| Session appears | The ground shakes, cracks glow in the dark plain, the ridge pushes up in three heavy thrusts, its crest line catches fire from left to right |
| Session ends | The crest goes out, the ridge breaks from the summit down and sinks into rising mist |
| Subagent born | A boulder of light breaks off the crest, rolls down and comes to rest as a small hill with its panel |
| Subagent finishes | The hill dissolves into sparks that climb back up to the crest |
| Starts waiting | The wind stops. The signal fire strikes up red, two beats of red light over snow and clouds, then it burns slowly |
| Wakes | A gust blows the fire out, coral light runs along the crest |
| Compaction | The peaks sink into the ridge like a wave running to the right, one bright line stays, and new summits grow from it |

### Abyss in motion

Weight and drag. Everything has a bow wave and swings after. Camera: drifts with a slow current.

| Event | Choreography |
|---|---|
| Always | Light from the surface falls in moving shafts. Plankton at several depths lights up in the wake of whatever moves. Working animals swim with strong uneven strokes, their strands follow late |
| Tool call | One hard stroke of the bell in 60 ms, a bead shoots into the strand, a pressure ring pushes plankton aside |
| Result | A bead climbs the strand back into the bell |
| Message | The bell fills with light and contracts, a dart shoots off with a cavity of bubbles behind it, and on impact the other animal is thrown back, its strands whirl, plankton lights up in a sphere |
| Session appears | Plankton gathers into a ball from all sides, a dark pulse, a bell unfolds with a first huge stroke, strands grow downward |
| Session ends | The strokes get weaker, the light withdraws into the center, the animal lets go and sinks as a rain of glowing flakes |
| Subagent born | A bud swells on the rim, tears off, and swims to its place in three quick strokes on its cord |
| Subagent finishes | It is reeled in by the cord and merges with the bell, which flares |
| Starts waiting | The animal stiffens, red spreads from the rim, two deep beats push the water, then a slow red glow |
| Wakes | It shakes, red scales come off, color floods back with a strong stroke |
| Compaction | Strands and beads are drawn up into the bell, it closes to a white sphere, then opens again with short strands |

## Rendering

**Frame.** One background pass, with the haze at quarter size. All shapes and glyphs as instanced quads from one buffer (96 bytes each), and one draw call per particle emitter in between, in painter's order. Then a bloom chain of seven steps, one pass for light shafts, and one for refraction and tone mapping. Colors are linear FP16 from start to end.

**Solids.** A look can also put lit bodies into the picture, and Symbiont does: boxes, round shapes and free meshes with a depth buffer, a shadow map of up to 4096 pixels, ambient occlusion at half size, four samples a pixel, soft reflections of a made studio and a glass pass. Its own shaders give them their material, can move the vertices of a mesh, and can draw textures that the others read. Solids hide text and shapes behind them, so the collision check also finds an opaque solid in front of text. It does not know what a shader moves. A look without solids pays nothing for this. The interface is `draw/solids.h` and `draw/kit.h`.

**Text.** DirectWrite rasterizes glyphs in grayscale at their real pixel size into one atlas, and the renderer places them. Windows Terminal splits the work in the same way. Tilted panels sample the atlas with mips and anisotropic filtering. Text on a working session is never smaller than 13 pixels at 100 percent scaling, and grows with the scaling of the monitor. Direct2D per frame was rejected because each switch costs a flush. Distance fields are weaker at these sizes and stay an option for large names only.

**HDR.** The swap chain is FP16 scRGB in both modes. In HDR the picture is scaled by the user's SDR white level, which is 240 nits on this display, and short highlights may go to 1.6 times that, see [Brightness](#brightness). In SDR a tone curve brings them back to white. A change of the HDR switch shows up in `IDXGIFactory1::IsCurrent`, which is checked at each wake-up and once a second.

**High DPI.** The manifest asks for per-monitor DPI awareness. Everything is laid out in physical pixels, with one atlas per scale in use.

**Several monitors.** One host window and one swap chain per monitor, one device per graphics adapter. Each monitor has the look of the tray menu; the primary monitor shows all sessions, and further monitors show the same scene laid out for their shape. A monitor can be switched off in the settings. The adapter is found through the output that owns the monitor: this machine has two adapters named RTX 4090, and the virtual display reports a third id of its own.

**Frame rate.** A steady 60 frames a second whenever the picture is visible, because camera, haze and sessions always move. Smoothness comes before saving power. A waitable swap chain with one finished frame in reserve sets the pace, and the scene is a function of time, so a change of rate does not change speed. The user can fix the rate at 30.

### GPU budget

The budget for every look is 2 ms a frame at 2940x1848, as the 95th percentile, together with a steady 60 frames a second. The user raised it from 0.5 ms in favor of motion and atmosphere.

| | Still picture version, nine sessions | Still picture version, quiet | With motion |
|---|---|---|---|
| Cortex | 0.21 ms | 0.17 ms | 0.65 to 0.66 ms, 95th percentile 1.33 to 1.48 ms |
| Substrate | 0.23 ms | 0.17 ms | Not in the prototype |
| Orrery | 0.20 ms | 0.17 ms | Not in the prototype |
| Cerebrum | 0.48 ms | 0.42 ms | 1.03 to 1.04 ms, 95th percentile 1.94 to 2.24 ms |
| Arcology | 0.29 ms | 0.21 ms | Not in the prototype |
| Slipstream | 0.27 ms | 0.23 ms | Not in the prototype |
| Ridgeline | 0.39 ms | 0.20 ms | Not in the prototype |
| Abyss | 0.27 ms | 0.18 ms | Not in the prototype |

The values with motion come from three runs each over the whole recorded stretch, with about 10 percent other load on the card. Cerebrum was over the budget in one of three runs, so it has no reserve. Its slow moments did not repeat at the same places, which points to the other load. If it has to become cheaper, its haze and the folds of the brain are the largest parts.

Medians by GPU timestamps on the RTX 4090 with no game running, drawn offscreen, so the cost of showing the picture is not included. Memory on the card was about 115 MB, the budget is 300 MB, and 450 MB for the looks with solids: four samples a pixel and a shadow map take that much, and it is given back about ten seconds after a switch to another look. Building a frame on the processor has a budget of 4 ms as the 95th percentile. Ridgeline took 4.6 ms in the still picture version and has to become cheaper.

**First live run** on the desktop, 60 Hz and HDR: Cerebrum 58.6 frames a second with 31 frames over 25 ms, Cortex 59.4 with 10, and single gaps of up to 234 ms. Building a frame never took more than 1.3 ms in Cerebrum, so the drawing code was not the cause. Suspected are the missing reserve of a finished frame and the lowest GPU priority. The app therefore uses three buffers with one in reserve and normal priority. A steady 60 is not proven until it has run on the desktop that way. Not measured either: the effect on a running game, on the encoder and on a local model. Stage 4 measures all three, with the wallpaper visible on a second monitor.

2 ms at 60 frames a second is 12 percent of the GPU. If the 95th percentile over 5 seconds goes over budget, the app first takes fewer steps through the haze and fewer particles, then smaller bloom sizes, and only then drops to 30 frames. It never drops data. GPU priority is normal and can be changed. Whether a running game suffers is measured in stage 4. If it does, the priority goes down while a game runs.

**Lost device.** Drop everything, find the adapter again, rebuild, and wait longer after each failed try. The scene lives outside the renderer and is not affected.

### Living in the desktop

- **Explorer restarts.** The host window dies with Explorer. In the proof `Present` still returned success after that, so the app cannot rely on it. It listens for `TaskbarCreated` in a hidden top-level window and also checks once a second that its host window exists, has the right parent and sits right under the icons. Then it attaches again and presents a complete frame before the window becomes visible.
- **A display is added or removed**, which happens each time the virtual streaming display starts or stops. `WM_DISPLAYCHANGE` is collected for 250 ms, then monitors are compared by device path. Known ones keep their state, new ones start unpaused. With no display left the app draws nothing and keeps reading.
- **Slideshow wallpapers** make Explorer rebuild the layer. The same once-a-second check covers it.
- **Exit and uninstall.** The app removes its windows and the normal wallpaper is visible again.

## Pausing

The app must not cost anything when nobody sees it, and must not find that out by polling windows. The check of its own host window once a second is the only timer, and it stops while the session is locked, asleep or without a display.

```
draw(monitor) = not hidden by the user
            and not locked, display on, not suspended
            and not covered(monitor)
```

**Covered.** The app takes the work area of the monitor and subtracts the visible frame of each window from the top down, until it reaches the desktop. If what is left are strips of at most 8 pixels and less than 1 percent of the area, the monitor is covered. That treats a maximized window, a full screen game and two snapped windows side by side alike. Windows that are invisible, minimized, cloaked, click-through, tool windows, or shaped, and layered ones that are not known to be opaque, do not count as cover. When in doubt it keeps drawing.

**What triggers the check.** `SetWinEventHook` out of context, for foreground, move and size, minimize, show, hide, destroy, cloak and desktop switch. An event only asks for a new check, at most one in 100 ms, with one more 300 ms after the last. Covered for 500 ms pauses, uncovered resumes at once.

**System state.** `WTSRegisterSessionNotification` for lock and unlock, `GUID_SESSION_DISPLAY_STATUS` for the display, `PBT_APMSUSPEND` and `PBT_APMRESUMEAUTOMATIC` for sleep. The state at start is read, not assumed.

**Measured** in a test program over 300 seconds on this desktop: 1.1 events a second on average and at most 49, 1.0 ms median and 7.2 ms at worst for a check, 0.04 percent of one processor core. All 31 tests of the cover rule passed. **Not measured:** resume on the live desktop (the monitor was covered the whole time), real games, lock, sleep, display off, Show Desktop, overlays and windows of elevated programs. They are test cases in stage 3.

**Resume shows the present:**

1. Reading goes on while paused, so the board is current. Pausing stops drawing, not data.
2. While paused, changes go into the scene without animation.
3. On resume the layout settles fully, clocks restart, and one complete frame is presented before the next one moves.
4. Calls from before the resume do not flash. Their quiet traces (ticks, the stream) are there. Messages delivered while nothing was visible fly afterwards (since 1.0.1): the newest eight of the last hour, oldest first, 4.5 s apart, with as much light as live ones and with the time of delivery before their words, which stand upright above the head and above the panels. They have no events and nothing live waits for them. A program start replays nothing.
5. If another monitor kept drawing, the resumed one joins its current state.

After sleep the last hour has a gap where the machine slept, as it should.

**Rejected:** `DXGI_STATUS_OCCLUDED` (in the proof every present returned it on a hidden desktop, but flip model chains are documented not to use it, and noticing the end would need polling), `RegisterOcclusionStatusWindow`, `SHQueryUserNotificationState` (polled), `ABN_FULLSCREENAPP` (one monitor, full screen only).

## Tray and settings

The app has no main window. The tray icon is its only control.

```
  Hide wallpaper            Ctrl+Alt+W
  Look                    > (o) Cortex
                            ( ) Substrate
                            ...
                            [ ] Change every 30 minutes
  [ ] Dim what is quiet
  Settings...
  Open Claude Explorer      (only if it is installed)
  Quit
```

- **Hide wallpaper** is the fast way out for a shared screen, because terminals show whatever a session reads. One click or the shortcut removes the app's windows within one frame, and the normal wallpaper is back. It stays hidden, also after a restart, until the user shows it again. The tray icon shows the state. If the shortcut is taken, the settings say so and offer another.
- **Look** switches live: the old picture fades out and the new one in, in 400 ms. Both use the same scene, so nothing is lost. The choice is remembered.
- **Change every 30 minutes** is a proposal and off by default. It waits until no message is in flight.
- **Dim what is quiet** is off by default, works in every look, takes effect live with a fade of 1.2 s and is remembered. Background, atmosphere, idle sessions and those waiting on background work, with their panels, keep a fifth of their light. Working sessions, their running panels, new calls and messages in flight keep all of it. A session waiting for the user stays fully red, its panels keep about half. A quiet session is lit for a moment while a call or a message happens at it. Nothing moves, only the light changes. The core starts each frame at the quiet level, and a look marks what belongs to a session with `AtLevel`, so whatever it forgets is dim rather than bright.
- **Settings**: monitors, frame rate, start with Windows, shortcut, minutes for the change. Stored in `%LOCALAPPDATA%\Wetware\settings.json`.

Not proposed, but possible later: hiding the wallpaper by itself while the screen is shared. Windows offers no reliable signal for that.

## Non-goals

- No notifications, no clicking on the picture, no replay. Claude Explorer has them.
- No legend, and no setting for one.
- No reduced motion or streaming mode.
- No looks by others, no plug-in interface, no look editor.
- No sessions from other machines.
- No lock screen, no screen saver, no Windows 10, no macOS.
- No sound.
- No change to Claude Explorer's hooks or files.

## Build plan

Sizes are lines of code with tests, estimated from the prototype (about 1,000 lines for core and three looks, very dense) and from the readers in this repository.

| Stage | Content | Done when | Lines |
|---|---|---|---|
| 0 | Desktop test: which attach method shows a picture on this Windows build | Done, all three do | none |
| 1 | Session feed without Qt, additions to `cx_sessions`, scene with stable identity | Claude Explorer still passes all tests on the shared watcher | 900 |
| 2 | Core: device, atlas, instances, bloom, tone mapping, panels, messages, layout rule and its check. Look: Cortex | Offscreen pictures of recorded scenes, no collisions from 0 to 14 sessions | 2,800 |
| 3 | Host: attach, monitors, HDR, pausing, resume, Explorer restart, lost device | Each case in Pausing and Living in the desktop checked on the real desktop | 1,900 |
| 4 | Tray, hide, live switching, settings. Looks: Substrate, Orrery. Measurements beside a game, the encoder and a model | The user can run it daily from the build folder, budgets met | 1,700 |
| 5 | Looks: Cerebrum, Arcology | Both pass check and budget | 1,300 |
| 6 | Looks: Slipstream, Ridgeline, Abyss. Timed change, if wanted | All eight pass check and budget | 1,900 |
| 7 | Name in all places, icon, installer, signing, release workflow. **First release** with all eight looks | Installs, updates and uninstalls silently | 500 |

About 11,000 lines. Stages 1, 2 and 3 can start side by side. Looks are independent of each other and can be built in parallel once stage 2 is done.

The base is master at 1.5.0 (fc574fa) or later, where Claude Explorer no longer has wallpaper mode. The user sees the app on the desktop from stage 3 on, long before the release.

**Tests.** The scene, the layout rule, the cover rule and the readers are plain functions with unit tests. Each look renders recorded scenes on the software rasterizer in CI, with the collision check and a check that every drawn string is in the scene. The recorded scenes in the repository are made up for the tests and hold no private text. What CI cannot see (desktop, HDR, sleep, games) is a written checklist per release.

**Installer.** Wetware gets a Forge installer of its own, separate from Claude Explorer's: `installer-wetware.toml`, machine scope, with the names above. It asks for Windows 11 and closes a running `Wetware.exe` through the restart manager. Options: start menu entry and hooks, both on by default. The hooks are registered by `wethook.exe install` in `post_install` and removed by `wethook.exe uninstall` in `pre_uninstall`, both with `as = "user"`, exactly as in `installer.toml`. The payload is `Wetware.exe`, `wethook.exe` and the Visual C++ runtime files, since this repository links the runtime dynamically. No Qt. The binaries are signed before the installer is built. Removing Wetware leaves its settings and log, as Claude Explorer does.

**Versions.** Wetware has its own version number, starting at 1.0.0, in `cmake/WetwareVersion.cmake` and `installer-wetware.toml`, and CI checks that they agree. Tags `wetware-v*` start its own workflow, `release-wetware.yml`. The workflow of Claude Explorer listens to `v*` and is not started by them. Releases of the app are not marked as the latest release of the repository, so links to the latest Claude Explorer stay right.

**Reference pictures and prototype.** Both hold text of real sessions, so they stay on the user's machine and never enter this repository: `%LOCALAPPDATA%\Strategos\evidence\16\18`, pictures at the top, code in `prototype\`. The README there says what each file is. The build order should copy ideas and formulas, not files: the code is dense, untested throwaway work without error handling.

| Take over | Where | Why |
|---|---|---|
| Cover rule for pausing | `pause/coverage.h`, `pause/tests.cpp` | Plain functions with 31 passing tests. The closest to product code |
| Event handling for pausing | `pause/probe.cpp` | Which window events are needed, and how they are bundled |
| Attach and clean removal | `attach/attach_probe.cpp` | Window styles, order under the icons, swap chain and DirectComposition calls that worked on the real desktop |
| One instance type and one draw call for text, lines, arcs, glow and panels | `looks/scene.h`, `looks/look.hlsl` | Carries the whole picture |
| Collision check and panel placement | `pack` in `looks/core_old.h`, `--check` in `looks/main.cpp` | The layout rule in a working form |
| Shape, color and motion of each look | `looks/look_<name>.cpp`, `looks/looks.cpp` for the first three, `looks/bg_<name>.hlsl` | The pictures come from here |
| Bloom, tone curve | `looks/look.hlsl`, `looks/main.cpp` | The tuned values |

Do not take over: the scene files, the scripts that build them, the layout search of Arcology (up to 2 seconds), and the glyph atlas, which has fixed sizes.

## Decisions made here

Calls made while designing, for a check while reading:

- No Qt in the app. Tray and settings in plain Win32.
- 60 frames a second whenever the picture is visible. The choice of 30 stays in the settings.
- The hide shortcut is Ctrl+Alt+W, and hidden survives a restart.
- A streak starts with the confirmed delivery, up to about a second after the call.
- Further monitors show the same scene and the same look.
- The first release waits for all eight looks.
- A finished tool box goes 12 seconds after its start, because no end is recorded.
- Links between sessions that exchanged a message last an hour and start empty.
- Wetware is versioned and released apart from Claude Explorer.
- Wetware brings a hook program of its own instead of sharing `cxhook.exe`.

## Open

Neither stops the build. Without an answer the recommendation holds.

1. **Look on first start.** Recommended: Cortex.
2. **Timed change of looks.** Proposed, off by default.

## Left to the builder

File layout inside the app, class names, the exact shaders, atlas packing, easing curves, and how recorded test scenes are stored. The pictures are the reference for the looks.
