#pragma once

#include "jsfx_to_png/jsfx_to_png.hpp"

#include <string>

namespace jsfx_to_png::detail {

Image load_png_file(const std::string& path);

} // namespace jsfx_to_png::detail
