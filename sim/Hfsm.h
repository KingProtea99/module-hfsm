#pragma once

#include "mealkit/core/Reflect.h"

// A hierarchical state machine for modes that last: boss phases, stun, berserk (docs/index.md). A condition shared by several states is
// written once, on their parent. The chart (states and transitions) is constant data the game owns; Machine is the only state, plain
// integers, so hashes, snapshots and replays include it.
//
//   const hfsm::StepResult r = hfsm::step(machine, chart, round, [&](mealkit::u32 condition) { return holds(condition); });
//
// The clock is whatever the game counts in: ticks, turns, rounds. What happens in a step, and in which order, is fixed (see step).
namespace hfsm {

using mealkit::u32;
using mealkit::u8;

inline constexpr u32 kMaxDepth = 3;   // levels, the top one included
inline constexpr u32 kMaxStates = 16;
inline constexpr u8 kNone = 0xFF;
inline constexpr u32 kAlways = 0xFFFFFFFFu; // Transition::condition: holds without asking the game

struct State {
    u8 parent = kNone;  // kNone: a top state. A parent comes before its children in the chart
    u8 initial = kNone; // the direct child entered with this state; kNone: a leaf
};

struct Transition {
    u8 from = 0;              // checked while `from` or any state inside it is active
    u8 to = 0;                // a state with children goes on to its initial child
    u32 condition = kAlways;  // the game's own number, handed to the step's callback
    u32 after = 0;            // least clocks since `from` was entered
    bool resume = false;      // go back to the children that were active when `to` was last left
};

// State 0 is where the machine starts. Transitions of one state are tried in the order written.
struct Chart {
    const State* states = nullptr;
    u32 stateCount = 0;
    const Transition* transitions = nullptr;
    u32 transitionCount = 0;
};

MEALKIT_STRUCT(Machine) {
    MEALKIT_FIELD(u8, leaf, 0xFF, "Active leaf state (255 = not started)");
    MEALKIT_FIELD(u32, nextStep, 0, "First clock the next step may run at");
    MEALKIT_ARRAY(u32, kMaxDepth, entered, "Clock each active level was entered, top level first");
    MEALKIT_ARRAY(u8, kMaxStates, lastChild, "Child each state was last left in, plus 1 (0 = none)");
};

struct Change {
    u8 from = kNone; // leaves
    u8 to = kNone;
    u32 transition = 0; // index in the chart
};
struct StepResult {
    u32 count = 0;
    Change changes[kMaxStates];
};

// ---- Chart queries ----

// 0 for a top state
inline u32 depthOf(const Chart& c, u8 state) {
    u32 depth = 0;
    for (u8 p = c.states[state].parent; p != kNone; p = c.states[p].parent) ++depth;
    return depth;
}

// `state` is `inner` or one of its parents
inline bool contains(const Chart& c, u8 state, u8 inner) {
    for (u8 s = inner; s != kNone; s = c.states[s].parent)
        if (s == state) return true;
    return false;
}

// Why the chart can't be used; nullptr when it can. Call it when the chart is loaded: step() trusts the chart.
inline const char* problem(const Chart& c) {
    if (c.stateCount == 0) return "a chart needs a state";
    if (c.stateCount > kMaxStates) return "too many states";
    for (u32 i = 0; i < c.stateCount; ++i) {
        const State& s = c.states[i];
        if (s.parent != kNone && s.parent >= i) return "a parent must come before its children";
        if (depthOf(c, static_cast<u8>(i)) >= kMaxDepth) return "states are nested too deep";
        bool hasChildren = false;
        for (u32 k = i + 1; k < c.stateCount; ++k) hasChildren = hasChildren || c.states[k].parent == i;
        if (hasChildren != (s.initial != kNone)) return "a state with children needs an initial child, a leaf has none";
        if (s.initial != kNone && (s.initial >= c.stateCount || c.states[s.initial].parent != i)) return "an initial state must be a direct child";
    }
    if (c.states[0].parent != kNone) return "state 0 must be a top state";
    for (u32 i = 0; i < c.transitionCount; ++i)
        if (c.transitions[i].from >= c.stateCount || c.transitions[i].to >= c.stateCount) return "a transition names a state the chart doesn't have";
    return nullptr;
}

// ---- Machine queries ----

inline bool started(const Machine& m) { return m.leaf != kNone; }

// `state` is active: the leaf or one of its parents
inline bool isIn(const Machine& m, const Chart& c, u8 state) { return started(m) && contains(c, state, m.leaf); }

// Active states from the top to the leaf; returns how many
inline u32 activePath(const Machine& m, const Chart& c, u8 (&path)[kMaxDepth]) {
    if (!started(m)) return 0;
    const u32 count = depthOf(c, m.leaf) + 1;
    u8 s = m.leaf;
    for (u32 i = count; i > 0; --i, s = c.states[s].parent) path[i - 1] = s;
    return count;
}

// Clocks since an active state was entered (0 for one that isn't active)
inline u32 clocksIn(const Machine& m, const Chart& c, u8 state, u32 now) {
    return isIn(m, c, state) ? now - m.entered[depthOf(c, state)] : 0;
}

// The states a change left (leaf first) and entered (outermost first). States around both leaves stay active and aren't listed
template <class F>
inline void forExited(const Chart& c, const Change& change, F&& f) {
    for (u8 s = change.from; s != kNone && !contains(c, s, change.to); s = c.states[s].parent) f(s);
}
template <class F>
inline void forEntered(const Chart& c, const Change& change, F&& f) {
    u8 path[kMaxDepth];
    u32 count = 0;
    for (u8 s = change.to; s != kNone && (change.from == kNone || !contains(c, s, change.from)); s = c.states[s].parent) path[count++] = s;
    while (count > 0) f(path[--count]);
}

// ---- Running ----

namespace detail {

// The leaf that entering `state` ends in
inline u8 leafOf(const Machine& m, const Chart& c, u8 state, bool resume) {
    while (c.states[state].initial != kNone) {
        const u8 last = m.lastChild[state];
        state = resume && last != 0 ? static_cast<u8>(last - 1) : c.states[state].initial;
    }
    return state;
}

inline void change(Machine& m, const Chart& c, u8 leaf, u32 now) {
    const Change ch{m.leaf, leaf, 0};
    forExited(c, ch, [&](u8 s) {
        if (c.states[s].parent != kNone) m.lastChild[c.states[s].parent] = static_cast<u8>(s + 1);
    });
    forEntered(c, ch, [&](u8 s) { m.entered[depthOf(c, s)] = now; });
    m.leaf = leaf;
}

} // namespace detail

// Enters state 0 and its initial children, forgetting everything before. The first step may run at `now`.
inline void start(Machine& m, const Chart& c, u32 now) {
    m = Machine{};
    m.nextStep = now;
    detail::change(m, c, detail::leafOf(m, c, 0, false), now);
}

// Forces a state (a scripted change, a debug key), outside the steps.
inline void enter(Machine& m, const Chart& c, u8 state, u32 now, bool resume = false) {
    if (isIn(m, c, state)) return;
    detail::change(m, c, detail::leafOf(m, c, state, resume), now);
}

// One step. The order never depends on anything but the chart, the machine and the answers of `holds(condition)`:
//  1. At most one step per clock: a second call for the same clock changes nothing.
//  2. Transitions are tried from the outermost active state inward, and in chart order within a state. The first that may fire does:
//     `from` has lasted `after` clocks, `to` isn't active yet, and the condition holds.
//  3. After a change the step tries again from the outermost state, until nothing fires, so everything that is due at this clock
//     happens at this clock (a stun ends and the next phase begins). A leaf this step has already been in isn't entered again, so a
//     step always ends.
// `holds` must only read state (no random numbers, nothing that differs between peers); it's asked only when it can matter.
template <class Holds>
inline StepResult step(Machine& m, const Chart& c, u32 now, Holds&& holds) {
    StepResult result;
    if (!started(m)) start(m, c, now);
    if (now < m.nextStep) return result;
    m.nextStep = now + 1;
    u32 visited = 1u << m.leaf;
    for (bool changed = true; changed;) {
        changed = false;
        u8 path[kMaxDepth];
        const u32 levels = activePath(m, c, path);
        for (u32 level = 0; level < levels && !changed; ++level) {
            for (u32 i = 0; i < c.transitionCount && !changed; ++i) {
                const Transition& t = c.transitions[i];
                if (t.from != path[level] || contains(c, t.to, m.leaf) || now - m.entered[level] < t.after) continue;
                const u8 leaf = detail::leafOf(m, c, t.to, t.resume);
                if ((visited >> leaf) & 1u) continue;
                if (t.condition != kAlways && !holds(t.condition)) continue;
                result.changes[result.count++] = Change{m.leaf, leaf, i};
                detail::change(m, c, leaf, now);
                visited |= 1u << leaf;
                changed = true;
            }
        }
    }
    return result;
}

} // namespace hfsm
