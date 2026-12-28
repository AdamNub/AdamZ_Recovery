#include "adamz/customization/theme_engine.h"
#include <cstdlib>
#include <iostream>
using namespace adamz::customization;
namespace { void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}} }
int main(){
 ThemeEngine e; Check(ValidateTheme(DefaultDarkTheme()).valid,"dark preset validates");
 Check(ValidateTheme(DefaultLightTheme()).valid,"light preset validates");
 Check(e.Current().id=="adamz.midnight","dark is default");
 auto light=DefaultLightTheme(); Check(e.Apply(light).valid&&e.Current().id=="adamz.daylight","valid theme applies");
 auto bad=light; bad.id="../unsafe"; Check(!e.Apply(bad).valid,"unsafe id rejected");
 bad=light; bad.id=".."; Check(!e.Apply(bad).valid,"reserved traversal id rejected");
 Check(e.Current().id=="adamz.daylight","invalid apply preserves active theme");
 bad=light; bad.colors.text_primary=bad.colors.background;
 Check(!ValidateTheme(bad).valid,"low contrast rejected");
 bad=light; bad.colors.accent&=0x00FFFFFFU; Check(!ValidateTheme(bad).valid,"translucent token rejected");
 bad=light; bad.metrics.reduce_motion=true; Check(!ValidateTheme(bad).valid,"reduced motion requires zero scale");
 bad.metrics.motion_scale=0; Check(ValidateTheme(bad).valid,"reduced motion profile validates");
 e.Reset(); Check(e.Current().id=="adamz.midnight","reset restores default");
 std::cout<<"All theme engine tests passed\n";
}
