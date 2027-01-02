#include "launcher/ps2_save.h"
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

using namespace cave;
namespace {
std::string Entry(std::string_view name, unsigned size, bool folder) {
    std::string header(512,'\0');
    header[0]=folder?0x27:0x17;
    header[1]=char(0x84);
    for(unsigned i=0;i<4;++i)header[4+i]=char(size>>(i*8));
    header.replace(64,name.size(),name);
    return header;
}
std::string Save(std::string_view dir,std::string_view file="icon.sys") {
    return Entry(dir,4,true)+Entry(".",0,true)+Entry("..",0,true)+
           Entry(file,1025,false)+std::string(1025,'x')+std::string(1023,'\xff')+
           Entry("save.bin",4,false)+"data"+std::string(1020,'\0');
}
void Check(bool result) {
    if(!result)throw std::runtime_error("PSU import check failed");
}
}
int main() try {
    const auto root=fs::temp_directory_path()/("evac-psu-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Check(fs::create_directory(root));
    struct Cleanup {
        fs::path root;
        ~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}
    } cleanup{root};
    const auto source=root/"memory.psu";
    const auto data=Paths(root,"rtype-final","game-data/rtype-final","test");
    const auto directory=data.profile/"mc0/BASLUS-20780";
    auto write=[&](const std::string& bytes){std::ofstream(source,std::ios::binary)<<bytes;};
    const auto good=Save("BASLUS-20780");
    write(good);
    Check(launcher::ImportPs2Save(data,"rtype-final",source).empty());
    Check(fs::file_size(directory/"icon.sys")==1025 && Ini::ReadText(directory/"save.bin")=="data");
    std::ofstream(directory/"save.bin")<<"previous";
    const auto reject=[&](const std::string& input){
        write(input);
        try{launcher::ImportPs2Save(data,"rtype-final",source);}
        catch(const std::exception&){Check(Ini::ReadText(directory/"save.bin")=="previous");return;}
        throw std::runtime_error("Invalid PSU accepted");
    };
    reject(Save("BISLPS-25352"));
    reject(Save("BASLUS-20780","../x"));
    reject(Save("BASLUS-20780","SAVE.BIN"));
    reject(good.substr(0,good.size()-1));
    reject(good+"trailing");
    {GameSession busy(root);std::async(std::launch::async,[&]{reject(good);}).get();}
    write(good);
    const auto backup=launcher::ImportPs2Save(data,"rtype-final",source);
    Check(!backup.empty() && Ini::ReadText(backup/"save.bin")=="previous");
    Check(Ini::ReadText(directory/"save.bin")=="data" && fs::file_size(source)==good.size());
    for(const auto& [id,name]:{std::pair{"espgaluda","BISLPS-25352ARRREP01"},
                               {"rtype-final","BESLES-51952"}, {"ibara","BISLPM-66301"},{"daioujou-ps2","BISLPS-25233"}}) {
        write(Save(name));
        const auto selected=Paths(root,id,fs::path("game-data")/id);
        Check(launcher::ImportPs2Save(selected,id,source).empty());
        Check(Ini::ReadText(selected.profile/"mc0"/name/"save.bin")=="data");
    }
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
