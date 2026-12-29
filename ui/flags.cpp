#include "ui/flags.hpp"

#include <cmath>
#include <iterator>
#include <string>

#include <facet/core/color.h>
#include <facet/core/draw.h>
#include <facet/core/image.h>
#include <facet/core/scale.h>
#include <facet/core/theme.h>

namespace stc::ui {

namespace {

// Drawn on a 4:3 field of 64 x 48 (Unicode's flag shape is not needed: these are pictures, because
// Windows has no flag glyphs in any of its fonts). Details that vanish at 12 to 20 pixels, such as
// the 50 stars or the Brazilian motto, are simplified.
struct Flag {
    const char* language;
    const char* shapes;
};

#define STC_STAR(transform) \
    "<path transform='" transform "' d='M0-1 .225-.309.951-.309.363.118.588.809 0 .382-.588.809-.363.118-.951-.309-.225-.309z'/>"

constexpr Flag kFlags[] = {
    {"en",
     "<path fill='#fff' d='M0 0h64v48H0z'/>"
     "<path fill='#b22234' d='M0 0h64v3.7H0zM0 7.4h64v3.7H0zM0 14.8h64v3.7H0zM0 22.2h64v3.6H0zM0 29.5h64v3.7H0z"
     "M0 36.9h64v3.7H0zM0 44.3h64V48H0z'/>"
     "<path fill='#3c3b6e' d='M0 0h29v25.8H0z'/>"
     "<g fill='#fff'><circle cx='5' cy='5' r='1.7'/><circle cx='14.5' cy='5' r='1.7'/><circle cx='24' cy='5' r='1.7'/>"
     "<circle cx='9.7' cy='12.9' r='1.7'/><circle cx='19.2' cy='12.9' r='1.7'/>"
     "<circle cx='5' cy='20.8' r='1.7'/><circle cx='14.5' cy='20.8' r='1.7'/><circle cx='24' cy='20.8' r='1.7'/></g>"},
    {"de",
     "<path fill='#000' d='M0 0h64v16H0z'/><path fill='#d00' d='M0 16h64v16H0z'/>"
     "<path fill='#ffce00' d='M0 32h64v16H0z'/>"},
    {"es",
     "<path fill='#aa151b' d='M0 0h64v48H0z'/><path fill='#f1bf00' d='M0 12h64v24H0z'/>"
     "<path fill='#aa151b' d='M14 19h10v7a5 5 0 0 1-10 0z'/><path fill='#fff' d='M19 19h5v5h-5z'/>"},
    {"fr",
     "<path fill='#fff' d='M0 0h64v48H0z'/><path fill='#002654' d='M0 0h21.3v48H0z'/>"
     "<path fill='#ce1126' d='M42.7 0H64v48H42.7z'/>"},
    {"it",
     "<path fill='#fff' d='M0 0h64v48H0z'/><path fill='#009246' d='M0 0h21.3v48H0z'/>"
     "<path fill='#ce2b37' d='M42.7 0H64v48H42.7z'/>"},
    {"pl", "<path fill='#fff' d='M0 0h64v24H0z'/><path fill='#dc143c' d='M0 24h64v24H0z'/>"},
    {"pt-BR",
     "<path fill='#009c3b' d='M0 0h64v48H0z'/><path fill='#ffdf00' d='M32 5 59 24 32 43 5 24z'/>"
     "<circle fill='#002776' cx='32' cy='24' r='10.5'/>"
     "<path fill='none' stroke='#fff' stroke-width='2.4' d='M22.5 21.5a24 24 0 0 1 19 6.5'/>"},
    {"tr",
     "<path fill='#e30a17' d='M0 0h64v48H0z'/><circle fill='#fff' cx='24' cy='24' r='12'/>"
     "<circle fill='#e30a17' cx='27' cy='24' r='9.6'/>"
     "<g fill='#fff'>" STC_STAR("translate(39.5 24) rotate(-90) scale(6)") "</g>"},
    {"ru",
     "<path fill='#fff' d='M0 0h64v16H0z'/><path fill='#0039a6' d='M0 16h64v16H0z'/>"
     "<path fill='#d52b1e' d='M0 32h64v16H0z'/>"},
    {"uk", "<path fill='#005bbb' d='M0 0h64v24H0z'/><path fill='#ffd500' d='M0 24h64v24H0z'/>"},
    {"zh-CN",
     "<path fill='#de2910' d='M0 0h64v48H0z'/><g fill='#ffde00'>" STC_STAR("translate(13 14) scale(8)")
         STC_STAR("translate(26 5.5) scale(2.9)") STC_STAR("translate(31 11) scale(2.9)")
             STC_STAR("translate(31 19) scale(2.9)") STC_STAR("translate(26 25) scale(2.9)") "</g>"},
    {"ja", "<path fill='#fff' d='M0 0h64v48H0z'/><circle fill='#bc002d' cx='32' cy='24' r='14'/>"},
    {"ko",
     "<path fill='#fff' d='M0 0h64v48H0z'/>"
     "<g transform='translate(32 24) rotate(33.7)'><path fill='#cd2e3a' d='M-11 0a11 11 0 0 1 22 0z'/>"
     "<path fill='#0047a0' d='M-11 0a11 11 0 0 0 22 0z'/><circle fill='#cd2e3a' cx='-5.5' cy='0' r='5.5'/>"
     "<circle fill='#0047a0' cx='5.5' cy='0' r='5.5'/></g>"
     "<g stroke='#000' stroke-width='2.2' fill='none'><path d='M9 15.5 15.5 6M11.8 17.4 18.3 7.9M14.6 19.3 21.1 9.8'/>"
     "<path d='M42.9 9.8 49.4 19.300M45.7 7.9 52.2 17.400M48.5 6 55 15.5'/>"
     "<path d='M42.9 38.2 49.4 28.700M45.7 40.1 52.2 30.600M48.5 42 55 32.5'/>"
     "<path d='M9 32.5 15.5 42M11.8 30.6 18.3 40.1M14.6 28.7 21.1 38.2'/></g>"},
};

// Rasterized at this height in design units; drawn smaller, never larger.
constexpr float kRasterUnits = 24.0F;

facet::ImageHandle image_of(std::size_t index) {
    static facet::ImageHandle handles[std::size(kFlags)];
    facet::ImageHandle& handle = handles[index];
    // A handle ends with the Facet context it was made in.
    if (facet::GetImageStatus(handle) == facet::ImageStatus::Invalid) {
        const std::string svg = std::string("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 48'>") +
                                kFlags[index].shapes + "</svg>";
        handle = facet::LoadSvgMemory(svg.c_str(), svg.size(), ImVec2(kRasterUnits * 4.0F / 3.0F, kRasterUnits));
    }
    return handle;
}

}  // namespace

void draw_flag(ImDrawList* draw_list, std::string_view language, ImVec2 center, float height) {
    for (std::size_t i = 0; i < std::size(kFlags); ++i) {
        if (language != kFlags[i].language) continue;
        const float h = std::round(height);
        const float w = std::round(height * 4.0F / 3.0F);
        const ImVec2 p0(std::round(center.x - w * 0.5F), std::round(center.y - h * 0.5F));
        const ImVec2 p1(p0.x + w, p0.y + h);
        const float radius = facet::Px(2.0F);
        facet::DrawImage(draw_list, image_of(i), p0, p1,
                         {.fit = facet::ImageFit::Cover, .radius = radius, .showStates = false});
        facet::StrokeRoundRect(draw_list, p0, p1, facet::ToU32(facet::T().colors.separator), radius);
        return;
    }
}

}  // namespace stc::ui
