#include "launcher/provider_update.h"
#include "common/catalogue.h"
#include <fstream>
#include <iostream>
#include <thread>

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
      }
      updates.Check(root,false);
      while(!updates.checks.empty()) {
        updates.Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      Check(updates.State(p).installed && !updates.State(p).version.empty(),"Installed version not remembered");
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