#include "text_renderer.hpp"

namespace jsfx_to_png::detail {

TextSize measure_text(const std::string& text, double size, bool)
{
    return {text.size() * size * 0.48, size};
}

bool draw_system_text(Image&, int, int, const std::string&, double, bool, double, double, double, double)
{
    return false;
}

} // namespace jsfx_to_png::detail
