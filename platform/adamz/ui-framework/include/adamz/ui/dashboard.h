#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace adamz::ui {
enum class ActionRisk{kReadOnly,kMutating,kCritical};
struct QuickAction{std::string id,title,required_capability,operation_type;ActionRisk risk{ActionRisk::kReadOnly};};
struct CapabilityState{std::string id;bool available{false};};
struct DashboardSnapshot{std::string device_label,build_label;std::uint32_t active_operation_count{0};std::vector<CapabilityState> capabilities;};
struct DashboardTile{QuickAction action;bool enabled{false};std::string unavailable_reason;};
struct UiActionRequest{std::string action_id,operation_type,required_capability;ActionRisk risk{ActionRisk::kReadOnly};};
class IUiActionDispatcher{
public:virtual ~IUiActionDispatcher()=default;
 // Must route to Core; Core repeats readiness, compatibility, policy and authorization checks.
 virtual bool Dispatch(const UiActionRequest& request)=0;
};
class DashboardPresenter{
public:
 explicit DashboardPresenter(IUiActionDispatcher& dispatcher);
 std::vector<DashboardTile> Build(const DashboardSnapshot&,const std::vector<QuickAction>&)const;
 bool Invoke(const DashboardSnapshot&,const QuickAction&,bool user_confirmed,IUiActionDispatcher&)const;
private:IUiActionDispatcher& dispatcher_;
};
}
