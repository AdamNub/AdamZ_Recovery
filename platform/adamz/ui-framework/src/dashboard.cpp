#include "adamz/ui/dashboard.h"
#include <algorithm>
namespace adamz::ui {
namespace {
bool Has(const DashboardSnapshot& s,const std::string& id){
 const auto it=std::find_if(s.capabilities.begin(),s.capabilities.end(),[&id](const auto& c){return c.id==id;});
 return it!=s.capabilities.end()&&it->available;
}
bool Valid(const QuickAction& a){return !a.id.empty()&&a.id.size()<=40&&!a.title.empty()&&a.title.size()<=48&&
 !a.required_capability.empty()&&a.required_capability.size()<=80&&!a.operation_type.empty()&&a.operation_type.size()<=48&&
 (a.risk==ActionRisk::kReadOnly||a.risk==ActionRisk::kMutating||a.risk==ActionRisk::kCritical);}
}
DashboardPresenter::DashboardPresenter(IUiActionDispatcher& d):dispatcher_(d){}
std::vector<DashboardTile> DashboardPresenter::Build(const DashboardSnapshot& s,const std::vector<QuickAction>& actions)const{
 std::vector<DashboardTile> out;if(actions.size()>12)return out;
 std::vector<std::string> seen;
 for(const auto& a:actions){if(!Valid(a)||std::find(seen.begin(),seen.end(),a.id)!=seen.end())continue;
  seen.push_back(a.id);const bool ok=Has(s,a.required_capability);
  out.push_back({a,ok,ok?"":"Required capability unavailable"});}
 return out;
}
bool DashboardPresenter::Invoke(const DashboardSnapshot& s,const QuickAction& a,bool confirmed)const{
 if(!Valid(a)||!Has(s,a.required_capability))return false;
 if(a.risk!=ActionRisk::kReadOnly&&!confirmed)return false;
 return dispatcher_.Dispatch({a.id,a.operation_type,a.required_capability,a.risk});
}
}
