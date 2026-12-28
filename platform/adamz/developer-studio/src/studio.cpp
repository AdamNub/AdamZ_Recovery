#include "adamz/studio/studio.h"
#include <cctype>
namespace adamz::studio {
namespace { core::Error Error(core::ErrorCode c,const std::string&m){return {c,m,"developer-studio",false,false};} }
bool DeveloperStudio::SafeToken(const std::string&v,std::size_t n){
 if(v.empty()||v.size()>n)return false;
 for(unsigned char c:v)if(!(std::isalnum(c)||c=='_'||c=='-'||c=='.'||c==':'))return false;
 return true;
}
core::Result<StudioJob> DeveloperStudio::Submit(const WorkspaceManifest&m,const BuildTask&t){
 if(m.schema_version!=1||!SafeToken(m.workspace_id,96)||!SafeToken(m.platform,64)||
    !SafeToken(m.source_revision,128)||!SafeToken(t.task_id,96)||
    !SafeToken(t.workspace_id,96)||!SafeToken(t.input_reference,512)||
    t.workspace_id!=m.workspace_id||!workspaces_.Contains(m.workspace_id))
  return core::Result<StudioJob>::Failure(Error(core::ErrorCode::kInvalidArgument,"invalid or unknown workspace/task"));
 switch(t.kind){
  case TaskKind::kValidateDeviceTree: case TaskKind::kBuildBootImage:
  case TaskKind::kRunTests: case TaskKind::kCollectDiagnostics: break;
  default:return core::Result<StudioJob>::Failure(Error(core::ErrorCode::kPolicyDenied,"unsupported studio task"));
 }
 auto submitted=backend_.Submit(t);
 if(!submitted.ok())return core::Result<StudioJob>::Failure(submitted.error());
 if(!SafeToken(submitted.value(),128))
  return core::Result<StudioJob>::Failure(Error(core::ErrorCode::kIntegrityFailure,"backend returned invalid job reference"));
 return core::Result<StudioJob>::Success({submitted.value(),JobState::kQueued,{}});
}
}  // namespace adamz::studio
