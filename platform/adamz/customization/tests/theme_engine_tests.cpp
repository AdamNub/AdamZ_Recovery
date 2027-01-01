#include "adamz/customization/theme_engine.h"
#include <cstdlib>
#include <iostream>
using namespace adamz::customization;
class Store final : public IThemeProfileStore {
public:
 bool Load(ThemeProfile& out) override { if(!load_ok)return false;out=value;return true; }
 bool Save(const ThemeProfile& in) override { if(!save_ok)return false;value=in;return true; }
 ThemeProfile value{DefaultDarkTheme()};bool load_ok{true},save_ok{true};
};
namespace { void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}} }
int main(){
 ThemeEngine e; Store store; Check(ValidateTheme(DefaultDarkTheme()).valid,"dark preset validates");
 Check(ValidateTheme(DefaultLightTheme()).valid,"light preset validates");
 Check(e.Current().id=="adamz.midnight","dark is default");
 auto light=DefaultLightTheme(); Check(e.Apply(light).valid&&e.Current().id=="adamz.daylight","valid theme applies");
 auto bad=light; bad.id="../unsafe"; Check(!e.Apply(bad).valid,"unsafe id rejected");
 bad=light; bad.id=".."; Check(!e.Apply(bad).valid,"reserved traversal id rejected");
 bad=light; bad.display_name="Bad\nTheme"; Check(!e.Apply(bad).valid,"control characters in display name rejected");
 Check(e.Current().id=="adamz.daylight","invalid apply preserves active theme");
 bad=light; bad.colors.text_primary=bad.colors.background;
 Check(!ValidateTheme(bad).valid,"low contrast rejected");
 bad=light; bad.colors.accent&=0x00FFFFFFU; Check(!ValidateTheme(bad).valid,"translucent token rejected");
 bad=light; bad.metrics.reduce_motion=true; Check(!ValidateTheme(bad).valid,"reduced motion requires zero scale");
 bad.metrics.motion_scale=0; Check(ValidateTheme(bad).valid,"reduced motion profile validates");
 store.save_ok=false;bad=light;bad.id="adamz.persist-fail";
 Check(!e.ApplyAndPersist(bad,store).valid&&e.Current().id=="adamz.daylight",
       "failed persistence leaves active theme unchanged");
 store.save_ok=true;Check(e.ApplyAndPersist(light,store).valid,"valid theme persists before activation");
 store.value=DefaultDarkTheme();Check(e.Restore(store).valid&&e.Current().id=="adamz.midnight",
       "validated stored theme restores");
 store.value=light;store.value.colors.text_primary=store.value.colors.background;
 Check(!e.Restore(store).valid&&e.Current().id=="adamz.midnight",
       "invalid stored theme cannot replace active theme");
 e.Reset(); Check(e.Current().id=="adamz.midnight","reset restores default");
 std::cout<<"All theme engine tests passed\n";
}
