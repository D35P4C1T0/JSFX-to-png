#include "jsfx_to_png/jsfx_to_png.hpp"

#include "png_writer.hpp"
#include "text_renderer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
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
    std::string gfx;
    std::map<int, double> slider_defaults;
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

SourceModel parse_source_model(const std::string& source)
{
    SourceModel model;
    enum class Section { header, init, gfx, other };
    Section section = Section::header;

    std::istringstream input(source);
    std::string line;
    while (std::getline(input, line)) {
        const std::string clean = trim(strip_line_comment(line));
        if (!clean.empty() && clean[0] == '@') {
            if (clean.rfind("@init", 0) == 0)
                section = Section::init;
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

        if (clean.rfind("slider", 0) == 0) {
            const std::size_t colon = clean.find(':');
            const std::size_t equals = clean.find('=');
            if (colon != std::string::npos && equals != std::string::npos && equals < colon) {
                try {
                    int index = std::stoi(clean.substr(6, equals - 6));
                    double value = std::stod(clean.substr(equals + 1, colon - equals - 1));
                    if (index >= 1)
                        model.slider_defaults[index] = value;
                } catch (...) {
                }
            }
        }

        if (section == Section::init)
            model.init += line + '\n';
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
    comma,
    semicolon
};

struct Token {
    TokenKind kind = TokenKind::end;
    std::string text;
    double number = 0.0;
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
        if (pos_ >= text_.size())
            return {};

        const char c = text_[pos_];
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
            return {TokenKind::number, value, std::stod(value)};
        }

        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '#') {
            const std::size_t start = pos_++;
            while (pos_ < text_.size()) {
                const char n = text_[pos_];
                if (!std::isalnum(static_cast<unsigned char>(n)) && n != '_' && n != '.')
                    break;
                ++pos_;
            }
            return {TokenKind::ident, text_.substr(start, pos_ - start), 0.0};
        }

        if (c == '"') {
            const std::size_t start = ++pos_;
            while (pos_ < text_.size() && text_[pos_] != '"')
                ++pos_;
            std::string value = text_.substr(start, pos_ - start);
            if (pos_ < text_.size())
                ++pos_;
            return {TokenKind::string_lit, value, 0.0};
        }

        ++pos_;
        switch (c) {
        case '+': return {TokenKind::plus, "+", 0.0};
        case '-': return {TokenKind::minus, "-", 0.0};
        case '*': return {TokenKind::star, "*", 0.0};
        case '/': return {TokenKind::slash, "/", 0.0};
        case '%': return {TokenKind::percent, "%", 0.0};
        case '(': return {TokenKind::lparen, "(", 0.0};
        case ')': return {TokenKind::rparen, ")", 0.0};
        case ',': return {TokenKind::comma, ",", 0.0};
        case ';': return {TokenKind::semicolon, ";", 0.0};
        case '?': return {TokenKind::question, "?", 0.0};
        case ':': return {TokenKind::colon, ":", 0.0};
        case '<':
            if (match('=')) return {TokenKind::less_equal, "<=", 0.0};
            return {TokenKind::less, "<", 0.0};
        case '>':
            if (match('=')) return {TokenKind::greater_equal, ">=", 0.0};
            return {TokenKind::greater, ">", 0.0};
        case '=':
            if (match('=')) return {TokenKind::equal_equal, "==", 0.0};
            return {TokenKind::equal, "=", 0.0};
        case '!':
            if (match('=')) return {TokenKind::not_equal, "!=", 0.0};
            break;
        default:
            break;
        }
        return next();
    }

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
    std::map<std::string, double> vars;
    std::map<std::string, std::string> strings;
    double r = 1.0;
    double g = 1.0;
    double b = 1.0;
    double a = 1.0;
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

void blend_pixel(State& state, int x, int y)
{
    if (x < 0 || y < 0 || x >= static_cast<int>(state.image.width) || y >= static_cast<int>(state.image.height))
        return;
    auto* pixel = state.image.rgba.data() + (static_cast<std::size_t>(y) * state.image.width + static_cast<std::size_t>(x)) * 4;
    const double alpha = std::clamp(state.a, 0.0, 1.0);
    const double inv = 1.0 - alpha;
    pixel[0] = static_cast<std::uint8_t>(byte_from_unit(state.r) * alpha + pixel[0] * inv);
    pixel[1] = static_cast<std::uint8_t>(byte_from_unit(state.g) * alpha + pixel[1] * inv);
    pixel[2] = static_cast<std::uint8_t>(byte_from_unit(state.b) * alpha + pixel[2] * inv);
    pixel[3] = 255;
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
    const int x2 = std::min<int>(x + w, state.image.width);
    const int y2 = std::min<int>(y + h, state.image.height);
    for (int py = std::max(0, y); py < y2; ++py)
        for (int px = std::max(0, x); px < x2; ++px)
            blend_pixel(state, px, py);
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

class Executor {
public:
    explicit Executor(State& state)
        : state_(state)
    {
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
    struct UserFunction {
        std::vector<std::string> params;
        std::string body;
    };

    static bool is_ident_char(char c)
    {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '#';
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
        std::istringstream stream(text);
        std::string item;
        while (std::getline(stream, item, ',')) {
            item = trim(item);
            if (!item.empty())
                names.push_back(item);
        }
        return names;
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
            const std::string name = code.substr(name_start, p - name_start);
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
            if (code.compare(p, 5, "local") == 0) {
                p = skip_ws(code, p + 5);
                if (p < code.size() && code[p] == '(') {
                    const std::size_t local_end = matching_paren(code, p);
                    if (local_end == std::string::npos)
                        break;
                    p = skip_ws(code, local_end + 1);
                }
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

    void statement()
    {
        if (accept(TokenKind::lparen))
            return;
        if (accept(TokenKind::rparen))
            return;
        if (token_.kind != TokenKind::ident) {
            next();
            return;
        }

        const std::string name = token_.text;
        next();
        if (token_.kind == TokenKind::plus || token_.kind == TokenKind::minus) {
            const TokenKind op = token_.kind;
            next();
            if (accept(TokenKind::equal)) {
                const double rhs = expression();
                state_.vars[name] = value_of(name) + (op == TokenKind::plus ? rhs : -rhs);
                sync_color_from_vars();
                return;
            }
        }
        if (token_.kind == TokenKind::less || token_.kind == TokenKind::greater
            || token_.kind == TokenKind::less_equal || token_.kind == TokenKind::greater_equal
            || token_.kind == TokenKind::equal_equal || token_.kind == TokenKind::not_equal) {
            const TokenKind op = token_.kind;
            next();
            const double lhs = value_of(name);
            const double rhs = additive();
            double cond = 0.0;
            switch (op) {
            case TokenKind::less: cond = lhs < rhs ? 1.0 : 0.0; break;
            case TokenKind::greater: cond = lhs > rhs ? 1.0 : 0.0; break;
            case TokenKind::less_equal: cond = lhs <= rhs ? 1.0 : 0.0; break;
            case TokenKind::greater_equal: cond = lhs >= rhs ? 1.0 : 0.0; break;
            case TokenKind::equal_equal: cond = lhs == rhs ? 1.0 : 0.0; break;
            case TokenKind::not_equal: cond = lhs != rhs ? 1.0 : 0.0; break;
            default: break;
            }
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
            return;
        }
        if (token_.kind == TokenKind::question) {
            const bool cond = value_of(name) != 0.0;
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
            assign(name);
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

        const double value = comparison();
        if (accept(TokenKind::question)) {
            const std::string when_true = string_expression();
            std::string when_false;
            if (accept(TokenKind::colon))
                when_false = string_expression();
            state_.strings[name] = value != 0.0 ? when_true : when_false;
            return;
        }

        state_.vars[name] = value;
        sync_color_from_vars();
    }

    std::string string_expression()
    {
        if (token_.kind == TokenKind::string_lit) {
            std::string value = token_.text;
            next();
            return value;
        }
        if (token_.kind == TokenKind::ident) {
            const std::string name = token_.text;
            auto str = state_.strings.find(name);
            if (str != state_.strings.end()) {
                next();
                return str->second;
            }
        }

        const double value = comparison();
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
        if (token_.kind == TokenKind::string_lit) {
            Arg arg;
            arg.is_text = true;
            arg.text = token_.text;
            next();
            return arg;
        }
        if (string_aware && token_.kind == TokenKind::ident) {
            const std::string name = token_.text;
            next();
            Arg arg;
            arg.symbol = name;
            auto str = state_.strings.find(name);
            if (str != state_.strings.end()) {
                arg.is_text = true;
                arg.text = str->second;
            } else if (!name.empty() && name[0] == '#') {
                arg.is_text = true;
                arg.text = state_.strings[name];
            } else {
                arg.number = value_of(name);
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
        double value = comparison();
        if (accept(TokenKind::question)) {
            const double when_true = expression();
            if (accept(TokenKind::colon)) {
                const double when_false = expression();
                value = value != 0.0 ? when_true : when_false;
            }
        }
        return value;
    }

    double comparison()
    {
        double value = additive();
        while (true) {
            const TokenKind op = token_.kind;
            if (op != TokenKind::less && op != TokenKind::greater && op != TokenKind::less_equal
                && op != TokenKind::greater_equal && op != TokenKind::equal_equal && op != TokenKind::not_equal)
                return value;
            next();
            const double rhs = additive();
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
        double value = unary();
        while (token_.kind == TokenKind::star || token_.kind == TokenKind::slash || token_.kind == TokenKind::percent) {
            const TokenKind op = token_.kind;
            next();
            const double rhs = unary();
            if (op == TokenKind::star)
                value *= rhs;
            else if (op == TokenKind::slash)
                value = rhs == 0.0 ? 0.0 : value / rhs;
            else
                value = rhs == 0.0 ? 0.0 : std::fmod(value, rhs);
        }
        return value;
    }

    double unary()
    {
        if (accept(TokenKind::minus))
            return -unary();
        if (accept(TokenKind::plus))
            return unary();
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
            const std::string name = token_.text;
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
            auto it = state_.vars.find(name);
            return it == state_.vars.end() ? 0.0 : it->second;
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
        auto arg = [&](std::size_t i, double fallback = 0.0) {
            return i < args.size() ? args[i] : fallback;
        };
        if (name == "min") return std::min(arg(0), arg(1));
        if (name == "max") return std::max(arg(0), arg(1));
        if (name == "abs") return std::abs(arg(0));
        if (name == "floor") return std::floor(arg(0));
        if (name == "ceil") return std::ceil(arg(0));
        if (name == "sin") return std::sin(arg(0));
        if (name == "cos") return std::cos(arg(0));
        if (name == "tan") return std::tan(arg(0));
        if (name == "sqrt") return std::sqrt(std::max(0.0, arg(0)));
        if (name == "pow") return std::pow(arg(0), arg(1));
        if (name == "log") return std::log(std::max(arg(0), 1e-300));
        if (name == "exp") return std::exp(arg(0));
        if (name == "rand") return 0.0;
        if (name == "slider") {
            const int idx = static_cast<int>(std::lround(arg(0)));
            return value_of("slider" + std::to_string(idx));
        }
        auto user = functions_.find(name);
        if (user != functions_.end()) {
            std::vector<Arg> call_args;
            call_args.reserve(args.size());
            for (double value : args)
                call_args.push_back({value, {}, {}, false});
            return call_user_function(name, user->second, call_args);
        }
        return 0.0;
    }

    void call(const std::string& name, const std::vector<Arg>& call_args)
    {
        const std::vector<double> args = numbers(call_args);
        auto arg = [&](std::size_t i, double fallback = 0.0) {
            return i < args.size() ? args[i] : fallback;
        };
        if (name == "gfx_set") {
            state_.r = arg(0, state_.r);
            state_.g = arg(1, state_.r);
            state_.b = arg(2, state_.g);
            state_.a = arg(3, 1.0);
            state_.vars["gfx_r"] = state_.r;
            state_.vars["gfx_g"] = state_.g;
            state_.vars["gfx_b"] = state_.b;
            state_.vars["gfx_a"] = state_.a;
        } else if (name == "gfx_rect") {
            const bool filled = args.size() < 5 || arg(4) != 0.0;
            if (filled)
                fill_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
            else
                stroke_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
        } else if (name == "gfx_line") {
            line(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
        } else if (name == "gfx_lineto") {
            line(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), iround(arg(0)), iround(arg(1)));
            state_.vars["gfx_x"] = arg(0);
            state_.vars["gfx_y"] = arg(1);
        } else if (name == "gfx_rectto") {
            fill_rect(state_, iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]),
                iround(arg(0) - state_.vars["gfx_x"]), iround(arg(1) - state_.vars["gfx_y"]));
            state_.vars["gfx_x"] = arg(0);
            state_.vars["gfx_y"] = arg(1);
        } else if (name == "gfx_circle") {
            const bool filled = args.size() < 4 || arg(3) != 0.0;
            circle(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), filled);
        } else if (name == "gfx_gradrect") {
            fill_rect(state_, iround(arg(0)), iround(arg(1)), iround(arg(2)), iround(arg(3)));
        } else if (name == "gfx_setpixel") {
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
        } else if (name == "gfx_setfont") {
            state_.vars["gfx_texth"] = arg(2, 12.0);
        } else if (name == "gfx_measurestr") {
            if (call_args.size() >= 3) {
                const std::string text = text_of(call_args[0]);
                const auto size = detail::measure_text(text, std::max(7.0, state_.vars["gfx_texth"]), font_bold_);
                if (!call_args[1].symbol.empty())
                    state_.vars[call_args[1].symbol] = std::max(1.0, size.width);
                if (!call_args[2].symbol.empty())
                    state_.vars[call_args[2].symbol] = std::max(1.0, size.height);
            }
        } else if (name == "gfx_drawstr" || name == "gfx_drawnumber" || name == "gfx_printf") {
            std::string text;
            if (name == "gfx_drawnumber")
                text = format_number(arg(0), static_cast<int>(std::max(0.0, arg(1, 0.0))));
            else if (!call_args.empty())
                text = text_of(call_args[0]);
            const int advance = draw_text(iround(state_.vars["gfx_x"]), iround(state_.vars["gfx_y"]), text);
            state_.vars["gfx_x"] += advance;
        } else if (name == "sprintf") {
            if (call_args.size() >= 2 && !call_args[0].symbol.empty()) {
                state_.strings[call_args[0].symbol] = format_sprintf(call_args);
            }
        } else if (name == "strcpy") {
            if (call_args.size() >= 2 && !call_args[0].symbol.empty())
                state_.strings[call_args[0].symbol] = text_of(call_args[1]);
        } else {
            auto user = functions_.find(name);
            if (user != functions_.end())
                (void)call_user_function(name, user->second, call_args);
        }
    }

    double call_user_function(const std::string& name, const UserFunction& fn, const std::vector<Arg>& args)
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
        return it == state_.vars.end() ? 0.0 : it->second;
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
        if (detail::draw_system_text(state_.image, x, y, text, font_h, font_bold_, state_.r, state_.g, state_.b, state_.a))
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

    State& state_;
    std::unique_ptr<Lexer> lexer_;
    Token token_;
    std::map<std::string, UserFunction> functions_;
    std::set<std::string> active_;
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
    SourceModel model = parse_source_model(source);
    if (model.gfx.empty())
        throw Error("JSFX source has no @gfx section: " + source_name);

    const std::uint32_t width = options.width != 0 ? options.width : (model.gfx_width != 0 ? model.gfx_width : 640);
    const std::uint32_t height = options.height != 0 ? options.height : (model.gfx_height != 0 ? model.gfx_height : 360);
    if (width == 0 || height == 0)
        throw Error("render dimensions must be non-zero");

    State state;
    state.image.width = width;
    state.image.height = height;
    fill_background(state.image, options.background);

    state.vars["gfx_w"] = width;
    state.vars["gfx_h"] = height;
    state.vars["gfx_r"] = 1.0;
    state.vars["gfx_g"] = 1.0;
    state.vars["gfx_b"] = 1.0;
    state.vars["gfx_a"] = 1.0;
    state.vars["srate"] = options.sample_rate;
    state.vars["pi"] = 3.14159265358979323846;
    state.vars["$pi"] = 3.14159265358979323846;

    for (const auto& slider : model.slider_defaults)
        state.vars["slider" + std::to_string(slider.first)] = slider.second;
    for (const SliderValue& slider : options.sliders) {
        if (slider.index <= 0)
            throw Error("slider index must be one-based");
        state.vars["slider" + std::to_string(slider.index)] = slider.value;
    }

    Executor executor(state);
    executor.run(model.init);
    const std::uint32_t frames = std::max<std::uint32_t>(1, options.frames);
    for (std::uint32_t i = 0; i < frames; ++i)
        executor.run(model.gfx);

    RenderResult result;
    result.image = std::move(state.image);
    result.warnings.push_back("approximate renderer: supports simple functions, ternaries, sliders, text, and primitive gfx; loops/images/blits/imports remain approximated or unsupported");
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
