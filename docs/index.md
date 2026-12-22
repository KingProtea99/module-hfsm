# Hierarchical State Machine

Nested states, up to 3 levels, for modes that last over many decisions: boss phases, stun, berserk. A condition that several states share ("stamina at 0: stunned") is written once, on their parent. What a character does inside a state stays the game's own code or rules. The machine is a few plain integers in state, and a step does its work in one fixed order, so hashes, snapshots, replays and every peer agree.

- Version 0.1.0, engine 0.9, no required modules
- State: `hfsm::Machine` (one per character)
- Simulation: `sim/Hfsm.h`

Which one to use: `ai` has a flat `Brain` that picks among a few states by score, every few ticks. Take `hfsm` when modes nest, when a condition holds for a whole group of states, or when the game runs in turns. The two can be used together (an `hfsm` state decides which options a `Chooser` is offered).

## Adding

```
tools\module.ps1 add -Project <your project> hfsm
```

The chart is constant data: a table in code, or vectors filled from a content file. Machines are state.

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

Limits: `kMaxDepth` 3 levels, `kMaxStates` 16 states. No parallel regions and no visual editor.
