#pragma once
// Player-facing text. The plugin points `textSource` at fusionframework::translations::Text at load (the language
// follows Fusion settings); the preview and tests draw the English. The translation table is collected from the
// Text("...") / Format("...", ...) literals, so pass literals; labels that arrive as data go in
// translations/B21_Vehicles.labels.txt.
#include <format>
#include <string>
#include <string_view>

namespace vehicles::i18n {
    inline std::string (*textSource)(std::string_view english){};

    inline std::string Text(std::string_view english) {
        return textSource ? textSource(english) : std::string(english);
    }

    // A translated pattern whose {} fields do not fit the arguments falls back to the English instead of throwing.
    template <class... Args>
    std::string Format(std::string_view english, const Args&... args) {
        try {
            return std::vformat(Text(english), std::make_format_args(args...));
        } catch (const std::format_error&) {
            return std::vformat(english, std::make_format_args(args...));
        }
    }
}
