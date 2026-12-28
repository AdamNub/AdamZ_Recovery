#include "adamz/plugins/plugin_runtime.h"
#include <cstdlib>
#include <iostream>
using namespace adamz;
namespace {
void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}}
class Verifier final:public plugins::IPluginSignatureVerifier{public:bool valid{true};plugins::PluginSignatureEvidence Verify(const std::string&)override{return {valid,"publisher","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","trust:key-1"};}};
class Consent final:public plugins::IPluginPermissionConsent{public:bool allow{true};bool Approve(const std::string&,const std::vector<std::string>&)override{return allow;}};
class Sandbox final:public plugins::IPluginSandboxHost{public:bool started{false};bool Start(const std::string&,const std::string&,const std::vector<std::string>&)override{started=true;return true;}bool Stop(const std::string&)override{started=false;return true;}};
plugins::PluginManifest Manifest(){return {"sample.viewer","1.2.0","1.0.0","publisher","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",{"ui.panel","device.inspect"}};}
}
int main(){Verifier v;Consent c;Sandbox s;plugins::PluginRuntime r(v,c,s,"1.1.0");
 auto installed=r.Install(Manifest(),"package:sample");Check(installed.ok()&&installed.value().state==plugins::PluginState::kReady,"verified and approved install");
 Check(r.Start("sample.viewer").ok()&&s.started,"start through sandbox host");
 Check(r.Stop("sample.viewer").ok()&&!s.started,"stop");
 Check(r.Revoke("sample.viewer").ok(),"revoke");
 Check(!r.Start("sample.viewer").ok(),"revoked plugin cannot restart");
 auto bad=Manifest();bad.requested_capabilities={"root.shell"};Check(!r.Install(bad,"package:bad").ok(),"unsupported capability denied");
 v.valid=false;bad=Manifest();bad.plugin_id="sample.bad";Check(!r.Install(bad,"package:bad").ok(),"signature failure denied");
 std::cout<<"All plugin runtime tests passed\n";
}
