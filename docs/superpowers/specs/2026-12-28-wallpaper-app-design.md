# Wetware: design

Status: name and looks are settled by the user. The rest is for approval.

## Intent

A live wallpaper that shows what every Claude Code session on this machine is doing, as a dense science fiction picture: an AI brain at work. It is there to be looked at. Claude Explorer stays the tool to read and click in.

Wetware is its own app in this repository, with its own name, icon, settings and installer. It shares the code that reads sessions and draws with its own GPU renderer. It ships with eight looks.

## Goals

- Eight looks that differ in structure, motion and material, not only in color.
- Everything that looks like information is information: each text, number, node, link, pulse and streak comes from a real session.
- Terminal boxes, task lists, tool calls, labels and rings stay. Messages between sessions are streaks of light.
- It runs all day beside games, a video encoder and local models on one RTX 4090 without anyone noticing its cost.
- It stops drawing when nobody can see it and comes back with the current picture.

**What would make it a failure even if it works:** invented activity, colliding boxes, a stutter in a game, a picture that is wrong after a resume, or private text on screen in a shared session with no fast way to hide it.

## Settled by the user

| Decision | Consequence |
|---|---|
| Separate app, same repository, shared session reading | New executable beside Claude Explorer |
| "The command stream up top can remain, but no legend/key." | The tool call stream is at the top of every look. There is no legend, not even behind a setting. Claude Explorer keeps its key |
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
         looks/    eight modules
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

Each effect with the signal that drives it. What is not in these tables does not move or light up.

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

### Known weaknesses of the looks

They are design work for the build, not open questions.

- A quiet scene in which every session waits is almost entirely red. The new background work state removes most of these cases. For the rest, red stays on the session itself and leaves panels and surroundings in the color of the look.
- Words of a message are partly hidden where the path passes behind panels. The build picks the path with the least cover.
- Ridgeline hides some of its own peaks behind panels, and an old quiet scene has all peaks at the left.
- Subagents, task lists, conflicts and up to 12 sessions were only tested with copied records in Arcology, Slipstream, Ridgeline and Abyss, and not at all in Cerebrum. No recorded moment had a task list, so the pictures show none.
- Arcology needs up to 2 seconds to find its layout. The layout runs on the feed thread, so frames are not held up, but the search has to become faster.

## Rendering

**Frame.** One background pass at quarter size, all shapes and glyphs as instanced quads from one buffer (96 bytes each) in one draw call, a bloom chain of seven steps, one pass for tone mapping. Colors are linear FP16 from start to end.

**Text.** DirectWrite rasterizes glyphs in grayscale at their real pixel size into one atlas, and the renderer places them. Windows Terminal splits the work in the same way. Tilted panels sample the atlas with mips and anisotropic filtering. Text on a working session is never smaller than 13 pixels at 100 percent scaling, and grows with the scaling of the monitor. Direct2D per frame was rejected because each switch costs a flush. Distance fields are weaker at these sizes and stay an option for large names only.

**HDR.** The swap chain is FP16 scRGB in both modes. In HDR the picture is scaled by the user's SDR white level, which is 240 nits on this display, and highlights such as streak heads may go to about 3 times that. In SDR a tone curve brings them back to white. A change of the HDR switch shows up in `IDXGIFactory1::IsCurrent`, which is checked at each wake-up and once a second.

**High DPI.** The manifest asks for per-monitor DPI awareness. Everything is laid out in physical pixels, with one atlas per scale in use.

**Several monitors.** One host window and one swap chain per monitor, one device per graphics adapter. Each monitor has the look of the tray menu; the primary monitor shows all sessions, and further monitors show the same scene laid out for their shape. A monitor can be switched off in the settings. The adapter is found through the output that owns the monitor: this machine has two adapters named RTX 4090, and the virtual display reports a third id of its own.

**Frame rate.** 60 frames a second while something moves that a person follows: a message, a new panel, a layout change. 30 otherwise. A waitable swap chain with one frame of latency sets the pace, and the scene is a function of time, so a change of rate does not change speed. The user can fix the rate at 30.

### GPU budget

| | Budget at 2940x1848 | Measured in the prototype, nine-session scene |
|---|---|---|
| Cortex | 0.5 ms | 0.21 ms |
| Substrate | 0.5 ms | 0.23 ms |
| Orrery | 0.5 ms | 0.20 ms |
| Cerebrum, Arcology, Slipstream, Ridgeline, Abyss | 0.5 ms each | Not measured yet, the card was in use |
| Quiet scene, the first three | 0.3 ms | 0.17 ms |
| Memory on the card | 300 MB | 115 MB, without swap chain |
| Building a frame on the processor | 1.0 ms | 0.4 to 0.7 ms |

Medians of 84 frames by GPU timestamps, on the RTX 4090 at about 2.6 GHz with no game running. Cortex at 3840x2160 took 0.27 ms. The prototype has no swap chain, so the cost of showing the picture is not in these numbers. Not measured: the effect on a running game, on the encoder and on a local model. Stage 4 measures all three, with the wallpaper visible on a second monitor.

0.5 ms at 30 frames a second is 1.5 percent of the GPU, at 60 it is 3 percent. If the median over 5 seconds goes over budget, the app drops to 30 frames, then halves the background and bloom sizes. It never drops data. It also asks Windows for low GPU priority, so a game goes first.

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

**Resume shows the present, without a replay:**

1. Reading goes on while paused, so the board is current. Pausing stops drawing, not data.
2. While paused, changes go into the scene without animation.
3. On resume the layout settles fully, clocks restart, and one complete frame is presented before the next one moves.
4. Calls and messages from before the resume do not flash or fly. Their quiet traces (ticks, cooled paths, the stream) are there.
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
  Settings...
  Open Claude Explorer      (only if it is installed)
  Quit
```

- **Hide wallpaper** is the fast way out for a shared screen, because terminals show whatever a session reads. One click or the shortcut removes the app's windows within one frame, and the normal wallpaper is back. It stays hidden, also after a restart, until the user shows it again. The tray icon shows the state. If the shortcut is taken, the settings say so and offer another.
- **Look** switches live: the old picture fades out and the new one in, in 400 ms. Both use the same scene, so nothing is lost. The choice is remembered.
- **Change every 30 minutes** is a proposal and off by default. It waits until no message is in flight.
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
- 60 frames a second only while something moves that a person follows, otherwise 30.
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
