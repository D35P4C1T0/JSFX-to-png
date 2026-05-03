#include "jsfx_to_png/jsfx_to_png.hpp"

#include <cstdint>
#include <iostream>

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "usage: smoke <example.jsfx>\n";
        return 2;
    }

    jsfx_to_png::RenderOptions options;
    options.width = 160;
    options.height = 90;
    options.sliders.push_back({1, 0.75});

    const auto result = jsfx_to_png::render_file(argv[1], options);
    if (result.image.rgba.size() != static_cast<std::size_t>(options.width) * options.height * 4) {
        std::cerr << "unexpected image size\n";
        return 1;
    }

    std::uint64_t sum = 0;
    for (std::uint8_t byte : result.image.rgba)
        sum += byte;
    if (sum == 0) {
        std::cerr << "rendered image is blank\n";
        return 1;
    }

    jsfx_to_png::write_png_file("smoke.png", result.image);

    jsfx_to_png::RenderOptions text_options;
    text_options.width = 0;
    text_options.height = 0;
    const auto text = jsfx_to_png::render_source(
        "desc:Text\n@gfx 120 40\n"
        "gfx_set(0.05,0.05,0.05,1); gfx_rect(0,0,gfx_w,gfx_h);\n"
        "gfx_setfont(1,\"Arial\",12); gfx_set(1,1,1,1); gfx_x=4; gfx_y=4; gfx_drawstr(\"TEXT 123\");\n",
        "text-fixture",
        text_options);
    std::uint64_t text_sum = 0;
    for (std::uint8_t byte : text.image.rgba)
        text_sum += byte;
    if (text_sum == 0 || text.image.width != 120 || text.image.height != 40) {
        std::cerr << "text render fixture failed\n";
        return 1;
    }
    return 0;
}
