#pragma once

#include "hfsm/sim/Hfsm.h"

#include "mealkit/core/TextFormat.h"

#include <string>
#include <string_view>
#include <vector>

// Charts with names: what the graph window shows and edits, and what a .hfsm file holds. The simulation runs on the plain Chart that
// compile() makes from one when the match starts; the names are for people.
//   @format hfsm 1
//   state alive
//   state combat in alive                     a state inside another; the first one inside is where it starts
//   state phase1 in combat
//   state phase2 in combat
//   state stunned in alive
//   to alive stunned when stamina_zero        from, to, and the game's name for the condition
//   to stunned combat after 2 resume          at least 2 clocks after stunned began; back to the phase it left
//   to combat phase2 when half_hp
namespace hfsm {

struct NamedState {
    std::string name;
    u8 parent = kNone;
    u8 initial = kNone;
    u32 id = 0; // stays with the state while it is edited (renamed, moved). 0: made in the editor
    bool operator==(const NamedState&) const = default;
};
struct NamedTransition {
    u8 from = 0, to = 0;
    std::string condition; // "": always
    u32 after = 0;
    bool resume = false;
    bool operator==(const NamedTransition&) const = default;
};
struct NamedChart {
    std::vector<NamedState> states; // parents before their children
    std::vector<NamedTransition> transitions;
    bool operator==(const NamedChart&) const = default;

    u8 find(std::string_view name) const {
        for (size_t i = 0; i < states.size(); ++i)
            if (states[i].name == name) return static_cast<u8>(i);
        return kNone;
    }
};

// A NamedChart as step() wants it. conditions[c] is the name behind Transition::condition c, in the order first used, unless the caller
// gave the names it knows. chart() points into the vectors, so take it anew after a copy.
struct CompiledChart {
    std::vector<State> states;
    std::vector<Transition> transitions;
    std::vector<std::string> conditions;
    Chart chart() const { return {states.data(), static_cast<u32>(states.size()), transitions.data(), static_cast<u32>(transitions.size())}; }
};

// known: the conditions the game can answer, in the order of its own numbers; a name not in it is an error. Empty: every name is taken.
// Returns false with the reason when the chart can't be used.
inline bool compile(const NamedChart& in, CompiledChart& out, std::string& error, const std::vector<std::string>& known = {}) {
    out = {};
    out.conditions = known;
    for (const NamedState& s : in.states) out.states.push_back({s.parent, s.initial});
    for (const NamedTransition& t : in.transitions) {
        u32 condition = kAlways;
        if (!t.condition.empty()) {
            for (condition = 0; condition < out.conditions.size() && out.conditions[condition] != t.condition;) ++condition;
            if (condition == out.conditions.size()) {
                if (!known.empty()) {
                    error = "unknown condition '" + t.condition + "'";
                    return false;
                }
                out.conditions.push_back(t.condition);
            }
        }
        out.transitions.push_back({t.from, t.to, condition, t.after, t.resume});
    }
    if (const char* why = problem(out.chart())) {
        error = why;
        return false;
    }
    return true;
}

inline bool validStateName(std::string_view s) {
    if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

inline constexpr mealkit::text::Format kChartFormat{"hfsm", 1}; // assets/hfsm/*.hfsm

// Problems go to errors as "path(line): message". Returns false if there were any.
inline bool parse(NamedChart& out, std::string_view text, const std::string& path, std::vector<std::string>& errors) {
    out = {};
    const size_t before = errors.size();
    mealkit::text::LineReader reader(text, kChartFormat, path);
    mealkit::text::Line line;
    std::vector<std::string_view> w;
    while (reader.next(line)) {
        mealkit::text::splitWords(line.text, w);
        if (w[0] == "state" && (w.size() == 2 || (w.size() == 4 && w[2] == "in"))) {
            NamedState s;
            s.name = std::string(w[1]);
            s.id = static_cast<u32>(out.states.size()) + 1;
            if (!validStateName(s.name)) reader.error(line, "bad state name '" + s.name + "' (letters, digits, _)");
            else if (out.find(s.name) != kNone) reader.error(line, "state '" + s.name + "' is already there");
            if (out.states.size() == kMaxStates) {
                reader.error(line, "at most " + std::to_string(kMaxStates) + " states");
                break;
            }
            if (w.size() == 4) {
                s.parent = out.find(w[3]);
                if (s.parent == kNone) reader.error(line, "no state '" + std::string(w[3]) + "' above this line");
                else if (out.states[s.parent].initial == kNone) out.states[s.parent].initial = static_cast<u8>(out.states.size());
            }
            out.states.push_back(std::move(s));
        } else if (w[0] == "to" && w.size() >= 3) {
            NamedTransition t;
            t.from = out.find(w[1]);
            t.to = out.find(w[2]);
            for (size_t i = 1; i < 3; ++i)
                if (out.find(w[i]) == kNone) reader.error(line, "no state '" + std::string(w[i]) + "' above this line");
            for (size_t i = 3; i < w.size(); ++i) {
                mealkit::f32 after = 0.0f;
                if (w[i] == "resume") t.resume = true;
                else if (w[i] == "when" && i + 1 < w.size()) t.condition = std::string(w[++i]);
                else if (w[i] == "after" && i + 1 < w.size() && mealkit::text::parseNumber(w[i + 1], after) && after >= 0.0f) t.after = static_cast<u32>(after), ++i;
                else {
                    reader.error(line, "expected 'when <condition>', 'after <clocks>' or 'resume', found '" + std::string(w[i]) + "'");
                    break;
                }
            }
            out.transitions.push_back(std::move(t));
        } else {
            reader.error(line, "expected 'state <name> [in <parent>]' or 'to <from> <to> ...'");
        }
    }
    errors.insert(errors.end(), reader.errors().begin(), reader.errors().end());
    if (errors.size() != before) return false;
    CompiledChart compiled;
    std::string why;
    if (compile(out, compiled, why)) return true;
    errors.push_back(path + ": " + why);
    return false;
}

// The .hfsm text. A state's initial child is written first among its siblings, which is what makes it the initial one.
inline std::string write(const NamedChart& chart) {
    std::string out = "# hfsm chart. Edit it in the editor: Modules > hfsm > Graph.\n@format hfsm 1\n";
    const auto line = [&](u8 i) {
        const NamedState& s = chart.states[i];
        out += "state " + s.name + (s.parent == kNone ? std::string() : " in " + chart.states[s.parent].name) + "\n";
    };
    const auto children = [&](const auto& self, u8 parent) -> void {
        const u8 first = parent == kNone ? kNone : chart.states[parent].initial;
        if (first != kNone) line(first), self(self, first);
        for (size_t i = 0; i < chart.states.size(); ++i) {
            const u8 s = static_cast<u8>(i);
            if (chart.states[i].parent == parent && s != first) line(s), self(self, s);
        }
    };
    children(children, kNone);
    for (const NamedTransition& t : chart.transitions) {
        out += "to " + chart.states[t.from].name + " " + chart.states[t.to].name;
        if (!t.condition.empty()) out += " when " + t.condition;
        if (t.after) out += " after " + std::to_string(t.after);
        if (t.resume) out += " resume";
        out += "\n";
    }
    return out;
}

} // namespace hfsm
