# Wetware: Symbiont

A tenth look, id `symbiont`, title "Symbiont". The rules of `2026-12-28-wallpaper-app-design.md` hold: only real data, words only through `Text`, red only for a session that needs the user, everything a function of the clock, the comfort limits, the frame budget.

## What it is

The inside of one alien body that fills the screen. Its flesh is a violet, wet, veined tissue with chambers in it. Each session is an organ that hangs in a chamber of its own. Around the organ lies its mantle, a wide frilled skin that grows outward ring by ring: the last hour is embedded in it as spores, the youngest at the organ and the oldest at the rim. Around the mantle, on stalks that carry fluid, hang the youngest nodes: one body for each thing that the session did or that happened to it, with a short title beside it. Subagents are smaller organs that bud off and grow stalks of their own. Messages run through the walls from chamber to chamber.

There are no panels and no stream of calls at the top: each call is a node where it happened. Running text is one line under the name of a working session: the last line of its terminal.

**Not Cortex:** that is light in empty space. **Not Abyss:** that is single animals in water. This is matter: solid, lit, wet, with shadows, and no empty space.

## Structure

| Part | Made of | Where |
|---|---|---|
| Tissue: walls, chamber floors, veins, pores | A height field drawn at half size each frame (`bake.hlsl`), lit at full size (`bg.hlsl`) | behind everything |
| Mantle with its growth rings | The same height field, around each organ | behind the spores |
| Organs, subagents, nodes, spores, stalks | Solids: meshes that stay on the card, moved in the vertex shader (`forms*.cpp`, `organs*.cpp`, `surface.hlsl`). Small ones on the screen use a mesh with fewer triangles | the picture plane |
| Titles, names, light, particles | Quads of the canvas | on top |

**Color.** The floors of the chambers are near black indigo to blue violet, the walls run through plum, teal, ochre and pale flesh, never red. Organs come in five flesh colors (bone, ochre, teal, gray green, olive) and four body forms; the session's key picks both, so a session keeps its look. Living light is acid green to gold in working organs and pale violet in resting ones. Families of nodes have hues of their own (below). Red is only the organ of a session that needs the user, and the skin right around it.

**Space.** `layout.cpp` splits the picture into one chamber for each session, by how much it has to show. The organ stands in the chamber with name and state beside or below it. Titled nodes are packed around it, nearest first. A node that has a place keeps it. When there is no room, the oldest finished node with the least importance lets go: it loses its title and sinks into the mantle as a spore. It is never dropped before its hour is over, and the name of a session never goes.

**Importance**, highest first: running calls and work, what waits for the user, failures of the last ten minutes, what is younger than 12 seconds, prompts, then everything else by age.

**A spore's place** follows from its age and key alone, `sporeAt()`: the distance from the organ grows with the age, evenly by area, and the angle comes from the key. So the hour drifts outward like growth rings, and no layout is needed for it.

**Text.** What lies behind a line of text sinks into shadow with a soft edge (`Canvas::shade`): the tissue widely, and stalks and cords only where they pass the line. Headers get more of it than titles. The state line of a session that needs the user is in a lighter red, since pure red reaches a contrast of 5.3 on black at best. `test_symbiont_text.cpp` holds the contrast of the worst letter of every text at its worst spot to at least 7 for headers and 4.5 for the rest, by the formula of WCAG 2. `wetshot --contrast` prints it for any scene.

## Course of a node

| Time | What happens |
|---|---|
| 0 | A bulge leaves the organ, or the subagent whose call it is, and runs along a growing stalk |
| 0.45 s | It opens into its form with a small overshoot, light at its peak, title in |
| while it runs | The form works: it turns, pumps or looks, and light creeps along the stalk toward it |
| result | A bright bead runs back along the stalk to the organ in 0.42 s, the form settles and its light sinks |
| failure | The form cracks: its flesh goes pale and dry with a sulfur yellow rim. The scar stays in the mantle for its hour |
| later | It lets go, sinks into the mantle in 1.1 s and is a spore of the same form until it is an hour old |

## Signs

The kind can be read from the silhouette. `NodeKind` in `scene.h` is the list.

| Kind | Form | Hue |
|---|---|---|
| Read | Cup with a lens in it | cyan |
| Edit | Pod with an open, stitched seam | gold |
| Write | Drop with a fresh bright tip | gold |
| Search | Radiolarian: a ball with long feelers | cyan |
| Shell | Coiled shell | green |
| Background | The same shell inside a turning ring | green |
| Monitor | Eye on a stalk that looks around | green |
| Web | Round net with spokes | blue |
| Mcp | Capsid: a faceted ball with pegs | magenta |
| Skill | Coiled fern | magenta |
| Spawn | Clear egg with an embryo | white violet |
| Send | Dart with a long tail | white |
| Tasks | Open pod with a row of peas | amber |
| Plan | Branching coral | amber |
| Question | Crook with a bead below it | white |
| Wakeup | Waisted chrysalis | amber |
| Tool | Ribbed capsule | magenta |
| Prompt | Anemone, larger than all others | white gold |
| Queued | Closed bud on two scales | white gold |
| Told | Forked receptor with a drop in it | white gold |
| Says | Fan of a bracket fungus | pale green |
| Thinks | Ball of brain coral | violet |
| Starts | Seed with two leaves | pale green |
| TurnEnds | Flat lid with a rim | violet |
| Notice | Bell with a clapper | amber |
| Permission | Two valves, half open | amber |
| Denied | Two valves, shut, with a band around them | sulfur |
| Interrupt | Cut stump | sulfur |
| Error | Burst husk | sulfur |
| Compaction | Stack of pressed discs | violet |
| Model | Piece of a double helix | blue |
| Mode | Three lobes | blue |
| Hook | Barbed claw | magenta |
| Context | Block of gills | violet |
| FileChange | Leaf with a bite out of it | gold |
| Place | Holdfast with three feet | blue |
| Config | Sand dollar with five petals | blue |
| Elicit | Round mouth with teeth | amber |
| Other | Lump with three knobs | gray violet |

What happens to a session as a whole:

| Event | Sign |
|---|---|
| SessionAppears | The wall splits, a chamber swells open, the organ inflates and beats for the first time |
| SessionEnds | The organ shrivels, its light drains into the wall, the chamber closes over it |
| SessionWaits | The organ clenches, red runs out from its core over the skin, two heavy beats, then one every 2.6 s |
| SessionRests | The beat gets slower, the light sinks. Waiting on background work: half bright, with a dashed ring of light and lit stalks to that work |
| SessionWakes | Red or dusk breaks up, green light floods the organ from its root |
| SessionCompacts | The mantle is drawn in, the organ is squeezed to half its size, holds, and lets go at 1.55 s |
| AgentBorn | A bud swells on the organ, tears off and drags a cord behind it |
| AgentFinishes | The bud is reeled in and swallowed, the organ bulges |
| CallStarts | The organ contracts once and a stalk shoots out |
| ResultArrives | The bead on the stalk comes home |
| MessageCharges | Light gathers in the organ, the wall behind it opens |
| MessageLaunches | A glowing body leaves through the wall with the words behind it |
| MessageLands | It strikes the other organ, which is dented and rings; the tissue around it lights up |
| MessageFails | The light spills over the wall of its own chamber and goes out |

## Where every event comes from

Three sources, in this order of preference:

1. **Transcript**: `<session>.jsonl`, and `subagents/agent-<id>.jsonl` for a subagent. `feed/records.cpp` reads each file once from where the last hour begins and then only what is added.
2. **Hook log**: what `wethook` appends to `%LOCALAPPDATA%\Wetware\events.jsonl`. It is quicker than the transcript by up to a second, so calls come from here first and get their result from the transcript. It is the only source for what no transcript has.
3. **Board**: the registry of running sessions, task files and output files of background shells, as before.

A node stays with its title until it lets go for want of room, and at least while it runs. After that it is a spore in the mantle until its hour is over. In the tables "stays" is only given where it differs from that, and "remains" is the spore unless said otherwise.

### Hook events

| Event | Source | Sign | Stays |
|---|---|---|---|
| SessionStart | hook log | SessionAppears for a new organ; node Starts, titled with the source: startup, resume, clear, fork. With source `compact` it ends the squeeze of SessionCompacts | |
| UserPromptSubmit | hook log, transcript | node Prompt with its first words; the organ wakes | |
| PreToolUse | hook log | a node of the tool's family; CallStarts | until its result, then as all |
| PostToolUse | transcript (`tool_result`); the hook log only names the output file of background work | the bead comes home, ResultArrives; the node settles | |
| PostToolUseFailure | transcript (`is_error`) | the node cracks and gets its sulfur rim | the scar for its hour |
| PermissionRequest | hook log, new | node Permission with the tool's name | |
| PermissionDenied | transcript (the error text of the result) | node Denied with the tool's name, and the scar on the call | |
| Notification | hook log | node Notice with its words; the organ turns red when it needs the user | red until it is answered |
| Stop | hook log, transcript (`turn_duration`) | node TurnEnds with the length of the turn; SessionRests | |
| StopFailure | transcript (API error record) | node Error with its words | |
| Interrupt | transcript ("Request interrupted by user") | node Interrupt | |
| SubagentStart | hook log | AgentBorn: a bud tears off | while it runs |
| SubagentStop | hook log | AgentFinishes: the bud is reeled in | its calls stay in the mantle |
| TaskCreated, TaskCompleted | transcript (TaskCreate, TaskUpdate), task files | node Tasks; a pea more in the pod, or one that lights up | the pod while there are tasks |
| TeammateIdle | hook log, new | node Notice with the teammate's name | |
| PreCompact | hook log, new | node Compaction; the squeeze of SessionCompacts begins | |
| PostCompact | transcript (`compact_boundary`) | the squeeze lets go, the node is done | |
| Elicitation | hook log, new | node Elicit with the server's name | |
| ConfigChange | hook log, new | node Config with the source or file | |
| PostModelSwitch | transcript (`model`, and the model of each answer) | node Model | |
| UserPromptExpansion | transcript (`<command-name>`) | node Skill with the command | |
| InstructionsLoaded | transcript (attachments `instructions`, `nested_memory`) | node Context with the file | |
| CwdChanged | transcript (`cwd` of the records) | node Place with the folder | |
| FileChanged | transcript (attachment `edited_text_file`) | node FileChange with the file | |
| SessionEnd | hook log, registry | SessionEnds | 4 s |

### Transcript records

| Record | Sign |
|---|---|
| `user` with text | node Prompt. A turn that a message, a task notification or a hook began is node Told |
| `user` with `tool_result` | result of the call: bead home, or a scar with `is_error` |
| `user` with `isCompactSummary`, `system` `compact_boundary` | node Compaction |
| `assistant` `text` | node Says with its first words |
| `assistant` `thinking` | node Thinks. Only that it happened: its words are not shown |
| `assistant` `tool_use` | node of the tool's family |
| `assistant` with `isApiErrorMessage`, stop reason `refusal` or `max_tokens`, `system` `model_refusal_no_fallback` | node Error |
| `system` `turn_duration` | node TurnEnds |
| `system` `stop_hook_summary` with an error or a block, attachments `hook_cancelled`, `hook_blocking_error`, `hook_non_blocking_error`, `hook_additional_context` | node Hook |
| `system` `informational` and other subtypes | node Notice |
| `queue-operation` `enqueue`, attachment `queued_command` | node Queued |
| `mode`, `permission-mode`, attachments `plan_mode`, `plan_mode_exit`, `auto_mode` | node Mode, only when the value changed |
| attachment `model`, another `model` in an answer | node Model, only when it changed |
| attachments `nested_memory`, `instructions`, `invoked_skills`, `compact_file_reference`, `task_reminder` | node Context |
| attachment `edited_text_file` | node FileChange |
| attachment `task_status` | node Told |
| Any other type, subtype or attachment that is not in "Not shown" | node Other with the type as its name |

### Tool families

| Family | Tools | Node | Title |
|---|---|---|---|
| Read | Read, NotebookRead | Read | file name |
| Edit | Edit, MultiEdit, NotebookEdit | Edit | file name |
| Write | Write | Write | file name |
| Search | Grep, Glob, LSP, ToolSearch | Search | the pattern |
| Shell | Bash, PowerShell | Shell | first words of the command |
| Background shell | the same with a task id | Background, for as long as it runs; its stalk stays lit | first words of the command |
| Monitor | Monitor | Monitor, for as long as it is armed | its description |
| Web | WebFetch, WebSearch | Web | host, or the query |
| MCP server | `mcp__<server>__<tool>` | Mcp | server and tool |
| Skill | Skill, slash commands | Skill | name of the skill |
| Subagent | Agent, Task, Workflow | Spawn, and the bud that comes out of it | description |
| Message | SendMessage, SendUserFile, PushNotification | Send, and the flight when it reaches another session | receiver |
| Task list | TaskCreate, TaskUpdate, TaskList, TaskGet, TaskStop, TaskOutput, TodoWrite | Tasks | subject |
| Plan | EnterPlanMode, ExitPlanMode | Plan | |
| Question | AskUserQuestion | Question | the question |
| Wakeup | ScheduleWakeup, CronCreate, CronDelete, CronList, RemoteTrigger | Wakeup | when, or the reason |
| Anything else | | Tool | its name |

## Growth of the log

`wethook` registers five events more than before: PermissionRequest, PreCompact, Elicitation, ConfigChange and TeammateIdle. All of them are rare, a few lines in an hour at most, and none of them comes with a tool call that simply runs. Results and failures of tools come from the transcript, so there is still no line for each result. `cxhook` of Claude Explorer keeps its list. An existing registration is completed by the installer of the update, which runs `wethook install`.

## Cost

On an RTX 4090 at 2940x1848, with about 25 percent other load on the card:

| Scene | On the card, median | 95th percentile | To build a frame |
|---|---|---|---|
| 1 session | 0.8 ms | 1.5 ms | 0.4 ms |
| 5 sessions | 1.4 ms | 2.2 ms | 1.0 ms |
| 9 sessions | 1.4 ms | 2.4 ms | 1.6 ms |
| 14 sessions, 3286 nodes | 1.5 to 1.8 ms | 2.4 to 3.3 ms | 2.2 ms |

With less other load, and with the shadows behind the text, three short runs with 14 sessions gave a median of 1.7 to 1.8 ms and a 95th percentile of 1.8 to 2.1 ms, at 2.7 ms to build a frame.

In the table the median is within the budget of 2 ms, the 95th percentile is not from five sessions on. Part of that is the other load: Cortex went from 0.95 to 1.7 ms in the same runs. Memory on the card is about 325 MB. The first picture takes about 110 ms, in which the forms are made. Lamps and ambient occlusion are off: they cost more than a millisecond and could not be told apart in a comparison. If it has to become cheaper, the organs and the tissue are the largest parts.

## Not shown

| What | Reason |
|---|---|
| MessageDisplay, PostToolBatch | They repeat what a transcript record says, many times in one answer |
| Setup | Runs in maintenance runs without a session that has an organ |
| PreModelSwitch, PreSkillShellCommand | Come before something that has its own sign, and a hook on them could hold it up |
| ElicitationResult | The result of the MCP call says that it was answered |
| DirectoryAdded | The command that adds it is shown. Older versions of Claude Code do not know the event and warn about it at each start |
| WorktreeCreate, WorktreeRemove | A hook on the first replaces how Claude Code makes a worktree. The call that asks for one is shown |
| The words of thinking | Not in the transcript in readable form, and private |
| Progress inside a running call | Claude Code writes nothing down until it returns. A background shell shows its last line |
| Repeated `mode`, `permission-mode`, `last-prompt`, `custom-title`, `ai-title`, `agent-name`, `session-owner` records | They are written again without a change. A change of mode and the name of a session are shown |
| `file-history-snapshot`, `file-history-delta`, `cost-state`, `call-started`, `declined-call`, `tools-used`, `bridge-session`, `agent-setting`, `derived-from`, `fork-context-ref`, `data-flow-*`, `api-request*`, `atis-latch`; `dequeue` and `remove` of the queue | Bookkeeping of Claude Code about something that has its own record |
| Attachments `skill_listing`, `deferred_tools_*`, `mcp_instructions_delta`, `environment`, `date`, `session_context`, `output_style*`, `total_tokens_reminder`, `thinking_drop`, `command_permissions`, `read_truncation_notice`, `remote_session_change`, `critical_system_reminder`, `silent_turn_reminder`, `hook_success`, `prompt_snapshot`, `credential_org`, `agent_listing_delta` | Put in by Claude Code itself with each turn, not something that happened |
| Sessions on other machines and in the cloud | Their records are not on this machine |

A record or tool that is in none of these tables gets the node Other or Tool with its own name.
