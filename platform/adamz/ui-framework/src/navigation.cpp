#include "adamz/ui/navigation.h"
#include <algorithm>
#include <utility>
namespace adamz::ui {
namespace {
bool Has(const std::vector<std::string>& caps,const std::string& required){
 return required.empty()||std::find(caps.begin(),caps.end(),required)!=caps.end();
}
bool SafeUiToken(const std::string& value, std::size_t max_len) {
 if(value.empty()||value.size()>max_len)return false;
 for(unsigned char c:value)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
  (c>='0'&&c<='9')||c=='.'||c=='-'||c=='_'))return false;
 return true;
}
bool SafeLabel(const std::string& label) {
 if(label.empty()||label.size()>32)return false;
 for(unsigned char c:label)if(c<0x20||c==0x7f)return false;
 return true;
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
  if(!SafeId(items[i].id)||!SafeLabel(items[i].label)||
   !SafeUiToken(items[i].icon_name,48)||
   (!items[i].required_capability.empty()&&!SafeUiToken(items[i].required_capability,80)))return false;
  for(std::size_t j=0;j<i;++j)if(items[i].id==items[j].id)return false;
 }
 items_=std::move(items);
 const bool exists=std::any_of(items_.begin(),items_.end(),[this](const auto& x){return x.id==selected_id_;});
 if(!exists) {
  selected_id_=items_.front().id;
 }
 return true;
}
std::vector<NavigationItem> NavigationModel::VisibleItems(const std::vector<std::string>& caps)const{
 std::vector<NavigationItem> out;for(const auto& x:items_)if(Has(caps,x.required_capability))out.push_back(x);return out;
}
bool NavigationModel::Select(const std::string& id,const std::vector<std::string>& caps){
 const auto it=std::find_if(items_.begin(),items_.end(),[&id](const auto& x){return x.id==id;});
 if(it==items_.end()||!Has(caps,it->required_capability))return false;
 selected_id_=id;
 return true;
}
const std::string& NavigationModel::SelectedId()const noexcept{return selected_id_;}
const std::vector<NavigationItem>& NavigationModel::Items()const noexcept{return items_;}
bool DockModel::SetPinnedItems(const NavigationModel& navigation,std::vector<std::string> ids){
 if(ids.size()<3||ids.size()>5)return false;
 for(std::size_t i=0;i<ids.size();++i){
  const auto& all=navigation.Items();
  if(std::none_of(all.begin(),all.end(),[&ids,i](const auto& item){return item.id==ids[i];}))return false;
  for(std::size_t j=0;j<i;++j)if(ids[i]==ids[j])return false;
 }
 pinned_ids_=std::move(ids);return true;
}
std::vector<NavigationItem> DockModel::VisibleItems(const NavigationModel& navigation,
 const std::vector<std::string>& caps)const{
 std::vector<NavigationItem> out;
 for(const auto& item:navigation.VisibleItems(caps))
  if(std::find(pinned_ids_.begin(),pinned_ids_.end(),item.id)!=pinned_ids_.end())out.push_back(item);
 return out;
}
const std::vector<std::string>& DockModel::PinnedIds()const noexcept{return pinned_ids_;}
namespace {
const NavigationItem* FindItem(const NavigationModel& navigation,const std::string& id){
 const auto& items=navigation.Items();
 const auto it=std::find_if(items.begin(),items.end(),[&id](const auto& x){return x.id==id;});
 return it==items.end()?nullptr:&(*it);
}
}
NavigationHistory::NavigationHistory(std::size_t max_depth)
 : max_depth_(std::clamp<std::size_t>(max_depth,2,64)){}
bool NavigationHistory::SetRoot(const NavigationModel& navigation,const std::string& id,
 const std::vector<std::string>& available){
 const auto* item=FindItem(navigation,id);
 if(!item||!Has(available,item->required_capability))return false;
 stack_.clear();stack_.push_back(id);return true;
}
bool NavigationHistory::Push(const NavigationModel& navigation,const std::string& id,
 const std::vector<std::string>& available){
 const auto* item=FindItem(navigation,id);
 if(!item||!Has(available,item->required_capability))return false;
 if(!stack_.empty()&&stack_.back()==id)return true;
 stack_.push_back(id);
 if(stack_.size()>max_depth_){
  // Keep root anchored and drop oldest intermediate entries.
  stack_.erase(stack_.begin()+1,
               stack_.begin()+1+static_cast<std::ptrdiff_t>(stack_.size()-max_depth_));
 }
 return true;
}
bool NavigationHistory::Back(NavigationModel& navigation,
 const std::vector<std::string>& available){
 PruneUnavailable(navigation,available);
 if(stack_.size()<=1)return false;
 stack_.pop_back();
 return navigation.Select(stack_.back(),available);
}
bool NavigationHistory::PopToRoot(NavigationModel& navigation,
 const std::vector<std::string>& available){
 PruneUnavailable(navigation,available);
 if(stack_.empty())return false;
 stack_.resize(1);
 return navigation.Select(stack_.front(),available);
}
void NavigationHistory::PruneUnavailable(const NavigationModel& navigation,
 const std::vector<std::string>& available){
 stack_.erase(std::remove_if(stack_.begin(),stack_.end(),
  [&navigation,&available](const std::string& id){
   const auto* item=FindItem(navigation,id);
   return !item||!Has(available,item->required_capability);
  }),stack_.end());
}
bool NavigationHistory::CanGoBack()const noexcept{return stack_.size()>1;}
const std::string& NavigationHistory::CurrentId()const noexcept{
 return stack_.empty()?empty_:stack_.back();
}
const std::vector<std::string>& NavigationHistory::Stack()const noexcept{return stack_;}
std::vector<std::string> NavigationHistory::Breadcrumbs(const NavigationModel& navigation)const{
 std::vector<std::string> out;out.reserve(stack_.size());
 for(const auto& id:stack_){
  const auto* item=FindItem(navigation,id);
  if(item)out.push_back(item->label);
 }
 return out;
}
}
