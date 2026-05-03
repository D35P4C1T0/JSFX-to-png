#include "text_renderer.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>

namespace jsfx_to_png::detail {
namespace {

CFStringRef make_cf_string(const std::string& text)
{
    return CFStringCreateWithBytes(
        kCFAllocatorDefault,
        reinterpret_cast<const UInt8*>(text.data()),
        text.size(),
        kCFStringEncodingUTF8,
        false);
}

CTFontRef make_font(double size, bool bold)
{
    CFStringRef name = CFSTR("Arial");
    CTFontRef base = CTFontCreateWithName(name, size, nullptr);
    if (!bold)
        return base;

    CTFontSymbolicTraits traits = kCTFontBoldTrait;
    CTFontRef bold_font = CTFontCreateCopyWithSymbolicTraits(base, size, nullptr, traits, traits);
    CFRelease(base);
    return bold_font ? bold_font : CTFontCreateWithName(name, size, nullptr);
}

CFAttributedStringRef make_attr_string(const std::string& text, double size, bool bold, CGColorRef color)
{
    CFStringRef cf_text = make_cf_string(text);
    CTFontRef font = make_font(size, bold);
    const void* keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
    const void* values[] = {font, color};
    CFDictionaryRef attrs = CFDictionaryCreate(
        kCFAllocatorDefault,
        keys,
        values,
        2,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef attr = CFAttributedStringCreate(kCFAllocatorDefault, cf_text, attrs);
    CFRelease(attrs);
    CFRelease(font);
    CFRelease(cf_text);
    return attr;
}

} // namespace

TextSize measure_text(const std::string& text, double size, bool bold)
{
    if (text.empty())
        return {0.0, size};

    CGFloat comps[] = {1, 1, 1, 1};
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGColorRef color = CGColorCreate(cs, comps);
    CFAttributedStringRef attr = make_attr_string(text, size, bold, color);
    CTLineRef line = CTLineCreateWithAttributedString(attr);

    CGFloat ascent = 0;
    CGFloat descent = 0;
    CGFloat leading = 0;
    const double width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    const double height = ascent + descent + leading;

    CFRelease(line);
    CFRelease(attr);
    CGColorRelease(color);
    CGColorSpaceRelease(cs);
    return {width, height > 0.0 ? height : size};
}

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
    double a)
{
    if (text.empty() || image.rgba.empty())
        return true;

    const TextSize measured = measure_text(text, size, bold);
    const std::size_t tw = static_cast<std::size_t>(std::ceil(measured.width)) + 4;
    const std::size_t th = static_cast<std::size_t>(std::ceil(std::max(measured.height, size))) + 4;
    if (tw == 0 || th == 0)
        return true;

    std::vector<std::uint8_t> scratch(tw * th * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        scratch.data(),
        tw,
        th,
        8,
        tw * 4,
        cs,
        kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    if (!ctx) {
        CGColorSpaceRelease(cs);
        return false;
    }

    CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
    CGContextTranslateCTM(ctx, 0, th);
    CGContextScaleCTM(ctx, 1, -1);

    CGFloat comps[] = {
        static_cast<CGFloat>(std::clamp(r, 0.0, 1.0)),
        static_cast<CGFloat>(std::clamp(g, 0.0, 1.0)),
        static_cast<CGFloat>(std::clamp(b, 0.0, 1.0)),
        static_cast<CGFloat>(std::clamp(a, 0.0, 1.0)),
    };
    CGColorRef color = CGColorCreate(cs, comps);
    CFAttributedStringRef attr = make_attr_string(text, size, bold, color);
    CTLineRef line = CTLineCreateWithAttributedString(attr);
    CGFloat ascent = 0;
    CGFloat descent = 0;
    CGFloat leading = 0;
    CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    CGContextSetTextPosition(ctx, 1, th - ascent - 2);
    CTLineDraw(line, ctx);

    CFRelease(line);
    CFRelease(attr);
    CGColorRelease(color);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);

    for (std::size_t sy = 0; sy < th; ++sy) {
        const int dy = y + static_cast<int>(sy);
        if (dy < 0 || dy >= static_cast<int>(image.height))
            continue;
        const std::size_t source_y = th - 1 - sy;
        for (std::size_t sx = 0; sx < tw; ++sx) {
            const int dx = x + static_cast<int>(sx);
            if (dx < 0 || dx >= static_cast<int>(image.width))
                continue;
            const std::uint8_t* src = scratch.data() + (source_y * tw + sx) * 4;
            const double alpha = src[3] / 255.0;
            if (alpha <= 0.0)
                continue;
            std::uint8_t* dst = image.rgba.data() + (static_cast<std::size_t>(dy) * image.width + static_cast<std::size_t>(dx)) * 4;
            const double inv = 1.0 - alpha;
            dst[0] = static_cast<std::uint8_t>(src[0] * alpha + dst[0] * inv);
            dst[1] = static_cast<std::uint8_t>(src[1] * alpha + dst[1] * inv);
            dst[2] = static_cast<std::uint8_t>(src[2] * alpha + dst[2] * inv);
            dst[3] = 255;
        }
    }
    return true;
}

} // namespace jsfx_to_png::detail
