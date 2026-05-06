#include "image_loader.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

namespace jsfx_to_png::detail {

Image load_png_file(const std::string& path)
{
    @autoreleasepool {
        NSString* ns_path = [NSString stringWithUTF8String:path.c_str()];
        NSURL* url = [NSURL fileURLWithPath:ns_path];
        CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
        if (!source)
            return {};
        CGImageRef image_ref = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
        CFRelease(source);
        if (!image_ref)
            return {};

        const std::size_t width = CGImageGetWidth(image_ref);
        const std::size_t height = CGImageGetHeight(image_ref);
        Image image;
        image.width = static_cast<std::uint32_t>(width);
        image.height = static_cast<std::uint32_t>(height);
        image.rgba.resize(width * height * 4);

        CGColorSpaceRef color_space = CGColorSpaceCreateDeviceRGB();
        CGContextRef context = CGBitmapContextCreate(
            image.rgba.data(),
            width,
            height,
            8,
            width * 4,
            color_space,
            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(color_space);
        if (!context) {
            CGImageRelease(image_ref);
            return {};
        }

        CGContextDrawImage(context, CGRectMake(0, 0, width, height), image_ref);
        CGContextRelease(context);
        CGImageRelease(image_ref);
        return image;
    }
}

} // namespace jsfx_to_png::detail
