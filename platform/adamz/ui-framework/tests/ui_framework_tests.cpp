#include "adamz/ui/navigation.h"
#include "adamz/ui/dashboard.h"
#include <cstdlib>
#include <iostream>
using namespace adamz::ui;
namespace {void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}}
class Dispatcher final:public IUiActionDispatcher{public:bool Dispatch(const UiActionRequest&r)override{++calls;last=r;return accept;}bool accept{true};int calls{0};UiActionRequest last{};};}
int main(){
 NavigationModel n;Check(n.SetItems({{"home","Home","house",""},{"install","Install","package","package.inspect"},
 {"backup","Backup","archive","backup.create"},{"tools","Tools","wrench",""}}),"navigation accepted");
 Check(n.VisibleItems({"package.inspect"}).size()==3,"capability-gated destinations hidden");
 Check(!n.Select("backup",{"package.inspect"}),"unavailable destination not selectable");
 Check(n.Select("install",{"package.inspect"})&&n.SelectedId()=="install","selection retained");
 Check(!n.SetItems({{"dup","One","one",""},{"dup","Two","two",""}}),"duplicate ids rejected");
 Check(!n.SetItems({{"../escape","Bad","bad",""}}),"unsafe id rejected");
 Check(!n.SetItems({{"bad","Bad\nLabel","bad",""}}),"control characters in navigation label rejected");
 Check(!n.SetItems({{"bad","Bad","bad icon",""}}),"invalid icon token rejected");
 Check(!n.SetItems({{"bad","Bad","bad","capability with spaces"}}),"invalid capability token rejected");
 DockModel dock;Check(dock.SetPinnedItems(n,{"home","install","backup"}),"three-item dock accepted");
 Check(dock.VisibleItems(n,{"package.inspect"}).size()==2,"dock hides unavailable destinations");
 Check(!dock.SetPinnedItems(n,{"home","install"}),"dock requires at least three items");
 Check(!dock.SetPinnedItems(n,{"home","install","install"}),"dock rejects duplicate pins");
 Check(!dock.SetPinnedItems(n,{"home","install","backup","tools","home","backup"}),"dock bounds pin count");
 Dispatcher d;DashboardPresenter p(d);
 DashboardSnapshot s{"Verified device","Recovery build",1,{{"package.inspect",true},{"partition.wipe",true},{"backup.create",false}}};
 std::vector<QuickAction>a{{"inspect","Inspect device","package.inspect","inspect",ActionRisk::kReadOnly},
 {"wipe","Wipe data","partition.wipe","wipe",ActionRisk::kCritical},
 {"backup","Create backup","backup.create","backup",ActionRisk::kMutating}};
 auto tiles=p.Build(s,a);Check(tiles.size()==3&&tiles[0].enabled&&!tiles[2].enabled,"tiles reflect capabilities");
 Check(p.Invoke(s,a[0],false)&&d.calls==1,"read-only request dispatches through Core boundary");
 Check(!p.Invoke(s,a[1],false)&&d.calls==1,"mutating action requires confirmation");
 Check(p.Invoke(s,a[1],true)&&d.calls==2,"confirmed action only submits Core request");
 Check(!p.Invoke(s,a[2],true),"unavailable capability cannot dispatch");
 Check(p.Build(s,std::vector<QuickAction>(13,a[0])).empty(),"oversized dashboard rejected");
 auto duplicates=p.Build(s,{a[0],a[0]});Check(duplicates.size()==1,"duplicate dashboard action ids collapsed");
 auto unknown_risk=a[0];unknown_risk.risk=static_cast<ActionRisk>(99);
 Check(!p.Invoke(s,unknown_risk,true)&&d.calls==2,"unknown action risk rejected");
 NavigationHistory hist(3);
 Check(!hist.CanGoBack()&&hist.CurrentId().empty(),"empty history starts clear");
 Check(hist.SetRoot(n,"home",{"package.inspect","backup.create"}),"history root set");
 Check(hist.Push(n,"install",{"package.inspect","backup.create"}),"push install");
 Check(hist.Push(n,"install",{"package.inspect","backup.create"})&&hist.Stack().size()==2,"duplicate top collapsed");
 Check(hist.Push(n,"backup",{"package.inspect","backup.create"}),"push backup");
 Check(hist.Push(n,"tools",{"package.inspect","backup.create"}),"push tools trims middle");
 Check(hist.Stack().size()==3&&hist.Stack().front()=="home"&&hist.CurrentId()=="tools","root anchored under max depth");
 auto crumbs=hist.Breadcrumbs(n);
 Check(crumbs.size()==3&&crumbs[0]=="Home"&&crumbs[1]=="Backup"&&crumbs[2]=="Tools","breadcrumbs resolve labels");
 Check(!hist.Push(n,"backup",{"package.inspect"}),"unavailable push rejected");
 hist.PruneUnavailable(n,{"package.inspect"});
 Check(hist.Stack().size()==2&&hist.Stack()[0]=="home"&&hist.Stack()[1]=="tools","revoked capability pruned");
 Check(hist.Back(n,{"package.inspect"})&&n.SelectedId()=="home"&&!hist.CanGoBack(),"back restores root");
 Check(hist.Push(n,"tools",{"package.inspect"})&&hist.PopToRoot(n,{"package.inspect"})&&hist.CurrentId()=="home","pop to root");
 std::cout<<"All UI framework tests passed\n";
}
