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

    const auto syntax = jsfx_to_png::render_source(
        "desc:Syntax\n@init\n"
        "i = 0; loop(8, (bars[i] = ((1 << (i & 1)) | (i & 3)) + ((i > 1) && (i < 6)); i += 1;));\n"
        "@gfx 180 100\n"
        "gfx_gradrect(0,0,gfx_w,gfx_h,0.02,0.03,0.04,1,0.0001,0.0001,0.0001,0,0,0,0.0002,0);\n"
        "i = 0; loop(8, (gfx_set(0.1*bars[i],0.35,0.8,1); gfx_rect(8+i*14,76-bars[i]*12,10,bars[i]*12); i += 1;));\n"
        "gfx_set(1,0.7,0.2,1); gfx_triangle(130,14,166,46,118,64,1);\n"
        "gfx_set(0.8,0.9,1,1); gfx_roundrect(12,12,70,24,6,0); gfx_arc(124,70,18,0,$pi);\n"
        "gfx_x = 10; gfx_y = 88; gfx_getpixel(pr,pg,pb); gfx_set(pr,pg,pb,1); gfx_rect(88,84,12,8); gfx_muladdrect(88,84,12,8,1.1,1.1,1.1,1,0.02,0.02,0.02,0);\n",
        "syntax-fixture",
        text_options);
    std::uint64_t syntax_sum = 0;
    for (std::uint8_t byte : syntax.image.rgba)
        syntax_sum += byte;
    if (syntax_sum == 0 || syntax.image.width != 180 || syntax.image.height != 100) {
        std::cerr << "syntax render fixture failed\n";
        return 1;
    }

    const auto slider_set = jsfx_to_png::render_source(
        "desc:SliderSet\nslider1=0<0,10,1>One\n@init\nfunction setit(v)(slider(1)=v;); setit(7);\n"
        "@gfx 40 20\n"
        "gfx_set(0,0,0,1); gfx_rect(0,0,gfx_w,gfx_h); gfx_set(1,1,1,1); gfx_rect(0,0,slider(1)*4,gfx_h);\n",
        "slider-set-fixture",
        text_options);
    if (slider_set.image.rgba[(30 * 4)] > 20 || slider_set.image.rgba[(20 * 4)] < 200) {
        std::cerr << "slider assignment fixture failed\n";
        return 1;
    }

    const auto slider_arg = jsfx_to_png::render_source(
        "desc:SliderArg\nslider7:gate=-46<-70,0,1>Gate\n@gfx 80 20\n"
        "function draw(sl_idx)(v=slider(sl_idx); gfx_set(1,1,1,1); gfx_rect(0,0,abs(v),gfx_h);); draw(7);\n",
        "slider-arg-fixture",
        text_options);
    if (slider_arg.image.rgba[(40 * 4)] < 200 || slider_arg.image.rgba[(60 * 4)] > 20) {
        std::cerr << "slider argument fixture failed\n";
        return 1;
    }

    const auto many_args = jsfx_to_png::render_source(
        "desc:ManyArgs\nslider7:gate=-46<-70,0,1>Gate\n@gfx 80 20\n"
        "function draw(sl_idx, cx, cy, r, minv, maxv, defv, label, hover_id)(v=slider(sl_idx); gfx_set(1,1,1,1); gfx_rect(0,0,abs(v),gfx_h);); draw(7,1,2,3,-70,0,-46,\"THRS\",99);\n",
        "many-args-fixture",
        text_options);
    if (many_args.image.rgba[(40 * 4)] < 200 || many_args.image.rgba[(60 * 4)] > 20) {
        std::cerr << "many args fixture failed\n";
        return 1;
    }

    jsfx_to_png::RenderOptions alias_options;
    alias_options.width = 80;
    alias_options.height = 20;
    alias_options.sliders.push_back({2, 9});
    const auto alias_override = jsfx_to_png::render_source(
        "desc:AliasOverride\nslider2:view=0<0,10,1>View\n@gfx\n"
        "gfx_set(1,1,1,1); gfx_rect(0,0,view*4,gfx_h);\n",
        "alias-override-fixture",
        alias_options);
    if (alias_override.image.rgba[(30 * 4)] < 200 || alias_override.image.rgba[(50 * 4)] > 20) {
        std::cerr << "slider alias override fixture failed\n";
        return 1;
    }

    const auto simple_return = jsfx_to_png::render_source(
        "desc:SimpleReturn\n@gfx 80 20\n"
        "function mx(px,pw)(px+pw-30;); x=mx(10,70); gfx_set(1,1,1,1); gfx_rect(x,0,10,gfx_h);\n",
        "simple-return-fixture",
        text_options);
    if (simple_return.image.rgba[(45 * 4)] > 20 || simple_return.image.rgba[(52 * 4)] < 200) {
        std::cerr << "simple return fixture failed\n";
        return 1;
    }

    const auto meter_default = jsfx_to_png::render_source(
        "desc:MeterDefault\n@gfx 80 20\n"
        "ui_missing_in_db > -90 ? gfx_set(1,0,0,1) : gfx_set(0,1,0,1); gfx_rect(0,0,gfx_w,gfx_h);\n",
        "meter-default-fixture",
        text_options);
    if (meter_default.image.rgba[0] > 20 || meter_default.image.rgba[1] < 200) {
        std::cerr << "meter default fixture failed\n";
        return 1;
    }

    const auto sprintf_branch = jsfx_to_png::render_source(
        "desc:SprintfBranch\nslider7:gate=-46<-70,0,1>Gate\n@gfx 120 24\n"
        "function draw(sl_idx)(val=slider(sl_idx); abs(val)>=100 ? sprintf(#s,\"%.0f\",val) : abs(val)>=10 ? sprintf(#s,\"%.1f\",val) : sprintf(#s,\"%.2f\",val); gfx_setfont(1,\"Arial\",12); gfx_set(1,1,1,1); gfx_x=2; gfx_y=2; gfx_drawstr(#s);); draw(7);\n",
        "sprintf-branch-fixture",
        text_options);
    std::uint64_t sprintf_sum = 0;
    for (std::uint8_t byte : sprintf_branch.image.rgba)
        sprintf_sum += byte;
    if (sprintf_sum == 0) {
        std::cerr << "sprintf branch fixture failed\n";
        return 1;
    }

    const auto block_comment = jsfx_to_png::render_source(
        "desc:BlockComment\n@init\n"
        "/* parser should ignore ellipses here\n"
        "...scope note\n"
        "*/\n"
        "value = 1;\n"
        "@gfx 40 20\n"
        "gfx_set(value,value,value,1); gfx_rect(0,0,gfx_w,gfx_h);\n",
        "block-comment-fixture",
        text_options);
    if (block_comment.image.rgba[0] < 200) {
        std::cerr << "block comment fixture failed\n";
        return 1;
    }

    const auto star_line_comment = jsfx_to_png::render_source(
        "desc:StarLineComment\n"
        "//************************************ banner comment *****************\n"
        "@gfx 40 20\n"
        "gfx_set(1,1,1,1); gfx_rect(0,0,gfx_w,gfx_h);\n",
        "star-line-comment-fixture",
        text_options);
    if (star_line_comment.image.rgba[0] < 200) {
        std::cerr << "star line comment fixture failed\n";
        return 1;
    }

    const auto instance_method = jsfx_to_png::render_source(
        "desc:InstanceMethod\n@init\n"
        "function config(value_) instance (xIn)(this.xIn=value_;); KInGain.config(9);\n"
        "@gfx 80 20\n"
        "gfx_set(1,1,1,1); gfx_rect(0,0,kingain.xin*4,gfx_h);\n",
        "instance-method-fixture",
        text_options);
    if (instance_method.image.rgba[(30 * 4)] < 200 || instance_method.image.rgba[(45 * 4)] > 20) {
        std::cerr << "instance method fixture failed\n";
        return 1;
    }

    const auto whitespace_params = jsfx_to_png::render_source(
        "desc:WhitespaceParams\n@init\n"
        "function sum(a b)(a+b;); v=sum(4,5);\n"
        "@gfx 80 20\n"
        "gfx_set(1,1,1,1); gfx_rect(0,0,v*4,gfx_h);\n",
        "whitespace-params-fixture",
        text_options);
    if (whitespace_params.image.rgba[(30 * 4)] < 200 || whitespace_params.image.rgba[(45 * 4)] > 20) {
        std::cerr << "whitespace params fixture failed\n";
        return 1;
    }

    const auto offscreen_blit = jsfx_to_png::render_source(
        "desc:OffscreenBlit\n@gfx 50 20\n"
        "gfx_setimgdim(127,20,20); gfx_dest=127; gfx_set(1,1,1,1); gfx_rect(0,0,20,20);"
        "gfx_dest=-1; gfx_set(0,0,0,1); gfx_rect(0,0,gfx_w,gfx_h); gfx_x=10; gfx_y=0; gfx_blit(127,1,0);\n",
        "offscreen-blit-fixture",
        text_options);
    if (offscreen_blit.image.rgba[(5 * 4)] > 20 || offscreen_blit.image.rgba[(15 * 4)] < 200) {
        std::cerr << "offscreen blit fixture failed\n";
        return 1;
    }

    const auto blitext = jsfx_to_png::render_source(
        "desc:BlitExt\n@gfx 60 30\n"
        "gfx_setimgdim(3,20,20); gfx_dest=3; gfx_set(1,1,1,1); gfx_rect(0,0,20,20);"
        "gfx_dest=-1; gfx_set(0,0,0,1); gfx_rect(0,0,gfx_w,gfx_h);"
        "coords[0]=0; coords[1]=0; coords[2]=20; coords[3]=20; coords[4]=10; coords[5]=5; coords[6]=40; coords[7]=20;"
        "gfx_blitext(3, coords, 0);\n",
        "blitext-fixture",
        text_options);
    if (blitext.image.rgba[(2 * 4)] > 20 || blitext.image.rgba[((10 * blitext.image.width + 20) * 4)] < 200) {
        std::cerr << "gfx_blitext fixture failed\n";
        return 1;
    }

    const auto additive_mode = jsfx_to_png::render_source(
        "desc:AdditiveMode\n@gfx 20 20\n"
        "gfx_set(0.4,0,0,1); gfx_rect(0,0,gfx_w,gfx_h); gfx_mode=1; gfx_set(0.4,0,0,1); gfx_rect(0,0,gfx_w,gfx_h);\n",
        "additive-mode-fixture",
        text_options);
    if (additive_mode.image.rgba[0] < 180) {
        std::cerr << "additive mode fixture failed\n";
        return 1;
    }

    const auto getimgdim = jsfx_to_png::render_source(
        "desc:GetImgDim\n@gfx 80 30\n"
        "gfx_setimgdim(11,30,12); gfx_getimgdim(11,w,h); gfx_set(1,1,1,1); gfx_rect(0,0,w,h);\n",
        "getimgdim-fixture",
        text_options);
    if (getimgdim.image.rgba[((8 * getimgdim.image.width + 20) * 4)] < 200
        || getimgdim.image.rgba[((20 * getimgdim.image.width + 20) * 4)] > 20) {
        std::cerr << "gfx_getimgdim fixture failed\n";
        return 1;
    }

    const auto blurto = jsfx_to_png::render_source(
        "desc:BlurTo\n@gfx 30 10\n"
        "gfx_set(0,0,0,1); gfx_rect(0,0,gfx_w,gfx_h); gfx_set(1,1,1,1); gfx_rect(0,0,4,gfx_h);"
        "gfx_x=0; gfx_y=0; gfx_blurto(12,10);\n",
        "blurto-fixture",
        text_options);
    if (blurto.image.rgba[(4 * 4)] < 20 || blurto.image.rgba[(16 * 4)] > 20) {
        std::cerr << "gfx_blurto fixture failed\n";
        return 1;
    }

    const auto drawchar = jsfx_to_png::render_source(
        "desc:DrawChar\n@gfx 80 24\n"
        "gfx_setfont(1,\"Arial\",14); gfx_set(1,1,1,1); gfx_x=2; gfx_y=2; gfx_drawchar($'d'); gfx_drawchar($'B');\n",
        "drawchar-fixture",
        text_options);
    std::uint64_t drawchar_sum = 0;
    for (std::uint8_t byte : drawchar.image.rgba)
        drawchar_sum += byte;
    if (drawchar_sum == 0) {
        std::cerr << "gfx_drawchar fixture failed\n";
        return 1;
    }

    const auto grouped_branch = jsfx_to_png::render_source(
        "desc:GroupedBranch\n@gfx 80 20\n"
        "v=1; v==1 ? (x=40; w=20;) : (x=0; w=10;); gfx_set(1,1,1,1); gfx_rect(x,0,w,gfx_h);\n",
        "grouped-branch-fixture",
        text_options);
    if (grouped_branch.image.rgba[(30 * 4)] > 20 || grouped_branch.image.rgba[(45 * 4)] < 200) {
        std::cerr << "grouped branch fixture failed\n";
        return 1;
    }

    const auto profile_defaults = jsfx_to_png::render_source(
        "desc:ProfileDefaults\nslider1:profile=2<0,2,1>Profile\nslider7:thrs=0<-70,0,1>Threshold\n"
        "@gfx 120 20\n"
        "function set_ui_slider(sl_idx, new_val)(slider(sl_idx)=new_val;); function apply_profile_gfx(val)(val==2?(set_ui_slider(7,-42);););"
        "gfx_set(1,1,1,1); gfx_rect(0,0,abs(slider(7)),gfx_h);\n",
        "profile-defaults-fixture",
        text_options);
    if (profile_defaults.image.rgba[(35 * 4)] < 200 || profile_defaults.image.rgba[(50 * 4)] > 20) {
        std::cerr << "profile defaults fixture failed\n";
        return 1;
    }
    const auto exact_set_ui_slider = jsfx_to_png::render_source(
        "desc:ExactSetUiSlider\nslider1:profile=5<0,6,1>Profile\nslider7:thrs=0<-70,0,1>Threshold\n"
        "@gfx 120 20\n"
        "function slider_mask(sl_id)(2 ^ (sl_id - 1);); function set_ui_slider(sl_idx, new_val) local(mask)(slider(sl_idx)=new_val; mask=slider_mask(sl_idx); sliderchange(mask); slider_automate(mask); dsp_needs_update=1;); function apply_profile_gfx(val)(val==5?(set_ui_slider(7,-45.7);););"
        "gfx_set(1,1,1,1); gfx_rect(0,0,abs(slider(7)),gfx_h);\n",
        "exact-set-ui-slider-fixture",
        text_options);
    if (exact_set_ui_slider.image.rgba[(35 * 4)] < 200 || exact_set_ui_slider.image.rgba[(50 * 4)] > 20) {
        std::cerr << "exact set_ui_slider fixture failed\n";
        return 1;
    }
    return 0;
}
