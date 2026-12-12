#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

// A vehicle's stats as a build terminal lists them, a row each (VehicleStats in VehicleRules.h), and what they compare
// against: a vehicle mod at a bay is weighed by its stats against the fitted vehicle's (`Compared`), and the same rows
// show the change, as FO4's workbench shows a weapon mod's.
namespace vehicles {

struct Stat {
    std::string label;
    std::string value;  // as shown, with its unit
    float amount = 0;   // what a comparison counts
    bool higherIsBetter = true;
    int decimals = 0;  // of the change's text
    std::optional<float> before;  // the fitted vehicle's amount, when compared
    std::string icon;             // a Fusion UI icon key drawn before the value (the fuel's)
    std::string labelIcon;        // one before the label (an ammo row's "stat.ammo")
};

// `candidate`'s rows, each given the amount of `current`'s row of the same label to compare against.
inline std::vector<Stat> Compared(std::vector<Stat> candidate, const std::vector<Stat>& current)
{
    for (auto& stat : candidate)
        if (const auto it = std::ranges::find(current, stat.label, &Stat::label); it != current.end()) stat.before = it->amount;
    return candidate;
}

}  // namespace vehicles
