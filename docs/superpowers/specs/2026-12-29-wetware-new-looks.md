# Wetware: nine new looks

**These looks were removed in 1.3.0.** What follows is kept as it was written.

Date: 2026-12-29. Status: mockups. All nine are to be built; nothing is in the app yet.

One minimalist look with dense data and eight looks with their own space, material and light. All are
drawn by code, with an extended copy of Wetware's renderer, on the made-up scenes of
`tests/wetware/scenes.cpp`. The design of the app itself is in `2026-12-28-wallpaper-app-design.md`.

Pictures, clips and code are not in the repository. They are in
`%LOCALAPPDATA%\Strategos\evidence\16\37\looks`:

- `sheet.png`: all nine, numbered and named
- `NN-name-busy.png` and `NN-name-quiet.png`: nine and two sessions, 2940x1848
- `NN-name.mp4`: 12 seconds with tool calls, a message (lands at 6.1 s) and a session that starts to
  wait for the user at 8 s
- `code\`: the kit and one folder per look. `code\README.md` says how to build it from nothing.

## How the nine were chosen

A look had to differ from the eight existing ones and from the other new ones in five points: the
space, what a session is, how the last hour is laid out, material and light, and the camera. These
ideas were compared:

| Idea | A session is | Result |
| --- | --- | --- |
| Datum | a plate raised from a milled sheet | chosen, the minimalist one |
| Kiln | a pot on a wheel | chosen |
| Quipu | a knotted cord | chosen |
| Intaglio | a cylinder seal rolling on clay | chosen |
| Firn | an ice core | chosen |
| Meniscus | a drop of ferrofluid | chosen |
| Counterpoise | a plate in a hanging mobile | chosen |
| Catalogue | an open card drawer | chosen |
| Telex | a punched paper tape | chosen |
| Incense | a column of smoke | dropped: the hour does not stay readable in smoke |
| Sand garden | a stone with raked rings | dropped: rings are close to Orrery, sand close to Intaglio |
| Crystals | a growing cluster | dropped: a node cloud in gray |
| Aquarium | a fish | dropped: close to Abyss |
| Bookshelf | a row of spines | dropped: a skyline in gray, and close to Catalogue |
| Clockwork | a gear train | dropped: dials, as in Orrery |
| Star chart | a constellation | dropped: a node cloud |
| Coral | a branching colony | dropped: close to Abyss and Cortex |
| Origami | a folded bird | dropped: no natural place for the hour or the terminal |
| Stained glass | a pane | dropped: flat, little use of depth |
| Loom | a strip of cloth | dropped: close to Quipu in material |

## What the looks share

The renderer in the app draws flat shapes at 3D positions and ray-marched haze. The mockups needed
solid bodies, so the copy of the renderer got a mesh path: a depth buffer, a shadow map of 4096
pixels, ambient occlusion at half size, 4 samples per pixel, soft studio reflections, a glass pass,
and text and shapes that solids can hide. "Mesh path" below means all of this. It is the first thing
to bring into the app, once, for all nine.

All costs below are measured at 2940x1848 with nine sessions, 240 frames per run, nine runs. The card
was shared with other work the whole time, and that changes the times by a factor of two to four.
Each section gives the run with the lowest median. The table in `## Comparison` also gives the
highest median. Measure again on a free card before tuning anything.

Five things are open in every look and are not repeated in each section:

- Layouts are made for nine and for two sessions. No other number was drawn. What is said about 0, 1,
  4 and 14 sessions is a plan, not a result.
- Only 2940x1848 was drawn. At 1920x1080 everything shrinks to about 0.6, and terminal text of 15
  pixels falls to about 9. Text needs a lower limit in real pixels (14 for terminals), with fewer
  rows first, then shorter names, then name and state only. About six full sessions should fit.
- Sessions and subagents that come and go need an eased change of place.
- The overlap check compares only the areas that a look registers. It does not see a solid, a shadow
  or a flying message in front of text. That was judged by eye. The check should learn to test
  solids in front of text before the looks are built.
- The dim option from order #16.36 was not at hand here. In each look one factor has to lower all
  light except the red of a session that waits for the user. The sections say what is special.

## The looks

### 1. Datum

**Idea.** A milled sheet of graphite. Everything is measured from its surface: what is more urgent
stands higher. Gray, white, amber and red, and no decoration.

**A session is** a plate over the sheet. Its height is its state.

| Sign | Data |
| --- | --- |
| Height of the plate | waiting for the user highest, then working, waiting on background work, idle |
| Large numbers | calls in the last hour, share of the context |
| 60 raised bars | calls per minute, newest at the right |
| Rail along the lower edge | context use, amber above 80 percent |
| Row of small blocks | tasks: done raised, active half raised, open flush |
| List with blocks at the right | subagents with task and time since the last call; the block is flat when finished |
| Left text block | terminal, last eight rows |
| Line under the name | the current call, the question, or what is waited for |
| Amber text at the right | the same file was changed by another session |
| The plate dips, the newest bar jumps | a tool call |
| Strip that runs through the gap between the rows | a message with its words |
| Red plate, slow lift every 2.5 s | waiting for the user |
| Dashed rim without a plate | waiting on background work |
| Low, dim plate | idle |
| Relief and numbers at the top right (quiet: along the lower edge) | all sessions together |

**Motion.** Plates tilt and breathe by a few units, shadows travel with the light (37 s), bars and
plates answer to each call.

**Camera.** Nearly face on, yaw ±0.105 and pitch 0.03 ±0.055 on a closed path of 31 s, turning about a
point between sheet and plates.

**Needs.** The mesh path. No shader of its own beyond a fine grain.

**Cost.** 1.0 ms on the card, 95% of frames below 2.5 ms. The median is within the budget of 2 ms.

**Weakness.** It has the least atmosphere of the nine. When the camera swings to one side, the plates
come under the desktop icons at the left edge: contrast for white labels falls from 4.3:1 to 2.2:1 at
22 s, against a target of 4.5:1. The figure includes Datum's own bright text, so it is the worst case.

**Still to solve.**
- Sessions: 0 leaves the sheet with the totals; 1 and 2 use the large plates; 4 as 2 by 2; 10 to 14 as
  4 by 4 with four terminal rows. The grid is a formula, but it knows three columns only.
- Left edge: a smaller swing or a wider margin.
- Collisions: rows and columns stay apart by design. A message between plates of the same row or over
  several rows needs its own way through the gaps; only session 0 to 5 was drawn.
- Budget: the solids and text cost most. Cut the 60 bars of idle plates to flat marks first.
- Dimming: simple. Text and light can share one factor.

### 2. Kiln

**Idea.** A potter's bench in low window light. Each session is being thrown while it works.

**A session is** a pot on a turning wheel, with a slate that leans beside it.

| Sign | Data |
| --- | --- |
| Slate | name, state, context in percent, terminal, types of the subagents |
| Wall of the pot, one ridge a minute | calls of the last hour, wide where there were many, newest at the rim |
| Wet bright ring that runs down the wall, a push to the wheel | a tool call |
| How far the glaze has run down | context use; amber glaze above 80 percent |
| Small cups by the wheel | subagents: turning while running, upside down when finished, toppled when failed |
| Pot glows red from inside, embers, red words | waiting for the user |
| Raw pot with an unfinished rim, turning slowly in cool light | waiting on background work |
| Wheel at rest, pot in shadow | idle |
| Glazed tile that flies between the slates | a message with its words |

**Motion.** Wheels turn and coast to a stop, shadows of leaves sway, dust and beams drift, embers rise.

**Camera.** Long lens, about 17 degrees down, closed path of 34 s.

**Needs.** The mesh path, free vertices for the pots, a shader for clay, glaze and wood.

**Cost.** 2.1 ms on the card, 95% of frames below 4.2 ms: just above the budget. The processor
needs another 2.1 to 2.5 ms, since all pots are built anew in each frame.

**Weakness.** Glowing pots look a little like lit plastic from close by. In gray only the glow marks
them. A glowing pot does not show its amber glaze; the percentage does.

**Still to solve.**
- Sessions: from 10 on, pots stand in each other. 0: an empty wheel in the light. 1: one large pot
  with its slate. 4: two in front, two behind. 14: rows of 4, 5 and 5 with two terminal rows. This is
  the hardest layout of the nine at 14.
- Collisions: the way of the message was placed by hand for one pair. It needs a search around the
  slates. Slates need a placement that respects wheels and cups.
- Budget: rebuild a pot only when its data changes and turn it in the shader; fewer vertices at the
  back; then fewer leaves.
- Dimming: lower sun, sky, beams and slates together. This suits the look.

### 3. Quipu

**Idea.** The knotted cords in which the Inca kept their records, hanging from one beam.

**A session is** a thick three-ply cord with a paper label.

| Sign | Data |
| --- | --- |
| Label | name, state, context in percent, question, types of the subagents, terminal |
| Knots, one per five minutes, newest on top | calls of the last hour; more calls, bigger knot |
| Yarn wound up the cord | context use; amber above 80 percent |
| Thin side cords | subagents: long and colored while running, short and gray when ended |
| Loop pulled tight at the top, a jerk runs down | a tool call |
| Red dye runs down, the cord is taut to below the picture | waiting for the user |
| Untwisted, frayed end, half the light | waiting on background work |
| Undyed, dim, nearly still | idle |
| Brass ring with a slip that slides along the beam | a message with its words |

The dye of the other cords only tells them apart. It has no other meaning.

**Motion.** Cords sway, shadows of leaves drift over the wall, shafts of light and dust.

**Camera.** From below, yaw ±0.075 (29 s), pitch -0.21 ±0.022 (34 s), sideways ±34.

**Needs.** The mesh path, many free vertices, a wool shader, thin fibers as shapes.

**Cost.** 2.0 ms on the card, 95% of frames below 3.7 ms: at the budget. The processor needs
4.6 to 5.4 ms to bend the cords, the highest of the nine.

**Weakness.** Knots stand for five minutes, not one. Labels hide the lower part of the cords, also
part of the frayed end. Winding and knots share one zone, so the context is harder to read on a busy
cord. Task lists and conflicts are not shown.

**Still to solve.**
- Sessions: 3 is too tight for the large labels, from 11 on labels in one row overlap. 0: the bare
  beam. 1: one large cord right of the middle. 4: labels in one row. 14: three rows of labels with two
  terminal rows, full text only for waiting and active sessions.
- Collisions: labels keep in front of the cords, but there is no test between labels, side cords and
  the slip.
- Budget: this is the most expensive look. Drop most of the loose fibers first, then use fewer sides
  and steps per cord. Bending fixed cords on the card would remove most of the processor time.
- Dimming: the red cord and its words keep their level, other labels go down to a readable minimum.

### 4. Intaglio

**Idea.** Cylinder seals roll over a slab of wet clay and leave the last hour behind them.

**A session is** a steel seal in its lane, with letters laid into the clay at its right.

| Sign | Data |
| --- | --- |
| Letters right of the seal | name, state, context, terminal |
| 60 ears of corn, one grain per call, newest at the seal | calls per minute in the last hour |
| The seal lurches, crumbs fly, a new grain rises | a tool call |
| Wire in the lower edge of the lane | context use: silver, amber above 80 percent, none if unknown |
| Small seals in side grooves | subagents with type and task; length of the groove is the time since the start, dull when finished |
| Seal at rest, glowing red, red words | waiting for the user |
| Hollow cage that floats over its shadow | waiting on background work |
| Dry, cracked lane, dull seal lying askew | idle |
| Steel ball that ploughs a furrow between the lanes | a message; its words lie in the furrow |

**Motion.** Seals roll to and fro, raking light swings (38 s), haze and dust drift, the furrow heals
after the message has landed.

**Camera.** Steeply from above (pitch 0.98), closed path of 34 s.

**Needs.** The mesh path, a clay shader that works out the relief per pixel.

**Cost.** 2.6 ms on the card, 95% of frames below 4.0 ms: above the budget.

**Weakness.** Above 14 calls a minute no more grains fit, only a little more height. The oldest
minutes and the start of the wire run off the left edge in several lanes. Neighboring seals overlap a
little. In gray a red seal is only a medium gray.

**Still to solve.**
- Sessions: breaks at 10, where the data of the lanes runs into that of the side grooves. 0 is not
  handled and would fail. 1: one large lane. 4: four lanes at about 1.25 size. 14: idle sessions with
  the name only, subagents as a count.
- At most 18 subagents are drawn in total; more are dropped without a word. That needs a count.
- Only the change to "waiting for the user" is eased. Other changes make the lanes jump.
- Collisions: the furrow has to stay left of the seals. Messages upward and several at once were not
  drawn.
- Budget: keep the relief in a texture that is drawn again only on a change; before that, fewer
  shadow steps in the clay.
- Dimming: sun, sky and letters together, without the red glow.

### 5. Firn

**Idea.** Ice cores in a cold store, lit from behind. The last hour is frozen in as layers.

**A session is** a drilled ice core at a slant, over a dark lath that carries the words.

| Sign | Data |
| --- | --- |
| Lath | name, state, context, terminal, question |
| 60 layers in the ice, newest at the upper end | calls: clear is none, milky with bubbles is many |
| Notches on the lath, a longer one every ten | minutes |
| Crack of light that rings out through the ice | a tool call |
| Thin side cores behind | subagents, dimmer when not running |
| Ridge of frost along the top | context use; amber end above 80 percent, none if unknown |
| Red light inside the ice, red words | waiting for the user |
| Hollow core | waiting on background work |
| Frosted over, dim | idle |
| Light that flies up the lane between the stacks | a message; its words on a strip at the sender, then at the receiver |

**Motion.** Cores turn, at a speed that follows the state. Mist and ice dust drift.

**Camera.** Closed path of 34 s, yaw ±0.050, pitch ±0.022, sideways ±16, depth ±34.

**Needs.** The mesh path with the glass pass, a shader that walks through the ice, its own background.

**Cost.** 2.3 ms on the card, 95% of frames below 3.9 ms: above the budget.

**Weakness.** Terminal text is small and at a slant. Ice does not show other ice through itself. The
ridge grows from the old end of the time layers, which has to be learned. Subagents have no names.

**Still to solve.**
- Sessions: breaks at 10, because the places are a fixed table; more are not drawn. 0: the lit room
  with mist. 1: one core across the picture. 4: one stack. 14: two stacks of seven with two rows.
- Collisions: the distance in a stack has to follow from core, lath and side cores.
- Budget: fewer steps through the ice, no bubbles in distant cores, then the ice at half size.
- Dimming: room and ice before the red is added.

### 6. Meniscus

**Idea.** Black magnetic liquid on a pale plate. Work makes it stand up in spikes.

**A session is** a drop in a shallow mold, with words printed beside it.

| Sign | Data |
| --- | --- |
| Print | name, state, context, terminal, question |
| 60 spikes in a spiral, newest in the middle | calls per minute, as height |
| The middle spike shoots up, a wave runs outward | a tool call |
| How far the mold is filled | context use; above 80 percent it stands over the rim with an amber line |
| Small drops that merge with the large one | subagents |
| Red light from under the drop, red words | waiting for the user |
| Open, broken ring | waiting on background work |
| Flat puddle like a mirror | idle |
| A drop that flies over and is swallowed | a message; its words in the text of the sender, then of the receiver |

**Motion.** Spikes breathe, outlines wobble, the reflections of the lamps swing, light of clouds
crosses the plate.

**Camera.** From about 56 degrees above, closed path of 32 s, yaw ±0.050.

**Needs.** Only a background shader with ray marching. The mesh path is not needed.

**Cost.** 1.9 ms on the card, 95% of frames below 3.2 ms. The median is just within the budget;
1.7 ms of it is the liquid.

**Weakness.** One of the brighter looks behind icons. The hour can be felt but not read by the minute.
Eight subagents melt into one lip and cannot be counted. Fine highlights may shimmer, since the liquid
has no anti-aliasing. The places are a plain grid of 3 by 3.

**Still to solve.**
- Sessions: breaks at 10. The shader has room for 512 numbers and nine sessions use 481, so the core
  needs a larger array. 0: the empty plate. 1: one large drop. 4: 2 by 2. 14: rows of 5, 5 and 4 with
  one terminal row.
- Collisions: each pixel looks at one drop only, so edges need at least 130 units between them. A
  message between any two sessions can cross words; only 0 to 5 was drawn.
- Budget: fewer shadow steps first. A small height texture per drop should save the most.
- Dimming: below about half the light, black print on the plate has to change to light print.

### 7. Counterpoise

**Idea.** A mobile of painted sheet metal turns in a room, and its shadows wander over the wall.

**A session is** a plate with its own outline, hung in one tree of arms.

| Sign | Data |
| --- | --- |
| Paint on the plate | name, state, context, types of the subagents, terminal, question |
| 60 weights on the wire under it, newest at the right | calls per minute, as size |
| Ball on a small arm above, which tilts | context use; amber above 80 percent, no ball if unknown |
| Small discs on threads | subagents; an empty ring when ended |
| The plate is tapped, the swing reaches the others later and weaker | a tool call |
| Red paint runs down, the plate comes forward and faces the viewer | waiting for the user |
| Half as bright, smaller, inside a wire outline | waiting on background work |
| Gray, turned aside, nearly still | idle |
| Paper slip that sails between the rows | a message with its words |

The paint of the other plates only tells them apart.

**Motion.** The whole mobile turns ±0.105 in 33 s, each plate drifts on its own, shadows, shafts of
light and dust move.

**Camera.** Yaw ±0.075 and sideways ±45 (31 s), pitch -0.035 ±0.022 (37 s).

**Needs.** The mesh path with soft shadows, free vertices for the plates.

**Cost.** 1.4 ms on the card, 95% of frames below 2.9 ms. The median is within the budget. The
processor needs another 1.6 to 1.9 ms for the free vertices.

**Weakness.** The balance is staged: the large arms follow the plates, they do not weigh them. In gray
a red plate is close to other plates, so the words and the forward place carry it. The wall is bright
at the lower right. Task lists and conflicts are not shown.

**Still to solve.**
- Sessions: 1 and 3 to 8 leave empty hooks, and from 10 on sessions are not drawn at all. The tree has
  to be made from the number of sessions. 0: one arm with the iron ball. 1: one plate against the ball.
  4: two arms with two plates each. 14: three rows at about 0.7 size.
- Collisions: plates are kept apart by chosen places and small swings only. The swing needs a limit
  from the distance to the neighbor.
- Budget: draw the weights as one instanced mesh, then use fewer segments per plate, then fewer shadow
  samples.
- Dimming: the wall goes down most, since it gives most of the light.

### 8. Catalogue

**Idea.** The card catalogue of an old library. Each session is a drawer pulled out to the viewer.

**A session is** an open drawer in a cabinet wall.

| Sign | Data |
| --- | --- |
| Slip in the brass frame | name, state, context |
| Large card that leans to the viewer | terminal |
| 60 cards on edge, newest in front | calls per minute, as height |
| The front card jumps, a wave runs back, the drawer jolts | a tool call |
| Brass slider on a rail | context use; amber above 80 percent, no slider if unknown |
| Tabs behind the terminal, colored by type | subagents; sunk and gray when finished |
| Drawer furthest out, red card with the question | waiting for the user |
| Drawer half out, paper dimmed | waiting on background work |
| Drawer furthest in, darkest paper | idle |
| Card with a blue rim that flies from deck to deck | a message with its words |

Shut drawers around the open ones have no label, so that they do not look like sessions.

**Motion.** Cards sway, the deck moves back with the clock, the lamp swings, dust drifts.

**Camera.** From the front, about 26 degrees down, closed path of 26 s.

**Needs.** The mesh path, a shader for wood, brass and paper.

**Cost.** 1.5 ms on the card, 95% of frames below 3.0 ms. The median is within the budget.

**Weakness.** The paper is bright for a wallpaper. It is calmer than Kiln and moves least between near
and far. Amber on paper has little contrast. In gray the red card is a medium gray, and the place of
the drawer and the words have to carry it.

**Still to solve.**
- Sessions: breaks at 10. 0: all drawers shut. 1: one drawer at 1.5 size. 4: 2 by 2. 14: 4 by 4 with
  two terminal rows. This is one of the easiest, since a cabinet is a grid already.
- Collisions: a message between columns has to go down to the gap between two rows, along it and up
  again; now it would cross terminals. More than nine subagents need a tab with a count.
- Budget: put the wood into a texture, then leave the inner cards out of the shadow pass.
- Dimming: paper and ink have to go down together, or the text loses contrast.

### 9. Telex

**Idea.** Paper tapes loop out of the dark to the viewer, light falls through the paper.

**A session is** a punched tape from its own roll.

| Sign | Data |
| --- | --- |
| Print on the flat stretch | name, state, context, terminal, question |
| Punched rows, one a minute, newest at the roll | calls per minute, as the number of holes |
| Bar under the print, size of the roll | context use; amber bar, edge and roll above 80 percent, no bar if unknown |
| Flash at the roll, paper dots, a wave along the loops | a tool call |
| Narrow tapes from the same roll | subagents with type and task; dark when finished |
| The end bends down, soaked in red and torn, red words | waiting for the user |
| Slack gray tape that lets light through | waiting on background work |
| Dark tape in small tight loops | idle |
| Paper strip that flies across and is drawn in | a message with its words |

**Motion.** Tapes breathe and float, torn ends sway, the warm light inside the bundle moves.

**Camera.** Closed path of 34 s, yaw ±0.085, pitch ±0.035.

**Needs.** The mesh path with free vertices, a paper shader with holes, its own background.

**Cost.** 0.9 ms on the card, 95% of frames below 1.8 ms: within the budget. The processor needs
another 1.0 to 1.2 ms.

**Weakness.** Many of the 60 minutes are hidden by prints or lie on the back of a loop, so the hour is
a texture and cannot be read by the minute. The rolls are mostly hidden with nine sessions. No light
falls through the punched holes.

**Still to solve.**
- Sessions: 0: an empty spindle. 1: one large tape. 4: two a side. 14: seven a side, which leaves room
  for about ten subagent strips; idle sessions become small rolls, subagents a count.
- The hour should come to the front, for example by punching the edge of the flat stretch.
- Collisions: a message between two tapes of the same side needs a way around the loops.
- Budget: fewer steps per ribbon, less dust, then bend the ribbons on the card.
- Dimming: lower the light more than the paper, or the dark print is lost.

## Comparison

| Look | Space | A session | The hour | Material and light | Camera |
| --- | --- | --- | --- | --- | --- |
| 1 Datum | grid over a sheet | plate | 60 bars | matte graphite, side light | nearly face on |
| 2 Kiln | workbench in depth | pot | ridges of the wall | clay and glaze, window light | low, long lens |
| 3 Quipu | curtain from a beam | cord | knots | dyed wool, dim wall | from below |
| 4 Intaglio | lanes on a slab | rolling seal | relief in clay | wet clay, steel, raking light | steeply from above |
| 5 Firn | two leaning stacks | ice core | layers and bubbles | ice, light from behind | from the front, objects at a slant |
| 6 Meniscus | plate with drops | drop | spikes in a spiral | black mirror on pale ground | from above |
| 7 Counterpoise | hanging tree | metal plate | weights on a wire | painted metal, shadows on a wall | from the front, swinging |
| 8 Catalogue | cabinet wall | drawer | cards on edge | wood, brass, paper, lamp | from above into the drawers |
| 9 Telex | loops in the dark | paper tape | punched holes | paper with light through it | free, among the loops |

Compared in gray, all nine beside the busy and quiet pictures of the eight existing looks: no two of
the 17 share a silhouette, and none could be taken for another. The eight existing looks are light
lines on black; the new ones are lit bodies with shadows. The closest pairs are Datum and Substrate
(both have rectangular panels, but Substrate links glowing frames in the dark and Datum is a grid of
solid plates with bars) and Quipu and Counterpoise (both hang, one as a row of cords, one as a tree
of plates before a pale wall). This was judged by eye, with the labels still in the pictures.

Measured cost of the busy scene and brightness of the stills:

| Look | Card, lowest median (95% below) | Card, highest median | Processor, median | Mean light | 95% of pixels below | Icon label contrast, busy / quiet |
| --- | --- | --- | --- | --- | --- | --- |
| 1 Datum | 1.0 ms (2.5) | 3.8 ms | 0.3 ms | 0.08 | 0.31 | 4.3 / 5.7 |
| 2 Kiln | 2.1 ms (4.2) | 8.5 ms | 2.1 to 2.5 ms | 0.08 | 0.25 | 5.8 / 11.7 |
| 3 Quipu | 2.0 ms (3.7) | 7.1 ms | 4.6 to 5.4 ms | 0.15 | 0.44 | 11.4 / 15.2 |
| 4 Intaglio | 2.6 ms (4.0) | 4.0 ms | 0.3 ms | 0.08 | 0.25 | 6.0 / 5.9 |
| 5 Firn | 2.3 ms (3.9) | 8.8 ms | 0.3 ms | 0.12 | 0.48 | 17.3 / 17.4 |
| 6 Meniscus | 1.9 ms (3.2) | 4.6 ms | 0.2 ms | 0.21 | 0.44 | 5.7 / 5.5 |
| 7 Counterpoise | 1.4 ms (2.9) | 5.1 ms | 1.6 to 1.9 ms | 0.20 | 0.58 | 13.7 / 13.7 |
| 8 Catalogue | 1.5 ms (3.0) | 5.2 ms | 0.3 ms | 0.15 | 0.64 | 15.3 / 15.2 |
| 9 Telex | 0.9 ms (1.8) | 3.4 ms | 1.0 to 1.2 ms | 0.13 | 0.42 | 19.7 / 19.0 |

The highest medians come from runs with the card at 98 to 99% load from other programs. The lowest
come from runs that started with the card at about 35 to 65% load, so the looks were not alone there
either. Light is a share of white, for the busy picture. The contrast target is 4.5:1.

## Recommendation

All nine are to be built. This order puts shared work first and leaves the hard problems until the
ground under them is tested:

1. **Datum.** It needs the mesh path and nearly nothing else, so it is the test for that path. It is
   also the one with the most information.
2. **Catalogue.** A grid that grows easily to 14 sessions, few materials. It adds textures and the
   rule for messages that go around text, which other looks need too.
3. **Counterpoise.** Adds free vertices and a layout made from the number of sessions.
4. **Firn.** Adds the glass pass. The layout is two stacks, which is simple.
5. **Meniscus.** Does not need the mesh path, but a larger data array and a height texture per drop.
   It can be built beside the others at any time.
6. **Kiln.** Needs cached meshes that change only with their data, and the hardest layout.
7. **Intaglio.** Needs the relief as a texture, and a new layout of its data.
8. **Telex.** Needs ribbons bent on the card. The hour should become readable before it is built.
9. **Quipu.** The strongest picture of the first round and the most expensive one. It gains from the
   ribbons of Telex: cords can be bent the same way.

Before the first look, bring over the mesh path and the check for solids in front of text.

## Limits

- These are mockups. Layouts are set for nine and two sessions at 2940x1848. The clips are 1960x1232.
- The times come from a computer that was busy with other work, on one graphics card.
- Every scene is made up. No look has run on live data, or for longer than some seconds.
- One message was drawn, from session 0 to session 5. Others, and several at once, were not.
- The clips cover 12 of the 26 to 37 seconds of a camera path. The rest was checked in single frames
  for the overlap of registered text areas, not watched.
- Contrast for icon labels is estimated from the brightness of the left eighth of the picture, not
  with real icons.
- `code\core` is a copy of the renderer at commit 40ae146. Changes made to the core since then, in
  order #16.36 for example, are not in it.
