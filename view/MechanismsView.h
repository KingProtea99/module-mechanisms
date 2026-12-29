#pragma once

#include "mechanisms/sim/Mechanisms.h"

#include <string>
#include <string_view>

// What to tell a player who stands at a switch or a door (assets/ui/prompt.ui). Ask with promptFor, show with fill.
namespace mechanisms {

MEALKIT_VIEWMODEL(PromptVm) {
    MEALKIT_FIELD(bool, open, false, "A prompt is shown");
    MEALKIT_FIELD(bool, usable, false, "Using it does something (show the button)");
    MEALKIT_FIELD(std::string, button, {}, "The button to press, \"E\"");
    MEALKIT_FIELD(std::string, text, {}, "\"Open\", \"Needs key 2\"");
};

enum class Say : u8 { Nothing, Use, Open, Close, Unlock, Locked, NeedsKey, NeedsMore, NeedsPeople };

struct Prompt {
    Say say = Say::Nothing;
    u32 number = 0; // NeedsKey: which. NeedsMore, NeedsPeople: how many
};

inline Prompt promptFor(const Switch& s) {
    if (s.mode == SwitchMode::Plate) {
        if (s.on) return {};
        if (s.locked) return {Say::Locked};
        const u32 needs = detail::atLeastOne(s.needs);
        return s.occupants < needs ? Prompt{Say::NeedsPeople, needs - s.occupants} : Prompt{};
    }
    if (s.mode == SwitchMode::Once && s.on) return {};
    return {s.locked ? Say::Locked : Say::Use};
}

// How many inputs are missing. In order it only says that it is locked: how far one got would give the order away.
inline Prompt promptFor(const Gate& g) {
    if (g.open) return {};
    return g.inOrder ? Prompt{Say::Locked} : Prompt{Say::NeedsMore, inputsNeeded(g) - inputsOn(g)};
}

// ring: the player's keys or the team's, nullptr in a game without keys
inline Prompt promptFor(const Door& d, const Keys* ring = nullptr) {
    if (d.state == DoorState::Open || d.state == DoorState::Opening) return {Say::Close};
    if (!d.locked) return {Say::Open};
    if (!d.key) return {Say::Locked};
    return ring && has(*ring, d.key) ? Prompt{Say::Unlock} : Prompt{Say::NeedsKey, d.key};
}

// The key's own name when the game's strings have one ("mechanisms.key_2 = the red key"), otherwise "key 2"
template <class Strings>
inline std::string keyName(u32 key, const Strings& strings) {
    const std::string own = "mechanisms.key_" + std::to_string(key);
    return strings.has(own) ? std::string(strings.get(own)) : std::string(strings.format("mechanisms.key", {{"number", std::to_string(key)}}));
}

// `button` is what the player presses, "E". `strings` is anything with has, get and format, such as ctx.strings (mealkit::loc::Strings).
template <class Strings>
inline void fill(PromptVm& vm, const Prompt& prompt, std::string_view button, const Strings& strings) {
    vm.open = prompt.say != Say::Nothing;
    vm.usable = prompt.say == Say::Use || prompt.say == Say::Open || prompt.say == Say::Close || prompt.say == Say::Unlock;
    vm.button.assign(vm.usable ? button : std::string_view());
    switch (prompt.say) {
    case Say::Nothing: vm.text.clear(); break;
    case Say::Use: vm.text = strings.get("mechanisms.use"); break;
    case Say::Open: vm.text = strings.get("mechanisms.open"); break;
    case Say::Close: vm.text = strings.get("mechanisms.close"); break;
    case Say::Unlock: vm.text = strings.get("mechanisms.unlock"); break;
    case Say::Locked: vm.text = strings.get("mechanisms.locked"); break;
    case Say::NeedsKey: vm.text = strings.format("mechanisms.needs_key", {{"key", keyName(prompt.number, strings)}}); break;
    case Say::NeedsMore: vm.text = strings.format("mechanisms.needs_more", {{"count", std::to_string(prompt.number)}}); break;
    case Say::NeedsPeople: vm.text = strings.format("mechanisms.needs_people", {{"count", std::to_string(prompt.number)}}); break;
    }
}

} // namespace mechanisms
