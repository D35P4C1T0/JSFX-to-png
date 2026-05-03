#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace jsfx_to_png {

struct Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

struct SliderValue {
    int index = 0;
    double value = 0.0;
};

struct RenderOptions {
    std::uint32_t width = 640;
    std::uint32_t height = 360;
    std::uint32_t frames = 1;
    double sample_rate = 48000.0;
    Color background = {0, 0, 0, 255};
    std::vector<SliderValue> sliders;
};

struct RenderResult {
    Image image;
    std::vector<std::string> warnings;
};

class Error : public std::runtime_error {
public:
    explicit Error(const std::string& message);
};

RenderResult render_file(const std::string& jsfx_path, const RenderOptions& options = {});
RenderResult render_source(
    const std::string& source,
    const std::string& source_name,
    const RenderOptions& options = {});

void write_png_file(const std::string& png_path, const Image& image);
void render_file_to_png(
    const std::string& jsfx_path,
    const std::string& png_path,
    const RenderOptions& options = {});

} // namespace jsfx_to_png
