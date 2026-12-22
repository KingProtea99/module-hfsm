// HFSM module tests: chart checks, shared transitions, order, chains, resume, minimum stay, once per clock, same input same state.
#include "hfsm/editor/ChartEdit.h"
#include "hfsm/sim/ChartText.h"
#include "hfsm/sim/Hfsm.h"

#include <cstdio>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace hfsm;

namespace {

// alive { combat { phase1, phase2, berserk }, stunned }, dead
enum : u8 { kAlive, kCombat, kPhase1, kPhase2, kBerserk, kStunned, kDead, kCount };
enum : u32 { kHpZero, kStaminaZero, kStaminaBack, kHalfHp, kEnraged, kConditions };

constexpr State kStates[] = {{kNone, kCombat}, {kAlive, kPhase1}, {kCombat, kNone}, {kCombat, kNone}, {kCombat, kNone}, {kAlive, kNone}, {kNone, kNone}};
constexpr Transition kTransitions[] = {
    {kStunned, kCombat, kStaminaBack, 2, true}, // written first, but alive's are tried before it
    {kAlive, kDead, kHpZero, 0, false},
    {kAlive, kStunned, kStaminaZero, 0, false},
    {kCombat, kPhase2, kHalfHp, 0, false},
    {kPhase2, kBerserk, kEnraged, 3, false},
};
constexpr Chart kChart{kStates, kCount, kTransitions, 5};

struct Facts {
    bool on[kConditions] = {};
    mutable u32 asked = 0;
    bool operator()(u32 c) const {
        ++asked;
        return on[c];
    }
};

void testChart() {
    CHECK(problem(kChart) == nullptr);
    CHECK(depthOf(kChart, kAlive) == 0 && depthOf(kChart, kPhase1) == 2);
    CHECK(contains(kChart, kAlive, kPhase2) && !contains(kChart, kPhase2, kAlive) && !contains(kChart, kStunned, kPhase2));

    CHECK(problem(Chart{}) != nullptr);
    const State deep[] = {{kNone, 1}, {0, 2}, {1, 3}, {2, kNone}};
    CHECK(problem(Chart{deep, 4, nullptr, 0}) != nullptr); // four levels
    CHECK(problem(Chart{deep, 3, nullptr, 0}) != nullptr); // initial child missing
    const State noInitial[] = {{kNone, kNone}, {0, kNone}};
    CHECK(problem(Chart{noInitial, 2, nullptr, 0}) != nullptr);
    const State selfParent[] = {{0, kNone}};
    CHECK(problem(Chart{selfParent, 1, nullptr, 0}) != nullptr);
    const Transition bad[] = {{0, 9, kAlways, 0, false}};
    const State one[] = {{kNone, kNone}};
    CHECK(problem(Chart{one, 1, bad, 1}) != nullptr);
}

void testStartAndPath() {
    Machine m;
    CHECK(!started(m) && !isIn(m, kChart, kAlive));
    start(m, kChart, 5);
    u8 path[kMaxDepth];
    CHECK(activePath(m, kChart, path) == 3 && path[0] == kAlive && path[1] == kCombat && path[2] == kPhase1);
    CHECK(isIn(m, kChart, kCombat) && !isIn(m, kChart, kStunned));
    CHECK(clocksIn(m, kChart, kPhase1, 9) == 4 && clocksIn(m, kChart, kStunned, 9) == 0);
}

// One condition on alive stuns from any phase, and the phase it left comes back
void testSharedConditionAndResume() {
    Machine m;
    Facts f;
    f.on[kHalfHp] = true;
    StepResult r = step(m, kChart, 0, f);
    CHECK(r.count == 1 && m.leaf == kPhase2);
    f.on[kHalfHp] = false;
    f.on[kStaminaZero] = true;
    r = step(m, kChart, 1, f);
    CHECK(r.count == 1 && r.changes[0].from == kPhase2 && r.changes[0].to == kStunned && r.changes[0].transition == 2);
    CHECK(clocksIn(m, kChart, kAlive, 4) == 4 && clocksIn(m, kChart, kStunned, 4) == 3); // alive wasn't left

    f.on[kStaminaZero] = false;
    f.on[kStaminaBack] = true;
    CHECK(step(m, kChart, 2, f).count == 0); // stunned for one clock, after 2
    CHECK(step(m, kChart, 3, f).count == 1 && m.leaf == kPhase2);
}

// The outermost state wins, whatever the chart order; an active target doesn't fire again
void testOrder() {
    Machine m;
    Facts f;
    f.on[kHpZero] = f.on[kStaminaZero] = f.on[kHalfHp] = true;
    const StepResult r = step(m, kChart, 0, f);
    CHECK(r.count == 1 && m.leaf == kDead);
    CHECK(step(m, kChart, 1, f).count == 0);

    Machine n;
    Facts g;
    g.on[kStaminaZero] = true;
    step(n, kChart, 0, g);
    const u32 entered = n.entered[1];
    CHECK(step(n, kChart, 1, g).count == 0 && n.leaf == kStunned && n.entered[1] == entered);
}

// A stun ending and a phase starting at the same clock both happen in that step; conditions that all hold can't loop
void testChain() {
    Machine m;
    Facts f;
    f.on[kStaminaZero] = true;
    step(m, kChart, 0, f);
    f.on[kStaminaZero] = false;
    f.on[kStaminaBack] = f.on[kHalfHp] = true;
    const StepResult r = step(m, kChart, 2, f);
    CHECK(r.count == 2 && r.changes[0].to == kPhase1 && r.changes[1].to == kPhase2 && m.leaf == kPhase2);

    const State two[] = {{kNone, kNone}, {kNone, kNone}};
    const Transition flip[] = {{0, 1, kAlways, 0, false}, {1, 0, kAlways, 0, false}};
    const Chart c{two, 2, flip, 2};
    Machine n;
    for (u32 clock = 0; clock < 4; ++clock) {
        CHECK(step(n, c, clock, f).count == 1);
        CHECK(n.leaf == (clock % 2 == 0 ? 1 : 0));
    }
}

void testOncePerClock() {
    Machine m;
    Facts f;
    step(m, kChart, 3, f);
    f.on[kStaminaZero] = true;
    f.asked = 0;
    CHECK(step(m, kChart, 3, f).count == 0 && f.asked == 0 && m.leaf == kPhase1);
    CHECK(step(m, kChart, 4, f).count == 1);
}

void testAfter() {
    Machine m;
    Facts f;
    f.on[kHalfHp] = f.on[kEnraged] = true;
    step(m, kChart, 10, f);
    CHECK(m.leaf == kPhase2); // berserk needs 3 clocks of phase 2
    step(m, kChart, 12, f);
    CHECK(m.leaf == kPhase2);
    f.on[kHalfHp] = false;
    step(m, kChart, 13, f);
    CHECK(m.leaf == kBerserk);
}

void testEnterAndExitLists() {
    u8 left[kMaxDepth], entered[kMaxDepth];
    u32 l = 0, e = 0;
    const Change toDead{kPhase2, kDead, 0};
    forExited(kChart, toDead, [&](u8 s) { left[l++] = s; });
    forEntered(kChart, toDead, [&](u8 s) { entered[e++] = s; });
    CHECK(l == 3 && left[0] == kPhase2 && left[1] == kCombat && left[2] == kAlive);
    CHECK(e == 1 && entered[0] == kDead);

    Machine m;
    start(m, kChart, 0);
    enter(m, kChart, kBerserk, 1);
    enter(m, kChart, kStunned, 2);
    enter(m, kChart, kCombat, 3, true);
    CHECK(m.leaf == kBerserk);
    enter(m, kChart, kDead, 4);
    enter(m, kChart, kAlive, 5);
    CHECK(m.leaf == kPhase1); // without resume: the initial children
}

// Two peers with the same facts stay equal, and one that takes over from a copy (snapshot, rejoin) goes on the same way
void testSameInputSameState() {
    Machine a, b;
    u32 seed = 1;
    for (u32 clock = 0; clock < 500; ++clock) {
        seed = seed * 1664525u + 1013904223u;
        Facts f;
        for (u32 i = 0; i < kConditions; ++i) f.on[i] = ((seed >> (8 + 3 * i)) & 7u) == 0;
        step(a, kChart, clock, f);
        if (clock == 250) b = a;
        else step(b, kChart, clock, f);
        CHECK(a.leaf == b.leaf && a.nextStep == b.nextStep && a.entered == b.entered && a.lastChild == b.lastChild);
        CHECK(kStates[a.leaf].initial == kNone);
        if (a.leaf == kDead) start(a, kChart, clock + 1), start(b, kChart, clock + 1);
    }
}

// The text of a chart: what it reads is what it writes, and mistakes name their line
void testText() {
    const char* text = "@format hfsm 1\nstate alive\nstate combat in alive\nstate phase1 in combat\nstate phase2 in combat\nstate stunned in alive\nstate dead\n"
                       "to alive dead when hp_zero\nto alive stunned when stamina_zero\nto stunned combat after 2 resume\nto combat phase2 when half_hp\n";
    NamedChart c;
    std::vector<std::string> errors;
    CHECK(parse(c, text, "a", errors) && errors.empty());
    CHECK(c.states.size() == 6 && c.transitions.size() == 4 && c.states[c.find("alive")].initial == c.find("combat"));
    CHECK(c.transitions[2].after == 2 && c.transitions[2].resume && c.transitions[2].condition.empty());
    NamedChart again;
    CHECK(parse(again, write(c), "b", errors) && again == c);

    CompiledChart compiled;
    std::string error;
    CHECK(compile(c, compiled, error) && compiled.conditions.size() == 3 && compiled.chart().transitions[2].condition == kAlways);
    CHECK(compile(c, compiled, error, {"half_hp", "hp_zero", "stamina_zero"}) && compiled.transitions[0].condition == 1);
    CHECK(!compile(c, compiled, error, {"hp_zero"}) && error.find("stamina_zero") != std::string::npos);

    const auto fails = [&](const char* bad, const char* where) {
        errors.clear();
        const bool ok = parse(again, bad, "f", errors);
        return !ok && errors[0].find(where) != std::string::npos;
    };
    CHECK(fails("@format hfsm 1\nstate a\nto a b\n", "3"));
    CHECK(fails("@format hfsm 1\nstate a\nstate a\n", "3"));
    CHECK(fails("@format hfsm 1\nstate a\nstate b\nto a b sometimes\n", "4"));
    CHECK(fails("@format hfsm 1\nstate a\nstate b in a\nstate c in b\nstate d in c\n", "deep"));
    CHECK(fails("@format hfsm 1\n", "state"));
}

// What the graph window does to a chart always leaves one that can run
void testEdit() {
    const auto usable = [](const NamedChart& c) {
        CompiledChart compiled;
        std::string error;
        return compile(c, compiled, error);
    };
    NamedChart c;
    CHECK(edit::addState(c, kNone, "alive") == 0);
    CHECK(edit::addState(c, kNone, "dead") == 1);
    CHECK(edit::addState(c, c.find("alive"), "fight") == 1 && c.find("dead") == 2 && usable(c)); // children come after their parent
    CHECK(edit::addState(c, c.find("fight"), "one") != kNone && edit::addState(c, c.find("fight"), "one") != kNone && c.find("one2") != kNone);
    CHECK(edit::addState(c, c.find("one")) == kNone); // 3 levels
    c.transitions.push_back({c.find("alive"), c.find("dead"), "hp_zero", 0, false});
    c.transitions.push_back({c.find("one"), c.find("one2"), "", 3, false});
    c.transitions.push_back({c.find("one"), c.find("dead"), "x", 0, false});
    CHECK(usable(c) && edit::orderOf(c, 2) == 2);
    CHECK(edit::moveTransition(c, 2, true) == 1 && c.transitions[1].condition == "x" && edit::moveTransition(c, 0, true) == 0);

    CHECK(edit::cantRename(c, 0, "dead") && edit::cantRename(c, 0, "a b") && !edit::cantRename(c, 0, "alive"));
    CHECK(edit::setParent(c, c.find("alive"), c.find("dead")) == kNone); // too deep
    CHECK(edit::setParent(c, c.find("alive"), c.find("one")) == kNone); // into itself
    CHECK(edit::setParent(c, c.find("one"), kNone) != kNone && c.states[c.find("fight")].initial == c.find("one2") && usable(c));
    edit::setStart(c, c.find("dead"));
    CHECK(c.find("dead") == 0 && usable(c));

    edit::removeState(c, c.find("alive"));
    CHECK(c.states.size() == 2 && c.find("fight") == kNone && c.transitions.size() == 1 && c.transitions[0].condition == "x" && usable(c));
    while (edit::addState(c, kNone) != kNone) {}
    CHECK(c.states.size() == kMaxStates && usable(c));
}

} // namespace

int main() {
    testText();
    testEdit();
    testChart();
    testStartAndPath();
    testSharedConditionAndResume();
    testOrder();
    testChain();
    testOncePerClock();
    testAfter();
    testEnterAndExitLists();
    testSameInputSameState();
    if (g_failed == 0) std::printf("hfsm_tests: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
