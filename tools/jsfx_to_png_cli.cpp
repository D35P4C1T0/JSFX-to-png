#include "jsfx_to_png/jsfx_to_png.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void usage()
{
    std::cerr
        << "Usage: jsfx-to-png [options] <input.jsfx> <output.png>\n"
        << "Options:\n"
        << "  --width <px>        Output width, default 640\n"
        << "  --height <px>       Output height, default 360\n"
        << "  --size <WxH>        Output size, overrides @gfx dimensions\n"
        << "  --frames <count>    Number of @gfx passes, default 1\n"
        << "  --slider N=VALUE    Override one-based JSFX slider value\n"
        << "  --background RRGGBB Background color, default 000000\n"
        << "  --help              Show this help\n";
}

std::uint32_t parse_u32(const std::string& value, const char* name)
{
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(value.c_str(), &end, 10);
    if (!end || *end != '\0' || parsed == 0)
        throw jsfx_to_png::Error(std::string("invalid ") + name + ": " + value);
    return static_cast<std::uint32_t>(parsed);
}

jsfx_to_png::SliderValue parse_slider(const std::string& value)
{
    const std::size_t equals = value.find('=');
    if (equals == std::string::npos)
        throw jsfx_to_png::Error("slider override must look like N=VALUE");
    return {std::stoi(value.substr(0, equals)), std::stod(value.substr(equals + 1))};
}

void parse_size(const std::string& value, jsfx_to_png::RenderOptions& options)
{
    const std::size_t x = value.find('x');
    const std::size_t upper_x = value.find('X');
    const std::size_t split = x == std::string::npos ? upper_x : x;
    if (split == std::string::npos)
        throw jsfx_to_png::Error("size must look like WxH");
    options.width = parse_u32(value.substr(0, split), "width");
    options.height = parse_u32(value.substr(split + 1), "height");
}

std::uint8_t parse_hex_byte(const std::string& text, std::size_t offset)
{
    return static_cast<std::uint8_t>(std::stoul(text.substr(offset, 2), nullptr, 16));
}

jsfx_to_png::Color parse_color(const std::string& text)
{
    if (text.size() != 6)
        throw jsfx_to_png::Error("background must be six hex digits");
    return {parse_hex_byte(text, 0), parse_hex_byte(text, 2), parse_hex_byte(text, 4), 255};
}

} // namespace

int main(int argc, char** argv)
{
    try {
        jsfx_to_png::RenderOptions options;
        options.width = 0;
        options.height = 0;
        std::string input;
        std::string output;

        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            auto need_value = [&](const char* option) -> std::string {
                if (i + 1 >= argc)
                    throw jsfx_to_png::Error(std::string("missing value for ") + option);
                return argv[++i];
            };

            if (arg == "--help" || arg == "-h") {
                usage();
                return 0;
            }
            if (arg == "--width") {
                options.width = parse_u32(need_value("--width"), "width");
            } else if (arg == "--height") {
                options.height = parse_u32(need_value("--height"), "height");
            } else if (arg == "--size") {
                parse_size(need_value("--size"), options);
            } else if (arg == "--frames") {
                options.frames = parse_u32(need_value("--frames"), "frames");
            } else if (arg == "--slider") {
                options.sliders.push_back(parse_slider(need_value("--slider")));
            } else if (arg == "--background") {
                options.background = parse_color(need_value("--background"));
            } else if (!arg.empty() && arg[0] == '-') {
                throw jsfx_to_png::Error("unknown option: " + arg);
            } else if (input.empty()) {
                input = arg;
            } else if (output.empty()) {
                output = arg;
            } else {
                throw jsfx_to_png::Error("too many positional arguments");
            }
        }

        if (input.empty() || output.empty()) {
            usage();
            return 2;
        }

        const auto result = jsfx_to_png::render_file(input, options);
        jsfx_to_png::write_png_file(output, result.image);
        for (const std::string& warning : result.warnings)
            std::cerr << "warning: " << warning << '\n';
        std::cout << "wrote " << output << " (" << result.image.width << "x" << result.image.height << ")\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
