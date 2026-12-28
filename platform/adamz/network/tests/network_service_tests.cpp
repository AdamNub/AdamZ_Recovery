#include "adamz/network/network_service.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;

namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class FakeProvider final : public network::INetworkProvider {
public:
    std::string provider_id{"wifi"};
    std::string session_id{"session-1"};
    bool connect_ok{true};
    bool disconnect_ok{true};
    bool return_connected{true};
    std::vector<network::NetworkCapability> Capabilities() const override {
        return {{"wifi-direct", true, false}, {"ethernet", false, true}};
    }
    core::Result<network::NetworkSession> Connect(const std::string&) override {
        if (!connect_ok) return core::Result<network::NetworkSession>::Failure(
            {core::ErrorCode::kIoFailure, "connect failed", "fake", true, false});
        return core::Result<network::NetworkSession>::Success(
            {session_id, provider_id, return_connected});
    }
    core::Result<bool> Disconnect(const std::string&) override {
        if (!disconnect_ok) return core::Result<bool>::Failure(
            {core::ErrorCode::kIoFailure, "disconnect failed", "fake", true, false});
        return core::Result<bool>::Success(true);
    }
};
}  // namespace

int main() {
    network::NetworkService service;
    FakeProvider provider;
    Check(service.RegisterProvider({"wifi", &provider}).ok(), "register provider");
    Check(!service.RegisterProvider({"wifi", &provider}).ok(), "duplicate provider rejected");
    Check(!service.RegisterProvider({"bad/id", &provider}).ok(), "unsafe provider ID rejected");

    auto caps = service.Capabilities();
    Check(caps.ok() && caps.value().size() == 2, "capabilities aggregated");
    Check(caps.value()[0].transport_id == "wifi:wifi-direct", "transport namespaced");

    auto session = service.Connect("wifi", "opaque-profile-ref");
    Check(session.ok() && session.value().connected, "connect succeeds");
    Check(service.Snapshot().sessions.size() == 1, "session tracked");
    Check(!service.Connect("missing", "profile").ok(), "unknown provider rejected");

    provider.return_connected = false;
    Check(!service.Connect("wifi", "profile").ok(), "disconnected provider result rejected");
    provider.return_connected = true;

    provider.session_id = "session-1";
    Check(!service.Connect("wifi", "profile").ok(), "duplicate session rejected");

    Check(!service.Disconnect("not-managed").ok(), "unknown session cannot disconnect");
    Check(service.Disconnect("session-1").ok(), "managed session disconnects");
    Check(service.Snapshot().sessions.empty(), "disconnected session removed");

    provider.connect_ok = false;
    Check(!service.Connect("wifi", "profile").ok(), "provider connect failure propagated");
    provider.connect_ok = true;

    auto session2 = service.Connect("wifi", "profile-2");
    Check(session2.ok(), "second session connects");
    provider.disconnect_ok = false;
    Check(!service.Disconnect(session2.value().session_id).ok(), "disconnect failure propagated");
    Check(service.Snapshot().sessions.size() == 1, "failed disconnect remains tracked");

    std::cout << "All network service tests passed\n";
    return 0;
}
