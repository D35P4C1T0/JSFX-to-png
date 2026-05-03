#pragma once

#include "jsfx_to_png/jsfx_to_png.hpp"

#include <string>
#include <vector>

namespace jsfx_to_png::detail {

std::vector<std::uint8_t> encode_png_rgba(const Image& image);
void write_file_bytes(const std::string& path, const std::vector<std::uint8_t>& bytes);

} // namespace jsfx_to_png::detail
