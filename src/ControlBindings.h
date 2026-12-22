#pragma once

#include "VehicleRules.h"

namespace vehicles::bindings {
using namespace codes;
enum Mode { Land, Air, Sea };
inline constexpr std::array sections{"ControlsLand", "ControlsAir", "ControlsSea"};
inline constexpr std::array modeNames{"Land", "Air", "Sea"};
inline Mode ModeOf(const Config& c) { return c.plane || c.rotor || c.airship ? Air : c.boat ? Sea : Land; }

// Route an input to the original button before the vehicle-specific tap, hold and analog rules.
inline constexpr std::uint32_t mouse = 0x20000;
inline bool Pad(std::uint32_t key) { return (key & 0x10000) != 0; }
inline bool Wheel(std::uint32_t key) { return key == (mouse | kWheelUp) || key == (mouse | kWheelDown); }

struct Slot {
    std::uint32_t key;
    const char* id;
    const char* label;
    const char* triggers = nullptr;
};
inline constexpr auto slots = std::to_array<Slot>({
    {kW, "Forward", "Accelerate / forward"}, {kS, "Back", "Brake / reverse"},
    {kA, "Left", "Turn left"}, {kD, "Right", "Turn right"},
    {kSpace, "Vertical", "Handbrake / jump jets"}, {kLControl, "Descend", "Descend / nose down"},
    {kLShift, "Boost", "Boost / fly fast"}, {kC, "Hop", "Hop / wheelie"}, {kZ, "Lift", "Lift / ramps"},
    {kL, "Land", "Park / switch flight mode"}, {kP, "Route", "Plan airship route"},
    {mouse | kMouseLeft, "Fire", "Fire / use attachment"}, {mouse | kMouseRight, "Aim", "Aim / zoom"},
    {kQ, "Weapon", "Change weapon / warhead"}, {kT, "Shell", "Change shell"},
    {kEquals, "SightIn", "Sight zoom in"}, {kMinus, "SightOut", "Sight zoom out"}, {kX, "TurretLock", "Lock turret"},
    {kG, "Gunner", "Change gunner station"},
    {kR, "Lights", "Headlights / reload while aiming"}, {kF, "Survey", "Survey"}, {kH, "Horn", "Horn"},
    {kV, "Camera", "Change camera"}, {mouse | kMouseMiddle, "AltCamera", "Alternate camera button"},
    {mouse | kWheelUp, "Closer", "Camera closer (hold camera)"}, {mouse | kWheelDown, "Further", "Camera farther (hold camera)"},
    {kU, "Reset", "Reset if stuck (hold)"}, {kE, "Exit", "Get out (hold)"}, {kUnbound, "Engine", "Engine on / off"},
    {kRTrigger, "PadRT", "Fire / use attachment", "Accelerate / forward"},
    {kLTrigger, "PadLT", "Aim / zoom", "Brake / reverse"},
    {kRShoulder, "PadRB", "Boost / handbrake", "Fire / use attachment"},
    {kLShoulder, "PadLB", "Survey", "Aim / zoom"},
    {kYButton, "PadY", "Handbrake / jump jets"}, {kXButton, "PadX", "Headlights / reload while aiming"},
    {kLStick, "PadLS", "Hop / boost"}, {kRStick, "PadRS", "Horn"},
    {kDpadUp, "PadUp", "Change weapon", "Survey"},
    {kDpadLeft, "PadLeft", "Weapon / lift / ramps (left)"}, {kDpadRight, "PadRight", "Weapon / lift / ramps (right)"},
    {kDpadDown, "PadDown", "Reset if stuck (hold)"}, {kBack, "PadView", "Camera / gunner station (hold)"},
    {kAButton, "PadA", "Park (tap) / get out (hold)"}
});

inline const char* Label(const Slot& slot, Mode mode, bool triggers)
{
    const auto key = slot.key;
    if (mode != Air && (key == kP || (mode == Land && key == kLControl) || (mode == Sea && key == kC))) return nullptr;
    if (mode == Air) {
        switch (key) {
        case kA: return "Turn / bank left";
        case kD: return "Turn / bank right";
        case kZ: return "Left rudder";
        case kC: return "Right rudder";
        case kSpace: case kYButton: return triggers && Pad(key) ? "Nose up" : "Climb / nose up";
        case kL: return "Land / dock";
        case kU: case kDpadDown: return "Reset / airship emergency stop";
        case kRTrigger: if (triggers) return "Plane throttle / climb"; break;
        case kLTrigger: if (triggers) return "Plane brake / descend"; break;
        case kLShoulder: return triggers ? "Plane nose down / aim" : "Descend / nose down";
        case kRShoulder: if (!triggers) return "Fly fast"; break;
        case kRStick: if (triggers) return "Plane aim / horn"; break;
        case kDpadLeft: return "Left rudder / change weapon";
        case kDpadRight: return "Right rudder / change weapon";
        case kDpadUp: return "Change weapon / plan route";
        case kAButton: return "Land or dock (tap) / get out (hold)";
        }
    }
    if (mode == Sea) {
        switch (key) {
        case kL: return "Park / dock / launch rowboat";
        case kSpace: case kYButton: return "Surface";
        case kLControl: return "Dive";
        case kXButton: return triggers ? "Headlights / dive" : "Headlights";
        case kLShoulder: if (!triggers) return "Dive / survey"; break;
        case kAButton: return "Dock or launch (tap) / get out (hold)";
        }
    }
    return triggers && slot.triggers ? slot.triggers : slot.label;
}

struct Key {
    std::uint32_t code;
    std::string name;
};

inline const std::vector<Key>& Keys()
{
    static const auto keys = [] {
        std::vector<Key> out{
            {kRTrigger,"RT"}, {kLTrigger,"LT"}, {kRShoulder,"RB"}, {kLShoulder,"LB"},
            {kAButton,"A"}, {kXButton,"X"}, {kYButton,"Y"}, {kBack,"Back"},
            {kLStick,"L stick click"}, {kRStick,"R stick click"}, {kDpadUp,"D-pad up"}, {kDpadDown,"D-pad down"},
            {kDpadLeft,"D-pad left"}, {kDpadRight,"D-pad right"},
            {mouse | kMouseLeft,"Left click"}, {mouse | kMouseRight,"Right click"}, {mouse | kMouseMiddle,"Middle click"},
            {mouse | 3,"Mouse 4"}, {mouse | 4,"Mouse 5"}, {mouse | kWheelUp,"Wheel up"}, {mouse | kWheelDown,"Wheel down"},
            {kUnbound,"None"}, {kSpace,"Space"}, {kLShift,"Shift"}, {kLControl,"Ctrl"}, {0xA4,"Alt"}, {0xA1,"R Shift"}, {0xA3,"R Ctrl"}, {0xA5,"R Alt"},
            {0x25,"Left"}, {0x26,"Up"}, {0x27,"Right"}, {0x28,"Down"}, {0x24,"Home"}, {0x23,"End"},
            {0x21,"PgUp"}, {0x22,"PgDn"}, {0x2D,"Insert"}, {0x2E,"Delete"}, {0x0D,"Enter"}, {0x08,"Backspace"},
            {0xBA,";"}, {0xBB,"="}, {0xBC,","}, {0xBD,"-"}, {0xBE,"."}, {0xBF,"/"}, {0xDB,"["}, {0xDD,"]"},
            {0xDC,"\\"}, {0xDE,"'"}, {0x6A,"Num *"}, {0x6B,"Num +"}, {0x6D,"Num -"}, {0x6E,"Num ."}, {0x6F,"Num /"}
        };
        for (unsigned char ch : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")) out.push_back({ch, std::string(1, char(ch))});
        for (unsigned i = 0; i < 10; ++i) out.push_back({0x60 + i, "Num " + std::to_string(i)});
        for (unsigned i = 0; i < 24; ++i) out.push_back({0x70 + i, "F" + std::to_string(1 + i)});
        out.push_back({0x09, "Tab"});
        out.push_back({0x14, "Caps Lock"});
        return out;
    }();
    return keys;
}

inline std::string Name(std::uint32_t code)
{
    const auto key = std::ranges::find(Keys(), code, &Key::code);
    return key != Keys().end() ? key->name : std::format("Key {:02X}", code);
}

// The controls are Fusion hotkeys (keys::Hotkey codes: virtual key, mouse 256+, pad 266+ in FusionFramework's order).
inline constexpr std::array<std::uint32_t, 16> padMasks{1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 0x1000, 0x2000, 0x4000, 0x8000, 9, 10};

inline int ToHotkey(std::uint32_t key)
{
    if (key == kUnbound) return 0;
    if (Pad(key)) {
        const auto mask = std::ranges::find(padMasks, key & 0xFFFF);
        return mask == padMasks.end() ? 0 : 266 + static_cast<int>(mask - padMasks.begin());
    }
    if (key & mouse) {
        const auto button = key & ~mouse;
        return button == kWheelUp ? 264 : button == kWheelDown ? 265 : 256 + static_cast<int>(button);
    }
    return static_cast<int>(key);
}

inline std::uint32_t FromHotkey(int code)
{
    if (code > 0 && code < 256) return static_cast<std::uint32_t>(code);
    if (code >= 256 && code <= 263) return mouse | static_cast<std::uint32_t>(code - 256);
    if (code == 264 || code == 265) return mouse | (code == 264 ? kWheelUp : kWheelDown);
    if (code >= 266 && code <= 281) return 0x10000 | padMasks[static_cast<std::size_t>(code - 266)];
    return kUnbound;
}

// A control's hotkey id: one per vehicle group, as each group keeps its own keys.
inline std::string HotkeyId(Mode mode, const Slot& slot) { return std::string(modeNames[mode]) + slot.id; }
// Whether the group has the control at all (Label gives it no name otherwise); only those are hotkeys.
inline bool Bound(const Slot& slot, Mode mode) { return Label(slot, mode, false) != nullptr; }

// The saved name of a key on the old Controls page, as Keys() names it.
inline std::optional<std::uint32_t> KeyNamed(std::string_view name, bool pad)
{
    const auto key = std::ranges::find_if(Keys(), [&](const Key& k) { return Pad(k.code) == pad && k.name == name; });
    return key != Keys().end() ? std::optional{key->code} : std::nullopt;
}

struct Profile {
    std::array<std::uint32_t, slots.size()> keys{};
    std::optional<PadLayout> layout;
    bool swapSticks = false;
    bool operator==(const Profile&) const = default;

    Profile()
    {
        for (std::size_t i = 0; i < slots.size(); ++i) keys[i] = slots[i].key;
    }

    // shortcut: a key bound to two controls drives only the first, and a wheel tick on a held control only taps it; the
    // Keybindings page shows the clash. Refuse such binds here if players trip over them.
    std::uint32_t Route(Device& device, std::uint32_t code) const
    {
        const auto it = std::ranges::find(keys, device == Device::kMouse ? code | mouse : code);
        if (it == keys.end()) return 0xFFFFFFFF;
        const auto key = slots[it - keys.begin()].key;
        device = Pad(key) ? Device::kGamepad : key & mouse ? Device::kMouse : Device::kKeyboard;
        return key & ~mouse;
    }

    std::string Hint(std::string_view text, bool pad) const
    {
        if (text.starts_with("Hold ")) return "Hold " + Hint(text.substr(5), pad);
        if (text == "V + wheel") {
            const auto up = Hint("Wheel up", false), down = Hint("Wheel down", false);
            return Hint("V", false) + " + " + (up == "Wheel up" && down == "Wheel down" ? "wheel" : up + "/" + down);
        }
        if (const auto split = text.find(" + "); split != text.npos)
            return Hint(text.substr(0, split), pad) + " + " + Hint(text.substr(split + 3), pad);
        if (pad && swapSticks && (text == "R stick" || text == "L stick" || text == "L stick up" || text == "L stick down"))
            return std::string(text.front() == 'L' ? "R" : "L") + std::string(text.substr(1));
        if (const auto split = text.find(" / "); split != text.npos) {
            const auto left = text.substr(0, split), right = text.substr(split + 3);
            const auto a = Hint(left, pad), b = Hint(pad ? "D-pad " + std::string(right) : std::string(right), pad);
            return pad && a == left && b.starts_with("D-pad ") && b.substr(6) == right ? std::string(text) : a + " / " + b;
        }
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (Pad(slots[i].key) == pad && keys[i] != slots[i].key && Name(slots[i].key) == text) return Name(keys[i]);
        return std::string(text);
    }
};

using Profiles = std::array<Profile, sections.size()>;
}
