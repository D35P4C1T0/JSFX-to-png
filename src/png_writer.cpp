#include "png_writer.hpp"

#include <array>
#include <fstream>
#include <stdexcept>

namespace jsfx_to_png::detail {
namespace {

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xff));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xff));
    out.push_back(static_cast<std::uint8_t>(value & 0xff));
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size)
{
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xffffffffu;
}

std::uint32_t adler32(const std::vector<std::uint8_t>& data)
{
    constexpr std::uint32_t mod = 65521;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (std::uint8_t byte : data) {
        a = (a + byte) % mod;
        b = (b + a) % mod;
    }
    return (b << 16) | a;
}

std::vector<std::uint8_t> zlib_store(const std::vector<std::uint8_t>& data)
{
    std::vector<std::uint8_t> out;
    out.reserve(data.size() + data.size() / 65535 * 5 + 16);
    out.push_back(0x78);
    out.push_back(0x01);

    std::size_t offset = 0;
    while (offset < data.size() || data.empty()) {
        const std::size_t remaining = data.size() - offset;
        const std::uint16_t len = static_cast<std::uint16_t>(remaining > 65535 ? 65535 : remaining);
        const bool final_block = offset + len >= data.size();
        out.push_back(final_block ? 0x01 : 0x00);
        out.push_back(static_cast<std::uint8_t>(len & 0xff));
        out.push_back(static_cast<std::uint8_t>((len >> 8) & 0xff));
        const std::uint16_t nlen = static_cast<std::uint16_t>(~len);
        out.push_back(static_cast<std::uint8_t>(nlen & 0xff));
        out.push_back(static_cast<std::uint8_t>((nlen >> 8) & 0xff));
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(offset),
            data.begin() + static_cast<std::ptrdiff_t>(offset + len));
        offset += len;
        if (data.empty())
            break;
    }

    append_u32(out, adler32(data));
    return out;
}

void append_chunk(
    std::vector<std::uint8_t>& png,
    const std::array<char, 4>& type,
    const std::vector<std::uint8_t>& payload)
{
    append_u32(png, static_cast<std::uint32_t>(payload.size()));
    const std::size_t chunk_start = png.size();
    for (char c : type)
        png.push_back(static_cast<std::uint8_t>(c));
    png.insert(png.end(), payload.begin(), payload.end());
    append_u32(png, crc32(png.data() + chunk_start, png.size() - chunk_start));
}

} // namespace

std::vector<std::uint8_t> encode_png_rgba(const Image& image)
{
    if (image.width == 0 || image.height == 0)
        throw Error("image dimensions must be non-zero");
    if (image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4)
        throw Error("image buffer does not match image dimensions");

    std::vector<std::uint8_t> png;
    png.insert(png.end(), {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'});

    std::vector<std::uint8_t> ihdr;
    append_u32(ihdr, image.width);
    append_u32(ihdr, image.height);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    append_chunk(png, {'I', 'H', 'D', 'R'}, ihdr);

    std::vector<std::uint8_t> filtered;
    filtered.reserve(static_cast<std::size_t>(image.height) * (1 + image.width * 4));
    for (std::uint32_t y = 0; y < image.height; ++y) {
        filtered.push_back(0);
        const auto begin = image.rgba.begin() + static_cast<std::ptrdiff_t>(y * image.width * 4);
        filtered.insert(filtered.end(), begin, begin + static_cast<std::ptrdiff_t>(image.width * 4));
    }

    append_chunk(png, {'I', 'D', 'A', 'T'}, zlib_store(filtered));
    append_chunk(png, {'I', 'E', 'N', 'D'}, {});
    return png;
}

void write_file_bytes(const std::string& path, const std::vector<std::uint8_t>& bytes)
{
    std::ofstream file(path, std::ios::binary);
    if (!file)
        throw Error("cannot open output file: " + path);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file)
        throw Error("failed writing output file: " + path);
}

} // namespace jsfx_to_png::detail
