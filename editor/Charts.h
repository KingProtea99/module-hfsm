#pragma once

#include "hfsm/sim/ChartText.h"

#include "mealkit/game/ModuleWindow.h"

#include <functional>
#include <string>
#include <vector>

// Where the graph window finds a game's charts. Files in assets/hfsm/*.hfsm are found without any code; a game that keeps its charts
// in a format of its own, or wants to see its running machines, registers a source in a .cpp of its source/editor/:
//
//   static const bool kRegistered = hfsm::editor::addChartSource({
//       .title = "Boss AI", .clock = "rounds",
//       .list = [](const auto& window) { return names; },
//       .load = [](const auto& window, const std::string& name, hfsm::NamedChart& out, std::string& error) { ... return true; },
//       .save = ...,   // left out: the chart can be looked at but not changed
//       .live = [](const auto& window, const std::string& name, std::vector<hfsm::editor::LiveMachine>& out) { ... },
//   });
namespace hfsm::editor {

using Window = mealkit::game::ModuleWindowContext;

// A running machine of a chart. Its state numbers are those of the chart load() gives: NamedState::id - 1
struct LiveMachine {
    std::string label; // whose it is
    Machine machine;
    u32 now = 0;
};

struct ChartSource {
    const char* title = "";
    const char* clock = "clocks";  // what the machine counts in: "ticks", "rounds"
    bool conditionText = false;    // conditions are written in the game's own language; otherwise each is one word
    std::function<std::vector<std::string>(const Window&)> list;
    std::function<bool(const Window&, const std::string& name, NamedChart& out, std::string& error)> load; // ids: state number + 1
    std::function<bool(const Window&, const std::string& name, const NamedChart& chart, std::string& error)> save;
    std::function<void(const Window&, const std::string& name, std::vector<LiveMachine>& out)> live;
};

inline MEALKIT_MODULE_LOCAL std::vector<ChartSource>& chartSources() {
    static std::vector<ChartSource> list;
    return list;
}
inline bool addChartSource(ChartSource source) {
    chartSources().push_back(std::move(source));
    return true;
}

} // namespace hfsm::editor
