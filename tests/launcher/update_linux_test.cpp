#include "launcher/linux_update.h"
#include <curl/curl.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

// Only the test executable redirects HTTPS. The production host, redirect policy
// and certificate verification still run on every request.
extern "C" CURL* __real_curl_easy_init();
extern "C" CURL* __wrap_curl_easy_init() {
    auto* handle=__real_curl_easy_init();
    const char* port=std::getenv("EVAC_TEST_UPDATE_HTTPS_PORT");
    if(!handle || !port) return handle;
    static curl_slist* routes=curl_slist_append(nullptr,("::127.0.0.1:"+std::string(port)).c_str());
    curl_easy_setopt(handle,CURLOPT_CONNECT_TO,routes);
    curl_easy_setopt(handle,CURLOPT_CAINFO,std::getenv("EVAC_TEST_UPDATE_CA"));
    curl_easy_setopt(handle,CURLOPT_PROXY,"");
    return handle;
}

int main(int argc,char** argv) {
    using namespace cave::launcher::update;
    if(argc<3) return 2;
    try {
        const std::string operation=argv[1];
        const auto root=std::filesystem::canonical(argv[2]);
        if(operation=="fetch") {
            const auto result=Fetch();
            if(!result.okay || !result.release || !TrustedProgram(*result.release))
                throw std::runtime_error("Release check failed: "+result.error);
            DownloadProgram(root,*result.release);
            std::cout<<result.release->tag<<'\n';
            return 0;
        }
        if(operation=="recover") {RecoverProgram(root);return 0;}
        if(argc!=4) return 2;
        std::ifstream input(argv[3]);
        const std::string body{std::istreambuf_iterator<char>(input),{}};
        const auto release=ParseRelease(body);
        if(!release || !TrustedProgram(*release)) throw std::runtime_error("No trusted Linux package");
        if(operation=="select") std::cout<<release->program->url<<'\n';
        else if(operation=="remember") {
            State state;Apply(state,{true,release,{}},Now());Save(root,state);
            if(Load(root).latest->program!=release->program) return 3;
        } else if(operation=="apply") InstallProgram(root,*release);
        else if(operation=="install") {DownloadProgram(root,*release);InstallProgram(root,*release);}
        else return 2;
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
