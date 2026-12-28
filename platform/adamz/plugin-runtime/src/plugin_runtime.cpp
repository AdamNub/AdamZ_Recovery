#include "adamz/plugins/plugin_runtime.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <sstream>
#include <utility>

namespace adamz::plugins {
namespace {
core::Error Error(core::ErrorCode code, const std::string& message) {
    return {code, message, "plugin-runtime", false, false};
}
bool ParseVersion(const std::string& value, unsigned long parts[3]) {
    std::istringstream input(value);
    std::string token;
    for (int i = 0; i < 3; ++i) {
        if (!std::getline(input, token, '.') || token.empty() ||
            (token.size() > 1 && token[0] == '0')) return false;
        for (unsigned char c : token) if (!std::isdigit(c)) return false;
        try { parts[i] = std::stoul(token); } catch (...) { return false; }
    }
    return !std::getline(input, token, '.');
}
}
PluginRuntime::PluginRuntime(IPluginSignatureVerifier& verifier,
    IPluginPermissionConsent& consent, IPluginSandboxHost& sandbox,
    std::string core_api_version)
    : verifier_(verifier), consent_(consent), sandbox_(sandbox),
      core_api_version_(std::move(core_api_version)) {}

bool PluginRuntime::SafeId(const std::string& v, std::size_t n) {
    if (v.empty() || v.size() > n) return false;
    for (unsigned char c : v)
        if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-' || c == ':')) return false;
    return true;
}
bool PluginRuntime::ValidVersion(const std::string& v) {
    unsigned long p[3]{}; return ParseVersion(v, p);
}
bool PluginRuntime::Compatible(const std::string& minimum, const std::string& current) {
    unsigned long a[3]{}, b[3]{};
    if (!ParseVersion(minimum, a) || !ParseVersion(current, b)) return false;
    for (int i=0;i<3;++i) { if (b[i] > a[i]) return true; if (b[i] < a[i]) return false; }
    return true;
}
bool PluginRuntime::AllowedCapability(const std::string& c) {
    static const char* allowed[] = {"ui.panel","ui.action","device.inspect",
        "storage.read","network.connect","logs.read","backup.create"};
    return std::any_of(std::begin(allowed), std::end(allowed),
        [&c](const char* v){ return c == v; });
}
core::Result<PluginRuntime::Entry*> PluginRuntime::FindLocked(const std::string& id) {
    auto i=entries_.find(id);
    if(i==entries_.end()) return core::Result<Entry*>::Failure(Error(core::ErrorCode::kTargetNotFound,"plugin not found"));
    return core::Result<Entry*>::Success(&i->second);
}
core::Result<const PluginRuntime::Entry*> PluginRuntime::FindLocked(const std::string& id) const {
    auto i=entries_.find(id);
    if(i==entries_.end()) return core::Result<const Entry*>::Failure(Error(core::ErrorCode::kTargetNotFound,"plugin not found"));
    return core::Result<const Entry*>::Success(&i->second);
}
core::Result<PluginSnapshot> PluginRuntime::Install(const PluginManifest& m,
    const std::string& package_ref) {
    if (!SafeId(m.plugin_id,96) || !SafeId(m.publisher_id,96) ||
        !ValidVersion(m.version) || !ValidVersion(m.minimum_core_api) ||
        m.package_digest.size()!=64 || !SafeId(package_ref,512) ||
        m.requested_capabilities.empty() || m.requested_capabilities.size()>32)
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kInvalidArgument,"invalid plugin manifest"));
    for(unsigned char c:m.package_digest) if(!std::isxdigit(c))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kInvalidArgument,"invalid package digest"));
    auto caps=m.requested_capabilities;
    std::sort(caps.begin(),caps.end());
    if(std::adjacent_find(caps.begin(),caps.end())!=caps.end() ||
       !std::all_of(caps.begin(),caps.end(),AllowedCapability))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kPolicyDenied,"duplicate or unsupported capability"));
    if(!Compatible(m.minimum_core_api,core_api_version_))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kUnsupportedCapability,"incompatible Core API"));
    const auto evidence=verifier_.Verify(package_ref);
    if(!evidence.verified || evidence.publisher_id!=m.publisher_id ||
       evidence.package_digest!=m.package_digest || evidence.trust_reference.empty())
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kSignatureInvalid,"package signature evidence mismatch"));
    if(!consent_.Approve(m.plugin_id,caps))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kAuthorizationRequired,"local permission approval denied"));
    std::lock_guard<std::mutex> lock(mutex_);
    if(entries_.count(m.plugin_id))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kInvalidArgument,"plugin already registered"));
    PluginSnapshot s{m.plugin_id,PluginState::kReady,caps,{}};
    entries_.emplace(m.plugin_id,Entry{m,package_ref,s});
    return core::Result<PluginSnapshot>::Success(s);
}
core::Result<PluginSnapshot> PluginRuntime::Start(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_); auto f=FindLocked(id);
    if(!f.ok()) return core::Result<PluginSnapshot>::Failure(f.error());
    auto& e=*f.value();
    if(e.snapshot.state!=PluginState::kReady && e.snapshot.state!=PluginState::kStopped)
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition,"plugin is not startable"));
    if(!sandbox_.Start(id,e.package_reference,e.snapshot.granted_capabilities)) {
        e.snapshot.state=PluginState::kFailed; e.snapshot.diagnostic_code="sandbox_start_failed";
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kIoFailure,"sandbox host rejected plugin start"));
    }
    e.snapshot.state=PluginState::kRunning; return core::Result<PluginSnapshot>::Success(e.snapshot);
}
core::Result<PluginSnapshot> PluginRuntime::Stop(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_); auto f=FindLocked(id);
    if(!f.ok()) return core::Result<PluginSnapshot>::Failure(f.error());
    auto& e=*f.value();
    if(e.snapshot.state!=PluginState::kRunning)
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kInvalidStateTransition,"plugin is not running"));
    if(!sandbox_.Stop(id)) return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kIoFailure,"sandbox stop failed"));
    e.snapshot.state=PluginState::kStopped; return core::Result<PluginSnapshot>::Success(e.snapshot);
}
core::Result<PluginSnapshot> PluginRuntime::Revoke(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_); auto f=FindLocked(id);
    if(!f.ok()) return core::Result<PluginSnapshot>::Failure(f.error());
    auto& e=*f.value();
    if(e.snapshot.state==PluginState::kRunning && !sandbox_.Stop(id))
        return core::Result<PluginSnapshot>::Failure(Error(core::ErrorCode::kIoFailure,"cannot stop plugin before revocation"));
    e.snapshot.granted_capabilities.clear(); e.snapshot.state=PluginState::kRevoked;
    e.snapshot.diagnostic_code="permissions_revoked";
    return core::Result<PluginSnapshot>::Success(e.snapshot);
}
core::Result<PluginSnapshot> PluginRuntime::Inspect(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_); auto f=FindLocked(id);
    if(!f.ok()) return core::Result<PluginSnapshot>::Failure(f.error());
    return core::Result<PluginSnapshot>::Success(f.value()->snapshot);
}
}  // namespace adamz::plugins
