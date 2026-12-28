#pragma once
#include <string>
#include <vector>
namespace adamz::ui {
struct NavigationItem { std::string id,label,icon_name,required_capability; };
class NavigationModel {
public:
 bool SetItems(std::vector<NavigationItem> items);
 std::vector<NavigationItem> VisibleItems(const std::vector<std::string>& available)const;
 bool Select(const std::string& id,const std::vector<std::string>& available);
 const std::string& SelectedId()const noexcept;
 const std::vector<NavigationItem>& Items()const noexcept;
private: std::vector<NavigationItem> items_; std::string selected_id_;
};
}
