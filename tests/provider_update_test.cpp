#include "launcher/provider_update.h"
#include "common/catalogue.h"
#include <fstream>
#include <iostream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace cave;
using namespace cave::launcher;
void Check(bool ok,const char* error) {if(!ok)throw std::runtime_error(error);}
int main(int argc,char** argv) {
  try {
    Check(argc==5,"Arguments: root, provider id, metadata, package");
    const auto& sdoj=BundledProvider("sdoj",Adapter::Sdoj);
#ifdef __linux__
    nativeRegistry=ReadRegistry(fs::canonical(argv[1]),Catalogue());
#endif
    ProviderUpdates updates;
    auto& state=updates.states[sdoj.id];
    state={true,"v1.9.1","v1.10.0"};
    Check(updates.Dots("sdoj",&sdoj)==std::pair{true,false},"Current update dot");
    Check(updates.Dots("sdoj",nullptr)==std::pair{false,true},"Alternate update dot");
    state.installed=false;
    Check(!state.Newer(),"Uninstalled version has an update dot");
    state={true,"v1.3.1-linux","v1.3.0-linux"};
    Check(!state.Newer(),"Downgrade offered");
    const auto root=fs::canonical(argv[1]);
    std::ifstream in(argv[3]);
    const std::string json((std::istreambuf_iterator<char>(in)),{});
    for(const auto& p:BundledProviders())if(p.id==argv[2]) {
      if(std::string_view(argv[3])=="--online") {
        Check(fs::is_empty(root),"Use an empty test directory");
        updates.Install(root,p);
        for(;;) {
          if(auto result=updates.FinishInstall()) {
            if(!result->okay)throw std::runtime_error(result->error);
            std::cout<<result->release->tag<<'\n';
            break;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
      } else {
        const auto release=ProviderRelease(p,json);
        InstallPackage(root,p,release,argv[4]);
        const auto local=InspectPackage(argv[4]);
        Check(local.provider && local.provider->id==p.id,"Local package identification");
        auto alternate=local.release;
        alternate.tag="v1.2.4";
        updates.InstallLocal(root,p,alternate,argv[4]);
        while(!updates.FinishInstall())std::this_thread::sleep_for(std::chrono::milliseconds(5));
        Check(updates.State(p).version=="v1.2.4" && HasRollback(root,p),"Local installation and backup");
        auto previous=(root/p.Program(kProviderTarget)).parent_path()/".evac-previous";
#ifdef _WIN32
        // A short-lived reader can block the rename of the backup during rollback.
        const auto reader=CreateFileW(previous.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                      nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        Check(reader!=INVALID_HANDLE_VALUE,"Open rollback directory");
        std::jthread releaseReader([reader]{
          std::this_thread::sleep_for(std::chrono::milliseconds(150));
          CloseHandle(reader);
        });
#endif
        RollbackPackage(root,p);
        updates.RolledBack(root,p);
        Check(updates.State(p).version==release.tag,"Restore previous version");
        // Force failure when publishing the next backup, after the program swap.
        fs::rename(previous/"index.json",previous/"held.json");
        bool failed=false;
        try {InstallPackage(root,p,alternate,argv[4]);}catch(const std::exception&){failed=true;}
        fs::rename(previous/"held.json",previous/"index.json");
        updates.RolledBack(root,p);
        Check(failed && updates.State(p).version==release.tag && HasRollback(root,p),"Interrupted swap lost previous version");
      }
      updates.Check(root,false);
      while(!updates.checks.empty()) {
        updates.Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      Check(updates.State(p).installed && !updates.State(p).version.empty(),"Installed version not remembered");
      if(std::string_view(argv[3])!="--online") {
        auto metadata=json;
        metadata.insert(1,R"("published_at":"2026-12-15T12:00:00Z",)");
        for(size_t pos=0;(pos=metadata.find("v1.2.3",pos))!=std::string::npos;pos+=6)
          metadata.replace(pos,6,"v1.3.0");
        auto drain=[](ProviderUpdates& service) {
          while(!service.checks.empty()) {
            service.Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
          }
        };
        updates.fetchLatest=[metadata](const std::string&){return metadata;};
        updates.Check(root,true);
        drain(updates);
        const auto checked=updates.State(p).checked;
        Check(updates.State(p).Newer() && checked>0 &&
              updates.State(p).publishedAt=="2026-12-15T12:00:00Z","Missing release information");
        ProviderUpdates offline;
        offline.fetchLatest=[](const std::string&)->std::string {throw std::runtime_error("GitHub HTTP 403");};
        offline.Check(root,false);
        drain(offline);
        Check(offline.State(p).error.empty() && offline.State(p).Newer(),"Offline cache");
        offline.Check(root,true);
        drain(offline);
        Check(offline.State(p).error=="GitHub HTTP 403" && offline.State(p).checked==checked &&
              offline.State(p).publishedAt==updates.State(p).publishedAt,"Startup refresh and cache retention");
        offline.Install(root,p);
        while(!offline.FinishInstall())std::this_thread::sleep_for(std::chrono::milliseconds(5));
        Check(offline.State(p).installFailed && offline.State(p).Newer() &&
              offline.State(p).error=="GitHub HTTP 403","Failed update must remain retryable");
      }
      const auto program=root/p.Program(kProviderTarget);
      Check(fs::is_regular_file(program) && fs::is_regular_file(program.parent_path()/"evac-version.txt"),"Incomplete install");
#ifndef _WIN32
      Check((fs::status(program).permissions()&fs::perms::owner_exec)!=fs::perms::none,"Missing executable permission");
#endif
      return 0;
    }
    throw std::runtime_error("Test provider missing");
  } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
