#include "adamz/customization/theme_engine.h"
#include <algorithm>
#include <cmath>
#include <utility>
namespace adamz::customization {
namespace {
double Channel(std::uint32_t color, unsigned shift) {
 const double value=static_cast<double>((color>>shift)&0xFFU)/255.0;
 return value<=0.04045 ? value/12.92 : std::pow((value+0.055)/1.055,2.4);
}
double Luminance(std::uint32_t c) {
 return 0.2126*Channel(c,16)+0.7152*Channel(c,8)+0.0722*Channel(c,0);
}
bool Opaque(std::uint32_t c) { return (c>>24U)==0xFFU; }
bool Bounded(float v,float lo,float hi) { return std::isfinite(v)&&v>=lo&&v<=hi; }
}
double ContrastRatio(std::uint32_t fg,std::uint32_t bg) {
 const double a=Luminance(fg),b=Luminance(bg);
 return (std::max(a,b)+0.05)/(std::min(a,b)+0.05);
}
ThemeProfile DefaultDarkTheme() { return ThemeProfile{}; }
ThemeProfile DefaultLightTheme() {
 ThemeProfile p; p.id="adamz.daylight"; p.display_name="Adamz Daylight";
 p.colors.background=0xFFF4F6FB; p.colors.surface=0xFFFFFFFF;
 p.colors.elevated_surface=0xFFE8EDF7; p.colors.text_primary=0xFF171D2A;
 p.colors.text_secondary=0xFF4E5A70; p.colors.accent=0xFF3458D4;
 p.colors.border=0xFFB8C2D5; p.colors.success=0xFF087A55;
 p.colors.warning=0xFF855000; p.colors.danger=0xFFB3263A; return p;
}
ThemeValidation ValidateTheme(const ThemeProfile& p) {
 ThemeValidation r; const auto fail=[&r](const std::string& e){r.errors.push_back(e);};
 if(p.id=="."||p.id==".."||p.id.empty()||p.id.size()>48) fail("theme id must contain 1..48 characters");
 for(char c:p.id) if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='.'||c=='-'||c=='_')) {
  fail("theme id contains unsupported characters"); break;
 }
 if(p.display_name.empty()||p.display_name.size()>64) fail("theme display name must contain 1..64 characters");
 for(unsigned char c:p.display_name) if(c<0x20||c==0x7f) {
  fail("theme display name contains control characters"); break;
 }
 const std::uint32_t colors[]={p.colors.background,p.colors.surface,p.colors.elevated_surface,
  p.colors.text_primary,p.colors.text_secondary,p.colors.accent,p.colors.border,
  p.colors.success,p.colors.warning,p.colors.danger};
 for(auto c:colors) if(!Opaque(c)){fail("theme colors must be opaque ARGB values");break;}
 const double threshold=p.metrics.high_contrast?7.0:4.5;
 if(ContrastRatio(p.colors.text_primary,p.colors.background)<threshold) fail("primary text contrast below accessibility threshold");
 if(ContrastRatio(p.colors.text_secondary,p.colors.background)<threshold) fail("secondary text contrast below accessibility threshold");
 if(ContrastRatio(p.colors.text_primary,p.colors.surface)<threshold) fail("primary text contrast on surface below accessibility threshold");
 if(ContrastRatio(p.colors.text_secondary,p.colors.surface)<threshold) fail("secondary text contrast on surface below accessibility threshold");
 if(ContrastRatio(p.colors.text_primary,p.colors.elevated_surface)<threshold) fail("primary text contrast on elevated surface below accessibility threshold");
 if(ContrastRatio(p.colors.text_secondary,p.colors.elevated_surface)<threshold) fail("secondary text contrast on elevated surface below accessibility threshold");
 if(ContrastRatio(p.colors.accent,p.colors.background)<3.0) fail("accent contrast below 3.0:1");
 if(!Bounded(p.metrics.base_spacing,2,24)) fail("base spacing must be 2..24 dp");
 if(!Bounded(p.metrics.corner_radius,0,36)) fail("corner radius must be 0..36 dp");
 if(!Bounded(p.metrics.control_height,40,80)) fail("control height must be 40..80 dp");
 if(!Bounded(p.metrics.body_text_size,12,24)) fail("body text size must be 12..24 sp");
 if(!Bounded(p.metrics.title_text_size,18,36)) fail("title text size must be 18..36 sp");
 if(!Bounded(p.metrics.motion_scale,0,1.5F)) fail("motion scale must be 0..1.5");
 if(p.metrics.density!=Density::kCompact&&p.metrics.density!=Density::kBalanced&&p.metrics.density!=Density::kComfortable)
  fail("unknown density mode");
 if(p.metrics.reduce_motion&&p.metrics.motion_scale>0) fail("reduced-motion themes require zero motion scale");
 r.valid=r.errors.empty(); return r;
}
ThemeEngine::ThemeEngine():current_(DefaultDarkTheme()){}
ThemeEngine::ThemeEngine(ThemeProfile p):current_(DefaultDarkTheme()){if(ValidateTheme(p).valid)current_=std::move(p);}
ThemeValidation ThemeEngine::Apply(const ThemeProfile& p){auto r=ValidateTheme(p);if(r.valid)current_=p;return r;}
ThemeValidation ThemeEngine::ApplyAndPersist(const ThemeProfile& p,IThemeProfileStore& store){
 auto result=ValidateTheme(p);if(!result.valid)return result;
 if(!store.Save(p)){result.valid=false;result.errors.push_back("theme profile persistence failed");return result;}
 current_=p;return result;
}
ThemeValidation ThemeEngine::Restore(IThemeProfileStore& store){
 ThemeProfile restored;
 if(!store.Load(restored))return {false,{"theme profile could not be loaded"}};
 auto result=ValidateTheme(restored);if(!result.valid)return result;
 current_=std::move(restored);return result;
}
const ThemeProfile& ThemeEngine::Current()const noexcept{return current_;}
void ThemeEngine::Reset(){current_=DefaultDarkTheme();}
}  // namespace adamz::customization
