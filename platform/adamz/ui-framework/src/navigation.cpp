#include "adamz/ui/navigation.h"
#include <algorithm>
#include <utility>
namespace adamz::ui {
namespace {
bool Has(const std::vector<std::string>& caps,const std::string& required){
 return required.empty()||std::find(caps.begin(),caps.end(),required)!=caps.end();
}
bool SafeId(const std::string& id){
 if(id.empty()||id.size()>40)return false;
 for(char c:id)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='.'||c=='-'||c=='_'))return false;
 return true;
}
}
bool NavigationModel::SetItems(std::vector<NavigationItem> items){
 if(items.empty()||items.size()>8)return false;
 for(std::size_t i=0;i<items.size();++i){
  if(!SafeId(items[i].id)||items[i].label.empty()||items[i].label.size()>32||
   items[i].icon_name.empty()||items[i].icon_name.size()>48||items[i].required_capability.size()>80)return false;
  for(std::size_t j=0;j<i;++j)if(items[i].id==items[j].id)return false;
 }
 items_=std::move(items);
 const bool exists=std::any_of(items_.begin(),items_.end(),[this](const auto& x){return x.id==selected_id_;});
 if(!exists)selected_id_=items_.front().id; return true;
}
std::vector<NavigationItem> NavigationModel::VisibleItems(const std::vector<std::string>& caps)const{
 std::vector<NavigationItem> out;for(const auto& x:items_)if(Has(caps,x.required_capability))out.push_back(x);return out;
}
bool NavigationModel::Select(const std::string& id,const std::vector<std::string>& caps){
 const auto it=std::find_if(items_.begin(),items_.end(),[&id](const auto& x){return x.id==id;});
 if(it==items_.end()||!Has(caps,it->required_capability))return false;selected_id_=id;return true;
}
const std::string& NavigationModel::SelectedId()const noexcept{return selected_id_;}
const std::vector<NavigationItem>& NavigationModel::Items()const noexcept{return items_;}
}
