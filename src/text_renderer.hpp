#pragma once

#include "jsfx_to_png/jsfx_to_png.hpp"

#include <string>

namespace jsfx_to_png::detail {

struct TextSize {
    double width = 0.0;
    double height = 0.0;
};

TextSize measure_text(const std::string& text, double size, bool bold);
bool draw_system_text(
    Image& image,
    int x,
    int y,
    const std::string& text,
    double size,
    bool bold,
    double r,
    double g,
    double b,
    double a);

} // namespace jsfx_to_png::detail
