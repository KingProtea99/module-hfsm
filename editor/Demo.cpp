// A boss with phases on the module's real functions: what a shared condition, a resume and an `after` do.
#include "hfsm/editor/Graph.h"

#include "mealkit/editor/ModuleDemo.h"

namespace {

using namespace hfsm;
using mealkit::f32;

constexpr const char* kChart = R"(@format hfsm 1
state alive
state combat in alive
state phase1 in combat
state phase2 in combat
state berserk in combat
state stunned in alive
state dead
to alive dead when hp_zero
to alive stunned when stamina_zero
to phase1 phase2 when half_hp
to phase2 berserk when low_hp
to stunned combat after 8 resume
)";

struct Boss {
    NamedChart named;
    CompiledChart compiled;
    Machine mind;
    int hp = 100, stamina = 100;
};

bool holds(const Boss& b, const std::string& condition) {
    if (condition == "hp_zero") return b.hp <= 0;
    if (condition == "stamina_zero") return b.stamina <= 0;
    if (condition == "half_hp") return b.hp <= 50;
    return condition == "low_hp" && b.hp <= 25;
}

void setUp(Boss& b) {
    b = {};
    std::vector<std::string> errors;
    std::string error;
    parse(b.named, kChart, "demo", errors);
    compile(b.named, b.compiled, error);
    start(b.mind, b.compiled.chart(), 0);
}

} // namespace

MEALKIT_MODULE_DEMO(hfsm_demo, "hfsm", "Fight a boss with phases and watch its states") {
    static mealkit::editor::ModuleDemo demo(8.0f);
    static Boss boss;
    static editor::Graph graph;
    static bool fighting = true;

    const u32 steps = demo.begin(window, "Keeps a character in lasting modes, one inside another: alive > combat > phase 1. A condition that many modes share is written once, "
                                         "on the mode around them.");
    if (demo.restarted()) setUp(boss), graph.fit();
    const Chart chart = boss.compiled.chart();
    for (u32 i = 0; i < steps; ++i) {
        const u32 now = demo.nextTick();
        const bool stunned = isIn(boss.mind, chart, boss.named.find("stunned"));
        if (stunned) boss.stamina = std::min(100, boss.stamina + 12);
        else if (fighting && now % 4 == 0 && boss.hp > 0) boss.hp = std::max(0, boss.hp - 3), boss.stamina = std::max(0, boss.stamina - 9);
        const StepResult r = step(boss.mind, chart, now, [&](u32 c) { return holds(boss, boss.compiled.conditions[c]); });
        for (u32 k = 0; k < r.count; ++k) {
            demo.event("%s -> %s", boss.named.states[r.changes[k].from].name.c_str(), boss.named.states[r.changes[k].to].name.c_str());
            graph.flash(r.changes[k].transition);
        }
    }

    demo.beginMain();
    u8 path[kMaxDepth];
    const u32 levels = activePath(boss.mind, chart, path);
    graph.draw("##graph", boss.named, ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 21.0f), std::vector<u8>(path, path + levels), false);
    demo.endMain();

    demo.beginSide();
    demo.section("The boss");
    char text[48];
    std::snprintf(text, sizeof(text), "HP %d", boss.hp);
    demo.bar(static_cast<f32>(boss.hp) / 100.0f, text);
    std::snprintf(text, sizeof(text), "Stamina %d", boss.stamina);
    demo.bar(static_cast<f32>(boss.stamina) / 100.0f, text);
    if (demo.button("Hit it")) boss.hp = std::max(0, boss.hp - 15);
    ImGui::SameLine();
    if (demo.button("Tire it out")) boss.stamina = 0;
    mkkit::checkbox("The party keeps attacking", &fighting);
    demo.endSide();

    demo.lookFor({{"Tire it out in any phase", "One arrow, from alive, covers all three phases."},
                  {"See where it goes when the stun ends", "\"resumes\": back to the phase it left, not to phase 1."},
                  {"Count the stun", "\"after 8\": it lasts at least 8 ticks."}});
    demo.events();
    demo.code("// assets/hfsm/boss.hfsm, made in the Graph window; read once when the match starts\n"
              "hfsm::parse(named, text, path, errors);\n"
              "hfsm::compile(named, chart, error, {\"hp_zero\", \"stamina_zero\", \"half_hp\"});  // the game's own numbers\n"
              "hfsm::start(boss.mind, chart.chart(), 0);                                      // Machine: a MEALKIT_FIELD\n"
              "\n"
              "// every tick or turn\n"
              "hfsm::step(boss.mind, chart.chart(), tick, [&](u32 condition) { return holds(boss, condition); });\n"
              "if (hfsm::isIn(boss.mind, chart.chart(), kPhase2)) { ... }");
}
