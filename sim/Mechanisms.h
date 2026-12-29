#pragma once

#include "mealkit/core/Reflect.h"

// Switches, gates, doors and key rings for puzzles and gated levels (docs/index.md). Each part is a small struct with a few functions
// and knows nothing of the others: a switch reports that it went on, and the game (or a flow row) tells the gate or the door.
// Whole numbers only, so a part hashes, snapshots and rewinds like any other field. Functions return what happened.
namespace mechanisms {

using mealkit::f32;
using mealkit::u32;
using mealkit::u64;
using mealkit::u8;

inline constexpr u32 kMaxInputs = 32; // of one gate
inline constexpr u32 kMaxKeys = 32;   // different keys in a game
inline constexpr u32 kNever = 0xFFFFFFFFu;

// Inputs and keys are numbered from 1. A flow row's amount as such a number, 0 when it isn't a whole one from 1 to `most`
inline u32 numberFrom(f32 amount, u32 most) {
    if (!(amount >= 1.0f && amount <= static_cast<f32>(most))) return 0; // NaN too
    const u32 number = static_cast<u32>(amount);
    return static_cast<f32>(number) == amount ? number : 0;
}

namespace detail {
inline u32 later(u32 tick, u32 ticks) { return ticks < kNever - tick ? tick + ticks : kNever; }
inline u32 atLeastOne(u32 n) { return n ? n : 1; }
inline u32 bit(u32 number) { return u32{1} << (number - 1); }
inline u32 countBits(u32 bits) {
    u32 n = 0;
    for (; bits; bits &= bits - 1) ++n;
    return n;
}
} // namespace detail

// ---------------------------------------------------------------- Switches

// Lever: every use turns it over. Button: on for a while after a use. Plate: on while enough stand on it. Once: the first use turns
// it on for good (only setOn puts it back)
MEALKIT_ENUM(SwitchMode, mealkit::u8, Lever, Button, Plate, Once)

MEALKIT_STRUCT(Switch) {
    // Setup, per object
    MEALKIT_FIELD(SwitchMode, mode, SwitchMode::Lever, "Mode");
    MEALKIT_FIELD(u32, number, 1, "Its number (the gate input it is for: the value of the events on and off)");
    MEALKIT_FIELD(mealkit::Ticks, time, mealkit::Ticks::seconds(3.0f), "Button: stays on for (s)");
    MEALKIT_FIELD(u32, needs, 1, "Plate: how many have to stand on it");
    MEALKIT_FIELD(bool, locked, false, "Locked: can't be used");
    MEALKIT_FIELD(bool, on, false, "On (set it for one that starts on)");
    // State
    MEALKIT_FIELD(bool, told, false, "On, as last reported");
    MEALKIT_FIELD(u32, occupants, 0, "Standing on it");
    MEALKIT_FIELD(u32, until, 0, "Button: comes out at tick");
    MEALKIT_FIELD(u32, turnedAt, kNever, "Last used, or set by the level, at tick");
};

MEALKIT_ENUM(SwitchEvent, mealkit::u8, None, On, Off, Denied)

// Enough stand on the plate, whether it is locked or not
inline bool pressed(const Switch& s) { return s.occupants >= detail::atLeastOne(s.needs); }

namespace detail {
inline SwitchEvent turn(Switch& s, bool on) {
    if (s.on == on) return SwitchEvent::None;
    s.on = s.told = on;
    return on ? SwitchEvent::On : SwitchEvent::Off;
}
} // namespace detail

// Turns it on or off whatever its lock says: for the level itself (a puzzle that starts over), not for players. A button turned on
// comes out after its time; a plate follows whoever steps on or off next.
inline SwitchEvent setOn(Switch& s, bool on, u32 tick) {
    if (on && s.mode == SwitchMode::Button) s.until = detail::later(tick, detail::atLeastOne(s.time.value));
    if (s.on != on) s.turnedAt = tick;
    return detail::turn(s, on);
}

// A player uses it. Denied: it is locked. Using a button that is on gives it its whole time again (None). Plates aren't used.
// It turns once per tick: two players who pull a lever together pull it once. Off and on again in one tick would also reach a gate
// as on, then off, because flow rows run in the order of the table.
inline SwitchEvent use(Switch& s, u32 tick) {
    if (s.mode == SwitchMode::Plate || (s.mode == SwitchMode::Once && s.on)) return SwitchEvent::None;
    if (s.locked) return SwitchEvent::Denied;
    if (s.turnedAt == tick) return SwitchEvent::None;
    return setOn(s, s.mode != SwitchMode::Lever || !s.on, tick);
}

// How many stand on the plate now, for a game that knows. enter and leave count for one that hears of each alone.
inline SwitchEvent setOccupants(Switch& s, u32 count) {
    if (s.mode != SwitchMode::Plate) return SwitchEvent::None;
    const u32 before = s.occupants;
    const bool wasPressed = pressed(s);
    s.occupants = count;
    if (pressed(s)) {
        if (s.on) return SwitchEvent::None;
        if (!s.locked) return detail::turn(s, true);
        return count > before ? SwitchEvent::Denied : SwitchEvent::None;
    }
    return wasPressed ? detail::turn(s, false) : SwitchEvent::None; // a lock doesn't hold it down
}
inline SwitchEvent enter(Switch& s) { return setOccupants(s, s.occupants < kNever ? s.occupants + 1 : kNever); }
inline SwitchEvent leave(Switch& s) { return setOccupants(s, s.occupants ? s.occupants - 1 : 0); }

inline void lock(Switch& s) { s.locked = true; }
// A plate someone waits on goes on at once
inline SwitchEvent unlock(Switch& s) {
    s.locked = false;
    return s.mode == SwitchMode::Plate && pressed(s) ? detail::turn(s, true) : SwitchEvent::None;
}

// Once per tick: buttons come out, and a switch that starts on says so
inline SwitchEvent step(Switch& s, u32 tick) {
    if (s.on != s.told) {
        s.told = s.on;
        if (s.on) setOn(s, true, tick); // a button's time starts now
        return s.on ? SwitchEvent::On : SwitchEvent::Off;
    }
    return s.mode == SwitchMode::Button && s.on && tick >= s.until ? detail::turn(s, false) : SwitchEvent::None;
}

// ---------------------------------------------------------------- Gates

// Opens when enough of its inputs are on, or when all of them came on in the order of their numbers
MEALKIT_STRUCT(Gate) {
    // Setup, per object
    MEALKIT_FIELD(u32, inputs, 2, "Inputs (1 to 32)");
    MEALKIT_FIELD(u32, needs, 0, "How many of them have to be on (0: all)");
    MEALKIT_FIELD(bool, inOrder, false, "In the order of their numbers; a wrong one starts over");
    // State
    MEALKIT_FIELD(u32, set, 0, "Inputs that are on (bits)");
    MEALKIT_FIELD(bool, open, false, "Open");
};

struct GateChange {
    bool wrong = false;    // in order: not the next one, so it starts over
    bool progress = false; // how many are on changed (inputsOn)
    bool opened = false;
    bool closed = false;
    explicit operator bool() const { return wrong || progress || opened || closed; }
};

inline u32 inputCount(const Gate& g) { return g.inputs < kMaxInputs ? detail::atLeastOne(g.inputs) : kMaxInputs; }
inline u32 inputsNeeded(const Gate& g) {
    const u32 all = inputCount(g);
    return g.inOrder || g.needs == 0 || g.needs > all ? all : g.needs;
}
inline u32 inputsOn(const Gate& g) { return detail::countBits(g.set); }
inline bool isSet(const Gate& g, u32 input) { return input >= 1 && input <= kMaxInputs && (g.set & detail::bit(input)) != 0; }
// 0 to 1, for a bar or a row of lamps
inline f32 progress(const Gate& g) {
    const u32 on = inputsOn(g), needed = inputsNeeded(g);
    return on < needed ? static_cast<f32>(on) / static_cast<f32>(needed) : 1.0f;
}

namespace detail {
inline GateChange change(Gate& g, u32 set) {
    GateChange c;
    c.progress = g.set != set;
    g.set = set;
    const bool open = inputsOn(g) >= inputsNeeded(g);
    c.opened = open && !g.open;
    c.closed = !open && g.open;
    g.open = open;
    return c;
}
} // namespace detail

// Input `input` (from 1) is on. One that is on already changes nothing, in order too: two players may press the same button.
inline GateChange set(Gate& g, u32 input) {
    if (input < 1 || input > inputCount(g) || isSet(g, input)) return {};
    if (g.inOrder && input != inputsOn(g) + 1) {
        GateChange c = detail::change(g, 0);
        c.wrong = true;
        return c;
    }
    return detail::change(g, g.set | detail::bit(input));
}

// It is off again. In order this does nothing: a button that comes out doesn't take its step back.
inline GateChange clear(Gate& g, u32 input) {
    if (g.inOrder || !isSet(g, input)) return {};
    return detail::change(g, g.set & ~detail::bit(input));
}

inline GateChange reset(Gate& g) { return detail::change(g, 0); }

// ---------------------------------------------------------------- Doors

MEALKIT_ENUM(DoorState, mealkit::u8, Closed, Opening, Open, Closing)
// What a closing door does with someone in the way
MEALKIT_ENUM(WhenBlocked, mealkit::u8, Reopen, Wait)

// Per kind of object
MEALKIT_STRUCT(DoorTuning) {
    MEALKIT_FIELD(mealkit::Ticks, moveTime, mealkit::Ticks::seconds(1.0f), "Opens and closes in (s)");
    MEALKIT_FIELD(WhenBlocked, whenBlocked, WhenBlocked::Reopen, "Someone in the way: opens again, or waits where it is");
};

// The body is the game's: it puts it where openRatio says
MEALKIT_STRUCT(Door) {
    // Setup, per object
    MEALKIT_FIELD(bool, locked, false, "Locked");
    MEALKIT_FIELD(u32, key, 0, "Key that opens the lock (1 to 32, 0: none does)");
    MEALKIT_FIELD(mealkit::Ticks, autoClose, {}, "Closes by itself after (s, 0: stays open)");
    MEALKIT_FIELD(DoorState, state, DoorState::Closed, "State (Open for one that starts open)");
    // State
    MEALKIT_FIELD(u32, moved, 0, "Opened so far (ticks of the way)");
    MEALKIT_FIELD(u32, travel, 1, "The whole way (ticks)");
    MEALKIT_FIELD(u32, waited, 0, "Open and free for (ticks)");
    MEALKIT_FIELD(u32, occupants, 0, "In the way");
    MEALKIT_FIELD(bool, closeLater, false, "Closes as soon as nobody is in the way");
    MEALKIT_FIELD(u32, changedAt, 0, "Told to move at tick");
    MEALKIT_FIELD(u32, triedAt, kNever, "Found locked at tick");
};

MEALKIT_ENUM(DoorEvent, mealkit::u8, None, Opening, Opened, Closing, Closed, Locked)

// 0 closed to 1 open
inline f32 openRatio(const Door& d) {
    if (d.state == DoorState::Closed) return 0.0f;
    if (d.state == DoorState::Open) return 1.0f;
    return static_cast<f32>(d.moved) / static_cast<f32>(detail::atLeastOne(d.travel));
}

namespace detail {
// The way in ticks may change while the match runs (settings edited in solo play): the door stays where it is
inline void measure(Door& d, const DoorTuning& t) {
    const u32 travel = atLeastOne(t.moveTime.value);
    if (d.state == DoorState::Closed) d.moved = 0;
    else if (d.state == DoorState::Open) d.moved = travel;
    else if (travel != d.travel) d.moved = static_cast<u32>(u64{d.moved} * travel / atLeastOne(d.travel));
    d.travel = travel;
}
inline DoorEvent go(Door& d, DoorState state, u32 tick) {
    d.state = state;
    d.changedAt = tick;
    d.waited = 0;
    d.closeLater = false;
    return state == DoorState::Opening ? DoorEvent::Opening : DoorEvent::Closing;
}
} // namespace detail

// Opens it, from where it is when it was closing. Locked: it is, and stays shut. On an open door the wait to close starts again.
inline DoorEvent open(Door& d, const DoorTuning& t, u32 tick) {
    if (d.state == DoorState::Open || d.state == DoorState::Opening) {
        d.closeLater = false;
        if (d.state == DoorState::Open) d.waited = 0, d.changedAt = tick;
        return DoorEvent::None;
    }
    if (d.locked) {
        d.triedAt = tick;
        return DoorEvent::Locked;
    }
    detail::measure(d, t);
    return detail::go(d, DoorState::Opening, tick);
}

// Closes it. With someone in the way it closes as soon as they are gone (None until then).
inline DoorEvent close(Door& d, const DoorTuning& t, u32 tick) {
    if (d.state == DoorState::Closed || d.state == DoorState::Closing) return DoorEvent::None;
    if (d.occupants) {
        d.closeLater = true;
        return DoorEvent::None;
    }
    detail::measure(d, t);
    return detail::go(d, DoorState::Closing, tick);
}

// For a player at the door. Two who press together don't cancel each other: a door told to move in this tick already does.
inline DoorEvent toggle(Door& d, const DoorTuning& t, u32 tick) {
    if ((d.state == DoorState::Opening || d.state == DoorState::Closing) && d.changedAt == tick) return DoorEvent::None;
    const bool opens = d.state == DoorState::Open || d.state == DoorState::Opening;
    return opens && !d.closeLater ? close(d, t, tick) : open(d, t, tick);
}

// A lock only keeps a shut door shut: an open one can still close
inline bool lock(Door& d) {
    if (d.locked) return false;
    d.locked = true;
    return true;
}
inline bool unlock(Door& d) {
    if (!d.locked) return false;
    d.locked = false;
    return true;
}

// Unlocks a door that was found locked in this very tick, if `key` is the one it takes. That is how a flow row that offers a key to every
// door reaches only the one somebody stands at. true: unlocked, so open it.
inline bool useKey(Door& d, u32 key, u32 tick) { return key && d.key == key && d.triedAt == tick && unlock(d); }

// How many are in the way now, for a game that knows. enter and leave count for one that hears of each alone.
inline void setOccupants(Door& d, u32 count, u32 tick) {
    if (d.occupants && !count && d.state == DoorState::Open) d.waited = 0, d.changedAt = tick;
    d.occupants = count;
}
inline void enter(Door& d, u32 tick) { setOccupants(d, d.occupants < kNever ? d.occupants + 1 : kNever, tick); }
inline void leave(Door& d, u32 tick) { setOccupants(d, d.occupants ? d.occupants - 1 : 0, tick); }

// Once per tick. A door told to open at tick 10 with 30 ticks to go is open at tick 40, whether it was told before or after this.
inline DoorEvent step(Door& d, const DoorTuning& t, u32 tick) {
    detail::measure(d, t);
    if (d.changedAt == tick) return DoorEvent::None;
    switch (d.state) {
    case DoorState::Opening:
        if (++d.moved < d.travel) return DoorEvent::None;
        d.state = DoorState::Open;
        d.waited = 0;
        return DoorEvent::Opened;
    case DoorState::Open:
        if (d.occupants) {
            d.waited = 0;
            return DoorEvent::None;
        }
        if (!d.closeLater && (!d.autoClose.value || ++d.waited < d.autoClose.value)) return DoorEvent::None;
        return detail::go(d, DoorState::Closing, tick);
    case DoorState::Closing:
        if (d.occupants) {
            if (t.whenBlocked == WhenBlocked::Wait) return DoorEvent::None;
            const DoorEvent e = detail::go(d, DoorState::Opening, tick);
            d.closeLater = !d.autoClose.value; // it was to be shut, so it tries again
            return e;
        }
        if (d.moved > 1) {
            --d.moved;
            return DoorEvent::None;
        }
        d.moved = 0;
        d.state = DoorState::Closed;
        return DoorEvent::Closed;
    case DoorState::Closed: break;
    }
    return DoorEvent::None;
}

// ---------------------------------------------------------------- Keys

// A key ring: of one player, or of the whole team
MEALKIT_STRUCT(Keys) {
    MEALKIT_FIELD(u32, held, 0, "Keys (bits)");
};

inline bool has(const Keys& k, u32 key) { return key >= 1 && key <= kMaxKeys && (k.held & detail::bit(key)) != 0; }
inline bool give(Keys& k, u32 key) {
    if (key < 1 || key > kMaxKeys || has(k, key)) return false;
    k.held |= detail::bit(key);
    return true;
}
inline bool take(Keys& k, u32 key) {
    if (!has(k, key)) return false;
    k.held &= ~detail::bit(key);
    return true;
}

} // namespace mechanisms
