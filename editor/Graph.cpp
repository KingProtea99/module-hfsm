#include "hfsm/editor/Graph.h"

#include <imgui_internal.h>
#include <mkkit/Style.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace hfsm::editor {
namespace {

// Sizes in ems (the font size times the zoom)
constexpr f32 kLeafHeight = 2.8f, kLeafWidth = 6.0f, kHeader = 2.0f, kPad = 1.4f, kRowGap = 1.8f, kColumnGap = 2.6f, kWireGap = 1.7f, kLabelWidth = 15.0f;

f32 textEms(const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x / ImGui::GetFontSize(); }

ImVec2 middle(const ImVec2& a, const ImVec2& b) { return ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f); }
bool inside(const ImVec2& p, const ImVec2& a, const ImVec2& b) { return p.x >= a.x && p.x < b.x && p.y >= a.y && p.y < b.y; }

} // namespace

// "2. self.health <= 0, after 3, resumes": the number only when the state has several, since that is the order they are tried in
std::string Graph::labelOf(const NamedChart& chart, size_t transition) const {
    const NamedTransition& t = chart.transitions[transition];
    std::string text = t.condition.empty() ? (t.after ? "" : "always") : t.condition;
    if (t.after) text += (text.empty() ? "after " : ", after ") + std::to_string(t.after);
    if (t.resume) text += ", resumes";
    u32 count = 0;
    const u32 order = edit::orderOf(chart, transition, &count);
    if (count > 1) text = std::to_string(order) + ". " + text;
    return text;
}

// Sizes from the inside out, and a place for every box that wasn't dragged: columns by how far a state is from the initial one
void Graph::measure(const NamedChart& chart, u8 parent, ImVec2& size) {
    std::vector<u8> children;
    for (size_t i = 0; i < chart.states.size(); ++i)
        if (chart.states[i].parent == parent) children.push_back(static_cast<u8>(i));
    if (children.empty()) {
        size = ImVec2(std::max(kLeafWidth, textEms(chart.states[parent].name) + 2.0f), kLeafHeight);
        return;
    }
    for (const u8 c : children) measure(chart, c, m_boxes[c].size);

    const auto childWith = [&](u8 state) { // the child that is or contains `state`
        for (const u8 c : children)
            if (edit::contains(chart, c, state)) return c;
        return kNone;
    };
    std::vector<int> column(chart.states.size(), -1);
    const u8 first = parent == kNone ? 0 : chart.states[parent].initial;
    column[first] = 0;
    f32 gap = kColumnGap;
    u32 fromParent = 0; // arrows from the parent itself come down from its header: each gets its own column and room for its label
    for (size_t pass = 0; pass < children.size(); ++pass)
        for (size_t i = 0; i < chart.transitions.size(); ++i) {
            const NamedTransition& t = chart.transitions[i];
            const u8 from = childWith(t.from), to = childWith(t.to);
            if (from == kNone || to == kNone || from == to) continue;
            if (pass == 0) gap = std::max(gap, std::min(textEms(labelOf(chart, i)) + 2.0f, kLabelWidth + 2.0f));
            if (column[from] >= 0 && column[to] < 0) column[to] = column[from] + 1;
        }
    int last = *std::max_element(column.begin(), column.end());
    for (size_t i = 0; i < chart.transitions.size(); ++i) {
        const NamedTransition& t = chart.transitions[i];
        if (parent == kNone || t.from != parent) continue;
        const u8 to = childWith(t.to);
        if (to == kNone) continue;
        ++fromParent;
        if (column[to] < 0) column[to] = ++last;
    }
    for (const u8 c : children)
        if (column[c] < 0) column[c] = last + 1; // nothing leads there: a scripted change
    const f32 top = fromParent ? 0.6f + kWireGap * static_cast<f32>(fromParent) : 0.0f;

    f32 x = 0.0f;
    const int columns = *std::max_element(column.begin(), column.end()) + 1;
    for (int k = 0; k < columns; ++k) {
        f32 y = top, width = 0.0f;
        for (const u8 c : children) {
            if (column[c] != k) continue;
            m_boxes[c].at = ImVec2(x, y);
            y += m_boxes[c].size.y + kRowGap;
            width = std::max(width, m_boxes[c].size.x);
        }
        if (width > 0.0f) x += width + gap;
    }
    ImVec2 end(0.0f, 0.0f);
    for (const u8 c : children) {
        if (const auto moved = m_places.find(chart.states[c].name); moved != m_places.end()) m_boxes[c].at = moved->second;
        end.x = std::max(end.x, m_boxes[c].at.x + m_boxes[c].size.x);
        end.y = std::max(end.y, m_boxes[c].at.y + m_boxes[c].size.y);
    }
    if (parent == kNone) {
        size = end;
        return;
    }
    m_boxes[parent].open = true;
    size = ImVec2(std::max(end.x + kPad * 2.0f, textEms(chart.states[parent].name) + 2.0f), end.y + kHeader + kPad * 2.0f);
}

void Graph::place(const NamedChart& chart, u8 parent, ImVec2 origin, f32 em) {
    for (size_t i = 0; i < chart.states.size(); ++i) {
        if (chart.states[i].parent != parent) continue;
        Box& b = m_boxes[i];
        b.min = ImVec2(origin.x + b.at.x * em, origin.y + b.at.y * em);
        b.max = ImVec2(b.min.x + b.size.x * em, b.min.y + b.size.y * em);
        if (b.open) place(chart, static_cast<u8>(i), ImVec2(b.min.x + kPad * em, b.min.y + (kHeader + kPad) * em), em);
    }
}

void Graph::route(const NamedChart& chart, f32 em) {
    enum Side { Left, Right, Top, Bottom };
    struct End {
        size_t wire;
        bool from;
        u8 state;
        Side side;
        f32 want; // where along the side it would like to be: across from the other end
        f32 at = 0.0f;
    };
    std::vector<End> ends;
    m_wires.assign(chart.transitions.size(), {});
    for (size_t i = 0; i < chart.transitions.size(); ++i) {
        const NamedTransition& t = chart.transitions[i];
        const Box &a = m_boxes[t.from], &b = m_boxes[t.to];
        const ImVec2 ca = middle(a.min, a.max), cb = middle(b.min, b.max);
        if (t.from != t.to && edit::contains(chart, t.from, t.to)) { // down from the parent's header
            ends.push_back({i, true, t.from, Top, cb.x});
            ends.push_back({i, false, t.to, Top, cb.x});
            continue;
        }
        if (edit::contains(chart, t.to, t.from)) { // up to the parent's header
            ends.push_back({i, true, t.from, Top, ca.x});
            ends.push_back({i, false, t.to, Top, ca.x});
            continue;
        }
        const f32 across = std::max(b.min.x - a.max.x, a.min.x - b.max.x), along = std::max(b.min.y - a.max.y, a.min.y - b.max.y);
        if (across >= along) {
            const bool right = cb.x > ca.x;
            const f32 y = a.open == b.open ? (ca.y + cb.y) * 0.5f : a.open ? cb.y : ca.y;
            ends.push_back({i, true, t.from, right ? Right : Left, y});
            ends.push_back({i, false, t.to, right ? Left : Right, y});
        } else {
            const bool down = cb.y > ca.y;
            const f32 x = a.open == b.open ? (ca.x + cb.x) * 0.5f : a.open ? cb.x : ca.x;
            ends.push_back({i, true, t.from, down ? Bottom : Top, x});
            ends.push_back({i, false, t.to, down ? Top : Bottom, x});
        }
    }
    // Ends that share a side spread out along it. The parent's header (an arrow to a state inside) is a side of its own
    const auto innerTop = [&](const End& e) {
        const NamedTransition& t = chart.transitions[e.wire];
        return e.side == Top && (e.from ? t.from != t.to && edit::contains(chart, t.from, t.to) : edit::contains(chart, t.to, t.from));
    };
    for (size_t i = 0; i < chart.states.size(); ++i)
        for (int group = 0; group < 5; ++group) {
            std::vector<End*> here;
            for (End& e : ends)
                if (e.state == i && (innerTop(e) ? 4 : static_cast<int>(e.side)) == group) here.push_back(&e);
            if (here.empty()) continue;
            const Box& b = m_boxes[i];
            const bool vertical = group == Left || group == Right;
            f32 lo = (vertical ? b.min.y : b.min.x) + 0.6f * em, hi = (vertical ? b.max.y : b.max.x) - 0.6f * em;
            if (vertical && b.open) lo += kHeader * em;
            std::stable_sort(here.begin(), here.end(), [](const End* x, const End* y) { return x->want < y->want; });
            const f32 count = static_cast<f32>(here.size()), step = std::min(kWireGap * em, (hi - lo) / std::max(count - 1.0f, 1.0f));
            // Around the middle of what they want, moved as a group to stay on the side
            f32 want = 0.0f;
            for (const End* e : here) want += e->want / count;
            const f32 span = step * (count - 1.0f), start = std::clamp(want - span * 0.5f, lo, std::max(lo, hi - span));
            bool spread = true; // far enough apart as they are: each across from its other end
            for (size_t k = 0; k < here.size(); ++k) {
                here[k]->at = std::clamp(here[k]->want, lo, hi);
                if (k > 0 && here[k]->at - here[k - 1]->at < step * 0.99f) spread = false;
            }
            for (size_t k = 0; k < here.size() && !spread; ++k) here[k]->at = start + step * static_cast<f32>(k);
        }
    std::vector<std::pair<ImVec2, ImVec2>> taken;
    for (size_t i = 0; i < m_wires.size(); ++i) {
        const End &from = ends[i * 2], &to = ends[i * 2 + 1];
        const auto point = [&](const End& e) {
            const Box& b = m_boxes[e.state];
            switch (e.side) {
            case Left: return ImVec2(b.min.x, e.at);
            case Right: return ImVec2(b.max.x, e.at);
            case Bottom: return ImVec2(e.at, b.max.y);
            default: return ImVec2(e.at, innerTop(e) ? b.min.y + kHeader * em : b.min.y);
            }
        };
        const auto pull = [&](const End& e, ImVec2 p, f32 length) {
            switch (e.side) {
            case Left: return ImVec2(p.x - length, p.y);
            case Right: return ImVec2(p.x + length, p.y);
            case Bottom: return ImVec2(p.x, p.y + length);
            default: return ImVec2(p.x, innerTop(e) ? p.y + length : p.y - length);
            }
        };
        Wire& w = m_wires[i];
        w.a = point(from), w.d = point(to);
        const f32 length = std::max(std::hypot(w.d.x - w.a.x, w.d.y - w.a.y) * 0.4f, em * 0.5f);
        w.b = pull(from, w.a, length), w.c = pull(to, w.d, length);
        w.label = labelOf(chart, i);
        const f32 width = std::min(textEms(w.label), kLabelWidth) * em + 0.6f * em, height = 1.35f * em;
        ImVec2 at = ImBezierCubicCalc(w.a, w.b, w.c, w.d, 0.5f);
        for (int tries = 0; tries < 24; ++tries) { // off the labels already there
            const ImVec2 lo(at.x - width * 0.5f, at.y - height * 0.5f), hi(at.x + width * 0.5f, at.y + height * 0.5f);
            const auto hit = std::find_if(taken.begin(), taken.end(), [&](const auto& r) { return lo.x < r.second.x && hi.x > r.first.x && lo.y < r.second.y && hi.y > r.first.y; });
            if (hit == taken.end()) break;
            at.y = hit->second.y + height * 0.5f + 0.1f * em;
        }
        w.labelMin = ImVec2(at.x - width * 0.5f, at.y - height * 0.5f), w.labelMax = ImVec2(at.x + width * 0.5f, at.y + height * 0.5f);
        taken.push_back({w.labelMin, w.labelMax});
    }
}

std::string Graph::draw(const char* id, NamedChart& chart, ImVec2 size, const std::vector<u8>& active, bool canEdit) {
    std::string changed;
    const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + size.x, at.y + size.y);
    ImGui::InvisibleButton(id, size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsWindowFocused();
    const ImGuiIO& io = ImGui::GetIO();
    const f32 font = ImGui::GetFontSize();

    m_boxes.assign(chart.states.size(), {});
    if (m_state != kNone && m_state >= chart.states.size()) m_state = kNone;
    if (m_transition >= static_cast<int>(chart.transitions.size())) m_transition = -1;
    if (!chart.states.empty()) measure(chart, kNone, m_bounds);
    if (m_fit && !chart.states.empty()) {
        const f32 margin = 1.5f;
        m_zoom = std::clamp(std::min(size.x / ((m_bounds.x + margin * 2.0f) * font), size.y / ((m_bounds.y + margin * 2.0f) * font)), 0.35f, 1.25f);
        m_pan = ImVec2((size.x - m_bounds.x * font * m_zoom) * 0.5f, (size.y - m_bounds.y * font * m_zoom) * 0.5f);
    }
    if (hovered && io.MouseWheel != 0.0f) { // about the mouse
        const f32 zoom = std::clamp(m_zoom * std::pow(1.15f, io.MouseWheel), 0.3f, 2.5f);
        const ImVec2 m(io.MousePos.x - at.x, io.MousePos.y - at.y);
        m_pan = ImVec2(m.x - (m.x - m_pan.x) * zoom / m_zoom, m.y - (m.y - m_pan.y) * zoom / m_zoom);
        m_zoom = zoom, m_fit = false;
    }
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)))
        m_pan = ImVec2(m_pan.x + io.MouseDelta.x, m_pan.y + io.MouseDelta.y), m_fit = false;

    const f32 em = font * m_zoom;
    place(chart, kNone, ImVec2(at.x + m_pan.x, at.y + m_pan.y), em);
    route(chart, em);

    // ---- What the mouse is on: a label or arrow first, then the innermost box
    u8 overState = kNone;
    int overWire = -1;
    u8 port = kNone;
    const auto portOf = [&](u8 s) { return ImVec2(m_boxes[s].max.x, m_boxes[s].min.y + (m_boxes[s].open ? kHeader : kLeafHeight) * 0.5f * em); };
    if (hovered) {
        const f32 grab = std::max(0.6f * em, font * 0.5f); // the dot stays easy to catch when zoomed out
        for (size_t i = 0; i < m_boxes.size(); ++i)
            if (inside(io.MousePos, m_boxes[i].min, ImVec2(m_boxes[i].max.x + grab, m_boxes[i].max.y))) overState = static_cast<u8>(i); // children come later
        if (canEdit && overState != kNone) {
            const ImVec2 p = portOf(overState);
            if (std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y) < grab) port = overState;
        }
        f32 best = 0.45f * em;
        for (size_t i = 0; i < m_wires.size() && port == kNone; ++i) {
            const Wire& w = m_wires[i];
            const ImVec2 near = ImBezierCubicClosestPointCasteljau(w.a, w.b, w.c, w.d, io.MousePos, 1.25f);
            const f32 distance = inside(io.MousePos, w.labelMin, w.labelMax) ? 0.0f : std::hypot(near.x - io.MousePos.x, near.y - io.MousePos.y);
            if (distance < best) best = distance, overWire = static_cast<int>(i);
        }
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (port != kNone) m_linking = port;
        else if (overWire >= 0) selectTransition(overWire);
        else {
            selectState(overState);
            m_moving = overState;
        }
    }
    if (m_moving != kNone) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || m_moving >= chart.states.size()) m_moving = kNone;
        else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f) && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            // Every box beside it keeps its place too, or the automatic layout would move them around the one being dragged
            for (size_t i = 0; i < chart.states.size(); ++i)
                if (chart.states[i].parent == chart.states[m_moving].parent) m_places.emplace(chart.states[i].name, m_boxes[i].at);
            ImVec2& p = m_places[chart.states[m_moving].name];
            p = ImVec2(p.x + io.MouseDelta.x / em, p.y + io.MouseDelta.y / em);
            if (chart.states[m_moving].parent != kNone) p = ImVec2(std::max(p.x, 0.0f), std::max(p.y, 0.0f));
            m_placesChanged = true, m_fit = false;
        }
    }
    if (m_linking != kNone && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (canEdit && overState != kNone && overState != m_linking && m_linking < chart.states.size()) {
            chart.transitions.push_back({m_linking, overState, "", 0, false});
            selectTransition(static_cast<int>(chart.transitions.size()) - 1);
            changed = "Add transition";
        }
        m_linking = kNone;
    }
    if (canEdit && hovered && overWire < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        // Where the mouse is, unless it turned a plain state into one with states inside. The boxes beside it keep their places
        const bool placed = overState == kNone || m_boxes[overState].open;
        const ImVec2 origin = overState == kNone ? ImVec2(at.x + m_pan.x, at.y + m_pan.y) : ImVec2(m_boxes[overState].min.x + kPad * em, m_boxes[overState].min.y + (kHeader + kPad) * em);
        ImVec2 p((io.MousePos.x - origin.x) / em - kLeafWidth * 0.5f, (io.MousePos.y - origin.y) / em - kLeafHeight * 0.5f);
        if (overState != kNone) p = ImVec2(std::max(p.x, 0.0f), std::max(p.y, 0.0f));
        std::map<std::string, ImVec2> beside;
        for (size_t i = 0; i < chart.states.size(); ++i)
            if (chart.states[i].parent == overState) beside.emplace(chart.states[i].name, m_boxes[i].at);
        const u8 made = edit::addState(chart, overState);
        if (made != kNone) {
            selectState(made), changed = "Add state";
            if (placed) {
                m_places.insert(beside.begin(), beside.end());
                m_places[chart.states[made].name] = p;
                m_placesChanged = true, m_fit = false;
            }
        }
    }
    if (canEdit && focused && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        if (m_transition >= 0) {
            chart.transitions.erase(chart.transitions.begin() + m_transition);
            m_transition = -1, changed = "Delete transition";
        } else if (m_state != kNone && chart.states.size() > 1) {
            edit::removeState(chart, m_state);
            m_state = kNone, changed = "Delete state";
        }
    }

    // ---- Drawing. A chart changed above has other numbers than the boxes: it's drawn next frame
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->PushClipRect(at, end, true);
    d->AddRectFilled(at, end, ImGui::GetColorU32(mkkit::gray(1)), ImGui::GetStyle().FrameRounding);
    if (chart.states.size() == m_boxes.size() && chart.transitions.size() == m_wires.size()) {
        const auto lit = [&](u8 s) { return std::find(active.begin(), active.end(), s) != active.end(); };
        ImFont* const face = ImGui::GetFont();
        const f32 line = std::max(1.0f, em / 14.0f);
        for (size_t i = 0; i < m_boxes.size(); ++i) {
            const Box& b = m_boxes[i];
            const u8 s = static_cast<u8>(i);
            const bool on = lit(s), picked = m_state == s, over = overState == s && overWire < 0;
            const f32 round = 0.35f * em;
            const int depth = static_cast<int>(edit::depthOf(chart, s));
            ImVec4 fill = b.open ? mkkit::gray(2 + depth) : mkkit::gray(5);
            if (on) fill = b.open ? ImLerp(fill, mkkit::accent(), 0.16f) : mkkit::accent();
            d->AddRectFilled(b.min, b.max, ImGui::GetColorU32(fill), round);
            const ImVec4 edge = picked ? mkkit::textStrong() : on ? mkkit::accentHover() : over ? mkkit::gray(9) : mkkit::gray(7);
            d->AddRect(b.min, b.max, ImGui::GetColorU32(edge), round, 0, picked ? line * 2.0f : line);
            const std::string& name = chart.states[i].name;
            const f32 width = textEms(name) * em;
            const ImVec2 textAt = b.open ? ImVec2(b.min.x + 0.8f * em, b.min.y + 0.5f * em) : ImVec2((b.min.x + b.max.x - width) * 0.5f, (b.min.y + b.max.y - em) * 0.5f);
            d->AddText(face, em, textAt, ImGui::GetColorU32(on ? mkkit::textStrong() : ImGui::GetStyleColorVec4(ImGuiCol_Text)), name.c_str());
            // The dot of the state a machine starts in, or that its parent starts in
            if (chart.states[i].parent == kNone ? i == 0 : chart.states[chart.states[i].parent].initial == s) {
                const ImVec2 dot(b.min.x - 0.2f * em, b.min.y - 0.45f * em), tip(b.min.x + 0.55f * em, b.min.y);
                const ImU32 color = ImGui::GetColorU32(mkkit::gray(11));
                d->AddLine(dot, tip, color, line);
                d->AddCircleFilled(dot, 0.24f * em, color);
                d->AddTriangleFilled(tip, ImVec2(tip.x - 0.45f * em, tip.y - 0.05f * em), ImVec2(tip.x - 0.12f * em, tip.y - 0.42f * em), color);
            }
        }
        m_flashTime = std::max(0.0f, m_flashTime - io.DeltaTime);
        for (int pass = 0; pass < 2; ++pass) // labels over every arrow
            for (size_t i = 0; i < m_wires.size(); ++i) {
                const Wire& w = m_wires[i];
                const bool picked = m_transition == static_cast<int>(i), over = overWire == static_cast<int>(i);
                ImVec4 color = picked ? mkkit::textStrong() : over ? mkkit::gray(12) : mkkit::gray(10);
                if (m_flash == static_cast<int>(i)) color = ImLerp(color, mkkit::warning(), std::min(m_flashTime * 2.0f, 1.0f));
                const ImU32 c = ImGui::GetColorU32(color);
                if (pass == 0) {
                    d->AddBezierCubic(w.a, w.b, w.c, w.d, c, picked || over ? line * 2.0f : line * 1.4f);
                    ImVec2 back(w.c.x - w.d.x, w.c.y - w.d.y);
                    const f32 n = std::max(std::hypot(back.x, back.y), 0.001f);
                    back = ImVec2(back.x / n * 0.7f * em, back.y / n * 0.7f * em);
                    d->AddTriangleFilled(w.d, ImVec2(w.d.x + back.x - back.y * 0.45f, w.d.y + back.y + back.x * 0.45f),
                                         ImVec2(w.d.x + back.x + back.y * 0.45f, w.d.y + back.y - back.x * 0.45f), c);
                    continue;
                }
                d->AddRectFilled(w.labelMin, w.labelMax, ImGui::GetColorU32(ImVec4(mkkit::gray(picked ? 5 : 1).x, mkkit::gray(picked ? 5 : 1).y, mkkit::gray(picked ? 5 : 1).z, 0.94f)), 0.3f * em);
                const ImVec4 clip(w.labelMin.x, w.labelMin.y, w.labelMax.x, w.labelMax.y);
                d->AddText(face, em * 0.95f, ImVec2(w.labelMin.x + 0.3f * em, w.labelMin.y + 0.2f * em), c, w.label.c_str(), nullptr, 0.0f, &clip);
            }
        if (canEdit && overState != kNone && m_linking == kNone && overWire < 0)
            d->AddCircleFilled(portOf(overState), (port != kNone ? 0.42f : 0.3f) * em, ImGui::GetColorU32(port != kNone ? mkkit::accentHover() : mkkit::gray(9)));
        if (m_linking != kNone && m_linking < m_boxes.size()) {
            const ImVec2 from = portOf(m_linking);
            d->AddLine(from, io.MousePos, ImGui::GetColorU32(mkkit::accentHover()), line * 2.0f);
            d->AddCircleFilled(io.MousePos, 0.25f * em, ImGui::GetColorU32(mkkit::accentHover()));
        }
    }
    d->PopClipRect();
    if (hovered && m_linking == kNone && !ImGui::IsAnyMouseDown()) {
        if (port != kNone) ImGui::SetTooltip("Drag onto another state to make a transition");
        else if (overWire >= 0 && overWire < static_cast<int>(chart.transitions.size()) && textEms(m_wires[static_cast<size_t>(overWire)].label) > kLabelWidth)
            ImGui::SetTooltip("%s", m_wires[static_cast<size_t>(overWire)].label.c_str());
    }
    return changed;
}

std::string Graph::placesText() const {
    std::string out;
    for (const auto& [name, at] : m_places) {
        char line[160];
        std::snprintf(line, sizeof(line), "%s %.2f %.2f\n", name.c_str(), static_cast<double>(at.x), static_cast<double>(at.y));
        out += line;
    }
    return out;
}

void Graph::setPlaces(const std::string& text) {
    m_places.clear();
    size_t start = 0;
    for (size_t end = text.find('\n'); end != std::string::npos; start = end + 1, end = text.find('\n', start)) {
        char name[96];
        ImVec2 at;
        if (std::sscanf(text.substr(start, end - start).c_str(), "%95s %f %f", name, &at.x, &at.y) == 3) m_places[name] = at;
    }
    m_fit = true;
}

void Graph::renamed(const std::string& from, const std::string& to) {
    const auto it = m_places.find(from);
    if (it == m_places.end()) return;
    m_places[to] = it->second;
    m_places.erase(it);
    m_placesChanged = true;
}

} // namespace hfsm::editor
