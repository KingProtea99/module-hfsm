#pragma once

#include "hfsm/sim/ChartText.h"

#include <algorithm>
#include <string>
#include <vector>

// Changes the graph window makes to a chart. Each keeps it usable: parents before children, an initial child in every state that has
// children, transitions that name existing states. No Dear ImGui here, so the module's tests cover it.
namespace hfsm::edit {

inline bool hasChildren(const NamedChart& c, u8 state) {
    return std::any_of(c.states.begin(), c.states.end(), [&](const NamedState& s) { return s.parent == state; });
}
inline u32 depthOf(const NamedChart& c, u8 state) {
    u32 depth = 0;
    for (u8 p = c.states[state].parent; p != kNone; p = c.states[p].parent) ++depth;
    return depth;
}
inline bool contains(const NamedChart& c, u8 state, u8 inner) {
    for (u8 s = inner; s != kNone; s = c.states[s].parent)
        if (s == state) return true;
    return false;
}
// Levels below `state` (0: a leaf)
inline u32 heightOf(const NamedChart& c, u8 state) {
    u32 height = 0;
    for (size_t i = 0; i < c.states.size(); ++i)
        if (contains(c, state, static_cast<u8>(i))) height = std::max(height, depthOf(c, static_cast<u8>(i)) - depthOf(c, state));
    return height;
}

// Puts the states in `order` (old numbers, some may be missing) and drops transitions of missing ones
inline void reorder(NamedChart& c, const std::vector<u8>& order) {
    std::vector<u8> now(c.states.size(), kNone);
    for (size_t i = 0; i < order.size(); ++i) now[order[i]] = static_cast<u8>(i);
    NamedChart out;
    for (const u8 old : order) {
        NamedState s = c.states[old];
        if (s.parent != kNone) s.parent = now[s.parent];
        if (s.initial != kNone) s.initial = now[s.initial];
        out.states.push_back(std::move(s));
    }
    for (NamedTransition t : c.transitions) {
        t.from = now[t.from], t.to = now[t.to];
        if (t.from != kNone && t.to != kNone) out.transitions.push_back(std::move(t));
    }
    c = std::move(out);
}

// Parents first, siblings in their present order, and an initial child exactly where there are children
inline void settle(NamedChart& c) {
    std::vector<u8> order;
    const auto walk = [&](const auto& self, u8 parent) -> void {
        for (size_t i = 0; i < c.states.size(); ++i)
            if (c.states[i].parent == parent) order.push_back(static_cast<u8>(i)), self(self, static_cast<u8>(i));
    };
    walk(walk, kNone);
    for (size_t i = 0; i < c.states.size(); ++i) {
        NamedState& s = c.states[i];
        if (s.initial != kNone && c.states[s.initial].parent == i) continue;
        s.initial = kNone;
        for (size_t k = 0; k < c.states.size() && s.initial == kNone; ++k)
            if (c.states[k].parent == i) s.initial = static_cast<u8>(k);
    }
    reorder(c, order);
}

inline std::string freeName(const NamedChart& c, const std::string& base) {
    std::string name = base;
    for (u32 n = 2; c.find(name) != kNone; ++n) name = base + std::to_string(n);
    return name;
}

// Why a state can't go into `parent` (kNone: the top); nullptr when it can. below: levels under the state itself
inline const char* cantPutInto(const NamedChart& c, u8 parent, u32 below = 0) {
    if (parent != kNone && depthOf(c, parent) + 1 + below >= kMaxDepth) return "states can be nested 3 levels deep";
    return nullptr;
}

// The new state's number, kNone when it can't be added
inline u8 addState(NamedChart& c, u8 parent, const std::string& base = "state") {
    if (c.states.size() >= kMaxStates || cantPutInto(c, parent)) return kNone;
    const std::string name = freeName(c, base);
    c.states.push_back({name, parent, kNone, 0});
    settle(c);
    return c.find(name);
}

// With everything inside it and every transition from or to them
inline void removeState(NamedChart& c, u8 state) {
    std::vector<u8> keep;
    for (size_t i = 0; i < c.states.size(); ++i)
        if (!contains(c, state, static_cast<u8>(i))) keep.push_back(static_cast<u8>(i));
    reorder(c, keep);
    settle(c);
}

inline const char* cantRename(const NamedChart& c, u8 state, const std::string& name) {
    if (!validStateName(name)) return "letters, digits and _, not starting with a digit";
    const u8 other = c.find(name);
    return other != kNone && other != state ? "another state has this name" : nullptr;
}

// Moves a state with everything in it. Returns its number afterwards, kNone when it can't go there
inline u8 setParent(NamedChart& c, u8 state, u8 parent) {
    if (c.states[state].parent == parent) return state;
    if ((parent != kNone && contains(c, state, parent)) || cantPutInto(c, parent, heightOf(c, state))) return kNone;
    const std::string name = c.states[state].name;
    c.states[state].parent = parent;
    settle(c);
    return c.find(name);
}

// State 0 is where a machine starts: this top state goes first
inline void setStart(NamedChart& c, u8 state) {
    std::vector<u8> order{state};
    for (size_t i = 0; i < c.states.size(); ++i)
        if (i != state) order.push_back(static_cast<u8>(i));
    reorder(c, order);
    settle(c);
}

// A transition moves among those of its own `from`: the order they are tried in
inline size_t moveTransition(NamedChart& c, size_t index, bool up) {
    for (size_t i = index; up ? i-- > 0 : ++i < c.transitions.size();)
        if (c.transitions[i].from == c.transitions[index].from) {
            std::swap(c.transitions[i], c.transitions[index]);
            return i;
        }
    return index;
}

// 1-based place of a transition among those of its state, and how many there are
inline u32 orderOf(const NamedChart& c, size_t index, u32* count = nullptr) {
    u32 at = 0, n = 0;
    for (size_t i = 0; i < c.transitions.size(); ++i) {
        if (c.transitions[i].from != c.transitions[index].from) continue;
        ++n;
        if (i == index) at = n;
    }
    if (count) *count = n;
    return at;
}

} // namespace hfsm::edit
