// Registers the parts for module composition (docs/index.md "Designer surface"): mechanisms.switch, .gate, .door and .keys. They never
// see each other: rows of tables/flow.table carry what one reports to the next.
#include "mechanisms/sim/Mechanisms.h"

#include "mealkit/core/SystemRegistry.h"

namespace mechanisms {
namespace {

using mealkit::systems::Components;
using mealkit::systems::Context;
using mealkit::systems::kNoObject;

// ---- Switch. On and off carry the switch's number, so one row (amount 1) serves every switch of a gate

enum SwitchEventIndex : u32 { kSwitchOn, kSwitchOff, kSwitchDenied };
enum SwitchAction : u32 { kUse, kTurnOn, kTurnOff, kEnterSwitch, kLeaveSwitch, kLockSwitch, kUnlockSwitch };

void report(Context& c, const Switch& s, u32 slot, SwitchEvent e) {
    switch (e) {
    case SwitchEvent::On: c.emit(kSwitchOn, slot, kNoObject, static_cast<f32>(s.number)); break;
    case SwitchEvent::Off: c.emit(kSwitchOff, slot, kNoObject, static_cast<f32>(s.number)); break;
    case SwitchEvent::Denied: c.emit(kSwitchDenied, slot); break;
    case SwitchEvent::None: break;
    }
}

void stepSwitches(Context& c, Components<Switch> all) {
    all.forEach([&](Switch& s, u32 slot) { report(c, s, slot, step(s, c.tick)); });
}

// Amounts aren't used: a row that says enter means one more
bool actSwitch(Context& c, Switch& s, u32 slot, u32 action, f32) {
    SwitchEvent e = SwitchEvent::None;
    bool done = false; // something changed that isn't an event
    switch (action) {
    case kUse:
        e = use(s, c.tick);
        done = s.mode == SwitchMode::Button; // pressed again: its time starts over
        break;
    case kTurnOn:
        e = setOn(s, true, c.tick);
        done = s.mode == SwitchMode::Button;
        break;
    case kTurnOff: e = setOn(s, false, c.tick); break;
    case kEnterSwitch:
    case kLeaveSwitch: {
        const u32 before = s.occupants;
        e = action == kEnterSwitch ? enter(s) : leave(s);
        done = s.occupants != before;
        break;
    }
    case kLockSwitch:
        done = !s.locked;
        lock(s);
        break;
    case kUnlockSwitch:
        done = s.locked;
        e = unlock(s);
        break;
    default: return false;
    }
    report(c, s, slot, e);
    return done || e != SwitchEvent::None;
}

f32 switchOutput(const Switch& s, u32) { return s.on ? 1.0f : 0.0f; }

// ---- Gate

enum GateEventIndex : u32 { kGateOpened, kGateClosed, kGateProgress, kGateWrong };
enum GateAction : u32 { kSet, kClear, kResetGate };

bool actGate(Context& c, Gate& g, u32 slot, u32 action, f32 amount) {
    GateChange change;
    switch (action) {
    case kSet: change = set(g, numberFrom(amount, kMaxInputs)); break;
    case kClear: change = clear(g, numberFrom(amount, kMaxInputs)); break;
    case kResetGate: change = reset(g); break;
    default: return false;
    }
    if (change.wrong) c.emit(kGateWrong, slot);
    if (change.progress) c.emit(kGateProgress, slot, kNoObject, static_cast<f32>(inputsOn(g)));
    if (change.opened) c.emit(kGateOpened, slot);
    if (change.closed) c.emit(kGateClosed, slot);
    return static_cast<bool>(change);
}

f32 gateOutput(const Gate& g, u32) { return progress(g); }

// ---- Door

enum DoorEventIndex : u32 { kDoorOpening, kDoorOpened, kDoorClosing, kDoorClosed, kDoorLocked, kDoorUnlocked };
enum DoorAction : u32 { kOpen, kClose, kToggle, kUnlockDoor, kLockDoor, kEnterDoor, kLeaveDoor, kUseKey };

void report(Context& c, const Door& d, u32 slot, DoorEvent e) {
    switch (e) {
    case DoorEvent::Opening: c.emit(kDoorOpening, slot); break;
    case DoorEvent::Opened: c.emit(kDoorOpened, slot); break;
    case DoorEvent::Closing: c.emit(kDoorClosing, slot); break;
    case DoorEvent::Closed: c.emit(kDoorClosed, slot); break;
    case DoorEvent::Locked: c.emit(kDoorLocked, slot, kNoObject, static_cast<f32>(d.key)); break; // the key it asks for
    case DoorEvent::None: break;
    }
}

void stepDoors(Context& c, Components<Door> all) {
    all.forEach([&](Door& d, u32 slot) { report(c, d, slot, step(d, c.tuningAs<DoorTuning>(), c.tick)); });
}

bool actDoor(Context& c, Door& d, u32 slot, u32 action, f32 amount) {
    const DoorTuning& t = c.tuningAs<DoorTuning>();
    DoorEvent e = DoorEvent::None;
    switch (action) {
    case kOpen:
    case kClose:
    case kToggle: {
        const bool later = d.closeLater;
        e = action == kOpen ? open(d, t, c.tick) : action == kClose ? close(d, t, c.tick) : toggle(d, t, c.tick);
        report(c, d, slot, e);
        return e != DoorEvent::None || d.closeLater != later;
    }
    case kUnlockDoor:
        if (!unlock(d)) return false;
        c.emit(kDoorUnlocked, slot);
        return true;
    case kLockDoor: return lock(d);
    case kEnterDoor: enter(d, c.tick); return true;
    case kLeaveDoor:
        if (!d.occupants) return false;
        leave(d, c.tick);
        return true;
    case kUseKey:
        if (!useKey(d, numberFrom(amount, kMaxKeys), c.tick)) return false;
        c.emit(kDoorUnlocked, slot);
        report(c, d, slot, open(d, t, c.tick));
        return true;
    default: return false;
    }
}

f32 doorOutput(const Door& d, u32) { return openRatio(d); }

// ---- Keys. Every event carries the key's number

enum KeysEventIndex : u32 { kGiven, kTaken, kUsed, kMissing };
enum KeysAction : u32 { kGive, kTake, kUseKeys };

bool actKeys(Context& c, Keys& k, u32 slot, u32 action, f32 amount) {
    const u32 key = numberFrom(amount, kMaxKeys);
    if (!key) return false;
    const auto tell = [&](u32 event) { c.emit(event, slot, kNoObject, static_cast<f32>(key)); };
    switch (action) {
    case kGive:
        if (!give(k, key)) return false;
        tell(kGiven);
        return true;
    case kTake:
        if (!take(k, key)) return false;
        tell(kTaken);
        return true;
    case kUseKeys: tell(has(k, key) ? kUsed : kMissing); return true;
    default: return false;
    }
}

} // namespace

MEALKIT_SYSTEM(mechanismsSwitch, "mechanisms.switch") {
    system.component<Switch>();
    system.events = {"on", "off", "denied"};
    system.actions = {"use", "on", "off", "enter", "leave", "lock", "unlock"};
    system.outputs = {"on"};
    system.onStep<Switch, &stepSwitches>();
    system.onAct<Switch, &actSwitch>();
    system.onOutput<Switch, &switchOutput>();
}

MEALKIT_SYSTEM(mechanismsGate, "mechanisms.gate") {
    system.component<Gate>();
    system.events = {"opened", "closed", "progress", "wrong"};
    system.actions = {"set", "clear", "reset"};
    system.outputs = {"progress"};
    system.onAct<Gate, &actGate>();
    system.onOutput<Gate, &gateOutput>();
}

MEALKIT_SYSTEM(mechanismsDoor, "mechanisms.door") {
    system.component<Door>();
    system.tuningType<DoorTuning>();
    system.events = {"opening", "opened", "closing", "closed", "locked", "unlocked"};
    system.actions = {"open", "close", "toggle", "unlock", "lock", "enter", "leave", "useKey"};
    system.outputs = {"openRatio"};
    system.onStep<Door, &stepDoors>();
    system.onAct<Door, &actDoor>();
    system.onOutput<Door, &doorOutput>();
}

MEALKIT_SYSTEM(mechanismsKeys, "mechanisms.keys") {
    system.component<Keys>();
    system.events = {"given", "taken", "used", "missing"};
    system.actions = {"give", "take", "use"};
    system.onAct<Keys, &actKeys>();
}

} // namespace mechanisms
