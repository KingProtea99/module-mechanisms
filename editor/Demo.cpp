// A cellar seen from above: two levers and a plate for a gate that opens the hall door, and a vault that wants a key.
#include "mechanisms/sim/Mechanisms.h"
#include "mechanisms/view/MechanismsView.h"

#include "mealkit/editor/ModuleDemo.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace {

using mealkit::f32;
using mealkit::u32;
using namespace mechanisms;

constexpr f32 kWide = 24.0f, kDeep = 11.0f;       // meters
constexpr f32 kDoorTop = 4.0f, kDoorWide = 3.0f;  // both doorways, along z
constexpr f32 kWall = 0.3f, kBody = 0.45f;        // half a wall, the player
constexpr f32 kHallX = 9.0f, kVaultX = 17.0f;
constexpr u32 kVaultKey = 2;

struct Spot {
    f32 x, z;
};
constexpr Spot kLevers[2] = {{3.0f, 2.2f}, {3.0f, 8.8f}}, kPlate{6.6f, 5.5f}, kKey{13.0f, 9.2f}, kChest{21.0f, 5.5f};

struct Cellar {
    Switch switches[3]; // two levers and the plate, numbered 1 to 3
    Gate gate;
    Door hall, vault;
    Keys ring;
    Spot player{1.5f, 5.5f};
    bool onPlate = false, inHall = false, inVault = false, chest = false;
};

// The module's English lines: the demo runs without a project's strings
struct DemoTexts {
    static std::string get(std::string_view key) {
        static constexpr std::pair<std::string_view, const char*> kLines[] = {
            {"mechanisms.use", "Use"}, {"mechanisms.open", "Open"}, {"mechanisms.close", "Close"}, {"mechanisms.unlock", "Unlock"}, {"mechanisms.locked", "Locked"},
            {"mechanisms.key_2", "the gold key"}, {"mechanisms.needs_key", "Needs {key}"}, {"mechanisms.needs_more", "Needs {count} more"}, {"mechanisms.needs_people", "Step on it"}};
        for (const auto& [name, text] : kLines)
            if (name == key) return text;
        return {};
    }
    static bool has(std::string_view key) { return !get(key).empty(); }
    static std::string format(std::string_view key, std::initializer_list<std::pair<std::string_view, std::string>> args) {
        std::string text = get(key);
        for (const auto& [name, value] : args) {
            const std::string hole = "{" + std::string(name) + "}";
            if (const size_t at = text.find(hole); at != std::string::npos) text.replace(at, hole.size(), value);
        }
        return text;
    }
};

f32 apart(Spot a, Spot b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }
bool inDoorway(Spot p, f32 wallX) { return std::fabs(p.x - wallX) < kWall + kBody && p.z > kDoorTop && p.z < kDoorTop + kDoorWide; }

// Walks toward `aim`; a wall lets through only where its door stands open
void walk(Spot& p, Spot aim, f32 most, const Cellar& c) {
    const f32 way = apart(p, aim);
    if (way < 0.05f) return;
    const f32 k = std::min(most, way) / way;
    Spot next{std::clamp(p.x + (aim.x - p.x) * k, kBody, kWide - kBody), std::clamp(p.z + (aim.z - p.z) * k, kBody, kDeep - kBody)};
    for (const auto& [x, door] : {std::pair<f32, const Door*>{kHallX, &c.hall}, {kVaultX, &c.vault}}) {
        if (std::fabs(next.x - x) >= kWall + kBody) continue;
        const bool was = inDoorway(p, x);
        if (was || (openRatio(*door) > 0.8f && next.z > kDoorTop + kBody && next.z < kDoorTop + kDoorWide - kBody)) next.z = std::clamp(next.z, kDoorTop + kBody, kDoorTop + kDoorWide - kBody);
        else next.x = p.x < x ? x - kWall - kBody : x + kWall + kBody;
    }
    p = next;
}

} // namespace

MEALKIT_MODULE_DEMO(mechanisms_demo, "mechanisms", "Two levers, a plate and a key between you and the treasure") {
    static mealkit::editor::ModuleDemo demo = mealkit::editor::ModuleDemo::atGameRate();
    static Cellar cellar;
    static DoorTuning tuning;
    static Spot aim;
    static f32 moveSeconds = 0.8f, closeSeconds = 2.0f;
    static bool shutsAgain = false, leversLocked = false;
    Cellar& c = cellar;

    const auto tellDoor = [&](const char* name, DoorEvent e) {
        static const char* const kWords[] = {"", "opening", "open", "closing", "closed", "locked"};
        if (e != DoorEvent::None) demo.event("%s: %s", name, kWords[static_cast<u32>(e)]);
    };
    const auto tellGate = [&](const GateChange& change) {
        if (change.progress) demo.event("gate: %u of %u", inputsOn(c.gate), inputsNeeded(c.gate));
        if (change.opened) {
            demo.event("gate: opened");
            tellDoor("hall door", open(c.hall, tuning, demo.tick()));
        }
        if (change.closed) {
            demo.event("gate: closed");
            if (shutsAgain) tellDoor("hall door", close(c.hall, tuning, demo.tick()));
        }
    };
    const auto tellSwitch = [&](const Switch& s, SwitchEvent e) {
        static const char* const kNames[] = {"lever 1", "lever 2", "plate 3"};
        if (e == SwitchEvent::None) return;
        demo.event("%s: %s", kNames[s.number - 1], e == SwitchEvent::On ? "on" : e == SwitchEvent::Off ? "off" : "locked");
        if (e == SwitchEvent::On) tellGate(set(c.gate, s.number));
        if (e == SwitchEvent::Off) tellGate(clear(c.gate, s.number));
    };

    const u32 steps = demo.begin(window, "Switches, gates, doors and keys. None of them knows the others: each says what happened to it, and the game or a row of the flow table passes it on.");
    if (demo.restarted()) {
        const u32 needs = c.gate.needs;
        c = {};
        for (u32 i = 0; i < 3; ++i) c.switches[i].number = i + 1;
        c.switches[2].mode = SwitchMode::Plate;
        c.gate.inputs = 3;
        c.gate.needs = needs;
        c.vault.locked = true;
        c.vault.key = kVaultKey;
        aim = c.player;
    }
    tuning.moveTime = mealkit::Ticks::seconds(moveSeconds);
    c.vault.autoClose = mealkit::Ticks::seconds(closeSeconds);
    c.switches[0].locked = c.switches[1].locked = leversLocked;

    for (u32 i = 0; i < steps; ++i) {
        const u32 tick = demo.nextTick();
        walk(c.player, aim, 7.0f * mealkit::Ticks{1}.toSeconds(), c);
        const bool onPlate = std::fabs(c.player.x - kPlate.x) < 1.0f && std::fabs(c.player.z - kPlate.z) < 1.0f;
        if (onPlate != c.onPlate) tellSwitch(c.switches[2], onPlate ? enter(c.switches[2]) : leave(c.switches[2]));
        c.onPlate = onPlate;
        const auto way = [&](Door& door, f32 x, bool& in) {
            const bool now = inDoorway(c.player, x);
            if (now != in) now ? enter(door, tick) : leave(door, tick);
            in = now;
        };
        way(c.hall, kHallX, c.inHall);
        way(c.vault, kVaultX, c.inVault);
        for (Switch& s : c.switches) tellSwitch(s, step(s, tick));
        tellDoor("hall door", step(c.hall, tuning, tick));
        tellDoor("vault door", step(c.vault, tuning, tick));
        if (apart(c.player, kKey) < 0.9f && give(c.ring, kVaultKey)) demo.event("took key %u", kVaultKey);
        if (!c.chest && apart(c.player, kChest) < 1.2f) {
            c.chest = true;
            demo.event("the treasure!");
        }
    }

    // ---- What the player stands at, and what a click does to it
    Prompt prompt;
    u32 lever = 2;
    bool atVault = false;
    for (u32 i = 0; i < 2; ++i)
        if (apart(c.player, kLevers[i]) < 1.8f) lever = i, prompt = promptFor(c.switches[i]);
    if (lever == 2 && std::fabs(c.player.x - kVaultX) < 2.2f && std::fabs(c.player.z - kDoorTop - kDoorWide / 2) < 2.2f) {
        atVault = true;
        prompt = promptFor(c.vault, &c.ring);
    } else if (lever == 2 && kHallX - c.player.x > 0.0f && kHallX - c.player.x < 1.4f && std::fabs(c.player.z - kDoorTop - kDoorWide / 2) < 2.2f) {
        prompt = promptFor(c.gate);
    }

    demo.beginMain();
    const f32 px = ImGui::GetContentRegionAvail().x / kWide;
    const auto view = demo.canvas("##cellar", 0.0f, kDeep * px);
    if (view.hovered) aim = {view.mouse.x / px, view.mouse.y / px};
    if (view.clicked && lever < 2) tellSwitch(c.switches[lever], use(c.switches[lever], demo.tick()));
    if (view.clicked && atVault) {
        const DoorEvent e = toggle(c.vault, tuning, demo.tick());
        tellDoor("vault door", e);
        if (e == DoorEvent::Locked && has(c.ring, c.vault.key)) { // the one line of a game with a key ring per player
            unlock(c.vault);
            demo.event("vault door: unlocked");
            tellDoor("vault door", open(c.vault, tuning, demo.tick()));
        }
    }

    const auto at = [&](f32 x, f32 z) { return view(x * px, z * px); };
    const auto box = [&](f32 x0, f32 z0, f32 x1, f32 z1, ImU32 color, f32 round = 0.0f) { view.draw->AddRectFilled(at(x0, z0), at(x1, z1), color, round); };
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text), dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 lit = IM_COL32(120, 200, 120, 255), gold = IM_COL32(232, 184, 84, 255), wood = IM_COL32(176, 130, 84, 255), iron = IM_COL32(110, 160, 230, 255);
    const auto words = [&](f32 x, f32 z, ImU32 color, const char* say) { // around a point
        const ImVec2 size = ImGui::CalcTextSize(say), p = at(x, z);
        view.draw->AddText(ImVec2(p.x - size.x * 0.5f, p.y - size.y * 0.5f), color, say);
    };

    // The plate, the levers, the key and the chest
    const f32 sunk = c.switches[2].on ? 0.12f : 0.0f;
    box(kPlate.x - 1.0f, kPlate.z - 1.0f, kPlate.x + 1.0f, kPlate.z + 1.0f, demo.solid(), 4.0f);
    box(kPlate.x - 0.85f + sunk, kPlate.z - 0.85f + sunk, kPlate.x + 0.85f - sunk, kPlate.z + 0.85f - sunk, c.switches[2].on ? lit : dim, 3.0f);
    words(kPlate.x, kPlate.z - 1.5f, text, "plate 3");
    for (u32 i = 0; i < 2; ++i) {
        const Spot p = kLevers[i];
        const bool on = c.switches[i].on;
        box(p.x - 0.7f, p.z - 0.25f, p.x + 0.7f, p.z + 0.25f, demo.solid(), 3.0f);
        const f32 tip = on ? 0.75f : -0.75f;
        view.draw->AddLine(at(p.x, p.z), at(p.x + tip, p.z - 0.55f), text, 3.0f);
        view.draw->AddCircleFilled(at(p.x + tip, p.z - 0.55f), px * 0.22f, on ? lit : IM_COL32(214, 92, 70, 255));
        words(p.x, p.z + 0.8f, text, i ? "lever 2" : "lever 1");
    }
    if (!has(c.ring, kVaultKey)) {
        view.draw->AddCircle(at(kKey.x - 0.4f, kKey.z), px * 0.24f, gold, 0, 3.0f);
        view.draw->AddLine(at(kKey.x - 0.15f, kKey.z), at(kKey.x + 0.6f, kKey.z), gold, 3.0f);
        view.draw->AddLine(at(kKey.x + 0.5f, kKey.z), at(kKey.x + 0.5f, kKey.z + 0.28f), gold, 3.0f);
        words(kKey.x, kKey.z + 0.9f, text, "key");
    }
    box(kChest.x - 0.7f, kChest.z - 0.5f, kChest.x + 0.7f, kChest.z + 0.5f, wood, 3.0f);
    box(kChest.x - 0.7f, kChest.z - 0.12f, kChest.x + 0.7f, kChest.z + 0.12f, c.chest ? gold : demo.solid());
    words(kChest.x, kChest.z + 1.0f, text, "treasure");

    // The walls with their doors: a panel slides into the wall as far as openRatio says
    for (const auto& [x, door, color] : {std::tuple<f32, const Door*, ImU32>{kHallX, &c.hall, iron}, {kVaultX, &c.vault, gold}}) {
        const f32 slid = kDoorWide * openRatio(*door);
        box(x - 0.16f, kDoorTop - slid, x + 0.16f, kDoorTop + kDoorWide - slid, color, 2.0f);
        box(x - kWall, 0.0f, x + kWall, kDoorTop, demo.solid());
        box(x - kWall, kDoorTop + kDoorWide, x + kWall, kDeep, demo.solid());
    }
    for (u32 i = 1; i <= 3; ++i) { // the gate's inputs as lamps on the wall
        const f32 z = 0.4f + static_cast<f32>(i) * 0.8f;
        view.draw->AddCircleFilled(at(kHallX, z), px * 0.24f, isSet(c.gate, i) ? lit : IM_COL32(40, 40, 44, 255));
        view.draw->AddCircle(at(kHallX, z), px * 0.24f, dim);
    }
    if (c.vault.locked) view.draw->AddCircleFilled(at(kVaultX, kDoorTop + kDoorWide / 2), px * 0.14f, IM_COL32(40, 40, 44, 255));
    view.draw->AddCircleFilled(at(c.player.x, c.player.z), px * kBody, text);
    if (has(c.ring, kVaultKey)) view.draw->AddCircleFilled(at(c.player.x, c.player.z), px * 0.18f, gold);

    static PromptVm vm; // what assets/ui/prompt.ui shows
    fill(vm, prompt, "Click", DemoTexts{});
    if (vm.open) {
        const std::string line = vm.usable ? vm.button + ": " + vm.text : vm.text;
        const ImVec2 size = ImGui::CalcTextSize(line.c_str());
        const ImVec2 p = at(std::clamp(c.player.x, 3.0f, kWide - 3.0f), c.player.z < 2.0f ? c.player.z + 1.3f : c.player.z - 1.3f);
        view.draw->AddRectFilled(ImVec2(p.x - size.x * 0.5f - 8.0f, p.y - size.y * 0.5f - 4.0f), ImVec2(p.x + size.x * 0.5f + 8.0f, p.y + size.y * 0.5f + 4.0f), IM_COL32(0, 0, 0, 215), 5.0f);
        view.draw->AddText(ImVec2(p.x - size.x * 0.5f, p.y - size.y * 0.5f), vm.usable ? IM_COL32_WHITE : gold, line.c_str());
    }
    demo.endCanvas(view);
    demo.endMain();

    demo.beginSide();
    demo.section("The gate");
    char said[48];
    std::snprintf(said, sizeof(said), "%u of %u, %s", inputsOn(c.gate), inputsNeeded(c.gate), c.gate.open ? "open" : "closed");
    demo.bar(progress(c.gate), said);
    int needs = static_cast<int>(inputsNeeded(c.gate));
    ImGui::PushItemWidth(-FLT_MIN);
    if (ImGui::SliderInt("##needs", &needs, 1, 3, "needs %d of 3")) {
        c.gate.needs = static_cast<u32>(needs);
        tellGate(mechanisms::detail::change(c.gate, c.gate.set)); // it may be enough now, or no longer
    }
    ImGui::PopItemWidth();
    mkkit::checkbox("The hall door shuts with it", &shutsAgain);
    mkkit::checkbox("Lock the levers", &leversLocked);
    demo.section("The doors");
    ImGui::PushItemWidth(-FLT_MIN);
    ImGui::SliderFloat("##move", &moveSeconds, 0.0f, 3.0f, "open in %.1f s");
    ImGui::SliderFloat("##close", &closeSeconds, 0.0f, 5.0f, closeSeconds > 0.0f ? "the vault shuts after %.1f s" : "the vault stays open");
    ImGui::PopItemWidth();
    int blocked = static_cast<int>(tuning.whenBlocked);
    demo.choice("Someone in the way: opens again", &blocked, static_cast<int>(WhenBlocked::Reopen));
    demo.choice("Someone in the way: waits", &blocked, static_cast<int>(WhenBlocked::Wait));
    tuning.whenBlocked = static_cast<WhenBlocked>(blocked);
    demo.endSide();

    demo.lookFor({{"Click at both levers, then step on the plate", "The third input opens the gate, and the gate opens the hall door in the same tick."},
                  {"Let the hall door shut with the gate, then step off the plate", "It shuts behind you: that puzzle needs a second player, or a gate that needs 2 of 3."},
                  {"Click at the vault without the key, then with it", "Locked says which key it takes. The lock stays open afterwards."},
                  {"Stop in the vault's doorway", "It never closes on you, and its wait starts when you leave."}});
    demo.events();
    demo.code("MEALKIT_FIELD(mechanisms::Switch, lever, {}, \"Lever\");             // in WorldState, one per thing in the level\n"
              "MEALKIT_FIELD(mechanisms::Gate, gate, {}, \"Gate\");\n"
              "MEALKIT_FIELD(mechanisms::Door, door, {}, \"Door\");\n"
              "\n"
              "if (mechanisms::use(state.lever, tick) == mechanisms::SwitchEvent::On && mechanisms::set(state.gate, state.lever.number).opened)\n"
              "    mechanisms::open(state.door, tuning.door, tick);\n"
              "mechanisms::step(state.lever, tick);                              // every tick\n"
              "mechanisms::step(state.door, tuning.door, tick);                  // then put the body where openRatio(state.door) says");
}
