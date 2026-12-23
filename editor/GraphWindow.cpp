// The Graph window: looks at and edits charts, tries them out with switches for their conditions, and follows the machines of a running game.
#include "hfsm/editor/Charts.h"
#include "hfsm/editor/Graph.h"

#include "mealkit/editor/ImGuiLayer.h"
#include "mealkit/platform/Paths.h"

#include <mkkit/Style.h>
#include <mkkit/UndoStack.h>

#include <algorithm>
#include <cstdio>

namespace hfsm::editor {
namespace {

namespace icon = mealkit::editor::icon;
using mealkit::f64;

// Charts in assets/hfsm/*.hfsm: there without any code of the game's
std::string chartFolder(const Window& w) { return std::string(w.projectFolder) + "/assets/hfsm"; }

bool loadFile(const Window& w, const std::string& name, NamedChart& out, std::string& error) {
    std::string text;
    if (!mealkit::readTextFile(chartFolder(w) + "/" + name, text)) {
        error = "can't read " + name;
        return false;
    }
    std::vector<std::string> errors;
    if (parse(out, text, name, errors)) return true;
    error = errors.front();
    return false;
}

constexpr const char* kFilesTitle = "assets/hfsm";
bool isFiles(const ChartSource& s) { return s.title == kFilesTitle; }
const bool kFiles = addChartSource({
    .title = kFilesTitle,
    .clock = "clocks",
    .list = [](const Window& w) { return mealkit::listFiles(chartFolder(w), ".hfsm"); },
    .load = &loadFile,
    .save = [](const Window& w, const std::string& name, const NamedChart& chart, std::string& error) {
        mealkit::createDirectories(chartFolder(w));
        if (mealkit::writeTextFile(chartFolder(w) + "/" + name, write(chart))) return true;
        error = "can't write " + name;
        return false;
    },
});

class GraphWindow {
public:
    void draw(Window& w) {
        m_listTimer -= w.dt;
        if (m_listTimer <= 0.0) { // files come and go while the window is open
            m_listTimer = 1.0;
            list(w);
        }
        if (m_picked.source < 0 && !m_items.empty()) open(w, m_items.front());
        drawBar(w);
        if (m_picked.source < 0) {
            mkkit::emptyState("No charts yet. A chart is a file in assets/hfsm, or comes from the game's code.", [&] {
                if (mkkit::actionButton(icon::kAdd, "New chart", {.primary = true})) create(w);
            });
            return;
        }
        if (!m_error.empty()) ImGui::TextColored(mkkit::danger(), "%s", m_error.c_str());
        const ChartSource& source = chartSources()[static_cast<size_t>(m_picked.source)];
        if (m_chart.states.empty() && (!source.notes || !m_error.empty())) return;

        std::vector<LiveMachine> live;
        if (w.game && source.live) source.live(w, m_picked.name, live);
        const f32 side = ImGui::GetFontSize() * 19.0f, gap = ImGui::GetStyle().ItemSpacing.x;
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const std::vector<u8> active = activeStates(live);
        const NamedChart before = m_chart;
        const std::string change = m_graph.draw("##graph", m_chart, ImVec2(std::max(room.x - side - gap, side), std::max(room.y, side)), active, editable());
        if (!change.empty()) changed(before);
        if (m_graph.takePlacesChanged()) m_placesDirty = true;
        if (m_placesDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) savePlaces(w);
        ImGui::SameLine();
        if (ImGui::BeginChild("##side", ImVec2(0.0f, 0.0f))) {
            if (!live.empty()) drawLive(live, source);
            drawSelected(source, live.empty());
            if (source.notes) drawNotes(w, source, live.empty() ? nullptr : &live[m_who]);
            if (live.empty()) drawTry(source);
        }
        ImGui::EndChild();
    }

private:
    struct Item {
        int source = -1;
        std::string name;
        bool operator==(const Item&) const = default;
    };

    void list(const Window& w) {
        m_items.clear();
        const std::vector<ChartSource>& sources = chartSources();
        for (size_t i = 0; i < sources.size(); ++i)
            for (const std::string& name : sources[i].list(w)) m_items.push_back({static_cast<int>(i), name});
        // What the game registered comes first
        std::stable_sort(m_items.begin(), m_items.end(), [&](const Item& a, const Item& b) { return !isFiles(sources[static_cast<size_t>(a.source)]) && isFiles(sources[static_cast<size_t>(b.source)]); });
    }
    bool editable() const { return static_cast<bool>(chartSources()[static_cast<size_t>(m_picked.source)].save); }
    bool dirty() const { return m_chart != m_saved; }

    void open(const Window& w, const Item& item) {
        m_picked = item;
        m_error.clear();
        m_chart = {};
        if (!chartSources()[static_cast<size_t>(item.source)].load(w, item.name, m_chart, m_error) && m_error.empty()) m_error = "can't be read";
        m_saved = m_chart;
        m_history.clear();
        m_graph.selectState(kNone);
        std::string places;
        mealkit::readTextFile(placesFile(w), places);
        m_graph.setPlaces(places);
        m_placesDirty = false;
        startTry();
    }
    // A new file with a first state, opened at once
    void create(Window& w) {
        for (u32 n = 1;; ++n) {
            const std::string name = "chart" + (n == 1 ? std::string() : std::to_string(n)) + ".hfsm";
            if (std::any_of(m_items.begin(), m_items.end(), [&](const Item& i) { return i.name == name; })) continue;
            NamedChart chart;
            edit::addState(chart, kNone, "idle");
            const auto file = std::find_if(chartSources().begin(), chartSources().end(), &isFiles);
            std::string error;
            if (!file->save(w, name, chart, error)) {
                w.status = error;
                return;
            }
            w.status = "Made assets/hfsm/" + name;
            list(w);
            open(w, {static_cast<int>(file - chartSources().begin()), name});
            return;
        }
    }
    void save(Window& w) {
        std::string error;
        if (!chartSources()[static_cast<size_t>(m_picked.source)].save(w, m_picked.name, m_chart, error)) {
            m_error = "Not saved: " + error;
            return;
        }
        w.status = "Saved " + m_picked.name;
        const std::string name = m_graph.state() != kNone ? m_chart.states[m_graph.state()].name : std::string();
        NamedChart again; // with the numbers the file gives the states now
        if (chartSources()[static_cast<size_t>(m_picked.source)].load(w, m_picked.name, again, error)) m_chart = again;
        m_error.clear();
        m_saved = m_chart;
        m_history.clear();
        if (!name.empty()) m_graph.selectState(m_chart.find(name));
        startTry();
    }
    void changed(const NamedChart& before) {
        m_history.push(before);
        m_error.clear();
        startTry();
    }

    // Where boxes were dragged to is this computer's business, not the game's: beside the editor's other caches
    std::string placesFile(const Window& w) const {
        std::string name = m_picked.name;
        std::replace_if(name.begin(), name.end(), [](char c) { return c == '/' || c == '\\' || c == ':' || c == ' '; }, '_');
        return std::string(w.projectFolder) + "/build/editor/hfsm/" + name + ".places";
    }
    void savePlaces(const Window& w) {
        mealkit::createDirectories(std::string(w.projectFolder) + "/build/editor/hfsm");
        mealkit::writeTextFile(placesFile(w), m_graph.placesText());
        m_placesDirty = false;
    }

    void drawBar(Window& w) {
        const std::vector<ChartSource>& sources = chartSources();
        const bool some = m_picked.source >= 0;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
        ImGui::BeginDisabled(m_items.empty());
        if (ImGui::BeginCombo("##chart", some ? (m_picked.name + (dirty() ? " *" : "")).c_str() : "No charts")) {
            int group = -1;
            for (const Item& item : m_items) {
                if (item.source != group) ImGui::SeparatorText(sources[static_cast<size_t>(item.source)].title);
                group = item.source;
                if (ImGui::Selectable(item.name.c_str(), item == m_picked) && !(item == m_picked)) {
                    if (dirty()) m_next = item;
                    else open(w, item);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kAdd, "New chart", {.detail = "A file in assets/hfsm"})) {
            if (some && dirty()) save(w);
            if (!some || !dirty()) create(w);
        }
        if (some) {
            const bool can = editable();
            ImGui::SameLine();
            ImGui::BeginDisabled(!can || !dirty());
            if (mkkit::iconButton(icon::kSave, "Save", {.detail = can ? nullptr : "The game shows this chart but has no way to write it"})) save(w);
            ImGui::EndDisabled();
            for (const bool back : {true, false}) {
                ImGui::SameLine();
                ImGui::BeginDisabled(!m_history.canStep(back));
                if (mkkit::iconButton(back ? icon::kUndo : icon::kRedo, back ? "Undo" : "Redo") && m_history.step(back, m_chart)) startTry();
                ImGui::EndDisabled();
            }
            ImGui::SameLine();
            if (mkkit::iconButton(icon::kFocus, "Show all")) m_graph.fit();
            ImGui::SameLine();
            if (mkkit::iconButton(icon::kGrid, "Arrange", {.detail = "Puts every box back where the window places it"})) {
                m_graph.arrange();
                savePlaces(w);
            }
        }
        if (m_next.source >= 0) ImGui::OpenPopup("Unsaved chart");
        if (ImGui::BeginPopupModal("Unsaved chart", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s has changes that aren't saved.", m_picked.name.c_str());
            const Item next = m_next;
            const bool keep = mkkit::actionButton(nullptr, "Save", {.primary = true});
            ImGui::SameLine();
            const bool drop = mkkit::actionButton(nullptr, "Discard");
            ImGui::SameLine();
            const bool stay = mkkit::actionButton(nullptr, "Cancel") || mkkit::cancelPressed();
            if (keep) save(w);
            if (keep || drop || stay) {
                m_next = {};
                ImGui::CloseCurrentPopup();
            }
            if (drop || (keep && !dirty())) open(w, next);
            ImGui::EndPopup();
        }
    }

    // ---- What is lit: the machine of the running game, or the one being tried
    std::vector<u8> activeStates(const std::vector<LiveMachine>& live) {
        std::vector<u8> active;
        u8 leaf = kNone;
        if (!live.empty()) {
            m_who = std::min(m_who, live.size() - 1);
            const Machine& m = live[m_who].machine;
            for (size_t i = 0; i < m_chart.states.size(); ++i)
                if (started(m) && m_chart.states[i].id == static_cast<u32>(m.leaf) + 1) leaf = static_cast<u8>(i);
            if (leaf != m_liveLeaf && leaf != kNone && m_liveLeaf != kNone)
                for (size_t i = 0; i < m_chart.transitions.size(); ++i) // the likely one: the game keeps where it is, not how it got there
                    if (edit::contains(m_chart, m_chart.transitions[i].from, m_liveLeaf) && edit::contains(m_chart, m_chart.transitions[i].to, leaf)) {
                        m_graph.flash(i);
                        break;
                    }
            m_liveLeaf = leaf;
        } else if (m_tryUsable) {
            leaf = m_try.leaf;
        }
        for (u8 s = leaf; s != kNone; s = m_chart.states[s].parent) active.push_back(s);
        return active;
    }

    void drawLive(const std::vector<LiveMachine>& live, const ChartSource& source) {
        ImGui::SeparatorText("Running game");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##who", live[m_who].label.c_str())) {
            for (size_t i = 0; i < live.size(); ++i)
                if (ImGui::Selectable(live[i].label.c_str(), i == m_who)) m_who = i, m_liveLeaf = kNone;
            ImGui::EndCombo();
        }
        const LiveMachine& l = live[m_who];
        u32 level = 0;
        std::vector<u8> path;
        for (u8 s = m_liveLeaf; s != kNone; s = m_chart.states[s].parent) path.insert(path.begin(), s);
        for (const u8 s : path) ImGui::Text("%*s%s, %u %s", static_cast<int>(level * 2), "", m_chart.states[s].name.c_str(), l.now - std::min(l.now, l.machine.entered[level]), source.clock), ++level;
        if (path.empty() && !m_chart.states.empty()) ImGui::TextDisabled(dirty() ? "Save to follow it: the game runs the saved chart" : "Not started");
        noteLines(l.notes);
    }

    static void noteLines(const std::vector<ChartNote>& notes) {
        ImGui::PushTextWrapPos(0.0f);
        for (const ChartNote& n : notes) {
            if (n.heading) ImGui::Spacing();
            const ImVec4 color = n.lit ? mkkit::accent() : ImGui::GetStyleColorVec4(n.heading ? ImGuiCol_TextDisabled : ImGuiCol_Text);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(n.text.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
    }
    // The game's lines for the picked state; with nothing picked, the whole chart's and those of the states that are active
    void drawNotes(const Window& w, const ChartSource& source, const LiveMachine* live) {
        if (m_graph.transition() >= 0) return;
        const auto part = [&](const std::string& title, u32 state) {
            const std::vector<ChartNote> notes = source.notes(w, m_picked.name, state, live);
            if (notes.empty()) return;
            ImGui::SeparatorText(title.c_str());
            noteLines(notes);
        };
        if (const u8 s = m_graph.state(); s != kNone && s < m_chart.states.size()) {
            if (m_chart.states[s].id) part("In " + m_chart.states[s].name, m_chart.states[s].id); // 0: made just now, not in the game's file yet
            return;
        }
        part(m_chart.states.empty() ? "Always" : "In every state", 0);
        std::vector<u8> path;
        if (live)
            for (u8 s = m_liveLeaf; s != kNone; s = m_chart.states[s].parent) path.insert(path.begin(), s);
        for (const u8 s : path) part("In " + m_chart.states[s].name, m_chart.states[s].id);
    }

    // ---- The selected state or transition
    void drawSelected(const ChartSource& source, bool help) {
        const NamedChart before = m_chart;
        bool edited = false;
        ImGui::BeginDisabled(!editable());
        if (m_graph.state() != kNone && m_graph.state() < m_chart.states.size()) edited = drawState(m_graph.state());
        else if (m_graph.transition() >= 0 && m_graph.transition() < static_cast<int>(m_chart.transitions.size())) edited = drawTransition(static_cast<size_t>(m_graph.transition()), source);
        else {
            ImGui::SeparatorText("Chart");
            ImGui::TextDisabled("%zu of %u states, %zu transitions", m_chart.states.size(), kMaxStates, m_chart.transitions.size());
            ImGui::PushTextWrapPos(0.0f);
            if (editable() && !help) ImGui::TextDisabled("Double click makes a state. Drag from a state's right edge for a transition."); // the room is for the running game
            else if (editable()) ImGui::TextDisabled("Double click makes a state, inside the one it is on. Drag the dot at a state's right edge onto another to make a transition. Delete removes what is picked.");
            else ImGui::TextDisabled("The game shows this chart but has no way to write it.");
            ImGui::PopTextWrapPos();
        }
        ImGui::EndDisabled();
        if (edited) changed(before);
    }

    bool drawState(u8 s) {
        bool edited = false;
        ImGui::SeparatorText("State");
        if (m_nameOf != s || m_nameWas != m_chart.states[s].name) {
            m_nameOf = s, m_nameWas = m_chart.states[s].name;
            std::snprintf(m_name, sizeof(m_name), "%s", m_nameWas.c_str());
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##name", m_name, sizeof(m_name));
        const char* why = edit::cantRename(m_chart, s, m_name);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            if (!why && m_nameWas != m_name) {
                m_graph.renamed(m_nameWas, m_name);
                m_chart.states[s].name = m_name;
                edited = true;
            } else {
                std::snprintf(m_name, sizeof(m_name), "%s", m_nameWas.c_str());
            }
        } else if (why) {
            ImGui::TextColored(mkkit::warning(), "%s", why);
        }
        const u8 parent = m_chart.states[s].parent;
        u8 to = parent;
        if (stateCombo("Inside", to, true, [&](u8 p) { return !(p != kNone && edit::contains(m_chart, s, p)) && !edit::cantPutInto(m_chart, p, edit::heightOf(m_chart, s)); })) {
            const u8 now = edit::setParent(m_chart, s, to);
            if (now != kNone) m_graph.selectState(now), edited = true;
            return edited;
        }
        const bool first = parent == kNone ? s == 0 : m_chart.states[parent].initial == s;
        bool start = first;
        ImGui::BeginDisabled(first);
        if (mkkit::checkbox(parent == kNone ? "The machine starts here" : "Its parent starts here", &start) && start) {
            const std::string name = m_chart.states[s].name;
            if (parent == kNone) edit::setStart(m_chart, s);
            else m_chart.states[parent].initial = s;
            m_graph.selectState(m_chart.find(name));
            edited = true;
        }
        ImGui::EndDisabled();
        if (edited) return true;

        ImGui::Spacing();
        ImGui::TextDisabled("Leaves by, tried in this order");
        bool any = false;
        for (u8 p = s; p != kNone; p = m_chart.states[p].parent) // the outermost state's go first when it runs; its own are what one looks for here
            for (size_t i = 0; i < m_chart.transitions.size(); ++i) {
                if (m_chart.transitions[i].from != p) continue;
                any = true;
                ImGui::PushID(static_cast<int>(i));
                const NamedTransition& t = m_chart.transitions[i];
                const std::string text = "to " + m_chart.states[t.to].name + (t.condition.empty() ? "" : " when " + t.condition) + (p == s ? "" : "  (from " + m_chart.states[p].name + ")");
                if (ImGui::Selectable(text.c_str())) m_graph.selectTransition(static_cast<int>(i));
                ImGui::PopID();
            }
        if (!any) ImGui::TextDisabled("Nothing: it stays");
        ImGui::Spacing();
        ImGui::BeginDisabled(m_chart.states.size() < 2);
        if (mkkit::iconButton(icon::kTrash, "Delete state", {.detail = "With the states inside it and the transitions from and to them"})) {
            edit::removeState(m_chart, s);
            m_graph.selectState(kNone);
            edited = true;
        }
        ImGui::EndDisabled();
        return edited;
    }

    bool drawTransition(size_t index, const ChartSource& source) {
        bool edited = false;
        ImGui::SeparatorText("Transition");
        NamedTransition& t = m_chart.transitions[index];
        const auto any = [](u8) { return true; };
        edited |= stateCombo("From", t.from, false, any);
        edited |= stateCombo("To", t.to, false, any);
        if (m_conditionOf != static_cast<int>(index) || m_conditionWas != t.condition) {
            m_conditionOf = static_cast<int>(index), m_conditionWas = t.condition;
            std::snprintf(m_condition, sizeof(m_condition), "%s", t.condition.c_str());
        }
        ImGui::TextDisabled("When");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##when", "always", m_condition, sizeof(m_condition));
        if (ImGui::IsItemDeactivatedAfterEdit() && t.condition != m_condition) {
            std::string text(mealkit::text::trim(m_condition));
            if (!source.conditionText) std::replace(text.begin(), text.end(), ' ', '_'); // one word in the file
            t.condition = text;
            edited = true;
        }
        int after = static_cast<int>(t.after);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
        const std::string label = std::string(source.clock) + " at least in it";
        ImGui::InputInt(label.c_str(), &after);
        if (after != static_cast<int>(t.after)) t.after = static_cast<u32>(std::clamp(after, 0, 1000000)), edited = true;
        if (edit::hasChildren(m_chart, t.to)) {
            edited |= mkkit::checkbox("Go back to where it was", &t.resume);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Resume: into the state inside %s that was active when it was last left, not its first one", m_chart.states[t.to].name.c_str());
        }
        ImGui::Spacing();
        u32 count = 0;
        const u32 order = edit::orderOf(m_chart, index, &count);
        ImGui::BeginDisabled(order <= 1);
        if (mkkit::iconButton(icon::kUp, "Try earlier")) m_graph.selectTransition(static_cast<int>(edit::moveTransition(m_chart, index, true))), edited = true;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(order >= count);
        if (mkkit::iconButton(icon::kDown, "Try later")) m_graph.selectTransition(static_cast<int>(edit::moveTransition(m_chart, index, false))), edited = true;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kTrash, "Delete transition")) {
            m_chart.transitions.erase(m_chart.transitions.begin() + static_cast<std::ptrdiff_t>(index));
            m_graph.selectTransition(-1);
            edited = true;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%u of %u from this state", order, count);
        return edited;
    }

    template <class Allowed>
    bool stateCombo(const char* label, u8& state, bool top, Allowed&& allowed) {
        bool picked = false;
        ImGui::TextDisabled("%s", label);
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##state", state == kNone ? "Nothing (top)" : m_chart.states[state].name.c_str())) {
            if (top && ImGui::Selectable("Nothing (top)", state == kNone, allowed(kNone) ? 0 : ImGuiSelectableFlags_Disabled) && state != kNone) state = kNone, picked = true;
            for (size_t i = 0; i < m_chart.states.size(); ++i) {
                const u8 s = static_cast<u8>(i);
                const std::string name = std::string(edit::depthOf(m_chart, s) * 2, ' ') + m_chart.states[i].name;
                if (ImGui::Selectable(name.c_str(), state == s, allowed(s) ? 0 : ImGuiSelectableFlags_Disabled) && state != s) state = s, picked = true;
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
        return picked;
    }

    // ---- Trying the chart: the real step() with a switch for every condition
    void startTry() {
        std::string why;
        m_tryUsable = compile(m_chart, m_compiled, why);
        if (!m_tryUsable && m_error.empty() && !m_chart.states.empty()) m_error = why;
        std::vector<char> on(m_compiled.conditions.size(), 0);
        for (size_t i = 0; i < on.size(); ++i)
            for (size_t k = 0; k < m_onNames.size(); ++k)
                if (m_onNames[k] == m_compiled.conditions[i]) on[i] = m_on[k];
        m_on = on, m_onNames = m_compiled.conditions;
        m_clock = 0;
        if (m_tryUsable) start(m_try, m_compiled.chart(), 0);
    }
    void drawTry(const ChartSource& source) {
        if (!m_tryUsable) return;
        ImGui::Spacing();
        ImGui::SeparatorText("Try it");
        if (mkkit::iconButton(icon::kStep, "Step", {.detail = "One clock: every transition that is due happens"})) {
            ++m_clock;
            const StepResult r = step(m_try, m_compiled.chart(), m_clock, [&](u32 c) { return m_on[c] != 0; });
            for (u32 i = 0; i < r.count; ++i) m_graph.flash(r.changes[i].transition);
        }
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kReset, "Start over")) startTry();
        ImGui::SameLine();
        ImGui::TextDisabled("%u %s, in %s", m_clock, source.clock, m_try.leaf < m_chart.states.size() ? m_chart.states[m_try.leaf].name.c_str() : "");
        for (size_t i = 0; i < m_compiled.conditions.size(); ++i) {
            bool on = m_on[i] != 0;
            ImGui::PushID(static_cast<int>(i));
            if (mkkit::checkbox(m_compiled.conditions[i].c_str(), &on)) m_on[i] = on ? 1 : 0;
            ImGui::PopID();
        }
        if (m_compiled.conditions.empty()) ImGui::TextDisabled("No conditions to switch");
    }

    std::vector<Item> m_items;
    f64 m_listTimer = 0.0;
    Item m_picked, m_next;
    NamedChart m_chart, m_saved;
    mkkit::History<NamedChart> m_history;
    std::string m_error;
    Graph m_graph;
    bool m_placesDirty = false;
    // fields being typed into
    char m_name[64] = {}, m_condition[512] = {};
    std::string m_nameWas, m_conditionWas;
    u8 m_nameOf = kNone;
    int m_conditionOf = -1;
    // live
    size_t m_who = 0;
    u8 m_liveLeaf = kNone;
    // try
    CompiledChart m_compiled;
    Machine m_try;
    u32 m_clock = 0;
    bool m_tryUsable = false;
    std::vector<char> m_on;
    std::vector<std::string> m_onNames;
};

} // namespace
} // namespace hfsm::editor

MEALKIT_MODULE_WINDOW(hfsm_graph, "hfsm", "Graph", "See, edit and try charts; follow them while the game runs") {
    static hfsm::editor::GraphWindow graph;
    graph.draw(window);
}
