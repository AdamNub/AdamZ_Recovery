#include "adamz/remote/session_manager.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;
namespace {
void Check(bool v, const char* m) { if (!v) { std::cerr << "FAIL: " << m << '\n'; std::exit(1); } }
class Auth final : public remote::IRemotePairingAuthenticator {
public:
    bool ok{true};
    core::Result<remote::AuthenticatedPeer> AuthenticateChallenge(const std::string&) override {
        if (!ok) return core::Result<remote::AuthenticatedPeer>::Failure(
            {core::ErrorCode::kSignatureInvalid,"bad challenge","test",false,false});
        return core::Result<remote::AuthenticatedPeer>::Success({"pc-01","auth-evidence"});
    }
};
class Consent final : public remote::IRemoteLocalConsent {
public:
    bool pair{true}, scope{true}, command{false};
    core::Result<bool> ApprovePairing(const remote::AuthenticatedPeer&) override {
        return core::Result<bool>::Success(pair);
    }
    core::Result<bool> ApproveScope(const std::string&, const remote::SessionScope&) override {
        return core::Result<bool>::Success(scope);
    }
    core::Result<bool> ApproveCommand(const std::string&, const std::string&, bool) override {
        return core::Result<bool>::Success(command);
    }
};
class Clock final : public remote::IRemoteClock {
public:
    std::uint64_t now{1000};
    std::uint64_t NowUnixSeconds() const override { return now; }
};
}
int main() {
    Auth auth; Consent consent; Clock clock;
    remote::RemoteSessionManager manager(auth, consent, clock);
    auto paired=manager.Pair("one-time-challenge");
    Check(paired.ok() && paired.value().authenticated,"pairing with local approval");
    Check(!paired.value().scope.destructive_operations_allowed,"pair grants read-only scope");
    auto inspect=manager.AuthorizeCommand(paired.value().session_id,"inspect",false);
    Check(inspect.ok() && inspect.value().permitted,"scoped inspect allowed");
    auto flash=manager.AuthorizeCommand(paired.value().session_id,"flash",true);
    Check(!flash.ok(),"unknown destructive command rejected");
    auto delete_attempt=manager.AuthorizeCommand(paired.value().session_id,"request_cancel",true);
    Check(delete_attempt.ok() && !delete_attempt.value().permitted,"destructive command requires local consent");
    consent.command=true;
    Check(manager.AuthorizeCommand(paired.value().session_id,"request_cancel",true).value().permitted,
          "explicit local destructive consent");
    remote::SessionScope too_long{{"inspect"},clock.now+3601,false};
    Check(!manager.RequestSession("pc-01",too_long).ok(),"session lifetime bounded");
    remote::SessionScope destructive{{"inspect"},clock.now+60,true};
    Check(!manager.RequestSession("pc-01",destructive).ok(),"standing destructive scope denied");
    consent.scope=false;
    remote::SessionScope read_scope{{"inspect","get_status"},clock.now+120,false};
    Check(!manager.RequestSession("pc-01",read_scope).ok(),"scope requires local approval");
    consent.scope=true;
    auto second=manager.RequestSession("pc-01",read_scope);
    Check(second.ok(),"approved scoped session");
    clock.now += 121;
    Check(!manager.AuthorizeCommand(second.value().session_id,"inspect",false).ok(),"expired session rejected");
    Check(manager.Revoke(paired.value().session_id).ok(),"revoke");
    Check(!manager.AuthorizeCommand(paired.value().session_id,"inspect",false).ok(),"revoked session denied");
    auth.ok=false;
    Check(!manager.Pair("another-challenge").ok(),"authenticator failure propagated");
    std::cout << "All remote session manager tests passed\n";
}
