# Mechanisms

Levers, buttons, pressure plates, keys, locks and doors for puzzles and gated levels. A door opens when two levers are pulled and someone stands on a plate, when the buttons are pressed in the right order, or for the player who carries its key. A designer connects them with rows of a table, without code.
- Version 0.1.0, engine 0.9.74 or newer, no other modules needed. The zones around things in the examples are `objects.trigger` from the module `objects`
- State: `mechanisms::Switch`, `Gate`, `Door` and `Keys`, one for each thing in the level (whole numbers only: hashed, saved in snapshots and rewound like other state)
- Simulation: `sim/Mechanisms.h` (rules), `sim/MechanismsSystem.cpp` (module composition), screen: `view/MechanismsView.h`
- UI: `modules/mechanisms/ui/prompt.ui` (view model `mechanisms::PromptVm`)

## In the editor

[Modules] > mechanisms > **Demo**, once the project's game code is built. You are the mouse: pull two levers, step on the plate, fetch the key and open the vault. Beside it are the gate's and the doors' settings, and the window ends with the code a game needs for it.

![The mechanisms demo](images/demo.png)

## The parts

| Part | What it does |
|---|---|
| Switch | A **lever** turns over with every use. A **button** is on for a while. A **plate** is on while enough players stand on it. **Once** stays on after its first use |
| Gate | Counts which of its inputs (up to 32) are on. It opens when all of them are, when a number of them is, or when they came on in the right order |
| Door | Opens and closes over a time, closes by itself if you want, can be locked with a key. It doesn't close on anyone it is told about ("An automatic door" below) |
| Keys | A key ring with up to 32 different keys, for each player or for the whole team |

The parts don't know each other. A switch reports `on`, and a row of the flow table passes that to a gate; the gate reports `opened`, and another row opens the door. So one lever can also open a door directly, start a lift or begin a conversation.

## Adding

```
tools\module.ps1 add -Project <your project> mechanisms
tools\module.ps1 add -Project <your project> objects
```

A designer places switches, gates and doors in MkRender once the game has object kinds for them. What differs from one door to the next (its key, whether it is locked) is a field of the object. What all doors of a kind share (how long they take to open) is a setting in `game.compose`.

```cpp
// source/sim/MechanismObjects.h
#include "mechanisms/sim/Mechanisms.h"

MEALKIT_OBJECT(Switch) {
    static constexpr const char* kObjectLabel = "Switch";
    MEALKIT_FIELD(mechanisms::SwitchMode, mode, mechanisms::SwitchMode::Lever, "Mode");
    MEALKIT_FIELD(mealkit::u32, number, 1, "Number (which input of the gate)|range=1..32");
    MEALKIT_FIELD(mealkit::Ticks, time, mealkit::Ticks::seconds(3.0f), "Button: stays on for (s)");
    MEALKIT_FIELD(mealkit::u32, needs, 1, "Plate: how many have to stand on it");
    MEALKIT_FIELD(bool, locked, false, "Locked");
    MEALKIT_FIELD(std::string, tag, "", "Tag (for flow rows)|pick=list:flow.from");
};
MEALKIT_OBJECT(Gate) {
    static constexpr const char* kObjectLabel = "Gate";
    static constexpr mealkit::u32 kObjectFlags = mealkit::reflect::kObjectMarker;
    MEALKIT_FIELD(mealkit::u32, inputs, 2, "Inputs|range=1..32");
    MEALKIT_FIELD(mealkit::u32, needs, 0, "How many have to be on (0: all)");
    MEALKIT_FIELD(bool, inOrder, false, "In the order of their numbers");
    MEALKIT_FIELD(std::string, tag, "", "Tag (for flow rows)|pick=list:flow.from");
};
MEALKIT_OBJECT(Door) {
    static constexpr const char* kObjectLabel = "Door";
    MEALKIT_FIELD(bool, locked, false, "Locked");
    MEALKIT_FIELD(mealkit::u32, key, 0, "Key (0: none opens it)|range=0..32");
    MEALKIT_FIELD(mealkit::Ticks, autoClose, {}, "Closes by itself after (s, 0: stays open)");
    MEALKIT_FIELD(mealkit::Vec3, slide, (mealkit::Vec3{0, 3, 0}), "Moves by this when open|unit=m");
    MEALKIT_FIELD(std::string, tag, "", "Tag (for flow rows)|pick=list:flow.from");
};
```

```cpp
// source/sim/MechanismParts.cpp: how a placed object fills the parts
#include "sim/MechanismObjects.h"
#include "mealkit/scene/SceneParts.h"
#include "objects/sim/Objects.h"

namespace scene = mealkit::scene;

// The zone around an object: who is in it can use it, or stands on it
static void zoneAround(objects::Trigger& zone, const scene::Entity& entity, mealkit::f32 reach) {
    const scene::Bounds b = scene::areaBounds(entity);
    zone.center = (b.min + b.max) * 0.5f;
    zone.halfSize = (b.max - b.min) * 0.5f + mealkit::Vec3{reach, reach, reach};
}

MEALKIT_SCENE_PART(switchZone, Switch, "objects.trigger", objects::Trigger) {
    zoneAround(part, entity, object.mode == mechanisms::SwitchMode::Plate ? 0.3f : 1.5f);
    return "";
}
MEALKIT_SCENE_PART(switchPart, Switch, "mechanisms.switch", mechanisms::Switch) {
    part.mode = object.mode, part.number = object.number, part.time = object.time;
    part.needs = object.needs, part.locked = object.locked;
    return object.tag;
}
MEALKIT_SCENE_PART(gatePart, Gate, "mechanisms.gate", mechanisms::Gate) {
    part.inputs = object.inputs, part.needs = object.needs, part.inOrder = object.inOrder;
    return object.tag;
}
MEALKIT_SCENE_PART(doorZone, Door, "objects.trigger", objects::Trigger) {
    zoneAround(part, entity, 1.5f);
    return "door"; // a second tag, which every door has: the rows under "Keys" use it
}
MEALKIT_SCENE_PART(doorPart, Door, "mechanisms.door", mechanisms::Door) {
    part.locked = object.locked, part.key = object.key, part.autoClose = object.autoClose;
    return object.tag;
}
```

The rest is the same for every composed module (engine docs/MODULES.md "Composition"): `scene::addPartKinds(kinds)` before `runner.setup`, and `scene::placeParts(runner, state.parts, level)` after `runner.setFlow`. Pass the players to `runner.setVisitors` every tick, so the zones see them.

Two things are the game's, because the module knows neither your physics nor your buttons:

```cpp
// Every tick, before the characters move: the door's body goes where the door says (closed: where it was placed)
const mealkit::f32 open = state.parts.value("Door", slot, "openRatio", 0.0f);
physics.setLinearVelocity(body, (closedAt + slide * open - physics.position(body)) / dt);

// Player `player` presses the use button: before runner.step, so the flow rows still see what it did
struct Placed { mealkit::u32 slot, generation = 1; };  // an object of the scene
for (mealkit::u32 slot = 0; slot < switchCount; ++slot) {
    const auto* zone = state.parts.find<objects::Trigger>("Switch", slot, "objects.trigger");
    if (zone && objects::isInside(*zone, player))
        runner.act(state.parts, "Switch", Placed{slot}, "mechanisms.switch", "use", 1, tick);
}
```

The same loop over the doors with `"mechanisms.door"` and `"toggle"` lets players open and close them. `switchCount` is what `placeParts` returns: `counts.of("Switch")`. In MkRender a switch or door that starts on or open needs its own field in the object: set `part.on = true` or `part.state = mechanisms::DoorState::Open`.

## Without composition

Every part is a struct with a few functions, for a game that prefers code:

```cpp
MEALKIT_FIELD(mechanisms::Switch, lever, {}, "Lever");       // in WorldState
MEALKIT_FIELD(mechanisms::Gate, gate, {}, "Gate");
MEALKIT_FIELD(mechanisms::Door, vault, {}, "Vault door");
MEALKIT_FIELD(mechanisms::Keys, keys, {}, "Keys");           // in PlayerSlot
MEALKIT_FIELD(mechanisms::DoorTuning, door, {}, "Doors");    // in Tuning

// A player pulls the lever
if (mechanisms::use(state.lever, tick) == mechanisms::SwitchEvent::On && mechanisms::set(state.gate, state.lever.number).opened)
    mechanisms::open(state.vault, tuning.door, tick);

// A player with a key ring of their own tries the vault
if (mechanisms::open(state.vault, tuning.door, tick) == mechanisms::DoorEvent::Locked && mechanisms::has(player.keys, state.vault.key)) {
    mechanisms::unlock(state.vault);
    mechanisms::open(state.vault, tuning.door, tick);
}

// Every tick
mechanisms::step(state.lever, tick);
mechanisms::step(state.vault, tuning.door, tick);
```

## Designer surface

Systems `mechanisms.switch`, `mechanisms.gate`, `mechanisms.door` and `mechanisms.keys`, for module composition (engine docs/MODULES.md "Composition"):

```
kind Switch
  use objects.trigger
  use mechanisms.switch
kind Gate
  use mechanisms.gate
kind Door
  use objects.trigger
  use mechanisms.door
    moveTime 1
    whenBlocked Reopen
kind Pawn
  use mechanisms.keys

order
  objects.trigger
  mechanisms.switch
  mechanisms.gate
  mechanisms.door
  mechanisms.keys
  flow
```

`flow` comes last, so rows see what happened in the same tick.

| | |
|---|---|
| Attaches to | any object; `mechanisms.keys` also to the match (`kind Match`: one ring for the team) |
| Numbers | door: `moveTime`, `whenBlocked` (`Reopen`, `Wait`). The rest is per object |
| Rows | none of its own |
| Scene objects | the game declares them, and fills their parts with `MEALKIT_SCENE_PART` (above) |
| Events | switch: `on`, `off`, `denied` (used while locked); gate: `opened`, `closed`, `progress`, `wrong`; door: `opening`, `opened`, `closing`, `closed`, `locked` (someone tried it), `unlocked`; keys: `given`, `taken`, `used`, `missing` |
| Actions | switch: `use`, `on`, `off`, `enter`, `leave`, `lock`, `unlock`; gate: `set`, `clear` (`amount`: the input), `reset`; door: `open`, `close`, `toggle`, `unlock`, `lock`, `enter`, `leave`, `useKey`; keys: `give`, `take`, `use` (`amount`: the key) |
| Outputs | switch: `on` (0 or 1); gate: `progress` (0 to 1); door: `openRatio` (0 closed to 1 open) |
| UI bindings | `mechanisms::PromptVm`: `open`, `usable`, `button`, `text` |
| Rule conditions and effects | none |

Some events carry a number, which a row's `amount` is multiplied by: `on` and `off` the switch's number, `progress` how many inputs are on, `locked` the door's key, and the events of `keys` the key. With `amount 1` that number arrives as it is. An amount that is no whole number from 1 to 32 does nothing where an input or a key is asked for.

### A door behind two levers and a plate

Two levers with the numbers 1 and 2 and a plate with the number 3, all with the tag `cellar`. A gate with 3 inputs and the tag `cellar_gate`, a door with the tag `cellar_door`.

```
row step_on
when objects.trigger.enter
run mechanisms.switch.enter

row step_off
when objects.trigger.exit
run mechanisms.switch.leave

row cellar_on
when mechanisms.switch.on
from cellar
run mechanisms.gate.set
to cellar_gate

row cellar_off
when mechanisms.switch.off
from cellar
run mechanisms.gate.clear
to cellar_gate

row cellar_opens
when mechanisms.gate.opened
from cellar_gate
run mechanisms.door.open
to cellar_door

row cellar_shuts
when mechanisms.gate.closed
from cellar_gate
run mechanisms.door.close
to cellar_door
```

Keep the rows in this order: what turns on above what turns off. Rows run from top to bottom, not in the order things happened, so when one player steps off the plate as another steps on, or one lever goes off as another goes on, the other order would end with the door shut.

The first two rows serve every plate of the game. The two `cellar` rows serve all switches of that gate, because each sends its own number. Leave the last row out for a door that stays open once the puzzle is solved.

All of it happens in the tick in which the last player steps on the plate. Rows can follow each other four times in a tick: zone, plate, gate, door is the longest chain, and a row on the door's `opening` (a sound, a light) is the last that still fits.

A player who dies or leaves on the plate doesn't hold it down: the zone reports `exit` for anyone the game stops passing to `setVisitors`. Crates can hold a plate down too, if the game passes them as visitors.

### Buttons in the right order

A gate with `inOrder`, and switches of the mode `Once` numbered in the order to press. The rows are those of `cellar`, and one that puts the switches back after a mistake:

```
row piano_wrong
when mechanisms.gate.wrong
from piano_gate
run mechanisms.switch.off
to piano
```

### Keys

A key lying in a zone with the tag `red_key` is key 2:

```
row red_key
when objects.trigger.enter
from red_key
run mechanisms.keys.give
target Other
amount 2
```

Three rows let everyone open the doors they have the key for. They serve all doors and all keys:

```
row door_try
when objects.trigger.enter
run mechanisms.door.open

row door_ask
when mechanisms.door.locked
run mechanisms.keys.use
target Inside

row door_key
when mechanisms.keys.used
run mechanisms.door.useKey
to door
```

The door says that it is locked and which key it takes, the players in its zone are asked for that key, and whoever has it offers it to the doors. Only a door that was tried in that very tick takes it, so other doors with the same key stay locked. Leave `door_try` out when players open doors with a button (`toggle`, above): the other two rows are the same.

- With `mechanisms.keys` under `kind Pawn` each player has a ring. The door needs its zone (`objects.trigger`) for `target Inside`, and one player in it with the key is enough for all.
- With `mechanisms.keys` under `kind Match` the team shares one. The rows are the same.
- One case rows can't tell apart: two players try two doors with the same key in the same tick, and only one of them has it. Then both doors open. Where that matters, use the lines under "Without composition".
- A key stays on the ring and the door stays unlocked. For a key that is used up, add `when mechanisms.keys.used`, `run mechanisms.keys.take`. If several players in the zone have the key, each of them loses it.
- `missing` is for a sound or a message. `unlock` opens a lock without a key, for a door with key 0 that a gate unlocks.

### An automatic door

A door whose object says it closes by itself after 2 seconds, the row `door_try` from above, and two more:

```
row door_way
when objects.trigger.enter
run mechanisms.door.enter

row door_free
when objects.trigger.exit
run mechanisms.door.leave
```

`enter` and `leave` tell the door that someone is in the way, here anyone in its zone. It stays open until the last one has left, and then waits its 2 seconds.

## The prompt

```cpp
#include "mechanisms/view/MechanismsView.h"
mechanisms::PromptVm prompt;                                       // bound to the screen with the prompt

const auto* door = state.parts.find<mechanisms::Door>("Door", slot, "mechanisms.door");   // the one the player stands at
const auto* keys = state.parts.find<mechanisms::Keys>("Pawn", pawnSlot, "mechanisms.keys");
mechanisms::fill(prompt, door ? mechanisms::promptFor(*door, keys) : mechanisms::Prompt{}, "E", ctx.strings);
```

Put `use prompt modules/mechanisms/ui/prompt.ui` in your HUD, or copy the file to change its look. It says Use, Open, Close or Unlock with the button to press, or what is missing: Locked, Needs key 2, Needs 2 more. At a door that a gate opens, show `promptFor(gate)`. A key gets a name with a line in your strings files: `mechanisms.key_2 = the red key`.

![The prompt](images/prompt.png)

## Rules

- A lock keeps players from using a switch. The actions `on` and `off` are the level's own and work anyway. A lock doesn't hold anything down: a locked button still comes out, and a locked plate comes up when it is left.
- Someone who waits on a locked plate turns it on when it is unlocked.
- Two players who use a lever, or `toggle` a door, in the same tick count as one: they don't cancel each other.
- A button pressed again while it is on gets its whole time again.
- An input that is on already counts once. In order that means pressing the same button twice is no mistake; the wrong one is, and all start over.
- In order, `clear` does nothing: a button that comes out doesn't take its step back. Use `reset`.
- A door told to open at tick 10 with 30 ticks to go is open at tick 40 on every machine. Told to turn around, it goes back from where it is.
- A lock keeps a closed door closed. An open one can still close, and is locked then.
- Someone in the way of a closing door: with `Reopen` it opens again and closes once they are gone, with `Wait` it stands still until then.
- Switches that start on report `on` in the first tick, so their gate knows.

## Reference

| Function | What it does |
|---|---|
| `use`, `setOn` | A player uses a switch; the level sets it |
| `enter`, `leave`, `setOccupants` | Who stands on a plate or in a door's way, one by one or as a number |
| `lock`, `unlock` | Switches and doors |
| `step` | Switches and doors, once per tick |
| `set`, `clear`, `reset` | A gate's inputs, numbered from 1. They return a `GateChange` |
| `isSet`, `inputsOn`, `inputsNeeded`, `progress` | A gate's state, for lamps and bars |
| `open`, `close`, `toggle`, `openRatio` | Doors |
| `useKey` | What the action `useKey` does: unlocks a door found locked in the same tick |
| `give`, `take`, `has` | Keys, numbered from 1 |
| `promptFor`, `fill`, `keyName` (`MechanismsView.h`) | The prompt |

## Version history

- 0.1.1: the game text in Japanese, Chinese (Simplified and Traditional), Spanish, French, German and Brazilian Portuguese (machine translated)
- 0.1.0: first version
