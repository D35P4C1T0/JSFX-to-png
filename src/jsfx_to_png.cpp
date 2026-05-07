#include "jsfx_to_png/jsfx_to_png.hpp"

#include "png_writer.hpp"
#include "text_renderer.hpp"
#include "image_loader.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <cstdio>

namespace jsfx_to_png {
namespace {

struct SourceModel {
    std::string init;
    std::string slider;
    std::string gfx;
    std::map<int, double> slider_defaults;
    std::map<std::string, double> slider_alias_defaults;
    std::map<int, std::string> slider_aliases;
    std::map<int, std::string> filenames;
    std::uint32_t gfx_width = 0;
    std::uint32_t gfx_height = 0;
};

std::string read_text_file(const std::string& path)
{
    std::ifstream file(path);
    if (!file)
        throw Error("cannot open JSFX file: " + path);
    std::ostringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

std::string trim(std::string text)
{
    auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    text.erase(text.begin(), std::find_if_not(text.begin(), text.end(), is_space));
    text.erase(std::find_if_not(text.rbegin(), text.rend(), is_space).base(), text.end());
    return text;
}

std::string lower_copy(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

std::string strip_line_comment(const std::string& line)
{
    bool in_string = false;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        if (line[i] == '"')
            in_string = !in_string;
        if (!in_string && line[i] == '/' && line[i + 1] == '/')
            return line.substr(0, i);
    }
    return line;
}

std::string strip_block_comments(const std::string& source)
{
    std::string out;
    out.reserve(source.size());
    bool in_string = false;
    bool in_block_comment = false;
    bool in_line_comment = false;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        const char next = i + 1 < source.size() ? source[i + 1] : '\0';
        if (in_line_comment) {
            out += c;
            if (c == '\n')
                in_line_comment = false;
            continue;
        }
        if (in_block_comment) {
            if (c == '*' && next == '/') {
                out += ' ';
                out += ' ';
                ++i;
                in_block_comment = false;
            } else if (c == '\n') {
                out += '\n';
                std::size_t p = i + 1;
                while (p < source.size() && (source[p] == ' ' || source[p] == '\t' || source[p] == '\r'))
                    ++p;
                if (p < source.size() && source[p] == '@')
                    in_block_comment = false;
            } else {
                out += ' ';
            }
            continue;
        }
        if (c == '"') {
            in_string = !in_string;
            out += c;
            continue;
        }
        if (!in_string && c == '/' && next == '/') {
            out += c;
            out += next;
            ++i;
            in_line_comment = true;
            continue;
        }
        if (!in_string && c == '/' && next == '*') {
            out += ' ';
            out += ' ';
            ++i;
            in_block_comment = true;
            continue;
        }
        out += c;
    }
    return out;
}

std::string expand_imports(const std::string& source, const std::filesystem::path& base_path, std::set<std::filesystem::path>& seen, int depth = 0)
{
    if (depth > 16)
        return source;

    std::ostringstream out;
    std::istringstream input(source);
    std::string line;
    while (std::getline(input, line)) {
        const std::string clean = trim(strip_line_comment(line));
        if (clean.rfind("import ", 0) != 0) {
            out << line << '\n';
            continue;
        }

        std::filesystem::path import_path(trim(clean.substr(7)));
        if (import_path.empty())
            continue;
        if (import_path.is_relative() && !base_path.empty())
            import_path = base_path / import_path;
        import_path = import_path.lexically_normal();
        if (!seen.insert(import_path).second)
            continue;

        std::ifstream imported(import_path);
        if (!imported)
            continue;
        std::ostringstream imported_text;
        imported_text << imported.rdbuf();
        out << expand_imports(imported_text.str(), import_path.parent_path(), seen, depth + 1) << '\n';
    }
    return out.str();
}

SourceModel parse_source_model(const std::string& source)
{
    SourceModel model;
    enum class Section { header, init, slider, gfx, other };
    Section section = Section::header;

    std::istringstream input(strip_block_comments(source));
    std::string line;
    while (std::getline(input, line)) {
        const std::string clean = trim(strip_line_comment(line));
        if (!clean.empty() && clean[0] == '@') {
            if (clean.rfind("@init", 0) == 0)
                section = Section::init;
            else if (clean.rfind("@slider", 0) == 0)
                section = Section::slider;
            else if (clean.rfind("@gfx", 0) == 0) {
                section = Section::gfx;
                std::istringstream gfx_decl(clean.substr(4));
                std::uint32_t w = 0;
                std::uint32_t h = 0;
                if (gfx_decl >> w >> h && w > 0 && h > 0) {
                    model.gfx_width = w;
                    model.gfx_height = h;
                }
            }
            else
                section = Section::other;
            continue;
        }

        if (clean.rfind("slider", 0) == 0 && clean.size() > 6 && std::isdigit(static_cast<unsigned char>(clean[6]))) {
            std::size_t p = 6;
            while (p < clean.size() && std::isdigit(static_cast<unsigned char>(clean[p])))
                ++p;
            std::string alias;
            if (p < clean.size() && clean[p] == ':') {
                const std::size_t alias_start = ++p;
                while (p < clean.size() && (std::isalnum(static_cast<unsigned char>(clean[p])) || clean[p] == '_'))
                    ++p;
                alias = clean.substr(alias_start, p - alias_start);
            }
            if (p < clean.size() && clean[p] == '=') {
                const std::size_t value_start = p + 1;
                const std::size_t value_end = clean.find_first_of("<:", value_start);
                try {
                    int index = std::stoi(clean.substr(6, p - 6));
                    double value = std::stod(clean.substr(value_start, value_end == std::string::npos ? std::string::npos : value_end - value_start));
                    if (index >= 1) {
                        model.slider_defaults[index] = value;
                        if (!alias.empty()) {
                            alias = lower_copy(alias);
                            model.slider_alias_defaults[alias] = value;
                            model.slider_aliases[index] = alias;
                        }
                    }
                } catch (...) {
                }
            }
        }
        if (clean.rfind("filename:", 0) == 0) {
            const std::size_t comma = clean.find(',');
            if (comma != std::string::npos) {
                try {
                    const int index = std::stoi(clean.substr(9, comma - 9));
                    const std::string path = trim(clean.substr(comma + 1));
                    if (index >= 0 && !path.empty())
                        model.filenames[index] = path;
                } catch (...) {
                }
            }
        }

        if (section == Section::init)
            model.init += line + '\n';
        else if (section == Section::slider)
            model.slider += line + '\n';
        else if (section == Section::gfx)
            model.gfx += line + '\n';
    }

    return model;
}

enum class TokenKind {
    end,
    number,
    ident,
    string_lit,
    plus,
    minus,
    star,
    slash,
    percent,
    amp,
    pipe,
    caret,
    shift_left,
    shift_right,
    tilde,
    bang,
    equal,
    less,
    greater,
    less_equal,
    greater_equal,
    equal_equal,
    not_equal,
    question,
    colon,
    lparen,
    rparen,
    lbracket,
    rbracket,
    comma,
    semicolon
};

struct Token {
    TokenKind kind = TokenKind::end;
    std::string text;
    double number = 0.0;
    std::size_t start = 0;
    std::size_t end = 0;
};

class Lexer {
public:
    explicit Lexer(std::string text)
        : text_(std::move(text))
    {
    }

    Token next()
    {
        skip_space();
        const std::size_t start = pos_;
        if (pos_ >= text_.size())
            return {TokenKind::end, {}, 0.0, pos_, pos_};

        const char c = text_[pos_];
        if (c == '$' && pos_ + 2 < text_.size() && text_[pos_ + 1] == '\'') {
            pos_ += 2;
            const unsigned char value = static_cast<unsigned char>(text_[pos_]);
            while (pos_ < text_.size() && text_[pos_] != '\'')
                ++pos_;
            if (pos_ < text_.size())
                ++pos_;
            return {TokenKind::number, {}, static_cast<double>(value), start, pos_};
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            const std::size_t start = pos_;
            ++pos_;
            while (pos_ < text_.size()) {
                const char n = text_[pos_];
                if (!std::isdigit(static_cast<unsigned char>(n)) && n != '.' && n != 'e' && n != 'E' && n != '+' && n != '-')
                    break;
                if ((n == '+' || n == '-') && text_[pos_ - 1] != 'e' && text_[pos_ - 1] != 'E')
                    break;
                ++pos_;
            }
            std::string value = text_.substr(start, pos_ - start);
            return {TokenKind::number, value, std::stod(value), start, pos_};
        }

        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '#') {
            const std::size_t start = pos_++;
            while (pos_ < text_.size()) {
                const char n = text_[pos_];
                if (!std::isalnum(static_cast<unsigned char>(n)) && n != '_' && n != '.')
                    break;
                ++pos_;
            }
            return {TokenKind::ident, text_.substr(start, pos_ - start), 0.0, start, pos_};
        }

        if (c == '"') {
            const std::size_t start = ++pos_;
            while (pos_ < text_.size() && text_[pos_] != '"')
                ++pos_;
            std::string value = text_.substr(start, pos_ - start);
            if (pos_ < text_.size())
                ++pos_;
            return {TokenKind::string_lit, value, 0.0, start, pos_};
        }

        ++pos_;
        switch (c) {
        case '+': return {TokenKind::plus, "+", 0.0, start, pos_};
        case '-': return {TokenKind::minus, "-", 0.0, start, pos_};
        case '*': return {TokenKind::star, "*", 0.0, start, pos_};
        case '/': return {TokenKind::slash, "/", 0.0, start, pos_};
        case '%': return {TokenKind::percent, "%", 0.0, start, pos_};
        case '&':
            match('&');
            return {TokenKind::amp, "&", 0.0, start, pos_};
        case '|':
            match('|');
            return {TokenKind::pipe, "|", 0.0, start, pos_};
        case '^': return {TokenKind::caret, "^", 0.0, start, pos_};
        case '~': return {TokenKind::tilde, "~", 0.0, start, pos_};
        case '(': return {TokenKind::lparen, "(", 0.0, start, pos_};
        case ')': return {TokenKind::rparen, ")", 0.0, start, pos_};
        case '[': return {TokenKind::lbracket, "[", 0.0, start, pos_};
        case ']': return {TokenKind::rbracket, "]", 0.0, start, pos_};
        case ',': return {TokenKind::comma, ",", 0.0, start, pos_};
        case ';': return {TokenKind::semicolon, ";", 0.0, start, pos_};
        case '?': return {TokenKind::question, "?", 0.0, start, pos_};
        case ':': return {TokenKind::colon, ":", 0.0, start, pos_};
        case '<':
            if (match('<')) return {TokenKind::shift_left, "<<", 0.0, start, pos_};
            if (match('=')) return {TokenKind::less_equal, "<=", 0.0, start, pos_};
            return {TokenKind::less, "<", 0.0, start, pos_};
        case '>':
            if (match('>')) return {TokenKind::shift_right, ">>", 0.0, start, pos_};
            if (match('=')) return {TokenKind::greater_equal, ">=", 0.0, start, pos_};
            return {TokenKind::greater, ">", 0.0, start, pos_};
        case '=':
            if (match('=')) return {TokenKind::equal_equal, "==", 0.0, start, pos_};
            return {TokenKind::equal, "=", 0.0, start, pos_};
        case '!':
            if (match('=')) return {TokenKind::not_equal, "!=", 0.0, start, pos_};
            return {TokenKind::bang, "!", 0.0, start, pos_};
        default:
            break;
        }
        return next();
    }

    const std::string& text() const { return text_; }
    void set_pos(std::size_t pos) { pos_ = std::min(pos, text_.size()); }

private:
    bool match(char c)
    {
        if (pos_ >= text_.size() || text_[pos_] != c)
            return false;
        ++pos_;
        return true;
    }

    void skip_space()
    {
        while (pos_ < text_.size()) {
            if (std::isspace(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
                continue;
            }
            if (pos_ + 1 < text_.size() && text_[pos_] == '/' && text_[pos_ + 1] == '/') {
                pos_ += 2;
                while (pos_ < text_.size() && text_[pos_] != '\n')
                    ++pos_;
                continue;
            }
            break;
        }
    }

    std::string text_;
    std::size_t pos_ = 0;
};

struct State {
    Image image;
    std::map<int, Image> images;
    std::map<std::string, double> vars;
    std::map<std::string, std::string> strings;
    std::map<int, std::string> slider_aliases;
    int dest = -1;
    double r = 1.0;
    double g = 1.0;
    double b = 1.0;
    double a = 1.0;

    Image& target()
    {
        auto image = images.find(dest);
        return dest >= 0 && image != images.end() ? image->second : this->image;
    }

    const Image& target() const
    {
        auto image = images.find(dest);
        return dest >= 0 && image != images.end() ? image->second : this->image;
    }
};

struct Arg {
    double number = 0.0;
    std::string text;
    std::string symbol;
    bool is_text = false;
};

std::uint8_t byte_from_unit(double value)
{
    return static_cast<std::uint8_t>(std::clamp(std::lround(value * 255.0), 0l, 255l));
}

int round_to_int(double value)
{
    return static_cast<int>(std::lround(value));
}

void blend_pixel(State& state, int x, int y)
{
    Image& image = state.target();
    if (x < 0 || y < 0 || x >= static_cast<int>(image.width) || y >= static_cast<int>(image.height))
        return;
    auto* pixel = image.rgba.data() + (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
    const double alpha = std::clamp(state.a, 0.0, 1.0);
    if ((static_cast<int>(std::lround(state.vars["gfx_mode"])) & 1) != 0) {
        pixel[0] = static_cast<std::uint8_t>(std::min(255.0, pixel[0] + byte_from_unit(state.r) * alpha));
        pixel[1] = static_cast<std::uint8_t>(std::min(255.0, pixel[1] + byte_from_unit(state.g) * alpha));
        pixel[2] = static_cast<std::uint8_t>(std::min(255.0, pixel[2] + byte_from_unit(state.b) * alpha));
        pixel[3] = 255;
        return;
    }
    const double inv = 1.0 - alpha;
    pixel[0] = static_cast<std::uint8_t>(byte_from_unit(state.r) * alpha + pixel[0] * inv);
    pixel[1] = static_cast<std::uint8_t>(byte_from_unit(state.g) * alpha + pixel[1] * inv);
    pixel[2] = static_cast<std::uint8_t>(byte_from_unit(state.b) * alpha + pixel[2] * inv);
    pixel[3] = 255;
}

std::array<double, 3> get_pixel_rgb(const State& state, int x, int y)
{
    const Image& image = state.target();
    if (x < 0 || y < 0 || x >= static_cast<int>(image.width) || y >= static_cast<int>(image.height))
        return {0.0, 0.0, 0.0};
    const auto* pixel = image.rgba.data() + (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
    return {pixel[0] / 255.0, pixel[1] / 255.0, pixel[2] / 255.0};
}

void fill_rect(State& state, int x, int y, int w, int h)
{
    if (w < 0) {
        x += w;
        w = -w;
    }
    if (h < 0) {
        y += h;
        h = -h;
    }
    const Image& image = state.target();
    const int x2 = std::min<int>(x + w, image.width);
    const int y2 = std::min<int>(y + h, image.height);
    for (int py = std::max(0, y); py < y2; ++py)
        for (int px = std::max(0, x); px < x2; ++px)
            blend_pixel(state, px, py);
}

void grad_rect(State& state, int x, int y, int w, int h, double r, double g, double b, double a,
    double drdx, double dgdx, double dbdx, double dadx, double drdy, double dgdy, double dbdy, double dady)
{
    const double old_r = state.r;
    const double old_g = state.g;
    const double old_b = state.b;
    const double old_a = state.a;
    if (w < 0) {
        x += w;
        w = -w;
    }
    if (h < 0) {
        y += h;
        h = -h;
    }
    const Image& image = state.target();
    const int x2 = std::min<int>(x + w, image.width);
    const int y2 = std::min<int>(y + h, image.height);
    for (int py = std::max(0, y); py < y2; ++py) {
        for (int px = std::max(0, x); px < x2; ++px) {
            const double ox = px - x;
            const double oy = py - y;
            state.r = r + drdx * ox + drdy * oy;
            state.g = g + dgdx * ox + dgdy * oy;
            state.b = b + dbdx * ox + dbdy * oy;
            state.a = a + dadx * ox + dady * oy;
            blend_pixel(state, px, py);
        }
    }
    state.r = old_r;
    state.g = old_g;
    state.b = old_b;
    state.a = old_a;
}

void muladd_rect(State& state, int x, int y, int w, int h,
    double mr, double mg, double mb, double ma, double ar, double ag, double ab, double aa)
{
    if (w < 0) {
        x += w;
        w = -w;
    }
    if (h < 0) {
        y += h;
        h = -h;
    }
    Image& image = state.target();
    const int x2 = std::min<int>(x + w, image.width);
    const int y2 = std::min<int>(y + h, image.height);
    for (int py = std::max(0, y); py < y2; ++py) {
        for (int px = std::max(0, x); px < x2; ++px) {
            auto* pixel = image.rgba.data() + (static_cast<std::size_t>(py) * image.width + static_cast<std::size_t>(px)) * 4;
            pixel[0] = byte_from_unit(pixel[0] / 255.0 * mr + ar);
            pixel[1] = byte_from_unit(pixel[1] / 255.0 * mg + ag);
            pixel[2] = byte_from_unit(pixel[2] / 255.0 * mb + ab);
            pixel[3] = byte_from_unit(pixel[3] / 255.0 * ma + aa);
        }
    }
}

void blit_image(State& state, const Image& src, int dst_x, int dst_y, double scale, int src_x, int src_y, int src_w, int src_h)
{
    if (src.rgba.empty() || src.width == 0 || src.height == 0)
        return;
    if (scale == 0.0)
        return;
    if (src_w == 0)
        src_w = static_cast<int>(src.width);
    if (src_h == 0)
        src_h = static_cast<int>(src.height);
    if (src_w < 0) {
        src_x += src_w;
        src_w = -src_w;
    }
    if (src_h < 0) {
        src_y += src_h;
        src_h = -src_h;
    }
    const int out_w = std::max(1, round_to_int(src_w * std::abs(scale)));
    const int out_h = std::max(1, round_to_int(src_h * std::abs(scale)));
    Image& dst = state.target();
    const double alpha = std::clamp(state.a, 0.0, 1.0);
    for (int y = 0; y < out_h; ++y) {
        const int sy = src_y + std::clamp(static_cast<int>(y / std::abs(scale)), 0, src_h - 1);
        if (sy < 0 || sy >= static_cast<int>(src.height))
            continue;
        const int dy = dst_y + y;
        if (dy < 0 || dy >= static_cast<int>(dst.height))
            continue;
        for (int x = 0; x < out_w; ++x) {
            const int sx = src_x + std::clamp(static_cast<int>(x / std::abs(scale)), 0, src_w - 1);
            if (sx < 0 || sx >= static_cast<int>(src.width))
                continue;
            const int dx = dst_x + x;
            if (dx < 0 || dx >= static_cast<int>(dst.width))
                continue;
            const auto* sp = src.rgba.data() + (static_cast<std::size_t>(sy) * src.width + static_cast<std::size_t>(sx)) * 4;
            auto* dp = dst.rgba.data() + (static_cast<std::size_t>(dy) * dst.width + static_cast<std::size_t>(dx)) * 4;
            const double sa = sp[3] / 255.0 * alpha;
            if ((static_cast<int>(std::lround(state.vars["gfx_mode"])) & 1) != 0) {
                dp[0] = static_cast<std::uint8_t>(std::min(255.0, dp[0] + sp[0] * sa));
                dp[1] = static_cast<std::uint8_t>(std::min(255.0, dp[1] + sp[1] * sa));
                dp[2] = static_cast<std::uint8_t>(std::min(255.0, dp[2] + sp[2] * sa));
                dp[3] = 255;
                continue;
            }
            const double inv = 1.0 - sa;
            dp[0] = static_cast<std::uint8_t>(sp[0] * sa + dp[0] * inv);
            dp[1] = static_cast<std::uint8_t>(sp[1] * sa + dp[1] * inv);
            dp[2] = static_cast<std::uint8_t>(sp[2] * sa + dp[2] * inv);
            dp[3] = static_cast<std::uint8_t>(255.0 * (sa + dp[3] / 255.0 * inv));
        }
    }
}

void blit_image_rect(State& state, const Image& src, int src_x, int src_y, int src_w, int src_h,
    int dst_x, int dst_y, int dst_w, int dst_h)
{
    if (src.rgba.empty() || src.width == 0 || src.height == 0 || dst_w == 0 || dst_h == 0)
        return;
    if (src_w == 0)
        src_w = static_cast<int>(src.width);
    if (src_h == 0)
        src_h = static_cast<int>(src.height);
    if (src_w < 0) {
        src_x += src_w;
        src_w = -src_w;
    }
    if (src_h < 0) {
        src_y += src_h;
        src_h = -src_h;
    }
    if (dst_w < 0) {
        dst_x += dst_w;
        dst_w = -dst_w;
    }
    if (dst_h < 0) {
        dst_y += dst_h;
        dst_h = -dst_h;
    }

    Image& dst = state.target();
    const double alpha = std::clamp(state.a, 0.0, 1.0);
    for (int y = 0; y < dst_h; ++y) {
        const int sy = src_y + std::clamp(static_cast<int>(static_cast<double>(y) * src_h / std::max(1, dst_h)), 0, src_h - 1);
        if (sy < 0 || sy >= static_cast<int>(src.height))
            continue;
        const int dy = dst_y + y;
        if (dy < 0 || dy >= static_cast<int>(dst.height))
            continue;
        for (int x = 0; x < dst_w; ++x) {
            const int sx = src_x + std::clamp(static_cast<int>(static_cast<double>(x) * src_w / std::max(1, dst_w)), 0, src_w - 1);
            if (sx < 0 || sx >= static_cast<int>(src.width))
                continue;
            const int dx = dst_x + x;
            if (dx < 0 || dx >= static_cast<int>(dst.width))
                continue;
            const auto* sp = src.rgba.data() + (static_cast<std::size_t>(sy) * src.width + static_cast<std::size_t>(sx)) * 4;
            auto* dp = dst.rgba.data() + (static_cast<std::size_t>(dy) * dst.width + static_cast<std::size_t>(dx)) * 4;
            const double sa = sp[3] / 255.0 * alpha;
            if ((static_cast<int>(std::lround(state.vars["gfx_mode"])) & 1) != 0) {
                dp[0] = static_cast<std::uint8_t>(std::min(255.0, dp[0] + sp[0] * sa));
                dp[1] = static_cast<std::uint8_t>(std::min(255.0, dp[1] + sp[1] * sa));
                dp[2] = static_cast<std::uint8_t>(std::min(255.0, dp[2] + sp[2] * sa));
                dp[3] = 255;
                continue;
            }
            const double inv = 1.0 - sa;
            dp[0] = static_cast<std::uint8_t>(sp[0] * sa + dp[0] * inv);
            dp[1] = static_cast<std::uint8_t>(sp[1] * sa + dp[1] * inv);
            dp[2] = static_cast<std::uint8_t>(sp[2] * sa + dp[2] * inv);
            dp[3] = static_cast<std::uint8_t>(255.0 * (sa + dp[3] / 255.0 * inv));
        }
    }
}

std::pair<double, double> image_dimensions(const State& state, int image_index)
{
    if (image_index < 0)
        return {static_cast<double>(state.image.width), static_cast<double>(state.image.height)};
    auto image = state.images.find(image_index);
    if (image == state.images.end())
        return {0.0, 0.0};
    return {static_cast<double>(image->second.width), static_cast<double>(image->second.height)};
}

void blur_rect(State& state, int x0, int y0, int x1, int y1)
{
    Image& image = state.target();
    if (image.rgba.empty() || image.width == 0 || image.height == 0)
        return;
    const int left = std::clamp(std::min(x0, x1), 0, static_cast<int>(image.width));
    const int right = std::clamp(std::max(x0, x1), 0, static_cast<int>(image.width));
    const int top = std::clamp(std::min(y0, y1), 0, static_cast<int>(image.height));
    const int bottom = std::clamp(std::max(y0, y1), 0, static_cast<int>(image.height));
    if (right - left <= 1 || bottom - top <= 1)
        return;

    Image before = image;
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            int sum[4]{};
            int count = 0;
            for (int oy = -1; oy <= 1; ++oy) {
                const int sy = std::clamp(y + oy, top, bottom - 1);
                for (int ox = -1; ox <= 1; ++ox) {
                    const int sx = std::clamp(x + ox, left, right - 1);
                    const auto* sp = before.rgba.data() + (static_cast<std::size_t>(sy) * before.width + static_cast<std::size_t>(sx)) * 4;
                    sum[0] += sp[0];
                    sum[1] += sp[1];
                    sum[2] += sp[2];
                    sum[3] += sp[3];
                    ++count;
                }
            }
            auto* dp = image.rgba.data() + (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
            dp[0] = static_cast<std::uint8_t>(sum[0] / count);
            dp[1] = static_cast<std::uint8_t>(sum[1] / count);
            dp[2] = static_cast<std::uint8_t>(sum[2] / count);
            dp[3] = static_cast<std::uint8_t>(sum[3] / count);
        }
    }
}

void stroke_rect(State& state, int x, int y, int w, int h)
{
    for (int px = x; px < x + w; ++px) {
        blend_pixel(state, px, y);
        blend_pixel(state, px, y + h - 1);
    }
    for (int py = y; py < y + h; ++py) {
        blend_pixel(state, x, py);
        blend_pixel(state, x + w - 1, py);
    }
}

void line(State& state, int x0, int y0, int x1, int y1)
{
    const int dx = std::abs(x1 - x0);
    const int sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0);
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        blend_pixel(state, x0, y0);
        if (x0 == x1 && y0 == y1)
            break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void circle(State& state, int cx, int cy, int radius, bool filled)
{
    if (radius <= 0)
        return;
    for (int y = -radius; y <= radius; ++y) {
        for (int x = -radius; x <= radius; ++x) {
            const int d = x * x + y * y;
            if ((filled && d <= radius * radius) || (!filled && std::abs(d - radius * radius) < radius))
                blend_pixel(state, cx + x, cy + y);
        }
    }
}

void triangle(State& state, int x1, int y1, int x2, int y2, int x3, int y3, bool filled)
{
    if (!filled) {
        line(state, x1, y1, x2, y2);
        line(state, x2, y2, x3, y3);
        line(state, x3, y3, x1, y1);
        return;
    }
    const int min_x = std::min({x1, x2, x3});
    const int max_x = std::max({x1, x2, x3});
    const int min_y = std::min({y1, y2, y3});
    const int max_y = std::max({y1, y2, y3});
    const auto edge = [](int ax, int ay, int bx, int by, int px, int py) {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    };
    for (int y = min_y; y <= max_y; ++y) {
        for (int x = min_x; x <= max_x; ++x) {
            const int a = edge(x1, y1, x2, y2, x, y);
            const int b = edge(x2, y2, x3, y3, x, y);
            const int c = edge(x3, y3, x1, y1, x, y);
            if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))
                blend_pixel(state, x, y);
        }
    }
}

void round_rect(State& state, int x, int y, int w, int h, int radius, bool filled)
{
    radius = std::max(0, std::min(radius, std::min(std::abs(w), std::abs(h)) / 2));
    if (radius == 0) {
        if (filled)
            fill_rect(state, x, y, w, h);
        else
            stroke_rect(state, x, y, w, h);
        return;
    }
    auto contains = [&](int px, int py, int inset) {
        const int left = x + inset;
        const int top = y + inset;
        const int right = x + w - 1 - inset;
        const int bottom = y + h - 1 - inset;
        const int r = std::max(0, radius - inset);
        if (px < left || px > right || py < top || py > bottom)
            return false;
        const int cx = px < left + r ? left + r : (px > right - r ? right - r : px);
        const int cy = py < top + r ? top + r : (py > bottom - r ? bottom - r : py);
        const int dx = px - cx;
        const int dy = py - cy;
        return dx * dx + dy * dy <= r * r;
    };
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            if (!contains(px, py, 0))
                continue;
            if (filled || !contains(px, py, 1))
                blend_pixel(state, px, py);
        }
    }
}

void arc(State& state, int cx, int cy, int radius, double start, double end)
{
    const int steps = std::max(12, static_cast<int>(std::abs(end - start) * radius));
    int prev_x = cx + static_cast<int>(std::lround(std::cos(start) * radius));
    int prev_y = cy + static_cast<int>(std::lround(std::sin(start) * radius));
    for (int i = 1; i <= steps; ++i) {
        const double t = start + (end - start) * (static_cast<double>(i) / steps);
        const int x = cx + static_cast<int>(std::lround(std::cos(t) * radius));
        const int y = cy + static_cast<int>(std::lround(std::sin(t) * radius));
        line(state, prev_x, prev_y, x, y);
        prev_x = x;
        prev_y = y;
    }
}

class Executor {
public:
    explicit Executor(State& state)
        : state_(state)
    {
    }

    void register_functions(const std::string& code)
    {
        (void)extract_functions(code);
    }

    bool has_function(const std::string& name) const
    {
        return functions_.find(lower_copy(name)) != functions_.end();
    }

    void run(const std::string& code)
    {
        lexer_ = std::make_unique<Lexer>(extract_functions(code));
        next();
        while (token_.kind != TokenKind::end) {
            statement();
            if (token_.kind == TokenKind::semicolon)
                next();
        }
    }

private:
    static constexpr int max_interpreter_iterations = 5000;

    struct UserFunction {
        std::vector<std::string> params;
        std::string body;
    };

    static bool is_ident_char(char c)
    {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '#' || c == '.';
    }

    static std::size_t skip_ws(const std::string& text, std::size_t pos)
    {
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
            ++pos;
        return pos;
    }

    static std::size_t matching_paren(const std::string& text, std::size_t open)
    {
        int depth = 0;
        bool in_string = false;
        for (std::size_t i = open; i < text.size(); ++i) {
            if (text[i] == '"')
                in_string = !in_string;
            if (in_string)
                continue;
            if (text[i] == '(')
                ++depth;
            else if (text[i] == ')' && --depth == 0)
                return i;
        }
        return std::string::npos;
    }

    static std::vector<std::string> split_names(const std::string& text)
    {
        std::vector<std::string> names;
        std::string item;
        for (char c : text) {
            if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
                item = trim(std::move(item));
                if (!item.empty())
                    names.push_back(lower_copy(item));
                item.clear();
            } else {
                item += c;
            }
        }
        item = trim(std::move(item));
        if (!item.empty())
            names.push_back(lower_copy(item));
        return names;
    }

    static std::string function_key(const std::string& name)
    {
        std::string key = lower_copy(name);
        const std::size_t dot = key.rfind('.');
        if (dot != std::string::npos)
            key = key.substr(dot + 1);
        return key;
    }

    static std::string instance_key(const std::string& name)
    {
        std::string key = lower_copy(name);
        const std::size_t dot = key.rfind('.');
        return dot == std::string::npos ? std::string() : key.substr(0, dot);
    }

    static bool simple_expression_body(std::string body)
    {
        body = trim(std::move(body));
        while (!body.empty() && body.back() == ';')
            body.pop_back();
        body = trim(std::move(body));
        if (body.empty())
            return false;
        int depth = 0;
        bool in_string = false;
        for (std::size_t i = 0; i < body.size(); ++i) {
            const char c = body[i];
            if (c == '"') {
                in_string = !in_string;
                continue;
            }
            if (in_string)
                continue;
            if (c == '(' || c == '[')
                ++depth;
            else if ((c == ')' || c == ']') && depth > 0)
                --depth;
            else if (depth == 0 && c == ';')
                return false;
            else if (depth == 0 && c == '=') {
                const char prev = i > 0 ? body[i - 1] : '\0';
                const char next = i + 1 < body.size() ? body[i + 1] : '\0';
                if (prev != '<' && prev != '>' && prev != '!' && prev != '=' && next != '=')
                    return false;
            }
        }
        return true;
    }

    double eval_inline_expression(std::string code)
    {
        code = trim(std::move(code));
        while (!code.empty() && code.back() == ';')
            code.pop_back();
        auto saved = std::move(lexer_);
        const Token saved_token = token_;
        lexer_ = std::make_unique<Lexer>(code);
        next();
        const double value = expression();
        lexer_ = std::move(saved);
        token_ = saved_token;
        return value;
    }

    std::string extract_functions(const std::string& code)
    {
        std::string out;
        std::size_t pos = 0;
        while (pos < code.size()) {
            const std::size_t found = code.find("function", pos);
            if (found == std::string::npos) {
                out.append(code.substr(pos));
                break;
            }
            const bool left_ok = found == 0 || !is_ident_char(code[found - 1]);
            const bool right_ok = found + 8 >= code.size() || !is_ident_char(code[found + 8]);
            if (!left_ok || !right_ok) {
                out.append(code.substr(pos, found + 8 - pos));
                pos = found + 8;
                continue;
            }

            out.append(code.substr(pos, found - pos));
            std::size_t p = skip_ws(code, found + 8);
            const std::size_t name_start = p;
            while (p < code.size() && is_ident_char(code[p]))
                ++p;
            const std::string name = lower_copy(code.substr(name_start, p - name_start));
            p = skip_ws(code, p);
            if (name.empty() || p >= code.size() || code[p] != '(') {
                pos = found + 8;
                continue;
            }
            const std::size_t params_end = matching_paren(code, p);
            if (params_end == std::string::npos)
                break;
            UserFunction fn;
            fn.params = split_names(code.substr(p + 1, params_end - p - 1));
            p = skip_ws(code, params_end + 1);
            for (;;) {
                const bool has_local = code.compare(p, 5, "local") == 0;
                const bool has_instance = code.compare(p, 8, "instance") == 0;
                if (!has_local && !has_instance)
                    break;
                p = skip_ws(code, p + (has_local ? 5 : 8));
                if (p >= code.size() || code[p] != '(')
                    break;
                const std::size_t vars_end = matching_paren(code, p);
                if (vars_end == std::string::npos)
                    break;
                p = skip_ws(code, vars_end + 1);
            }
            if (p >= code.size() || code[p] != '(') {
                pos = p;
                continue;
            }
            const std::size_t body_end = matching_paren(code, p);
            if (body_end == std::string::npos)
                break;
            fn.body = code.substr(p + 1, body_end - p - 1);
            functions_[name] = std::move(fn);
            pos = body_end + 1;
            if (pos < code.size() && code[pos] == ';')
                ++pos;
        }
        return out;
    }

    void next()
    {
        token_ = lexer_->next();
    }

    bool accept(TokenKind kind)
    {
        if (token_.kind != kind)
            return false;
        next();
        return true;
    }

    static bool is_comparison(TokenKind kind)
    {
        return kind == TokenKind::less || kind == TokenKind::greater || kind == TokenKind::less_equal
            || kind == TokenKind::greater_equal || kind == TokenKind::equal_equal || kind == TokenKind::not_equal;
    }

    static double compare_values(double lhs, TokenKind op, double rhs)
    {
        switch (op) {
        case TokenKind::less: return lhs < rhs ? 1.0 : 0.0;
        case TokenKind::greater: return lhs > rhs ? 1.0 : 0.0;
        case TokenKind::less_equal: return lhs <= rhs ? 1.0 : 0.0;
        case TokenKind::greater_equal: return lhs >= rhs ? 1.0 : 0.0;
        case TokenKind::equal_equal: return lhs == rhs ? 1.0 : 0.0;
        case TokenKind::not_equal: return lhs != rhs ? 1.0 : 0.0;
        default: return 0.0;
        }
    }

    void ternary_statement(double cond)
    {
        while (token_.kind != TokenKind::question && token_.kind != TokenKind::semicolon
            && token_.kind != TokenKind::colon && token_.kind != TokenKind::end)
            next();
        if (accept(TokenKind::question)) {
            if (cond != 0.0) {
                statement();
                if (accept(TokenKind::colon))
                    skip_statement();
            } else {
                skip_statement();
                if (accept(TokenKind::colon))
                    statement();
            }
        }
    }

    void statement()
    {
        if (accept(TokenKind::lparen)) {
            while (token_.kind != TokenKind::rparen && token_.kind != TokenKind::end) {
                statement();
                if (token_.kind == TokenKind::semicolon)
                    next();
            }
            accept(TokenKind::rparen);
            return;
        }
        if (accept(TokenKind::rparen))
            return;
        if (token_.kind != TokenKind::ident) {
            next();
            return;
        }

        const std::string name = lower_copy(token_.text);
        next();
        if (name == "loop" && accept(TokenKind::lparen)) {
            loop_statement();
            return;
        }
        if (name == "while" && accept(TokenKind::lparen)) {
            while_statement();
            return;
        }
        const std::string target = variable_key(name);
        if (token_.kind == TokenKind::plus || token_.kind == TokenKind::minus) {
            const TokenKind op = token_.kind;
            next();
            if (accept(TokenKind::equal)) {
                const double rhs = expression();
                state_.vars[target] = value_of(target) + (op == TokenKind::plus ? rhs : -rhs);
                sync_color_from_vars();
                return;
            }
        }
        if (is_comparison(token_.kind)) {
            const TokenKind op = token_.kind;
            next();
            const double lhs = value_of(target);
            const double rhs = additive();
            ternary_statement(compare_values(lhs, op, rhs));
            return;
        }
        if (token_.kind == TokenKind::question) {
            const bool cond = value_of(target) != 0.0;
            next();
            if (cond) {
                statement();
                if (accept(TokenKind::colon))
                    skip_statement();
            } else {
                skip_statement();
                if (accept(TokenKind::colon))
                    statement();
            }
            return;
        }
        if (accept(TokenKind::equal)) {
            assign(target);
            return;
        }
        if (accept(TokenKind::lparen)) {
            std::vector<Arg> args;
            if (token_.kind != TokenKind::rparen) {
                do {
                    args.push_back(parse_call_arg(name));
                } while (accept(TokenKind::comma));
            }
            accept(TokenKind::rparen);
            if (name == "slider" && accept(TokenKind::equal)) {
                const int idx = args.empty() ? 0 : static_cast<int>(std::lround(args[0].number));
                const double value = expression();
                if (idx > 0) {
                    state_.vars["slider" + std::to_string(idx)] = value;
                    auto alias = state_.slider_aliases.find(idx);
                    if (alias != state_.slider_aliases.end())
                        state_.vars[alias->second] = value;
                }
                return;
            }
            if (is_comparison(token_.kind)) {
                const double lhs = function(name, numbers(args));
                const TokenKind op = token_.kind;
                next();
                const double rhs = additive();
                ternary_statement(compare_values(lhs, op, rhs));
                return;
            }
            if (token_.kind == TokenKind::question) {
                const bool cond = function(name, numbers(args)) != 0.0;
                next();
                if (cond) {
                    statement();
                    if (accept(TokenKind::colon))
                        skip_statement();
                } else {
                    skip_statement();
                    if (accept(TokenKind::colon))
                        statement();
                }
                return;
            }
            call(name, args);
        }
    }

    void assign(const std::string& name)
    {
        if (token_.kind == TokenKind::string_lit) {
            state_.strings[name] = token_.text;
            next();
            return;
        }

        std::vector<std::string> targets{name};
        while (token_.kind == TokenKind::ident) {
            const std::size_t rewind = token_.start;
            const std::string next_name = lower_copy(token_.text);
            next();
            const std::string next_target = variable_key(next_name);
            if (accept(TokenKind::equal)) {
                targets.push_back(next_target);
                continue;
            }
            lexer_->set_pos(rewind);
            next();
            break;
        }

        const double value = bitwise_or();
        if (accept(TokenKind::question)) {
            const std::string when_true = string_expression();
            std::string when_false;
            if (accept(TokenKind::colon))
                when_false = string_expression();
            state_.strings[name] = value != 0.0 ? when_true : when_false;
            return;
        }

        for (const std::string& target : targets)
            state_.vars[target] = value;
        if (name == "gfx_dest")
            state_.dest = static_cast<int>(std::lround(value));
        sync_color_from_vars();
    }

    std::string variable_key(const std::string& name)
    {
        std::string key = lower_copy(name);
        if (!instance_stack_.empty() && key.rfind("this.", 0) == 0)
            key = instance_stack_.back() + key.substr(4);
        if (!accept(TokenKind::lbracket))
            return key;
        const double index = expression();
        accept(TokenKind::rbracket);
        return key + "[" + std::to_string(static_cast<long long>(std::llround(index))) + "]";
    }

    std::string capture_until_current_call_end()
    {
        const std::string& text = lexer_->text();
        const std::size_t body_start = token_.start;
        std::size_t pos = body_start;
        int depth = 0;
        bool in_string = false;
        for (; pos < text.size(); ++pos) {
            const char c = text[pos];
            if (c == '"') {
                in_string = !in_string;
                continue;
            }
            if (in_string)
                continue;
            if (c == '(' || c == '[') {
                ++depth;
            } else if (c == ')' || c == ']') {
                if (depth == 0 && c == ')')
                    break;
                if (depth > 0)
                    --depth;
            }
        }
        const std::string body = pos > body_start ? text.substr(body_start, pos - body_start) : std::string();
        lexer_->set_pos(pos < text.size() ? pos + 1 : pos);
        next();
        return body;
    }

    void run_inline_code(const std::string& code)
    {
        auto saved = std::move(lexer_);
        const Token saved_token = token_;
        lexer_ = std::make_unique<Lexer>(code);
        next();
        while (token_.kind != TokenKind::end) {
            statement();
            if (token_.kind == TokenKind::semicolon)
                next();
        }
        lexer_ = std::move(saved);
        token_ = saved_token;
    }

    void loop_statement()
    {
        const int count = std::clamp(static_cast<int>(std::llround(expression())), 0, max_interpreter_iterations);
        accept(TokenKind::comma);
        const std::string body = capture_until_current_call_end();
        const bool has_dmach_guard = body.find("dmach") != std::string::npos;
        for (int i = 0; i < count; ++i) {
            run_inline_code(body);
            if (has_dmach_guard && value_of("dmach") == 0.0)
                break;
        }
    }

    void while_statement()
    {
        const std::string& text = lexer_->text();
        const std::size_t condition_start = token_.start;
        (void)expression();
        const std::size_t condition_end = token_.start;
        if (!accept(TokenKind::rparen))
            return;
        const std::string condition = text.substr(condition_start, condition_end - condition_start);
        if (!accept(TokenKind::lparen))
            return;
        const std::string body = capture_until_current_call_end();
        for (int guard = 0; guard < max_interpreter_iterations; ++guard) {
            auto saved = std::move(lexer_);
            const Token saved_token = token_;
            lexer_ = std::make_unique<Lexer>(condition);
            next();
            const double keep_going = expression();
            lexer_ = std::move(saved);
            token_ = saved_token;
            if (keep_going == 0.0)
                break;
            run_inline_code(body);
        }
    }

    std::string string_expression()
    {
        if (token_.kind == TokenKind::string_lit) {
            std::string value = token_.text;
            next();
            return value;
        }
        if (token_.kind == TokenKind::ident) {
            const std::string name = lower_copy(token_.text);
            auto str = state_.strings.find(name);
            if (str != state_.strings.end()) {
                next();
                return str->second;
            }
        }

        const double value = bitwise_or();
        if (accept(TokenKind::question)) {
            std::string when_true = string_expression();
            std::string when_false;
            if (accept(TokenKind::colon))
                when_false = string_expression();
            return value != 0.0 ? when_true : when_false;
        }
        return format_number(value, 2);
    }

    Arg parse_call_arg(const std::string& callee)
    {
        const bool string_aware = callee == "gfx_drawstr" || callee == "gfx_measurestr"
            || callee == "gfx_printf" || callee == "sprintf" || callee == "strcpy";
        const bool output_aware = callee == "gfx_measurestr" || callee == "gfx_getpixel"
            || callee == "gfx_blitext" || callee == "gfx_getimgdim";
        if (token_.kind == TokenKind::string_lit) {
            Arg arg;
            arg.is_text = true;
            arg.text = token_.text;
            next();
            return arg;
        }
        if ((string_aware || output_aware) && token_.kind == TokenKind::ident) {
            const std::string name = lower_copy(token_.text);
            next();
            const std::string symbol = variable_key(name);
            Arg arg;
            arg.symbol = symbol;
            auto str = state_.strings.find(symbol);
            if (str != state_.strings.end()) {
                arg.is_text = true;
                arg.text = str->second;
            } else if (!symbol.empty() && symbol[0] == '#') {
                arg.is_text = true;
                arg.text = state_.strings[symbol];
            } else {
                arg.number = value_of(symbol);
                arg.text = format_number(arg.number, 2);
            }
            return arg;
        }
        Arg arg;
        arg.number = expression();
        return arg;
    }

    static std::vector<double> numbers(const std::vector<Arg>& args)
    {
        std::vector<double> out;
        out.reserve(args.size());
        for (const Arg& arg : args)
            out.push_back(arg.number);
        return out;
    }

    void skip_statement()
    {
        int depth = 0;
        while (token_.kind != TokenKind::end) {
            if (depth == 0 && (token_.kind == TokenKind::semicolon || token_.kind == TokenKind::colon))
                return;
            if (token_.kind == TokenKind::lparen)
                ++depth;
            else if (token_.kind == TokenKind::rparen) {
                if (depth == 0)
                    return;
                --depth;
            }
            next();
        }
    }

    double expression()
    {
        double value = bitwise_or();
        if (accept(TokenKind::question)) {
            const double when_true = expression();
            if (accept(TokenKind::colon)) {
                const double when_false = expression();
                value = value != 0.0 ? when_true : when_false;
            }
        }
        return value;
    }

    double bitwise_or()
    {
        double value = bitwise_xor();
        while (accept(TokenKind::pipe)) {
            const auto lhs = static_cast<long long>(std::llround(value));
            const auto rhs = static_cast<long long>(std::llround(bitwise_xor()));
            value = static_cast<double>(lhs | rhs);
        }
        return value;
    }

    double bitwise_xor()
    {
        return bitwise_and();
    }

    double bitwise_and()
    {
        double value = comparison();
        while (accept(TokenKind::amp)) {
            const auto lhs = static_cast<long long>(std::llround(value));
            const auto rhs = static_cast<long long>(std::llround(comparison()));
            value = static_cast<double>(lhs & rhs);
        }
        return value;
    }

    double comparison()
    {
        double value = shift();
        while (true) {
            const TokenKind op = token_.kind;
            if (op != TokenKind::less && op != TokenKind::greater && op != TokenKind::less_equal
                && op != TokenKind::greater_equal && op != TokenKind::equal_equal && op != TokenKind::not_equal)
                return value;
            next();
            const double rhs = shift();
            switch (op) {
            case TokenKind::less: value = value < rhs ? 1.0 : 0.0; break;
            case TokenKind::greater: value = value > rhs ? 1.0 : 0.0; break;
            case TokenKind::less_equal: value = value <= rhs ? 1.0 : 0.0; break;
            case TokenKind::greater_equal: value = value >= rhs ? 1.0 : 0.0; break;
            case TokenKind::equal_equal: value = value == rhs ? 1.0 : 0.0; break;
            case TokenKind::not_equal: value = value != rhs ? 1.0 : 0.0; break;
            default: break;
            }
        }
    }

    double shift()
    {
        double value = additive();
        while (token_.kind == TokenKind::shift_left || token_.kind == TokenKind::shift_right) {
            const TokenKind op = token_.kind;
            next();
            const auto lhs = static_cast<long long>(std::llround(value));
            const auto rhs = std::clamp(static_cast<int>(std::llround(additive())), 0, 62);
            value = static_cast<double>(op == TokenKind::shift_left ? (lhs << rhs) : (lhs >> rhs));
        }
        return value;
    }

    double additive()
    {
        double value = multiplicative();
        while (token_.kind == TokenKind::plus || token_.kind == TokenKind::minus) {
            const TokenKind op = token_.kind;
            next();
            const double rhs = multiplicative();
            value = op == TokenKind::plus ? value + rhs : value - rhs;
        }
        return value;
    }

    double multiplicative()
    {
        double value = power();
        while (token_.kind == TokenKind::star || token_.kind == TokenKind::slash || token_.kind == TokenKind::percent) {
            const TokenKind op = token_.kind;
            next();
            const double rhs = power();
            if (op == TokenKind::star)
                value *= rhs;
            else if (op == TokenKind::slash)
                value = rhs == 0.0 ? 0.0 : value / rhs;
            else
                value = rhs == 0.0 ? 0.0 : std::fmod(value, rhs);
        }
        return value;
    }

    double power()
    {
        double value = unary();
        if (accept(TokenKind::caret))
            value = std::pow(value, power());
        return value;
    }

    double unary()
    {
        if (accept(TokenKind::minus))
            return -unary();
        if (accept(TokenKind::plus))
            return unary();
        if (accept(TokenKind::bang))
            return unary() == 0.0 ? 1.0 : 0.0;
        if (accept(TokenKind::tilde))
            return static_cast<double>(~static_cast<long long>(std::llround(unary())));
        return primary();
    }

    double primary()
    {
        if (token_.kind == TokenKind::number) {
            const double value = token_.number;
            next();
            return value;
        }
        if (token_.kind == TokenKind::ident) {
            const std::string name = lower_copy(token_.text);
            next();
            if (accept(TokenKind::lparen)) {
                std::vector<double> args;
                if (token_.kind != TokenKind::rparen) {
                    do {
                        args.push_back(expression());
                    } while (accept(TokenKind::comma));
                }
                accept(TokenKind::rparen);
                return function(name, args);
            }
            return value_of(variable_key(name));
        }
        if (accept(TokenKind::lparen)) {
            const double value = expression();
            accept(TokenKind::rparen);
            return value;
        }
        next();
        return 0.0;
    }

    double function(const std::string& name, const std::vector<double>& args)
    {
        const std::string key = function_key(name);
        const std::string instance = instance_key(name);
        auto arg = [&](std::size_t i, double fallback = 0.0) {
            return i < args.size() ? args[i] : fallback;
        };
        if (key == "min") return std::min(arg(0), arg(1));
        if (key == "max") return std::max(arg(0), arg(1));
        if (key == "clamp") return std::clamp(arg(0), arg(1), arg(2));
        if (key == "db2gain") return std::pow(10.0, arg(0) * 0.05);
        if (key == "gain2db") return 20.0 * std::log10(std::max(arg(0), 1e-300));
        if (key == "abs") return std::abs(arg(0));
        if (key == "floor") return std::floor(arg(0));
        if (key == "ceil") return std::ceil(arg(0));
        if (key == "sin") return std::sin(arg(0));
        if (key == "cos") return std::cos(arg(0));
        if (key == "tan") return std::tan(arg(0));
        if (key == "sqrt") return std::sqrt(std::max(0.0, arg(0)));
        if (key == "pow") return std::pow(arg(0), arg(1));
        if (key == "log") return std::log(std::max(arg(0), 1e-300));
        if (key == "exp") return std::exp(arg(0));
        if (key == "rand") return 0.0;
        if (key == "slider") {
            const int idx = static_cast<int>(std::lround(arg(0)));
            return value_of("slider" + std::to_string(idx));
        }
        auto user = functions_.find(key);
        if (user != functions_.end()) {
            std::vector<Arg> call_args;
            call_args.reserve(args.size());
            for (double value : args)
                call_args.push_back({value, {}, {}, false});
            return call_user_function(key, user->second, call_args, instance);
        }
        return 0.0;
    }

    void call(const std::string& name, const std::vector<Arg>& call_args)
    {
        const std::string key = function_key(name);
        const std::string instance = instance_key(name);
        const std::vector<double> args = numbers(call_args);
        auto arg = [&](std::size_t i, double fallback = 0.0) {
            return i < args.size() ? args[i] : fallback;
        };
        if (key == "gfx_set") {
            state_.r = arg(0, state_.r);
            state_.g = arg(1, state_.r);
            state_.b = arg(2, state_.g);
            state_.a = arg(3, 1.0);
            state_.vars["gfx_r"] = state_.r;
            state_.vars["gfx_g"] = state_.g;
            state_.vars["gfx_b"] = state_.b;
            state_.vars["gfx_a"] = state_.a;
        } else if (key == "gfx_rect") {
            const bool filled = args.size() < 5 || arg(4) != 0.0;
            if (filled)
                fill_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
            else
                stroke_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
        } else if (key == "gfx_line") {
            line(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
        } else if (key == "gfx_lineto") {
            line(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), iround(arg(0)), iround(arg(1)));
            state_.vars["gfx_x"] = arg(0);
            state_.vars["gfx_y"] = arg(1);
        } else if (key == "gfx_rectto") {
            fill_rect(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]),
                iround(arg(0) - state_.vars["gfx_x"]), iround(arg(1) - state_.vars["gfx_y"]));
            state_.vars["gfx_x"] = arg(0);
            state_.vars["gfx_y"] = arg(1);
        } else if (key == "gfx_circle") {
            const bool filled = args.size() < 4 || arg(3) != 0.0;
            circle(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), filled);
        } else if (key == "gfx_triangle") {
            const bool filled = args.size() < 7 || arg(6) != 0.0;
            triangle(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)), iround(arg(4)), iround(arg(5)), filled);
        } else if (key == "gfx_roundrect") {
            const bool filled = args.size() < 6 || arg(5) != 0.0;
            round_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)), iround(arg(4)), filled);
        } else if (key == "gfx_arc") {
            arc(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), arg(3), arg(4));
        } else if (key == "gfx_gradrect") {
            grad_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)),
                arg(4, state_.r), arg(5, state_.g), arg(6, state_.b), arg(7, state_.a),
                arg(8), arg(9), arg(10), arg(11), arg(12), arg(13), arg(14), arg(15));
        } else if (key == "gfx_muladdrect") {
            muladd_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)),
                arg(4, 1.0), arg(5, 1.0), arg(6, 1.0), arg(7, 1.0),
                arg(8), arg(9), arg(10), arg(11));
        } else if (key == "gfx_blit") {
            const int image_index = static_cast<int>(std::lround(arg(0)));
            const auto image = state_.images.find(image_index);
            if (image != state_.images.end()) {
                const int src_x = args.size() >= 4 ? iround(arg(3)) : 0;
                const int src_y = args.size() >= 5 ? iround(arg(4)) : 0;
                const int src_w = args.size() >= 6 ? iround(arg(5)) : 0;
                const int src_h = args.size() >= 7 ? iround(arg(6)) : 0;
                blit_image(state_, image->second, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), arg(1, 1.0), src_x, src_y, src_w, src_h);
            }
        } else if (key == "gfx_blitext") {
            const int image_index = static_cast<int>(std::lround(arg(0)));
            const auto image = state_.images.find(image_index);
            if (image != state_.images.end() && call_args.size() >= 2 && !call_args[1].symbol.empty()) {
                const std::string& base = call_args[1].symbol;
                auto coord = [&](int i) {
                    return value_of(base + "[" + std::to_string(i) + "]");
                };
                blit_image_rect(state_, image->second,
                    iround(coord(0)), iround(coord(1)), iround(coord(2)), iround(coord(3)),
                    iround(coord(4)), iround(coord(5)), iround(coord(6)), iround(coord(7)));
            }
        } else if (key == "gfx_setimgdim") {
            const int image_index = static_cast<int>(std::lround(arg(0)));
            const int width = std::max(1, iround(arg(1)));
            const int height = std::max(1, iround(arg(2)));
            if (image_index >= 0) {
                Image image;
                image.width = static_cast<std::uint32_t>(width);
                image.height = static_cast<std::uint32_t>(height);
                image.rgba.assign(static_cast<std::size_t>(width) * height * 4, 0);
                state_.images[image_index] = std::move(image);
            }
        } else if (key == "gfx_getimgdim") {
            if (call_args.size() >= 3) {
                const int image_index = static_cast<int>(std::lround(arg(0, -1.0)));
                const auto [width, height] = image_dimensions(state_, image_index);
                if (!call_args[1].symbol.empty())
                    state_.vars[call_args[1].symbol] = width;
                if (!call_args[2].symbol.empty())
                    state_.vars[call_args[2].symbol] = height;
            }
        } else if (key == "gfx_blurto") {
            blur_rect(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), iround(arg(0)), iround(arg(1)));
            state_.vars["gfx_x"] = arg(0);
            state_.vars["gfx_y"] = arg(1);
        } else if (key == "gfx_getpixel") {
            if (call_args.size() >= 3) {
                const auto rgb = get_pixel_rgb(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]));
                if (!call_args[0].symbol.empty())
                    state_.vars[call_args[0].symbol] = rgb[0];
                if (!call_args[1].symbol.empty())
                    state_.vars[call_args[1].symbol] = rgb[1];
                if (!call_args[2].symbol.empty())
                    state_.vars[call_args[2].symbol] = rgb[2];
            }
        } else if (key == "gfx_setpixel") {
            const double old_r = state_.r;
            const double old_g = state_.g;
            const double old_b = state_.b;
            state_.r = arg(0);
            state_.g = arg(1);
            state_.b = arg(2);
            blend_pixel(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]));
            state_.r = old_r;
            state_.g = old_g;
            state_.b = old_b;
        } else if (key == "gfx_setfont") {
            state_.vars["gfx_texth"] = arg(2, 12.0);
        } else if (key == "gfx_measurestr") {
            if (call_args.size() >= 3) {
                const std::string text = text_of(call_args[0]);
                const auto size = detail::measure_text(text, std::max(7.0, state_.vars["gfx_texth"]), font_bold_);
                if (!call_args[1].symbol.empty())
                    state_.vars[call_args[1].symbol] = std::max(1.0, size.width);
                if (!call_args[2].symbol.empty())
                    state_.vars[call_args[2].symbol] = std::max(1.0, size.height);
            }
        } else if (key == "gfx_drawstr" || key == "gfx_drawnumber" || key == "gfx_printf" || key == "gfx_drawchar") {
            std::string text;
            if (key == "gfx_drawnumber")
                text = format_number(arg(0), static_cast<int>(std::max(0.0, arg(1, 0.0))));
            else if (key == "gfx_drawchar")
                text.assign(1, static_cast<char>(std::clamp(iround(arg(0)), 0, 255)));
            else if (!call_args.empty())
                text = text_of(call_args[0]);
            const int advance = draw_text(iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), text);
            state_.vars["gfx_x"] += advance;
        } else if (key == "sprintf") {
            if (call_args.size() >= 2 && !call_args[0].symbol.empty()) {
                state_.strings[call_args[0].symbol] = format_sprintf(call_args);
            }
        } else if (key == "strcpy") {
            if (call_args.size() >= 2 && !call_args[0].symbol.empty())
                state_.strings[call_args[0].symbol] = text_of(call_args[1]);
        } else if (key == "ui_knob" || key == "ui_knob_disabled") {
            draw_ui_knob(call_args, key == "ui_knob_disabled");
        } else {
            auto user = functions_.find(key);
            if (user != functions_.end())
                (void)call_user_function(key, user->second, call_args, instance);
        }
    }

    double call_user_function(const std::string& name, const UserFunction& fn, const std::vector<Arg>& args, const std::string& instance = {})
    {
        if (call_depth_ > 64 || active_.count(name))
            return 0.0;

        std::map<std::string, double> old_values;
        std::map<std::string, std::string> old_strings;
        std::set<std::string> missing;
        std::set<std::string> missing_strings;
        for (std::size_t i = 0; i < fn.params.size(); ++i) {
            auto it = state_.vars.find(fn.params[i]);
            if (it == state_.vars.end())
                missing.insert(fn.params[i]);
            else
                old_values[fn.params[i]] = it->second;
            auto sit = state_.strings.find(fn.params[i]);
            if (sit == state_.strings.end())
                missing_strings.insert(fn.params[i]);
            else
                old_strings[fn.params[i]] = sit->second;

            if (i < args.size() && args[i].is_text)
                state_.strings[fn.params[i]] = args[i].text;
            state_.vars[fn.params[i]] = i < args.size() ? args[i].number : 0.0;
        }

        ++call_depth_;
        active_.insert(name);
        if (!instance.empty())
            instance_stack_.push_back(instance);
        if (simple_expression_body(fn.body)) {
            const double result = eval_inline_expression(fn.body);
            if (!instance.empty())
                instance_stack_.pop_back();
            active_.erase(name);
            --call_depth_;
            for (const auto& item : old_values)
                state_.vars[item.first] = item.second;
            for (const std::string& item : missing)
                state_.vars.erase(item);
            for (const auto& item : old_strings)
                state_.strings[item.first] = item.second;
            for (const std::string& item : missing_strings)
                state_.strings.erase(item);
            sync_color_from_vars();
            return result;
        }
        auto saved = std::move(lexer_);
        Token saved_token = token_;
        lexer_ = std::make_unique<Lexer>(fn.body);
        next();
        double last = 0.0;
        while (token_.kind != TokenKind::end) {
            statement();
            if (token_.kind == TokenKind::semicolon)
                next();
        }
        lexer_ = std::move(saved);
        token_ = saved_token;
        if (!instance.empty())
            instance_stack_.pop_back();
        active_.erase(name);
        --call_depth_;

        for (const auto& item : old_values)
            state_.vars[item.first] = item.second;
        for (const std::string& item : missing)
            state_.vars.erase(item);
        for (const auto& item : old_strings)
            state_.strings[item.first] = item.second;
        for (const std::string& item : missing_strings)
            state_.strings.erase(item);
        sync_color_from_vars();
        return last;
    }

    double value_of(const std::string& name) const
    {
        auto it = state_.vars.find(name);
        if (it != state_.vars.end())
            return it->second;
        if (name.rfind("ui_", 0) == 0
            && (name.find("_db") != std::string::npos || name.find("_dbfs") != std::string::npos || name.find("lufs") != std::string::npos))
            return -100.0;
        return 0.0;
    }

    static std::string format_number(double value, int digits)
    {
        char buffer[64]{};
        digits = std::clamp(digits, 0, 6);
        std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
        return buffer;
    }

    std::string text_of(const Arg& arg) const
    {
        if (arg.is_text)
            return arg.text;
        if (!arg.symbol.empty()) {
            auto str = state_.strings.find(arg.symbol);
            if (str != state_.strings.end())
                return str->second;
        }
        return format_number(arg.number, 2);
    }

    std::string format_sprintf(const std::vector<Arg>& args) const
    {
        const std::string fmt = text_of(args[1]);
        char buffer[256]{};
        const double a = args.size() > 2 ? args[2].number : 0.0;
        const double b = args.size() > 3 ? args[3].number : 0.0;
        const double c = args.size() > 4 ? args[4].number : 0.0;
        const std::string s = args.size() > 2 ? text_of(args[2]) : "";

        if (fmt.find("%s") != std::string::npos)
            std::snprintf(buffer, sizeof(buffer), fmt.c_str(), s.c_str());
        else if (fmt.find('%') != std::string::npos)
            std::snprintf(buffer, sizeof(buffer), fmt.c_str(), a, b, c);
        else
            std::snprintf(buffer, sizeof(buffer), "%s", fmt.c_str());
        return buffer;
    }

    void draw_ui_knob(const std::vector<Arg>& call_args, bool disabled)
    {
        const std::vector<double> args = numbers(call_args);
        auto arg = [&](std::size_t i, double fallback = 0.0) {
            return i < args.size() ? args[i] : fallback;
        };
        const int slider_index = static_cast<int>(std::lround(arg(0)));
        const double cx = arg(1);
        const double cy = arg(2);
        const double radius = arg(3, 14.0);
        const double minv = arg(4);
        const double maxv = arg(5, 1.0);
        const double value = function("slider", {static_cast<double>(slider_index)});
        const double pct = std::clamp((value - minv) / std::max(0.0001, maxv - minv), 0.0, 1.0);
        const double angle = -2.356 + pct * 4.712;
        const int ix = iround(cx);
        const int iy = iround(cy);
        const int ir = iround(radius);

        const double old_r = state_.r;
        const double old_g = state_.g;
        const double old_b = state_.b;
        const double old_a = state_.a;

        if (disabled)
            set_color(0.09, 0.09, 0.105, 1.0);
        else
            set_color(state_.vars["mod_r"] * 0.15, state_.vars["mod_g"] * 0.12, state_.vars["mod_b"] * 0.16, 1.0);
        circle(state_, ix, iy, ir, true);

        if (disabled)
            set_color(0.28, 0.30, 0.34, 0.62);
        else
            set_color(state_.vars["mod_r"], state_.vars["mod_g"], state_.vars["mod_b"], 0.85);
        circle(state_, ix, iy, ir, false);

        const int nx = iround(cx + (radius - 2.0) * std::sin(angle));
        const int ny = iround(cy - (radius - 2.0) * std::cos(angle));
        if (disabled)
            set_color(0.38, 0.42, 0.48, 0.58);
        else
            set_color(state_.vars["mod_r"] * 0.5 + 0.38, state_.vars["mod_g"] * 0.25 + 0.60, state_.vars["mod_b"] * 0.15 + 0.72, 1.0);
        line(state_, ix, iy, nx, ny);

        const std::string value_text = format_knob_value(value);
        state_.vars["gfx_texth"] = 11.0;
        if (disabled)
            set_color(0.46, 0.48, 0.52, 0.82);
        else
            set_color(0.92, 0.92, 0.94, 1.0);
        auto size = detail::measure_text(value_text, state_.vars["gfx_texth"], font_bold_);
        draw_text(iround(cx - size.width * 0.5), iround(cy - radius - 15.0), value_text);

        const std::size_t label_index = disabled ? 6 : 7;
        const std::string label = call_args.size() > label_index ? text_of(call_args[label_index]) : "";
        if (!label.empty()) {
            if (disabled)
                set_color(0.38, 0.42, 0.48, 0.80);
            else
                set_color(state_.vars["mod_r"] * 0.50 + 0.32, state_.vars["mod_g"] * 0.28 + 0.36, state_.vars["mod_b"] * 0.28 + 0.38, 1.0);
            size = detail::measure_text(label, state_.vars["gfx_texth"], font_bold_);
            draw_text(iround(cx - size.width * 0.5), iround(cy + radius + 4.0), label);
        }

        set_color(old_r, old_g, old_b, old_a);
    }

    static std::string format_knob_value(double value)
    {
        if (std::abs(value) >= 100.0)
            return format_number(value, 0);
        if (std::abs(value) >= 10.0)
            return format_number(value, 1);
        return format_number(value, 2);
    }

    static const char* glyph(char c)
    {
        switch (static_cast<char>(std::toupper(static_cast<unsigned char>(c)))) {
        case 'A': return "01110""10001""10001""11111""10001""10001""10001";
        case 'B': return "11110""10001""10001""11110""10001""10001""11110";
        case 'C': return "01111""10000""10000""10000""10000""10000""01111";
        case 'D': return "11110""10001""10001""10001""10001""10001""11110";
        case 'E': return "11111""10000""10000""11110""10000""10000""11111";
        case 'F': return "11111""10000""10000""11110""10000""10000""10000";
        case 'G': return "01111""10000""10000""10011""10001""10001""01110";
        case 'H': return "10001""10001""10001""11111""10001""10001""10001";
        case 'I': return "11111""00100""00100""00100""00100""00100""11111";
        case 'J': return "00111""00010""00010""00010""10010""10010""01100";
        case 'K': return "10001""10010""10100""11000""10100""10010""10001";
        case 'L': return "10000""10000""10000""10000""10000""10000""11111";
        case 'M': return "10001""11011""10101""10101""10001""10001""10001";
        case 'N': return "10001""11001""10101""10011""10001""10001""10001";
        case 'O': return "01110""10001""10001""10001""10001""10001""01110";
        case 'P': return "11110""10001""10001""11110""10000""10000""10000";
        case 'Q': return "01110""10001""10001""10001""10101""10010""01101";
        case 'R': return "11110""10001""10001""11110""10100""10010""10001";
        case 'S': return "01111""10000""10000""01110""00001""00001""11110";
        case 'T': return "11111""00100""00100""00100""00100""00100""00100";
        case 'U': return "10001""10001""10001""10001""10001""10001""01110";
        case 'V': return "10001""10001""10001""10001""10001""01010""00100";
        case 'W': return "10001""10001""10001""10101""10101""10101""01010";
        case 'X': return "10001""10001""01010""00100""01010""10001""10001";
        case 'Y': return "10001""10001""01010""00100""00100""00100""00100";
        case 'Z': return "11111""00001""00010""00100""01000""10000""11111";
        case '0': return "01110""10001""10011""10101""11001""10001""01110";
        case '1': return "00100""01100""00100""00100""00100""00100""01110";
        case '2': return "01110""10001""00001""00010""00100""01000""11111";
        case '3': return "11110""00001""00001""01110""00001""00001""11110";
        case '4': return "00010""00110""01010""10010""11111""00010""00010";
        case '5': return "11111""10000""10000""11110""00001""00001""11110";
        case '6': return "01110""10000""10000""11110""10001""10001""01110";
        case '7': return "11111""00001""00010""00100""01000""01000""01000";
        case '8': return "01110""10001""10001""01110""10001""10001""01110";
        case '9': return "01110""10001""10001""01111""00001""00001""01110";
        case '-': return "00000""00000""00000""11111""00000""00000""00000";
        case '+': return "00000""00100""00100""11111""00100""00100""00000";
        case '.': return "00000""00000""00000""00000""00000""01100""01100";
        case '%': return "11001""11010""00010""00100""01000""01011""10011";
        case ':': return "00000""01100""01100""00000""01100""01100""00000";
        case '/': return "00001""00010""00010""00100""01000""01000""10000";
        case '|': return "00100""00100""00100""00100""00100""00100""00100";
        default: return nullptr;
        }
    }

    void draw_scaled_pixel(int x, int y, int w, int h)
    {
        fill_rect(state_, x, y, std::max(1, w), std::max(1, h));
    }

    int draw_text(int x, int y, const std::string& text)
    {
        const double font_h = std::clamp(state_.vars["gfx_texth"], 7.0, 64.0);
        const auto measured = detail::measure_text(text, font_h, font_bold_);
        if (detail::draw_system_text(state_.target(), x, y, text, font_h, font_bold_, state_.r, state_.g, state_.b, state_.a))
            return iround(measured.width);

        const double cell_w = std::max(4.0, font_h * 0.48);
        const double glyph_w = std::max(3.0, cell_w * 0.78);
        const double px_w = std::max(1.0, glyph_w / 5.0);
        const double px_h = std::max(1.0, font_h / 7.0);
        int pen = x;
        for (char c : text) {
            if (c == ' ') {
                pen += iround(cell_w);
                continue;
            }
            const char* bits = glyph(c);
            if (!bits) {
                stroke_rect(state_, pen, y + iround(2 * px_h), iround(3 * px_w), iround(5 * px_h));
                pen += iround(cell_w);
                continue;
            }
            for (int gy = 0; gy < 7; ++gy) {
                for (int gx = 0; gx < 5; ++gx) {
                    if (bits[gy * 5 + gx] == '1')
                        draw_scaled_pixel(
                            pen + iround(gx * px_w),
                            y + iround(gy * px_h),
                            iround(px_w),
                            iround(px_h));
                }
            }
            pen += iround(cell_w);
        }
        return std::max(0, pen - x);
    }

    static int iround(double value)
    {
        return static_cast<int>(std::lround(value));
    }

    void sync_color_from_vars()
    {
        state_.r = state_.vars["gfx_r"];
        state_.g = state_.vars["gfx_g"];
        state_.b = state_.vars["gfx_b"];
        state_.a = state_.vars["gfx_a"];
    }

    void set_color(double r, double g, double b, double a)
    {
        state_.r = r;
        state_.g = g;
        state_.b = b;
        state_.a = a;
        state_.vars["gfx_r"] = r;
        state_.vars["gfx_g"] = g;
        state_.vars["gfx_b"] = b;
        state_.vars["gfx_a"] = a;
    }

    State& state_;
    std::unique_ptr<Lexer> lexer_;
    Token token_;
    std::map<std::string, UserFunction> functions_;
    std::set<std::string> active_;
    std::vector<std::string> instance_stack_;
    int call_depth_ = 0;
    bool font_bold_ = false;
};

void fill_background(Image& image, Color color)
{
    image.rgba.resize(static_cast<std::size_t>(image.width) * image.height * 4);
    for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
        image.rgba[i + 0] = color.r;
        image.rgba[i + 1] = color.g;
        image.rgba[i + 2] = color.b;
        image.rgba[i + 3] = color.a;
    }
}

void sync_slider_aliases(State& state)
{
    for (const auto& item : state.slider_aliases) {
        const auto slider = state.vars.find("slider" + std::to_string(item.first));
        if (slider != state.vars.end())
            state.vars[item.second] = slider->second;
    }
}

void set_slider_value(State& state, int index, double value)
{
    if (index <= 0)
        return;
    state.vars["slider" + std::to_string(index)] = value;
    auto alias = state.slider_aliases.find(index);
    if (alias != state.slider_aliases.end())
        state.vars[alias->second] = value;
}

void seed_meter_telemetry_defaults(State& state)
{
    static const char* signal_db_vars[] = {
        "ui_input_in_db", "ui_input_out_db", "ui_input_smart_in_db", "ui_input_smart_out_db",
        "ui_input_smart_rms_db", "ui_gate_in_db", "ui_gate_out_db", "ui_1175_in_db",
        "ui_1175_out_db", "ui_la2_in_db", "ui_la2_out_db", "ui_mt_in_db", "ui_mt_out_db",
        "ui_brown_in_db", "ui_brown_out_db", "ui_lim_in_db", "ui_lim_out_db", "ui_out_in_db",
        "ui_out_out_db", "ui_out_pre_auto_dbfs", "ui_out_peak_dbfs", "ui_out_peak_bar_dbfs",
        "ui_out_peak_max_dbfs", "ui_global_lufs_m", "ui_global_lufs_s", "ui_global_lufs_i",
        "ui_global_rms_db", "disp_lufs_m", "disp_lufs_s", "disp_lra", "avg_lufs_disp",
        "avg_rms_disp", "avg_out_disp", "avg_peak_disp"
    };
    for (const char* name : signal_db_vars)
        state.vars[name] = -100.0;
}

bool image_is_uniform_rgb(const Image& image)
{
    if (image.rgba.size() < 4)
        return true;
    const std::uint8_t r = image.rgba[0];
    const std::uint8_t g = image.rgba[1];
    const std::uint8_t b = image.rgba[2];
    for (std::size_t i = 4; i + 2 < image.rgba.size(); i += 4) {
        if (image.rgba[i] != r || image.rgba[i + 1] != g || image.rgba[i + 2] != b)
            return false;
    }
    return true;
}

} // namespace

Error::Error(const std::string& message)
    : std::runtime_error(message)
{
}

RenderResult render_file(const std::string& jsfx_path, const RenderOptions& options)
{
    return render_source(read_text_file(jsfx_path), jsfx_path, options);
}

RenderResult render_source(
    const std::string& source,
    const std::string& source_name,
    const RenderOptions& options)
{
    std::set<std::filesystem::path> seen_imports;
    const std::filesystem::path base_path = std::filesystem::path(source_name).parent_path();
    const std::string expanded_source = expand_imports(source, base_path, seen_imports);
    SourceModel model = parse_source_model(expanded_source);
    if (model.gfx.empty())
        throw Error("JSFX source has no @gfx section: " + source_name);

    const std::uint32_t width = options.width != 0 ? options.width : (model.gfx_width != 0 ? model.gfx_width : 640);
    const std::uint32_t height = options.height != 0 ? options.height : (model.gfx_height != 0 ? model.gfx_height : 360);
    if (width == 0 || height == 0)
        throw Error("render dimensions must be non-zero");

    State state;
    state.image.width = width;
    state.image.height = height;
    state.slider_aliases = model.slider_aliases;
    fill_background(state.image, options.background);
    for (const auto& filename : model.filenames) {
        std::filesystem::path asset_path(filename.second);
        if (asset_path.is_relative() && !base_path.empty())
            asset_path = base_path / asset_path;
        Image asset = detail::load_png_file(asset_path.string());
        if (!asset.rgba.empty())
            state.images[filename.first] = std::move(asset);
    }

    state.vars["gfx_w"] = width;
    state.vars["gfx_h"] = height;
    state.vars["gfx_r"] = 1.0;
    state.vars["gfx_g"] = 1.0;
    state.vars["gfx_b"] = 1.0;
    state.vars["gfx_a"] = 1.0;
    state.vars["gfx_dest"] = -1.0;
    state.vars["gfx_ext_flags"] = 0.0;
    state.vars["gfx_ext_retina"] = 1.0;
    state.vars["gfx_mode"] = 0.0;
    state.vars["srate"] = options.sample_rate;
    state.vars["pi"] = 3.14159265358979323846;
    state.vars["$pi"] = 3.14159265358979323846;
    seed_meter_telemetry_defaults(state);

    for (const auto& slider : model.slider_defaults)
        set_slider_value(state, slider.first, slider.second);
    for (const auto& slider : model.slider_alias_defaults)
        state.vars[slider.first] = slider.second;
    for (const SliderValue& slider : options.sliders) {
        if (slider.index <= 0)
            throw Error("slider index must be one-based");
        set_slider_value(state, slider.index, slider.value);
    }

    Executor executor(state);
    executor.register_functions(model.gfx);
    executor.run(model.init);
    sync_slider_aliases(state);
    executor.run(model.slider);
    sync_slider_aliases(state);
    if (executor.has_function("apply_profile_gfx")) {
        for (const auto& slider : model.slider_defaults)
            set_slider_value(state, slider.first, slider.second);
        sync_slider_aliases(state);
        executor.run("apply_profile_gfx(profile);");
    }
    for (const SliderValue& slider : options.sliders)
        set_slider_value(state, slider.index, slider.value);
    sync_slider_aliases(state);
    executor.run(model.slider);
    sync_slider_aliases(state);
    const std::uint32_t frames = std::max<std::uint32_t>(1, options.frames);
    for (std::uint32_t i = 0; i < frames; ++i)
        executor.run(model.gfx);

    if (image_is_uniform_rgb(state.image)) {
        auto fallback = state.images.find(0);
        if (fallback != state.images.end()) {
            state.dest = -1;
            state.r = state.g = state.b = state.a = 1.0;
            blit_image(state, fallback->second, 0, 0, 1.0, 0, 0, 0, 0);
        }
    }

    RenderResult result;
    result.image = std::move(state.image);
    result.warnings.push_back("approximate renderer: supports simple functions, ternaries, sliders, text, loop/while, array-like slots, bitwise/logical ops, primitive gfx, offscreen buffers, and PNG blits; rotation, advanced blend modes, and interactive/audio state remain approximated or unsupported");
    return result;
}

void write_png_file(const std::string& png_path, const Image& image)
{
    detail::write_file_bytes(png_path, detail::encode_png_rgba(image));
}

void render_file_to_png(
    const std::string& jsfx_path,
    const std::string& png_path,
    const RenderOptions& options)
{
    write_png_file(png_path, render_file(jsfx_path, options).image);
}

} // namespace jsfx_to_png
