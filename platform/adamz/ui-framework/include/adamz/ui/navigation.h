#pragma once
#include <cstddef>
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
class DockModel {
public:
 bool SetPinnedItems(const NavigationModel& navigation, std::vector<std::string> ids);
 std::vector<NavigationItem> VisibleItems(const NavigationModel& navigation,
     const std::vector<std::string>& available_capabilities) const;
 const std::vector<std::string>& PinnedIds() const noexcept;
private:
 std::vector<std::string> pinned_ids_;
};

// Bounded back-stack over NavigationModel destinations with capability pruning.
class NavigationHistory {
public:
 explicit NavigationHistory(std::size_t max_depth = 16);
 bool SetRoot(const NavigationModel& navigation, const std::string& id,
              const std::vector<std::string>& available);
 bool Push(const NavigationModel& navigation, const std::string& id,
           const std::vector<std::string>& available);
 bool Back(NavigationModel& navigation, const std::vector<std::string>& available);
 bool PopToRoot(NavigationModel& navigation, const std::vector<std::string>& available);
 void PruneUnavailable(const NavigationModel& navigation,
                       const std::vector<std::string>& available);
 bool CanGoBack() const noexcept;
 const std::string& CurrentId() const noexcept;
 const std::vector<std::string>& Stack() const noexcept;
 std::vector<std::string> Breadcrumbs(const NavigationModel& navigation) const;
private:
 std::size_t max_depth_;
 std::vector<std::string> stack_;
 std::string empty_;
};

}
