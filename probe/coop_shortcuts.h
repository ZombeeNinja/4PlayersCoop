#pragma once

#include <array>
#include <string_view>

namespace coop_shortcuts {

enum class Menu { LbLeft, RbLeft, LbDown, RbR3, L3R3, Keyboard };

struct Preset {
    const char* key;
    const char* label;
};

inline constexpr std::array presets{
    Preset{"lb_dpad_left", "LB/L1 + D-pad Left"},
    Preset{"rb_dpad_left", "RB/R1 + D-pad Left"},
    Preset{"lb_dpad_down", "LB/L1 + D-pad Down"},
    Preset{"rb_r3", "RB/R1 + R3"},
    Preset{"l3_r3", "L3 + R3"},
    Preset{"keyboard", "Keyboard (F8)"},
};
inline constexpr char setting[] = "menu_shortcut";

inline Menu parse(std::string_view value) {
    for (std::size_t i = 0; i < presets.size(); ++i) {
        if (value == presets[i].key) return static_cast<Menu>(i);
    }
    return Menu::RbLeft;
}

inline const Preset& preset(Menu mode) { return presets[static_cast<unsigned>(mode)]; }

inline Menu next(Menu mode) {
    return static_cast<Menu>((static_cast<unsigned>(mode) + 1) % presets.size());
}

struct Buttons {
    bool lb, rb, l3, r3, left, down, right, b, a;

    bool camera() const { return lb && r3; }
    bool look_behind() const { return r3 && !lb; }

    bool menu(Menu mode) const {
        if (camera()) return false;
        switch (mode) {
        case Menu::LbLeft: return lb && left;
        case Menu::RbLeft: return rb && left;
        case Menu::LbDown: return lb && down;
        case Menu::RbR3: return rb && r3;
        case Menu::L3R3: return l3 && r3;
        case Menu::Keyboard: return false;
        }
        return false;
    }

    bool shoulder_available(Menu mode) const { return lb && !r3 && !menu(mode); }
};

struct DriverCombat {
    bool aim, fire, handbrake;
};

inline DriverCombat driver_combat(Buttons buttons, Menu mode, bool keyboard,
                                  bool aim, bool fire, bool handbrake, bool enabled) {
    if (keyboard) return {enabled && aim, enabled && fire, handbrake};
    if (!enabled || !buttons.shoulder_available(mode)) return {false, false, handbrake};
    return {true, buttons.rb || buttons.b, buttons.a};
}

} // namespace coop_shortcuts
