#include "adamz/studio/studio.h"
#include <cstdlib>
#include <iostream>
using namespace adamz;
namespace {
void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}}
class Workspaces final:public studio::IWorkspaceCatalog{public:bool Contains(const std::string&id)const override{return id=="tree-main";}};
class Backend final:public studio::IBuildBackend{public:bool called{false};core::Result<std::string> Submit(const studio::BuildTask&)override{called=true;return core::Result<std::string>::Success("job-42");}};
}
int main(){Workspaces w;Backend b;studio::DeveloperStudio s(w,b);
 studio::WorkspaceManifest m{"tree-main","android-recovery","abc123",1};
 studio::BuildTask t{"task-1",studio::TaskKind::kBuildBootImage,"tree-main","source-ref"};
 auto r=s.Submit(m,t);Check(r.ok()&&r.value().job_id=="job-42"&&b.called,"remote build submitted");
 auto bad=t;bad.input_reference="; rm -rf /";b.called=false;
 Check(!s.Submit(m,bad).ok()&&!b.called,"command-like input rejected before backend");
 bad=t;bad.workspace_id="other";Check(!s.Submit(m,bad).ok(),"workspace binding enforced");
 std::cout<<"All Developer Studio tests passed\n";
}
