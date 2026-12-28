# Hierarchical State Machine

Nested states, up to 3 levels, for modes that last over many decisions: boss phases, stun, berserk. A condition that several states share ("stamina at 0: stunned") is written once, on their parent. What a character does inside a state stays the game's own code or rules.

- Version 0.3.1, engine 0.9, no required modules
- State: `hfsm::Machine` (one per character)
- Simulation: `sim/Hfsm.h` (the machine), `sim/ChartText.h` (`.hfsm` files)
- Charts: `assets/hfsm/*.hfsm`, drawn and edited in the **Graph** window

Which one to use: `ai` has a flat `Brain` that picks among a few states by score, every few ticks. Take `hfsm` when modes nest, when a condition holds for a whole group of states, or when the game runs in turns. The two can be used together (an `hfsm` state decides which options a `Chooser` is offered).

## In the editor

[Modules] > hfsm, once the project's game code is built.

**Graph** draws a chart: a state is a box, the states inside it are boxes in the box, a transition is an arrow with its condition.

![The Graph window](images/graph.png)

- **Edit.** Double click makes a state, inside the one it is on. Drag the dot at a state's right edge onto another state for a transition. The panel on the right has the name, parent, condition, wait and order of what is picked; undo, redo and save are above. Dragging a box only moves the picture; it isn't saved in the chart.
- **Try it.** Turn conditions on and step the clock: the active states light up, and the arrows that fired flash. This runs the same `step` the game runs.
- **Watch the game.** While the game plays, a chart whose game says which machines run on it (below) shows the live state of the one you pick.

It lists the files in `assets/hfsm/` without any code. A game that keeps its charts in its own format adds a source in a `.cpp` in `source/editor/`:

```cpp
#include "hfsm/editor/Charts.h"

static const bool kRegistered = hfsm::editor::addChartSource({
    .title = "Boss AI",
    .clock = "rounds",
    .list = [](const auto& window) { return chartNames(window.projectFolder); },
    .load = [](const auto& window, const std::string& name, hfsm::NamedChart& out, std::string& error) { /* read it */ return true; },
    .save = [](const auto& window, const std::string& name, const hfsm::NamedChart& chart, std::string& error) { /* write it */ return true; }, // left out: look only
    .live = [](const auto& window, const std::string& name, std::vector<hfsm::editor::LiveMachine>& out) { /* {label, machine, now} */ },       // left out: no live view
});
```

**Demo** is a boss with a stun, two phases and a berserk mode to hit and tire out: what a shared transition, "resumes" and "after" do.

![The hfsm demo](images/demo.png)

## Designer surface

Registers no system: what a character does in a state, and what a condition means, is the game's own code. A designer owns the chart: which states there are, what leads from one to the other and how long each lasts at least.

| | |
|---|---|
| Attaches to | nothing by itself (`game.compose` can't `use` it); the characters whose game code runs a machine |
| Numbers | `after` of each transition, in the chart |
| Rows | `assets/hfsm/*.hfsm`, drawn and edited in [Modules] > hfsm > **Graph**. `when` offers the conditions the game names; a new condition needs game code |
| Scene objects | none |
| Events | none |
| Actions | none |
| UI bindings | none |
| Rule conditions and effects | none |

## Adding

```
tools\module.ps1 add -Project <your project> hfsm
```

The chart is constant data: a `.hfsm` file, a table in code, or vectors filled from the game's own content. Machines are state.

### From a file

The Graph window writes this; it's plain text, so it can be written by hand and reviewed in a diff:

```
@format hfsm 1
state alive
state combat in alive
state phase1 in combat
state phase2 in combat
state stunned in alive
to alive stunned when stamina_zero
to stunned combat after 2 resume
to combat phase2 when half_hp
```

The first state is where the machine starts, and the first one inside a state is where that state starts. `when` names a condition, `after` is the least time in `from`, `resume` goes back to the state inside the target that was left.

```cpp
#include "hfsm/sim/ChartText.h"

// Match start: text of assets/hfsm/boss.hfsm. The names are the game's conditions in the order of its enum; a name not in it is an error
hfsm::NamedChart named;
hfsm::CompiledChart boss;
if (!hfsm::parse(named, text, "assets/hfsm/boss.hfsm", errors) || !hfsm::compile(named, boss, error, {"hp_zero", "stamina_zero", "half_hp"})) { /* report */ }
hfsm::step(c.mind, boss.chart(), round, [&](u32 condition) { return holds(world, c, condition); });
```

The chart decides the simulation, so every peer needs the same file: put its text in the content hash the game compares when players join.

### In code

```cpp
// alive { combat { phase1, phase2 }, stunned }, dead
enum : u8 { kAlive, kCombat, kPhase1, kPhase2, kStunned, kDead };
enum : u32 { kHpZero, kStaminaZero, kStaminaBack, kHalfHp };
constexpr hfsm::State kStates[] = {
    {hfsm::kNone, kCombat}, {kAlive, kPhase1}, {kCombat}, {kCombat}, {kAlive}, {hfsm::kNone}};   // {parent, initial child}
constexpr hfsm::Transition kTransitions[] = {
    // from, to, condition, after, resume
    {kAlive, kDead, kHpZero, 0, false},
    {kAlive, kStunned, kStaminaZero, 0, false},      // from any phase
    {kStunned, kCombat, kStaminaBack, 1, true},      // back to the phase it left
    {kCombat, kPhase2, kHalfHp, 0, false},
};
constexpr hfsm::Chart kChart{kStates, 6, kTransitions, 4};

// source/sim/World.h
MEALKIT_FIELD(hfsm::Machine, mind, {}, "AI state");

// once a tick or once a turn, at a fixed place, characters in a fixed order
const hfsm::StepResult r = hfsm::step(c.mind, kChart, round, [&](u32 condition) { return holds(world, c, condition); });
for (u32 i = 0; i < r.count; ++i)
    hfsm::forEntered(kChart, r.changes[i], [&](u8 state) { /* start the phase's music event, reset a counter */ });
if (hfsm::isIn(c.mind, kChart, kPhase2)) { /* phase 2's rules */ }
```

Check a chart that comes from data with `hfsm::problem(chart)` when it's loaded; `step` trusts the chart.

## Rules of a step

The machine is a few plain integers in state, and a step does its work in one fixed order, so hashes, snapshots, replays and every peer agree.

1. **Once per clock.** The clock is what the game counts in (ticks, turns, rounds). A second call for the same clock changes nothing, so a repeated call can't move one peer ahead.
2. **Outermost state first**, then inward; within a state, the order written. The first transition that may fire does: its `from` has lasted `after` clocks, its target isn't active yet, and its condition holds.
3. **Everything due happens now.** After a change the step looks again from the outermost state, until nothing fires: a stun that ends and a phase that begins at the same clock both happen in that step. A leaf the step has already been in isn't entered again, so conditions that hold at the same time can't loop.
4. **Parents stay.** A change leaves and enters only the states that differ: from `phase1` to `stunned`, `alive` keeps its entry time.
5. The condition callback only reads state. No random numbers in it: how often it's called depends on the state the machine is in.

## Reference

| Function | What it does |
|---|---|
| `problem(chart)` | Why a chart can't be used, or `nullptr` |
| `start`, `step`, `enter` | State 0 and its initial children; one step; force a state |
| `isIn`, `activePath`, `clocksIn` | Whether a state is active, the active states from the top, how long one has lasted |
| `forExited`, `forEntered` | The states one change left (inner first) and entered (outer first) |
| `depthOf`, `contains` | Chart queries |
| `parse`, `write` (`ChartText.h`) | `.hfsm` text ↔ `NamedChart` (names, for people) |
| `compile(named, out, error, conditions)` | `NamedChart` → the plain `Chart` that `step` runs on |

Limits: `kMaxDepth` 3 levels, `kMaxStates` 16 states. No parallel regions.

## Version history

- 0.3.1: short summary, features, Korean text, cover and demo clip for the registry site
- 0.3.0: Graph window: a source's `notes` (what the game keeps in a state) and `LiveMachine::notes` (what a character just decided), charts without states
- 0.2.0: Graph window, `.hfsm` files (`ChartText.h`), chart sources for a game's own format, demo
- 0.1.0: first version
