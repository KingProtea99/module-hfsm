#pragma once

#include "hfsm/editor/ChartEdit.h"

#include <imgui.h>

#include <map>
#include <string>
#include <vector>

// A chart drawn as a graph: a state is a box, the states inside it are boxes in the box, a transition is an arrow with its condition.
// Drag to move, wheel to zoom, right or middle drag to pan. With canEdit, dragging the dot at a state's right edge onto another state
// makes a transition and a double click adds a state.
namespace hfsm::editor {

using mealkit::f32;

class Graph {
public:
    // What changed the chart this frame ("" nothing): the caller keeps the undo steps. active: states to light up, by number
    std::string draw(const char* id, NamedChart& chart, ImVec2 size, const std::vector<u8>& active, bool canEdit);
    void flash(size_t transition) { m_flash = static_cast<int>(transition), m_flashTime = 1.0f; }

    u8 state() const { return m_state; }              // selected, kNone
    int transition() const { return m_transition; }   // selected, -1
    void selectState(u8 state) { m_state = state, m_transition = -1; }
    void selectTransition(int transition) { m_state = kNone, m_transition = transition; }

    void fit() { m_fit = true; }           // show the whole chart, also when the window changes size, until the view is moved
    void arrange() { m_places.clear(), m_fit = true; } // forget where boxes were dragged to
    // Where boxes were dragged to, one "name x y" a line; not part of the chart
    std::string placesText() const;
    void setPlaces(const std::string& text);
    void renamed(const std::string& from, const std::string& to);
    bool takePlacesChanged() {
        const bool changed = m_placesChanged;
        m_placesChanged = false;
        return changed;
    }

private:
    struct Box {
        ImVec2 at, size;    // in ems, at from the parent's inside
        ImVec2 min, max;    // on the screen
        bool open = false;  // has states inside
    };
    struct Wire {
        ImVec2 a, b, c, d;  // cubic curve on the screen
        ImVec2 labelMin, labelMax;
        std::string label;
    };
    void measure(const NamedChart& chart, u8 parent, ImVec2& size);
    void place(const NamedChart& chart, u8 parent, ImVec2 origin, f32 em);
    void route(const NamedChart& chart, f32 em);
    std::string labelOf(const NamedChart& chart, size_t transition) const;

    std::map<std::string, ImVec2> m_places;
    std::vector<Box> m_boxes;
    std::vector<Wire> m_wires;
    ImVec2 m_pan{0.0f, 0.0f}, m_bounds{0.0f, 0.0f};
    f32 m_zoom = 1.0f;
    bool m_fit = true, m_placesChanged = false;
    u8 m_state = kNone, m_moving = kNone, m_linking = kNone;
    int m_transition = -1;
    int m_flash = -1;
    f32 m_flashTime = 0.0f;
};

} // namespace hfsm::editor
