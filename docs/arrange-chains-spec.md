# Spec: one Arrange button with a chain layout

Status: implemented in 1.1.1 on `custom/organized-layout`.

## 1. Summary

Replace Organized Mode and the separate Arrange button with a single
**Arrange** button that offers four layouts. The new default, **Chains**, shows
the current connections as cleanly as it can: signal flows left to right, each
processing chain has its own island, and wires run level where possible.

Arrange runs once, when asked. After that, nodes stay where the user puts them.

### Goals

- One button, one shortcut, four layouts.
- Fewer crossing and sloping wires than Organized Mode.
- Free manual placement after arranging.
- Repeatable: the same connections always give the same Chains layout (section 4).

### Non-goals

- Continuous re-arranging or snapping nodes back into place.
- Creating, removing or changing any connection.
- Changing upstream's two algorithms or how wires are drawn.
- A provably minimal number of crossings.

## 2. Terms

| Term | Meaning |
|---|---|
| **Source** | Connected node with only output ports: microphone, MIDI keyboard, browser playback |
| **Destination** | Connected node with only input ports: speakers, recorder |
| **Processor** | Connected node with both input and output ports: synth, EQ, compressor |
| **Idle node** | Node with no connections to other nodes; a self-connection does not count |
| **Chain** | Group of processors connected to each other, ignoring links through sources and destinations |
| **Island** | Coloured, titled background panel around a group of nodes |
| **Level wire** | Wire whose two ports differ in height by at most 1 scene unit |

Roles come from the ports a node actually has, not from its declared mode.
Ignoring sources and destinations when finding chains stops shared devices, such
as the speakers, from merging the whole graph into one chain.

## 3. User interface

### Arrange button

- Clicking **Arrange** (`Ctrl+R`) runs the current layout once.
- Its dropdown lists the layouts as exclusive choices. Choosing one makes it
  current and runs it immediately:

| Menu text | Algorithm |
|---|---|
| **Chains** (default) | New, this spec |
| **Stages** | New, section 4a |
| **Signal flow** | Upstream Sugiyama layout |
| **Compact** | Upstream topological sort |

- The View menu has the same action and choices. The existing list in Options
  gains Chains and stays in sync with the button.
- The Organized Mode button and `Ctrl+Shift+R` are removed.
- Arrange is disabled when there is nothing to arrange (fewer than two nodes, or
  exactly one selected).

### What gets arranged

| Selection | Result |
|---|---|
| Nothing | The whole graph |
| Two or more nodes | Only those nodes; all others stay still |

A Chains selection keeps its current top-left corner if there is room, otherwise
it moves down to the first free space. Signal flow and Compact handle a selection
as upstream does.

### Undo

Each Arrange is one undo step that restores both node positions and islands.

## 4. Chains layout

```
SOURCES          PROCESSING (one island per chain)       DESTINATIONS
Keyboard   ───   [ Synth ── EQ ── Compressor ]    ───    Speakers
Mic        ───   [ Noise filter ]                 ───    Recorder
Browser    ──────────────────────────────────────────    (Speakers)

IDLE             unconnected nodes, grouped by type
```

### Priorities

When goals conflict, the earlier one wins:

1. No overlapping nodes or islands.
2. Signal flows left to right, except on feedback links.
3. Each chain stays together in its island.
4. Fewest crossing wires.
5. Most level wires, then the smallest total slope.
6. Compact, with short wires.

### Steps

1. **Classify** each node as source, processor, destination or idle.
2. **Find chains** as connected components of the processors.
3. **Cut feedback loops** with a depth-first search in stable key order. Links
   that close a loop are ignored for column assignment only.
4. **Assign columns** within each chain by longest path, so every step reads left
   to right. Splits and merges stay in the same island.
5. **Reserve lanes** for wires that skip columns, and for source-to-destination
   wires that bypass processing, so they do not run behind nodes.
6. **Order** nodes within columns, and chains from top to bottom, with repeated
   sweeps in both directions. Sweeps use actual port positions and include links
   to sources and destinations. Keep the best result found, not the last.
7. **Align vertically** so that as many wires as possible are level. On splits and
   merges, favour the branch with the most wires. Place shared devices near the
   middle of the nodes they connect to.
8. **Place idle nodes** below the graph, grouped by type and then alphabetically.
9. **Create the islands.**

### Repeatability

Arranging the whole graph again with the same nodes and connections must give
exactly the same positions and islands. The result depends only on:

- the nodes, their names and their ports;
- the connections between those ports;
- node sizes and port heights, which follow from the labels and font.

It must not depend on current node positions, manual moves, island changes, window
size, zoom, the order in which nodes or connections appeared, or earlier layouts.
The whole graph is always placed from the same fixed origin, and ties are broken
by the node's stable key.

So after moving nodes around, or disconnecting and reconnecting the same ports,
Arrange returns to the same picture. For a selection, the arrangement within the
selection is repeatable, but where it lands depends on the free space.

Several nodes with the same name are told apart by a number given in order of
appearance, so identical twins may swap places after a restart.

Signal flow and Compact are upstream code and do not fully guarantee this: Signal
flow orders idle nodes by their current position, and Compact uses the window
size. Both are given nodes in stable key order to reduce the differences.

### Islands

- One island each for sources, destinations and idle nodes, and one per chain.
- Colour shows the media type, using the existing palette. Mixed audio and MIDI
  uses the shared colour.
- A chain's title lists its first and last node, for example
  "Synth → Compressor". A chain with one node uses that node's name.
- Signal flow and Compact have no islands. Running either on the whole graph
  removes the existing ones; undo brings them back.

## 4a. Stages layout

The arrangement of the former Organized Mode, run once like the others. It shows
what each node is, where Chains shows what it is connected to.

```
              SOURCES       PROCESSING              DESTINATIONS
MIDI          Keyboard      [ Arpeggiator ]
MIDI, idle    Drum pad
Audio         Mic           [ EQ ── Compressor ]    Speakers
Audio, idle                                         Headphones
```

- One band for each media type in use, always in the same order: MIDI, audio +
  MIDI, audio, video, other. Idle nodes get a band right below their own type.
- Each band has up to three islands: sources, processing and destinations. Empty
  ones are left out.
- Processing is split into columns, so chains read from left to right.
- Ordering, levelling and repeatability work as for Chains, and wires between
  bands count too. Bands never swap places, so graphs with many wires between
  media types have more crossings than with Chains.
- Everything said about islands and new nodes in section 5 applies.

## 5. After arranging

### Moving nodes

Nodes can be placed anywhere and are never moved back. An island follows its
members:

- Dropped inside or touching its island: the island resizes to fit.
- Dropped completely outside: the node leaves the island, and the island shrinks.
- Dropped on another island: the node joins that island.
- An island whose nodes are all moved together moves along with them.
- An island with no nodes left disappears.

A drag and its island changes are one undo step. Island membership only affects
the background; the next Arrange works it out again from the connections.

### Connection changes

Connecting or disconnecting moves nothing and leaves islands as they are.

### New nodes

- A node with a saved position returns to it, as today.
- A node without one goes to the first free spot in or below its matching group,
  without moving other nodes.
- Placement waits until the node's ports have arrived, because its size and
  connections are unknown before that. It must not happen during a drag, and it
  adds no undo step.
- If no islands exist, upstream's current placement is used.

### First run

If no node has a saved position, Arrange runs once automatically after the graph
has loaded. This adds no undo step.

## 6. Settings

| Setting | Change |
|---|---|
| `ArrangeAlgorithm` | Keep `0` = Compact and `1` = Signal flow; add `2` = Chains and `3` = Stages. Default becomes `2`; unknown values fall back to `2` |
| `OrganizedMode` | Removed |
| `LayoutAreas`, `LayoutKeys` | Replaced by islands with title, colour and member node keys |

If a saved `OrganizedMode` key is found, the layout is set to Stages once and the
old keys are removed. Node positions are kept. Old islands are dropped until the
next Arrange.

## 7. Implementation

- Rework `qpwgraph_area_layout` as the pure Chains engine: plain data in, positions
  and islands out, with no access to live graph objects. Its input needs per-port
  links and port heights, which it does not have today.
- Leave `qpwgraph_layout` and `qpwgraph_toposort` untouched, so future upstream
  rebases stay simple. Techniques may be adapted from them, with attribution.
- Remove the automatic re-arranging, the mode state and the unused `organizeAll()`
  from the canvas. Keep the background painting and the combined undo command.
- Update the README, user manual and ChangeLog.

## 8. Tests and acceptance

### Layout engine

Sample graphs: simple chain, stereo chain, split, merge, feedback loop,
self-connection, shared speakers, source straight to destination, mixed MIDI and
audio, idle nodes only, empty graph, and a generated graph of about 250 nodes.

- [x] No nodes or islands overlap, and every node is placed exactly once.
- [x] Every link except cut feedback links runs left to right.
- [x] A simple chain with matching port spacing has only level wires.
- [x] Shuffling the order of nodes, ports and links gives an identical layout.

### Comparison

Measure crossings, level wires and total slope on the same samples for Chains,
the old Organized Mode and Signal flow.

- [x] Chains has no more crossings than Organized Mode on any hand-made sample,
      and fewer in total.
- [x] Chains has more level wires in total than Organized Mode.
- [x] Signal flow figures are reported for reference. It has no fixed sides or
      islands, so Chains is not required to beat it.

The old engine's figures are recorded before it is replaced.

### Application

- [x] Each layout runs from the button, menu and shortcut, and undoes in one step.
- [x] Chains gives identical positions and islands when repeated: immediately, after
      moving nodes by hand, after resizing the window or zooming, after
      disconnecting and reconnecting the same ports, and after a restart.
- [x] Arranging a selection leaves all other nodes where they were.
- [x] A moved node stays put after connection changes, new nodes and a restart.
- [x] Islands follow moved nodes as described in section 5.
- [x] A new node overlaps nothing and moves nothing.
- [x] Old settings migrate once without losing node positions.
- [x] No layout action requests a connection change.
- [x] A 250-node graph arranges in under 200 ms in a release build.

## 9. Known limits

- Some effects appear in PipeWire as two separate nodes, one for input and one for
  output, with no visible link between them. The layout sees a destination and a
  source, so such a chain is split. Pairing them could be a later addition.
- A processor connected to almost everything, such as a DAW, joins its neighbours
  into one large chain.
- Wires sharing a device have to fan in, and nodes with different port spacing
  cannot have all their wires level.

## 10. Decisions

| # | Question | Decision |
|---|---|---|
| 1 | Should a node dropped completely outside its island leave it? | Yes; stretching would make islands overlap |
| 2 | Should applications that only play sound, such as a browser, count as sources? | Yes; their ports do not distinguish them from devices |
| 3 | Should Arrange run by itself on the first start? | Yes, only when no positions are saved |
| 4 | Should choosing a layout in the dropdown also run it? | Yes |
