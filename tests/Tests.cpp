// Mechanisms module tests: switches, gates, doors and keys by themselves, then the registered systems in a composition with the flow rows
// of docs/index.md, amounts that make no sense, hashing and snapshots, the prompt's values and the module's texts.
#include "mechanisms/sim/Mechanisms.h"
#include "mechanisms/view/MechanismsView.h"

#include "mealkit/core/Composition.h"
#include "mealkit/core/Hash.h"
#include "mealkit/data/Tables.h"
#include "mealkit/loc/Strings.h"
#include "mealkit/sim/Table.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace mechanisms;
using mealkit::Vec3;
namespace sys = mealkit::systems;

static_assert(std::is_trivially_copyable_v<Switch> && std::is_trivially_copyable_v<Gate> && std::is_trivially_copyable_v<Door> && std::is_trivially_copyable_v<Keys>);

using mealkit::reflect::hashOf;

// ---------------------------------------------------------------- The parts by themselves

static void levers() {
    Switch s;
    CHECK(use(s, 5) == SwitchEvent::On && s.on && step(s, 5) == SwitchEvent::None);
    CHECK(use(s, 6) == SwitchEvent::Off && !s.on);
    lock(s);
    CHECK(use(s, 7) == SwitchEvent::Denied && !s.on);
    CHECK(setOn(s, true, 7) == SwitchEvent::On && setOn(s, true, 7) == SwitchEvent::None); // the level itself may
    CHECK(use(s, 8) == SwitchEvent::Denied && s.on);                                       // locked: stays on too
    CHECK(unlock(s) == SwitchEvent::None && use(s, 9) == SwitchEvent::Off);
    CHECK(use(s, 10) == SwitchEvent::On && use(s, 10) == SwitchEvent::None && s.on && use(s, 11) == SwitchEvent::Off); // two pull it together: once
    CHECK(setOn(s, true, 12) == SwitchEvent::On && use(s, 12) == SwitchEvent::None && s.on);
    Switch first; // tick 0 is a tick like any other
    CHECK(use(first, 0) == SwitchEvent::On && use(first, 0) == SwitchEvent::None && use(first, 1) == SwitchEvent::Off);
    CHECK(enter(s) == SwitchEvent::None && s.occupants == 0); // nobody stands on a lever

    // One that starts on says so in its first step, once
    Switch starts;
    starts.on = true;
    CHECK(step(starts, 0) == SwitchEvent::On && step(starts, 1) == SwitchEvent::None);
    starts.on = false; // changed by game code
    CHECK(step(starts, 2) == SwitchEvent::Off && step(starts, 3) == SwitchEvent::None);

    Switch once;
    once.mode = SwitchMode::Once;
    CHECK(use(once, 1) == SwitchEvent::On && use(once, 2) == SwitchEvent::None && once.on && step(once, 100000) == SwitchEvent::None);
    lock(once);
    CHECK(use(once, 3) == SwitchEvent::None); // it is done, not denied
    unlock(once);
    CHECK(setOn(once, false, 4) == SwitchEvent::Off && use(once, 5) == SwitchEvent::On); // a puzzle that starts over
}

static void buttons() {
    Switch s;
    s.mode = SwitchMode::Button;
    s.time.value = 10;
    CHECK(use(s, 0) == SwitchEvent::On && step(s, 0) == SwitchEvent::None && step(s, 9) == SwitchEvent::None && s.on);
    CHECK(step(s, 10) == SwitchEvent::Off && !s.on && step(s, 11) == SwitchEvent::None);
    CHECK(use(s, 20) == SwitchEvent::On && use(s, 25) == SwitchEvent::None); // pressed again: the whole time from here
    CHECK(step(s, 34) == SwitchEvent::None && step(s, 35) == SwitchEvent::Off);
    use(s, 40);
    lock(s);
    CHECK(use(s, 41) == SwitchEvent::Denied && step(s, 49) == SwitchEvent::None && step(s, 50) == SwitchEvent::Off); // a lock doesn't hold it in
    unlock(s);

    s.time.value = 0; // no time: one tick
    CHECK(use(s, 60) == SwitchEvent::On && step(s, 60) == SwitchEvent::None && step(s, 61) == SwitchEvent::Off);
    s.time.value = 0xFFFFFFFFu; // longer than there are ticks: it doesn't wrap around
    CHECK(use(s, 100) == SwitchEvent::On && s.until == kNever && step(s, 101) == SwitchEvent::None && step(s, kNever - 1) == SwitchEvent::None);

    Switch starts;
    starts.mode = SwitchMode::Button;
    starts.time.value = 10;
    starts.on = true;
    CHECK(step(starts, 50) == SwitchEvent::On && step(starts, 59) == SwitchEvent::None && step(starts, 60) == SwitchEvent::Off);
}

static void plates() {
    Switch s;
    s.mode = SwitchMode::Plate;
    CHECK(use(s, 0) == SwitchEvent::None && !s.on);
    CHECK(enter(s) == SwitchEvent::On && enter(s) == SwitchEvent::None && s.occupants == 2);
    CHECK(leave(s) == SwitchEvent::None && s.on && leave(s) == SwitchEvent::Off && !s.on); // two leave one by one
    CHECK(leave(s) == SwitchEvent::None && s.occupants == 0 && enter(s) == SwitchEvent::On); // one leave too many isn't owed
    CHECK(setOccupants(s, 0) == SwitchEvent::Off);

    s.needs = 2;
    CHECK(enter(s) == SwitchEvent::None && enter(s) == SwitchEvent::On && enter(s) == SwitchEvent::None && leave(s) == SwitchEvent::None);
    CHECK(leave(s) == SwitchEvent::Off && s.occupants == 1);
    s.needs = 0; // as 1
    CHECK(pressed(s) && setOccupants(s, 0) == SwitchEvent::None && !pressed(s));

    s = {};
    s.mode = SwitchMode::Plate;
    lock(s);
    CHECK(enter(s) == SwitchEvent::Denied && !s.on && s.occupants == 1);
    CHECK(unlock(s) == SwitchEvent::On); // who waits on it is still there
    lock(s);
    CHECK(leave(s) == SwitchEvent::Off && enter(s) == SwitchEvent::Denied && leave(s) == SwitchEvent::None);
    CHECK(enter(s) == SwitchEvent::Denied && enter(s) == SwitchEvent::Denied && leave(s) == SwitchEvent::None && leave(s) == SwitchEvent::None); // only stepping on is denied
    unlock(s);

    CHECK(setOn(s, true, 1) == SwitchEvent::On && enter(s) == SwitchEvent::None && leave(s) == SwitchEvent::Off); // follows who steps off next
    s.occupants = kNever;
    s.on = s.told = true;
    CHECK(enter(s) == SwitchEvent::None && s.occupants == kNever);
}

static void gates() {
    Gate g;
    g.inputs = 3;
    CHECK(inputsNeeded(g) == 3 && progress(g) == 0.0f);
    GateChange c = set(g, 2);
    CHECK(c.progress && !c.opened && isSet(g, 2) && !isSet(g, 1) && inputsOn(g) == 1);
    CHECK(!set(g, 2) && !set(g, 0) && !set(g, 4) && !set(g, 33) && !set(g, kNever) && inputsOn(g) == 1);
    set(g, 1);
    CHECK(progress(g) == 2.0f / 3.0f);
    c = set(g, 3);
    CHECK(c.opened && c.progress && g.open && progress(g) == 1.0f);
    CHECK(!clear(g, 4) && !clear(g, 0));
    c = clear(g, 1);
    CHECK(c.closed && !g.open && inputsOn(g) == 2 && !clear(g, 1));
    c = reset(g);
    CHECK(c.progress && !c.closed && g.set == 0 && !reset(g));

    g.needs = 2; // any two of three
    CHECK(!set(g, 1).opened && set(g, 3).opened && !set(g, 2).opened && inputsOn(g) == 3 && progress(g) == 1.0f);
    CHECK(!clear(g, 1).closed && clear(g, 2).closed);
    g.needs = 9; // more than there are: all
    CHECK(inputsNeeded(g) == 3);

    Gate wide;
    wide.inputs = 1000;
    CHECK(inputCount(wide) == 32);
    for (u32 i = 1; i < 32; ++i) CHECK(!set(wide, i).opened);
    CHECK(set(wide, 32).opened && wide.set == 0xFFFFFFFFu && reset(wide).closed);
    Gate none;
    none.inputs = 0; // as 1: a gate without inputs isn't open from the start
    CHECK(!none.open && progress(none) == 0.0f && set(none, 1).opened);

    Gate order;
    order.inputs = 3;
    order.needs = 1; // not used in order
    order.inOrder = true;
    CHECK(set(order, 1).progress && !set(order, 1) && !clear(order, 1)); // pressed twice, comes out: nothing lost
    c = set(order, 3);
    CHECK(c.wrong && c.progress && order.set == 0);
    c = set(order, 2);
    CHECK(c.wrong && !c.progress && order.set == 0);
    CHECK(!set(order, 1).opened && !set(order, 2).opened && set(order, 3).opened && !set(order, 1) && !set(order, 2));
    CHECK(reset(order).closed && !order.open);
}

static void doors() {
    DoorTuning t;
    t.moveTime.value = 30;
    Door d;
    CHECK(openRatio(d) == 0.0f && open(d, t, 10) == DoorEvent::Opening && open(d, t, 10) == DoorEvent::None);
    CHECK(step(d, t, 10) == DoorEvent::None && openRatio(d) == 0.0f); // the tick it was told in doesn't count
    for (u32 tick = 11; tick < 40; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(openRatio(d) == 29.0f / 30.0f && step(d, t, 40) == DoorEvent::Opened && openRatio(d) == 1.0f);
    for (u32 tick = 41; tick < 500; ++tick) CHECK(step(d, t, tick) == DoorEvent::None); // no auto close
    CHECK(close(d, t, 500) == DoorEvent::Closing && openRatio(d) == 1.0f && close(d, t, 500) == DoorEvent::None);
    for (u32 tick = 501; tick < 530; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(openRatio(d) == 1.0f / 30.0f && step(d, t, 530) == DoorEvent::Closed && d.moved == 0 && openRatio(d) == 0.0f);

    // Turned around halfway it goes back the way it came
    open(d, t, 600);
    for (u32 tick = 601; tick <= 610; ++tick) step(d, t, tick);
    CHECK(d.moved == 10 && toggle(d, t, 610) == DoorEvent::Closing);
    for (u32 tick = 611; tick < 620; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 620) == DoorEvent::Closed);

    // Two press together, at tick 0 too: it opens, and doesn't turn around at once
    Door both;
    CHECK(toggle(both, t, 0) == DoorEvent::Opening && toggle(both, t, 0) == DoorEvent::None && both.state == DoorState::Opening);
    CHECK(toggle(both, t, 1) == DoorEvent::Closing && toggle(both, t, 1) == DoorEvent::None && both.state == DoorState::Closing);

    // Told before or after the step of the tick: the same
    Door before, after;
    open(before, t, 5);
    step(before, t, 5);
    step(after, t, 5);
    open(after, t, 5);
    for (u32 tick = 6; tick < 20; ++tick) step(before, t, tick), step(after, t, tick);
    CHECK(hashOf(before) == hashOf(after) && before.moved == 14);

    // No time at all: open in the next tick
    DoorTuning at0;
    at0.moveTime.value = 0;
    Door quick;
    CHECK(open(quick, at0, 0) == DoorEvent::Opening && step(quick, at0, 0) == DoorEvent::None && step(quick, at0, 1) == DoorEvent::Opened);
    CHECK(close(quick, at0, 2) == DoorEvent::Closing && step(quick, at0, 3) == DoorEvent::Closed);

    // The setting changes while it moves: it stays where it is
    Door edited;
    open(edited, t, 0);
    for (u32 tick = 1; tick <= 15; ++tick) step(edited, t, tick);
    CHECK(openRatio(edited) == 0.5f);
    t.moveTime.value = 60;
    step(edited, t, 16);
    CHECK(edited.travel == 60 && edited.moved == 31);
    t.moveTime.value = 0xFFFFFFFFu; // no overflow on the way
    step(edited, t, 17);
    CHECK(openRatio(edited) > 0.51f && openRatio(edited) < 0.52f);
}

static void autoClose() {
    DoorTuning t;
    t.moveTime.value = 10;
    Door d;
    d.autoClose.value = 20;
    open(d, t, 0);
    for (u32 tick = 1; tick < 10; ++tick) step(d, t, tick);
    CHECK(step(d, t, 10) == DoorEvent::Opened);
    for (u32 tick = 11; tick < 30; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 30) == DoorEvent::Closing);
    for (u32 tick = 31; tick < 40; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 40) == DoorEvent::Closed);

    // Opened again while open, and someone in the way: the wait starts over from there
    open(d, t, 100);
    for (u32 tick = 101; tick <= 120; ++tick) step(d, t, tick);
    CHECK(d.state == DoorState::Open && open(d, t, 120) == DoorEvent::None);
    for (u32 tick = 121; tick < 130; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    enter(d, 130), enter(d, 130), leave(d, 135);
    for (u32 tick = 130; tick < 200; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    leave(d, 200);
    for (u32 tick = 200; tick < 220; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 220) == DoorEvent::Closing);

    // One that starts open
    Door starts;
    starts.state = DoorState::Open;
    CHECK(openRatio(starts) == 1.0f);
    starts.autoClose.value = 5;
    for (u32 tick = 0; tick < 5; ++tick) CHECK(step(starts, t, tick) == DoorEvent::None);
    CHECK(step(starts, t, 5) == DoorEvent::Closing && starts.moved == 10);
}

static void blocked() {
    DoorTuning t;
    t.moveTime.value = 10;
    const auto openAt0 = [&](Door& d) {
        open(d, t, 0);
        for (u32 tick = 1; tick <= 10; ++tick) step(d, t, tick);
    };
    // Reopen: it opens again, and shuts once the way is free
    Door d;
    openAt0(d);
    close(d, t, 20);
    for (u32 tick = 21; tick <= 24; ++tick) step(d, t, tick);
    enter(d, 24);
    CHECK(d.moved == 6 && step(d, t, 25) == DoorEvent::Opening);
    for (u32 tick = 26; tick < 29; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 29) == DoorEvent::Opened && step(d, t, 60) == DoorEvent::None);
    leave(d, 60);
    CHECK(step(d, t, 60) == DoorEvent::None && step(d, t, 61) == DoorEvent::Closing);
    for (u32 tick = 62; tick < 71; ++tick) CHECK(step(d, t, tick) == DoorEvent::None);
    CHECK(step(d, t, 71) == DoorEvent::Closed);

    // Told to close with someone in it: later. Told to open again meanwhile: not at all
    Door later;
    openAt0(later);
    enter(later, 11);
    CHECK(close(later, t, 12) == DoorEvent::None && later.closeLater && toggle(later, t, 13) == DoorEvent::None && !later.closeLater);
    leave(later, 14);
    for (u32 tick = 14; tick < 50; ++tick) CHECK(step(later, t, tick) == DoorEvent::None);

    // Wait: it stands still and goes on
    t.whenBlocked = WhenBlocked::Wait;
    Door waits;
    openAt0(waits);
    close(waits, t, 20);
    step(waits, t, 21);
    enter(waits, 21);
    for (u32 tick = 22; tick < 40; ++tick) CHECK(step(waits, t, tick) == DoorEvent::None);
    CHECK(waits.moved == 9 && waits.state == DoorState::Closing);
    leave(waits, 40);
    for (u32 tick = 41; tick < 49; ++tick) CHECK(step(waits, t, tick) == DoorEvent::None);
    CHECK(step(waits, t, 49) == DoorEvent::Closed);
    leave(waits, 50);
    CHECK(waits.occupants == 0);
    waits.occupants = kNever;
    enter(waits, 51);
    CHECK(waits.occupants == kNever);
}

static void locks() {
    DoorTuning t;
    t.moveTime.value = 10;
    Door d;
    d.locked = true;
    d.key = 2;
    CHECK(!useKey(d, 2, 0)); // nobody tried it yet
    CHECK(open(d, t, 7) == DoorEvent::Locked && toggle(d, t, 7) == DoorEvent::Locked && d.state == DoorState::Closed);
    CHECK(!useKey(d, 1, 7) && !useKey(d, 0, 7) && !useKey(d, 2, 8) && d.locked);
    CHECK(useKey(d, 2, 7) && !d.locked && !useKey(d, 2, 7) && open(d, t, 7) == DoorEvent::Opening);
    for (u32 tick = 8; tick <= 17; ++tick) step(d, t, tick);
    CHECK(lock(d) && !lock(d) && close(d, t, 20) == DoorEvent::Closing); // a locked door can still shut
    step(d, t, 21);
    CHECK(open(d, t, 21) == DoorEvent::Locked && d.state == DoorState::Closing);
    CHECK(unlock(d) && !unlock(d) && open(d, t, 21) == DoorEvent::Opening);

    Door keyless; // key 0: only unlock opens it
    keyless.locked = true;
    CHECK(open(keyless, t, 3) == DoorEvent::Locked && !useKey(keyless, 0, 3) && keyless.locked);

    Keys k;
    CHECK(!has(k, 1) && give(k, 1) && !give(k, 1) && has(k, 1) && give(k, 32) && k.held == 0x80000001u);
    CHECK(!give(k, 0) && !give(k, 33) && !has(k, 0) && !has(k, 33) && !take(k, 2) && take(k, 1) && !has(k, 1) && k.held == 0x80000000u);
}

static void numbers() {
    const f32 inf = std::numeric_limits<f32>::infinity(), nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK(numberFrom(1.0f, 32) == 1 && numberFrom(32.0f, 32) == 32 && numberFrom(33.0f, 32) == 0);
    for (const f32 bad : {0.0f, -0.0f, -1.0f, 0.5f, 1.5f, 31.99f, 1e9f, 1e30f, -1e30f, inf, -inf, nan}) CHECK(numberFrom(bad, 32) == 0);
}

// ---------------------------------------------------------------- Composed

// What the objects module's objects.trigger reports, as far as rows see it: who came in and who left (someone who isn't passed in any more too)
namespace {
MEALKIT_STRUCT(Zone) {
    MEALKIT_FIELD(Vec3, center, {}, "Center");
    MEALKIT_FIELD(u64, inside, 0, "Inside");
};
void stepZones(sys::Context& c, sys::Components<Zone> all) {
    all.forEach([&](Zone& z, u32 slot) {
        u64 now = 0;
        for (u32 i = 0; i < c.pointCount; ++i)
            if (mealkit::lengthSq(c.points[i] - z.center) <= 1.0f) now |= u64{1} << c.pointSlots[i];
        const u64 was = z.inside;
        z.inside = now;
        for (u32 who = 0; who < 64; ++who)
            if ((now & ~was) >> who & 1) c.emit(0, slot, who);
        for (u32 who = 0; who < 64; ++who)
            if ((was & ~now) >> who & 1) c.emit(1, slot, who);
    });
}
u64 zoneMembers(const Zone& z) { return z.inside; }
} // namespace

MEALKIT_SYSTEM(testZone, "objects.trigger") {
    system.component<Zone>();
    system.events = {"enter", "exit"};
    system.onStep<Zone, &stepZones>();
    system.onMembers<Zone, &zoneMembers>();
}

struct Id {
    u32 slot, generation;
};

// A game around the systems: kinds Switch, Gate, Door and Pawn, with players at points
struct Level {
    sys::Runner runner;
    sys::ComponentStore parts;
    mealkit::sim::Table<sys::FlowRow> flow;
    std::vector<std::string> errors;
    std::vector<u32> slots;
    std::vector<Vec3> points;
    u32 tick = 0;

    explicit Level(const char* composition) {
        sys::Composition c;
        CHECK(sys::parseComposition(composition, "game.compose", c, errors));
        CHECK(runner.setup(c, {"Switch", "Gate", "Door", "Pawn"}, parts, errors));
        said();
    }
    void said() {
        for (const std::string& e : errors) std::printf("%s\n", e.c_str());
        errors.clear();
    }
    sys::FlowRow& row(const char* when, const char* from, const char* run, const char* to = "") {
        flow.ids.push_back("row" + std::to_string(flow.ids.size()));
        flow.rows.emplace_back();
        sys::FlowRow& r = flow.rows.back();
        r.when = when, r.from = from, r.run = run, r.to = to;
        return r;
    }
    void rows() {
        CHECK(runner.setFlow(flow, errors));
        said();
    }
    template <class T>
    void place(const char* kind, u32 slot, const char* system, const T& value, const char* tag = "") {
        CHECK(runner.place(parts, kind, slot, system, value, tick));
        if (*tag) runner.tag(kind, slot, tag);
    }
    void begin() { // a tick: then what players do, then end
        ++tick;
        runner.clearEvents();
    }
    void end() {
        runner.setVisitors("Pawn", slots.data(), points.data(), static_cast<u32>(slots.size()));
        runner.step(parts, tick);
    }
    void run(u32 ticks) {
        for (u32 i = 0; i < ticks; ++i) begin(), end();
    }
    bool act(const char* kind, u32 slot, const char* system, const char* action, f32 amount = 1.0f) {
        return runner.act(parts, kind, Id{slot, 1}, system, action, amount, tick);
    }
    u32 count(const char* system, const char* event, u32 slot = sys::kNoObject) const {
        u32 n = 0;
        for (const auto& f : runner.events())
            if (std::strcmp(f.system->name, system) == 0 && std::strcmp(f.system->events[f.event.event], event) == 0 && (slot == sys::kNoObject || f.event.slot == slot)) ++n;
        return n;
    }
    const Switch& lever(u32 slot) const { return *parts.find<Switch>("Switch", slot, "mechanisms.switch"); }
    const Gate& gate(u32 slot) const { return *parts.find<Gate>("Gate", slot, "mechanisms.gate"); }
    const Door& door(u32 slot) const { return *parts.find<Door>("Door", slot, "mechanisms.door"); }
    const Keys& keys(const char* kind, u32 slot) const { return *parts.find<Keys>(kind, slot, "mechanisms.keys"); }
};

static const char* const kPuzzle = "@format compose 1\n"
                                   "kind Switch\n  use objects.trigger\n  use mechanisms.switch\n"
                                   "kind Gate\n  use mechanisms.gate\n"
                                   "kind Door\n  use mechanisms.door\n    moveTime 0.5\n"
                                   "order\n  objects.trigger\n  mechanisms.switch\n  mechanisms.gate\n  mechanisms.door\n  flow\n";

static Switch numbered(SwitchMode mode, u32 number) {
    Switch s;
    s.mode = mode;
    s.number = number;
    return s;
}

// The rows of docs/index.md "A door behind two levers and a plate"
static void puzzleRows(Level& level) {
    level.row("objects.trigger.enter", "", "mechanisms.switch.enter");
    level.row("objects.trigger.exit", "", "mechanisms.switch.leave");
    level.row("mechanisms.switch.on", "cellar", "mechanisms.gate.set", "cellar_gate");
    level.row("mechanisms.switch.off", "cellar", "mechanisms.gate.clear", "cellar_gate");
    level.row("mechanisms.gate.opened", "cellar_gate", "mechanisms.door.open", "cellar_door");
    level.row("mechanisms.gate.closed", "cellar_gate", "mechanisms.door.close", "cellar_door");
}

static void placePuzzle(Level& level) {
    level.place("Switch", 0, "mechanisms.switch", numbered(SwitchMode::Lever, 1), "cellar");
    level.place("Switch", 1, "mechanisms.switch", numbered(SwitchMode::Lever, 2), "cellar");
    level.place("Switch", 2, "mechanisms.switch", numbered(SwitchMode::Plate, 3), "cellar");
    level.place("Switch", 3, "mechanisms.switch", numbered(SwitchMode::Lever, 1), "elsewhere");
    for (u32 slot = 0; slot < 4; ++slot) level.parts.edit<Zone>("Switch", slot, "objects.trigger")->center = {static_cast<f32>(slot) * 10.0f, 0, 0};
    Gate g;
    g.inputs = 3;
    level.place("Gate", 0, "mechanisms.gate", g, "cellar_gate");
    level.place("Door", 0, "mechanisms.door", Door{}, "cellar_door");
    level.place("Door", 1, "mechanisms.door", Door{}, "other_door");
}

static void chain() {
    Level level(kPuzzle);
    puzzleRows(level);
    // One row more hangs on the end of the longest chain: the zone, the plate, the gate, the door, and this
    level.row("mechanisms.door.opening", "cellar_door", "mechanisms.switch.lock", "cellar");
    level.rows();
    placePuzzle(level);
    const u32 half = mealkit::Ticks::seconds(0.5f).value;

    level.begin();
    CHECK(level.act("Switch", 0, "mechanisms.switch", "use") && level.act("Switch", 3, "mechanisms.switch", "use"));
    level.end();
    CHECK(level.gate(0).set == 1 && level.count("mechanisms.gate", "progress") == 1 && level.parts.value("Gate", 0, "progress", -1.0f) == 1.0f / 3.0f);
    CHECK(level.parts.value("Switch", 0, "on", -1.0f) == 1.0f && level.parts.value("Switch", 1, "on", -1.0f) == 0.0f);
    level.begin();
    CHECK(level.act("Switch", 1, "mechanisms.switch", "use"));
    level.end();
    CHECK(level.gate(0).set == 3 && level.door(0).state == DoorState::Closed);

    // Two walk onto the plate: everything happens in that tick, down to the last row
    level.slots = {4, 9};
    level.points = {Vec3{20, 0, 0}, Vec3{20.5f, 0, 0}};
    level.run(1);
    CHECK(level.lever(2).occupants == 2 && level.count("mechanisms.switch", "on", 2) == 1 && level.gate(0).open);
    CHECK(level.door(0).state == DoorState::Opening && level.door(1).state == DoorState::Closed && level.lever(0).locked && !level.lever(3).locked);
    level.run(half - 1);
    CHECK(level.count("mechanisms.door", "opened") == 0);
    level.run(1);
    CHECK(level.count("mechanisms.door", "opened", 0) == 1 && level.parts.value("Door", 0, "openRatio", -1.0f) == 1.0f);
    CHECK(level.parts.value("Door", 1, "openRatio", -1.0f) == 0.0f);

    // One walks off. The other disappears (dies, leaves the game): the zone says exit, so the plate comes up and the door shuts
    level.points[0] = {50, 0, 0};
    level.run(1);
    CHECK(level.lever(2).occupants == 1 && level.lever(2).on && level.door(0).state == DoorState::Open);
    level.slots = {4};
    level.points = {Vec3{50, 0, 0}};
    level.run(1);
    CHECK(level.lever(2).occupants == 0 && !level.lever(2).on && level.count("mechanisms.gate", "closed") == 1 && level.door(0).state == DoorState::Closing);
}

// What happens together in a tick leaves the gate as the switches are, and the door as the gate is
static void together() {
    Level level(kPuzzle);
    puzzleRows(level);
    level.rows();
    placePuzzle(level);
    level.parts.edit<Gate>("Gate", 0, "mechanisms.gate")->needs = 1;
    level.begin();
    CHECK(level.act("Switch", 0, "mechanisms.switch", "use"));
    level.end();
    CHECK(level.lever(0).on && level.gate(0).set == 1 && level.door(0).state == DoorState::Opening);
    // Two players pull the lever that is on
    level.begin();
    CHECK(level.act("Switch", 0, "mechanisms.switch", "use") && !level.act("Switch", 0, "mechanisms.switch", "use"));
    level.end();
    CHECK(!level.lever(0).on && level.gate(0).set == 0 && level.door(0).state == DoorState::Closing);
    // One lever goes off while the other goes on: the gate stays open
    level.begin();
    level.act("Switch", 1, "mechanisms.switch", "use");
    level.end();
    level.begin();
    level.act("Switch", 1, "mechanisms.switch", "use"), level.act("Switch", 0, "mechanisms.switch", "use");
    level.end();
    CHECK(level.gate(0).set == 1 && level.gate(0).open && level.count("mechanisms.gate", "closed") == 0 && level.door(0).state == DoorState::Opening);
    // One steps off the plate while another steps on: it stays down
    level.slots = {1, 2};
    level.points = {Vec3{20, 0, 0}, Vec3{50, 0, 0}};
    level.run(1);
    CHECK(level.lever(2).on && level.gate(0).set == 5);
    level.points = {Vec3{50, 0, 0}, Vec3{20, 0, 0}};
    level.run(1);
    CHECK(level.lever(2).on && level.lever(2).occupants == 1 && level.count("mechanisms.switch", "off") == 0 && level.gate(0).set == 5);
}

// Levers that start on reach the gate in the first tick, without anyone touching them
static void startsOn() {
    Level level(kPuzzle);
    puzzleRows(level);
    level.rows();
    placePuzzle(level);
    level.parts.edit<Switch>("Switch", 0, "mechanisms.switch")->on = true;
    level.run(1);
    CHECK(level.gate(0).set == 1);
}

// Buttons in the right order; a wrong one starts over and puts the switches back
static void sequence() {
    Level level(kPuzzle);
    level.row("mechanisms.switch.on", "piano", "mechanisms.gate.set", "piano_gate");
    level.row("mechanisms.switch.off", "piano", "mechanisms.gate.clear", "piano_gate");
    level.row("mechanisms.gate.wrong", "piano_gate", "mechanisms.switch.off", "piano");
    level.rows();
    for (u32 i = 0; i < 3; ++i) level.place("Switch", i, "mechanisms.switch", numbered(SwitchMode::Once, i + 1), "piano");
    Gate g;
    g.inputs = 3;
    g.inOrder = true;
    level.place("Gate", 0, "mechanisms.gate", g, "piano_gate");
    const auto press = [&](u32 slot) {
        level.begin();
        level.act("Switch", slot, "mechanisms.switch", "use");
        level.end();
    };
    press(0);
    CHECK(level.gate(0).set == 1 && level.lever(0).on);
    press(2);
    CHECK(level.gate(0).set == 0 && level.count("mechanisms.gate", "wrong") == 1 && !level.lever(0).on && !level.lever(2).on);
    press(0), press(1);
    CHECK(level.gate(0).set == 3 && !level.gate(0).open);
    press(2);
    CHECK(level.gate(0).open && level.count("mechanisms.gate", "opened") == 1 && level.lever(0).on && level.lever(1).on && level.lever(2).on);
}

static const char* const kKeyRows = "objects.trigger\n  mechanisms.keys\n  mechanisms.door\n  flow\n";

// The rows of docs/index.md "Keys": they are the same for a ring per player and for the team's
static void keyRows(Level& level) {
    level.row("objects.trigger.enter", "", "mechanisms.door.open");
    level.row("mechanisms.door.locked", "", "mechanisms.keys.use").target = sys::FlowTarget::Inside;
    level.row("mechanisms.keys.used", "", "mechanisms.door.useKey", "door");
    level.rows();
}

static void placeDoors(Level& level) {
    for (u32 slot = 0; slot < 4; ++slot) { // two take key 2, one key 5, one none
        Door d;
        d.locked = true;
        d.key = slot < 2 ? 2 : slot == 2 ? 5 : 0;
        level.place("Door", slot, "mechanisms.door", d, "door");
        level.parts.edit<Zone>("Door", slot, "objects.trigger")->center = {static_cast<f32>(slot) * 10.0f, 0, 0};
    }
}

static void keysPerPlayer() {
    Level level((std::string("@format compose 1\nkind Door\n  use objects.trigger\n  use mechanisms.door\nkind Pawn\n  use mechanisms.keys\norder\n  ") + kKeyRows).c_str());
    keyRows(level);
    placeDoors(level);
    level.runner.place(level.parts, "Pawn", 0, 0);
    level.runner.place(level.parts, "Pawn", 1, 0);
    level.begin();
    CHECK(level.act("Pawn", 1, "mechanisms.keys", "give", 2) && has(level.keys("Pawn", 1), 2) && !has(level.keys("Pawn", 0), 2));
    level.end();

    // Player 0 has no key: the door stays shut and says which it wants
    level.slots = {0, 1};
    level.points = {Vec3{0, 0, 0}, Vec3{99, 0, 0}};
    level.run(1);
    CHECK(level.count("mechanisms.door", "locked", 0) == 1 && level.count("mechanisms.keys", "missing", 0) == 1 && level.count("mechanisms.keys", "used") == 0);
    for (const auto& f : level.runner.events())
        if (std::strcmp(f.system->name, "mechanisms.door") == 0) CHECK(f.event.value == 2.0f);
    CHECK(level.door(0).locked && level.door(0).state == DoorState::Closed);

    // Player 1 has it: that door opens in the same tick, and the other door with the same key doesn't
    level.points = {Vec3{99, 0, 0}, Vec3{10, 0, 0}};
    level.run(1);
    CHECK(level.count("mechanisms.keys", "used", 1) == 1 && level.count("mechanisms.door", "unlocked", 1) == 1 && level.count("mechanisms.door", "opening", 1) == 1);
    CHECK(!level.door(1).locked && level.door(1).state == DoorState::Opening && level.door(0).locked && level.door(0).state == DoorState::Closed);
    CHECK(has(level.keys("Pawn", 1), 2)); // a key isn't used up

    // The wrong key, and a door no key opens
    level.points[1] = {20, 0, 0};
    level.run(1);
    CHECK(level.door(2).locked && level.count("mechanisms.keys", "missing", 1) == 1);
    level.points[1] = {30, 0, 0};
    level.run(1);
    CHECK(level.door(3).locked && level.count("mechanisms.door", "locked", 3) == 1 && level.count("mechanisms.keys", "missing") == 0);

    // Pressed by game code while they stand there: the same rows
    level.begin();
    CHECK(level.act("Pawn", 1, "mechanisms.keys", "give", 5));
    level.end();
    level.points[1] = {20, 0, 0};
    level.parts.edit<Zone>("Door", 2, "objects.trigger")->inside = 2; // already inside: entering isn't what opens it
    level.begin();
    CHECK(level.act("Door", 2, "mechanisms.door", "toggle"));
    level.end();
    CHECK(level.count("objects.trigger", "enter") == 0 && level.door(2).state == DoorState::Opening);
}

static void keysOfTheTeam() {
    Level level((std::string("@format compose 1\nkind Match\n  use mechanisms.keys\nkind Door\n  use objects.trigger\n  use mechanisms.door\norder\n  ") + kKeyRows).c_str());
    keyRows(level);
    placeDoors(level);
    level.slots = {0};
    level.points = {Vec3{0, 0, 0}};
    level.run(1);
    CHECK(level.door(0).locked && level.count("mechanisms.keys", "missing") == 1);
    level.points[0] = {99, 0, 0};
    level.begin();
    CHECK(level.runner.actMatch(level.parts, "mechanisms.keys", "give", 2, level.tick) && has(level.keys(sys::kMatchKind, 0), 2));
    level.end();
    level.points[0] = {0, 0, 0};
    level.run(1);
    CHECK(level.door(0).state == DoorState::Opening && level.door(1).locked && level.count("mechanisms.keys", "used") == 1);
}

// An automatic door: opens for who comes near and stays open while someone is there
static void automatic() {
    Level level("@format compose 1\nkind Door\n  use objects.trigger\n  use mechanisms.door\n    moveTime 0.1\n    whenBlocked Wait\norder\n  objects.trigger\n  mechanisms.door\n  flow\n");
    level.row("objects.trigger.enter", "", "mechanisms.door.open");
    level.row("objects.trigger.enter", "", "mechanisms.door.enter");
    level.row("objects.trigger.exit", "", "mechanisms.door.leave");
    level.rows();
    Door d;
    d.autoClose = mealkit::Ticks::seconds(1.0f);
    level.place("Door", 0, "mechanisms.door", d);
    level.slots = {0};
    level.points = {Vec3{}};
    level.run(mealkit::Ticks::seconds(5.0f).value);
    CHECK(level.door(0).state == DoorState::Open && level.door(0).occupants == 1);
    level.slots.clear();
    level.points.clear();
    level.run(1);
    CHECK(level.door(0).occupants == 0);
    level.run(d.autoClose.value - 1);
    CHECK(level.door(0).state == DoorState::Open);
    level.run(1);
    CHECK(level.door(0).state == DoorState::Closing);
}

static void actions() {
    Level level("@format compose 1\nkind Switch\n  use mechanisms.switch\nkind Gate\n  use mechanisms.gate\nkind Door\n  use mechanisms.door\nkind Pawn\n  use mechanisms.keys\n"
                "order\n  mechanisms.switch\n  mechanisms.gate\n  mechanisms.door\n  mechanisms.keys\n");
    level.place("Switch", 0, "mechanisms.switch", numbered(SwitchMode::Lever, 7));
    level.place("Switch", 1, "mechanisms.switch", numbered(SwitchMode::Plate, 1));
    level.place("Switch", 2, "mechanisms.switch", numbered(SwitchMode::Button, 1));
    level.place("Gate", 0, "mechanisms.gate", Gate{});
    level.place("Door", 0, "mechanisms.door", Door{});
    level.place("Pawn", 0, "mechanisms.keys", Keys{});
    level.begin();
    const auto lever = [&](u32 slot, const char* action) { return level.act("Switch", slot, "mechanisms.switch", action); };
    CHECK(lever(0, "on") && !lever(0, "on") && level.runner.events().size() == 1 && level.runner.events()[0].event.value == 7.0f);
    CHECK(lever(0, "off") && lever(0, "lock") && !lever(0, "lock") && lever(0, "use") && level.count("mechanisms.switch", "denied") == 1);
    CHECK(level.runner.events().back().event.value == 1.0f && lever(0, "unlock") && !lever(0, "unlock"));
    CHECK(lever(1, "enter") && lever(1, "enter") && lever(1, "leave") && lever(1, "leave") && !lever(1, "leave") && !lever(1, "use") && !lever(0, "enter"));
    CHECK(lever(2, "use") && lever(2, "use") && level.count("mechanisms.switch", "on", 2) == 1);

    const f32 inf = std::numeric_limits<f32>::infinity(), nan = std::numeric_limits<f32>::quiet_NaN();
    const u64 gateBefore = hashOf(level.gate(0)), keysBefore = hashOf(level.keys("Pawn", 0));
    const size_t eventsBefore = level.runner.events().size();
    for (const f32 bad : {0.0f, -1.0f, 0.5f, 1.5f, 33.0f, 1e9f, 1e30f, inf, -inf, nan}) {
        for (const char* action : {"set", "clear"}) CHECK(!level.act("Gate", 0, "mechanisms.gate", action, bad));
        for (const char* action : {"give", "take", "use"}) CHECK(!level.act("Pawn", 0, "mechanisms.keys", action, bad));
        CHECK(!level.act("Door", 0, "mechanisms.door", "useKey", bad));
    }
    CHECK(gateBefore == hashOf(level.gate(0)) && keysBefore == hashOf(level.keys("Pawn", 0)) && level.runner.events().size() == eventsBefore);
    CHECK(!level.act("Gate", 0, "mechanisms.gate", "set", 3) && !level.act("Gate", 0, "mechanisms.gate", "reset")); // it has two inputs

    CHECK(level.act("Gate", 0, "mechanisms.gate", "set", 1) && level.act("Gate", 0, "mechanisms.gate", "set", 2) && level.act("Gate", 0, "mechanisms.gate", "reset"));
    std::string said;
    for (size_t i = eventsBefore; i < level.runner.events().size(); ++i) {
        const auto& f = level.runner.events()[i];
        said += std::string(f.system->events[f.event.event]) + " " + std::to_string(static_cast<int>(f.event.value)) + ", ";
    }
    CHECK(said == "progress 1, progress 2, opened 1, progress 0, closed 1, ");

    const auto door = [&](const char* action) { return level.act("Door", 0, "mechanisms.door", action); };
    CHECK(door("lock") && !door("lock") && door("open") && level.count("mechanisms.door", "locked") == 1 && level.runner.events().back().event.value == 0.0f);
    CHECK(door("unlock") && !door("unlock") && level.count("mechanisms.door", "unlocked") == 1 && door("toggle") && !door("open"));
    CHECK(door("enter") && door("close") && level.door(0).closeLater && !door("close") && door("open") && !level.door(0).closeLater);
    CHECK(door("leave") && !door("leave") && door("close") && level.count("mechanisms.door", "closing") == 1);
    CHECK(level.act("Pawn", 0, "mechanisms.keys", "give", 32) && !level.act("Pawn", 0, "mechanisms.keys", "give", 32) && level.runner.events().back().event.value == 32.0f);
    CHECK(level.act("Pawn", 0, "mechanisms.keys", "take", 32) && !level.act("Pawn", 0, "mechanisms.keys", "take", 32));
}

// The composition and the rows as docs/index.md prints them, all in one game
static void documented(const std::string& moduleFolder) {
    std::ifstream page(moduleFolder + "/docs/index.md");
    CHECK(page.good());
    std::string line, block, composition, rows;
    bool inside = false;
    while (std::getline(page, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("```", 0) != 0) {
            if (inside) block += line + "\n";
            continue;
        }
        if (inside && block.rfind("kind ", 0) == 0) composition = "@format compose 1\n" + block;
        if (inside && block.rfind("row ", 0) == 0) rows += "\n" + block;
        inside = !inside;
        block.clear();
    }
    Level level(composition.c_str());

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mealkit_mechanisms_tests";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "flow.table", std::ios::binary) << "@format table 1\n" << rows;
    mealkit::data::TableText read;
    std::string warnings;
    CHECK(mealkit::data::readTableText((dir / "flow.table").string(), read, &warnings));
    fs::remove_all(dir);
    level.flow.ids = read.ids;
    level.flow.rows.resize(read.ids.size());
    for (size_t i = 0; i < read.ids.size(); ++i)
        mealkit::reflect::fromText(mealkit::reflect::typeOf<sys::FlowRow>(), &level.flow.rows[i], read.rows[i], &warnings);
    if (!warnings.empty()) std::printf("docs/index.md: %s\n", warnings.c_str());
    CHECK(warnings.empty() && level.flow.size() == 13);
    level.rows();

    placePuzzle(level); // the zones of its switches are at x = 0, 10, 20 and 30
    Door vault;
    vault.locked = true;
    vault.key = 2;
    level.place("Door", 2, "mechanisms.door", vault, "door");
    level.parts.edit<Zone>("Door", 0, "objects.trigger")->center = {-10, 0, 0};
    level.parts.edit<Zone>("Door", 1, "objects.trigger")->center = {-20, 0, 0};
    level.parts.edit<Zone>("Door", 2, "objects.trigger")->center = {-30, 0, 0};
    level.runner.tag("Switch", 3, "red_key");
    level.runner.place(level.parts, "Pawn", 0, 0);
    level.slots = {0};
    level.points = {Vec3{-30, 0, 0}};
    level.run(1);
    CHECK(level.door(2).locked && level.count("mechanisms.keys", "missing") == 1);
    level.points[0] = {30, 0, 0}; // the key
    level.run(1);
    CHECK(has(level.keys("Pawn", 0), 2));
    level.points[0] = {-30, 0, 0};
    level.run(1);
    CHECK(level.door(2).state == DoorState::Opening && level.door(2).occupants == 1);
    level.begin();
    level.act("Switch", 0, "mechanisms.switch", "use"), level.act("Switch", 1, "mechanisms.switch", "use");
    level.points[0] = {20, 0, 0};
    level.end();
    CHECK(level.door(0).state == DoorState::Opening && level.door(1).state == DoorState::Closed && level.door(2).occupants == 0);
}

// The same calls give the same state on every machine, and a copy of the state (a late joiner, a rewind) goes on the same way
static void replays() {
    const auto play = [](Level& level, u32 from, u32 to) {
        for (u32 i = from; i < to; ++i) {
            level.begin();
            if (i % 7 == 0) level.act("Switch", 0, "mechanisms.switch", "use");
            if (i % 11 == 0) level.act("Switch", 1, "mechanisms.switch", "use");
            level.slots = {3};
            level.points = {Vec3{i % 40 < 25 ? 20.0f : 50.0f, 0, 0}};
            level.end();
        }
    };
    const auto fresh = [](Level& level) {
        puzzleRows(level);
        level.rows();
        placePuzzle(level);
    };
    Level a(kPuzzle), b(kPuzzle), late(kPuzzle);
    fresh(a), fresh(b), fresh(late);
    const auto hash = [](const Level& level) {
        mealkit::Hasher h;
        const mealkit::reflect::ContainerOps& ops = sys::ComponentStore::reflectOps();
        for (u32 slot = 0; slot < ops.capacity(&level.parts); ++slot)
            if (ops.live(&level.parts, slot)) mealkit::reflect::hashValue(*ops.element(&level.parts, slot), ops.item(&level.parts, slot), h);
        return h.value;
    };
    const u64 start = hash(a);
    play(a, 0, 150);
    play(b, 0, 150);
    CHECK(hash(a) == hash(b) && hash(a) != start);
    late.parts = a.parts;
    late.tick = a.tick;
    play(a, 150, 400);
    play(late, 150, 400);
    CHECK(hash(a) == hash(late) && hash(a) != hash(b));
}

// ---------------------------------------------------------------- Screen

struct Texts {
    std::map<std::string, std::string, std::less<>> lines;
    bool has(std::string_view k) const { return lines.find(k) != lines.end(); }
    const std::string& get(std::string_view k) const { return lines.find(k)->second; }
    std::string format(std::string_view k, std::initializer_list<std::pair<std::string_view, std::string>> args) const {
        std::string text = get(k);
        for (const auto& [name, value] : args) {
            const std::string hole = "{" + std::string(name) + "}";
            if (const size_t at = text.find(hole); at != std::string::npos) text.replace(at, hole.size(), value);
        }
        return text;
    }
};

static Texts readTexts(const std::string& path) {
    Texts texts;
    std::vector<mealkit::loc::StringEntry> entries;
    std::string errors;
    CHECK(mealkit::loc::readStringsFile(path, entries, &errors) && errors.empty());
    for (const auto& e : entries) CHECK(texts.lines.emplace(e.key, e.value).second);
    return texts;
}

static void prompts(const std::string& moduleFolder) {
    Texts en = readTexts(moduleFolder + "/assets/strings/en.txt");
    const Texts ko = readTexts(moduleFolder + "/assets/strings/ko.txt");
    CHECK(en.lines.size() == 9 && ko.lines.size() == en.lines.size());
    for (const auto& [key, text] : en.lines) CHECK(ko.has(key));

    PromptVm vm;
    const auto shows = [&](const Prompt& p, const char* text, bool usable) {
        fill(vm, p, "E", en);
        return vm.open && vm.text == text && vm.usable == usable && vm.button == (usable ? "E" : "");
    };
    const auto nothing = [&](const Prompt& p) {
        fill(vm, p, "E", en);
        return !vm.open && !vm.usable && vm.text.empty();
    };
    Switch s;
    CHECK(shows(promptFor(s), "Use", true));
    s.locked = true;
    CHECK(shows(promptFor(s), "Locked", false));
    s.mode = SwitchMode::Once, s.on = true;
    CHECK(nothing(promptFor(s)));
    s = {};
    s.mode = SwitchMode::Plate, s.needs = 3;
    enter(s);
    CHECK(shows(promptFor(s), "Needs 2 more on it", false));
    enter(s), enter(s);
    CHECK(s.on && nothing(promptFor(s)));

    Gate g;
    g.inputs = 3;
    set(g, 1);
    CHECK(shows(promptFor(g), "Needs 2 more", false));
    g.inOrder = true;
    CHECK(shows(promptFor(g), "Locked", false));
    g.open = true;
    CHECK(nothing(promptFor(g)));

    Door d;
    Keys ring;
    DoorTuning t;
    CHECK(shows(promptFor(d), "Open", true));
    d.locked = true;
    CHECK(shows(promptFor(d, &ring), "Locked", false));
    d.key = 2;
    CHECK(shows(promptFor(d), "Needs key 2", false) && shows(promptFor(d, &ring), "Needs key 2", false));
    en.lines["mechanisms.key_2"] = "the red key";
    CHECK(shows(promptFor(d, &ring), "Needs the red key", false));
    give(ring, 2);
    CHECK(shows(promptFor(d, &ring), "Unlock", true));
    unlock(d);
    open(d, t, 1);
    CHECK(shows(promptFor(d, &ring), "Close", true));

    fill(vm, {Say::NeedsKey, 5}, "E", ko);
    CHECK(vm.text == "5번 열쇠 필요");
}

int main() {
    levers();
    buttons();
    plates();
    gates();
    doors();
    autoClose();
    blocked();
    locks();
    numbers();
    chain();
    together();
    startsOn();
    sequence();
    keysPerPlayer();
    keysOfTheTeam();
    automatic();
    actions();
    documented(MECHANISMS_MODULE_DIR);
    replays();
    prompts(MECHANISMS_MODULE_DIR);
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("mechanisms tests passed\n");
    return 0;
}
