Every Claude Code session on this machine, drawn as the shape of the work.

A live session is a node, every workflow run and subagent under it is a smaller
node on a link, and the boxes hanging off a session are what it is doing right
now: the shell still writing, the monitor still armed, the tool call in flight,
the task list, the plan. The graph settles under repulsion and link tension, the
camera fits itself to whatever is on the canvas, and work pops in and out as it
starts and ends.

New in 1.4.0:

Wallpaper mode. Start it with `--wallpaper` and the canvas runs behind the
desktop icons on the primary monitor instead of in a window. It stays off the
taskbar and out of Alt-Tab, reattaches itself if Explorer restarts, and falls
back to a normal window if the shell will not take it.

Requires Windows 11.
