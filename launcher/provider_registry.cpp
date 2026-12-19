#include "provider_registry.h"
#include "common/paths.h"
#include "providers_generated.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace cave::launcher {
namespace {
using Json = nlohmann::json;
std::string Component(std::string value, bool spaces=false) {
    constexpr std::string_view valid="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.";
    if(value.empty() || value.size()>100 || value.front()=='.' || value.back()=='.' ||
       value.front()==' ' || value.back()==' ' ||
       value.find_first_not_of(spaces?std::string(valid)+" ":std::string(valid))!=value.npos)
        throw std::runtime_error("Invalid provider path or identifier: "+value);
    return value;
}

void Append(Providers& entries,const Json& document,bool local) {
    if(document.at("format")!=1 || !document.at("providers").is_array())
        throw std::runtime_error("Unsupported provider registry");
    for(const auto& item:document.at("providers")) {
        Provider p;
        p.id=Component(item.at("id").get<std::string>());
        if(p.id=="evac")throw std::runtime_error("Reserved provider ID");
        p.title=Component(item.at("title").get<std::string>());
        p.edition=Component(item.at("edition").get<std::string>());
        p.directory="external/"+Component(item.at("directory").get<std::string>());
        p.repository=item.at("repository").get<std::string>();
        const auto slash=p.repository.find('/');
        if(slash==p.repository.npos)throw std::runtime_error("Expected GitHub owner/repository");
        Component(p.repository.substr(0,slash));
        Component(p.repository.substr(slash+1));
        p.project=L"https://github.com/"+std::wstring(p.repository.begin(),p.repository.end());
        const auto& adapter=item.at("adapter");
        if(adapter=="native") {
            p.adapter=Adapter::Native;
            p.data=Component(item.at("data").get<std::string>());
            const auto mode=item.value("dataMode",std::string("adjacent"));
            if(mode!="game_data_root" && mode!="adjacent")throw std::runtime_error("Unsupported data mode");
            p.acceptsDataRoot=mode=="game_data_root";
        } else if(!local && adapter=="arcade") {
            p.adapter=Adapter::Arcade;
            p.rom=Component(item.at("rom").get<std::string>());
            p.settings=Component(item.at("settings").get<std::string>());
            p.eeprom=Component(item.at("eeprom").get<std::string>());
        } else if(!local && adapter=="sdoj")p.adapter=Adapter::Sdoj;
        else throw std::runtime_error("Unsupported adapter for "+p.id);
        p.builds=item.at("builds").get<decltype(p.builds)>();
        if(p.builds.empty())throw std::runtime_error("Missing provider build: "+p.id);
        for(const auto& [target,file]:p.builds) {
            Component(file,true);
            if(target!="linux-x64" && target!="linux-arm64" &&
               (target!="windows-x64" || p.adapter==Adapter::Native))
                throw std::runtime_error("Unsupported build: "+target);
        }
        if(p.adapter!=Adapter::Native) {
#ifdef _WIN32
            p.executable=p.Program("windows-x64");
#else
            p.executable=p.Program(kLinuxTarget);
#endif
        }
        for(const auto& other:entries) {
            if(other.id==p.id || other.directory==p.directory ||
               (other.edition==p.edition && (other.title!=p.title || p.adapter!=Adapter::Native)))
                throw std::runtime_error("Conflicting provider: "+p.id);
        }
        entries.push_back(std::move(p));
    }
}
}

std::string Provider::Program(std::string_view target) const {
    return directory+"/"+builds.at(std::string(target));
}
const Providers& BundledProviders() {
    static const auto entries=[] {
        Providers result;
        Append(result,Json::parse(kBundledProviders),false);
        return result;
    }();
    return entries;
}
const Provider& BundledProvider(std::string_view edition,Adapter adapter) {
    for(const auto& p:BundledProviders())if(p.edition==edition && p.adapter==adapter)return p;
    throw std::runtime_error("Missing provider for "+std::string(edition));
}

const LocalEdition* Registry::Find(std::string_view id) const {
    for(const auto& edition:editions)if(edition.id==id)return &edition;
    return nullptr;
}

Registry ReadRegistry(const fs::path& root,std::span<const Game> games) {
    Registry registry;
    auto& entries=registry.providers;
    entries=BundledProviders();
    const auto file=root/"user-data/providers.json";
    if(fs::exists(file)) {
        if(!fs::is_regular_file(file) || fs::file_size(file)>256*1024)
            throw std::runtime_error("Invalid user-data/providers.json");
        const auto document=Json::parse(std::ifstream(file));
        Append(entries,document,true);
        const auto editions=document.value("editions",Json::array());
        if(!editions.is_array())throw std::runtime_error("Expected editions array");
        for(const auto& item:editions) {
            LocalEdition e;
            e.id=Component(item.at("id").get<std::string>());
            e.title=Component(item.at("title").get<std::string>());
            e.name=item.at("name").get<std::string>();
            e.platform=Component(item.at("platform").get<std::string>());
            e.marker=Component(item.at("marker").get<std::string>(),true);
            e.dataDir="game-data/"+e.id;
            if(e.id.size()>64 || e.id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")!=e.id.npos ||
               e.name.empty() || e.name.size()>160 || registry.Find(e.id) ||
               std::ranges::any_of(games,[&](const Game& g){return g.id==e.id;}) ||
               std::ranges::any_of(BundledProviders(),[&](const Provider& p){return p.edition==e.id;}))
                throw std::runtime_error("Invalid or duplicate edition: "+e.id);
            if(item.contains("cover"))
                e.cover=DataChild(root,"user-data/covers/"+Component(item.at("cover").get<std::string>()));
            if(!std::ranges::any_of(entries,[&](const Provider& p){
                return p.edition==e.id && p.title==e.title && p.builds.contains(kLinuxTarget);
            }))throw std::runtime_error("Missing local provider for "+e.id);
            registry.editions.push_back(std::move(e));
        }
    }
    // A local title can supply one default cover for its other editions.
    for(auto& e:registry.editions) {
        if(!e.cover.empty())continue;
        if(const auto* base=registry.Find(e.title);base && base->title==e.title)e.cover=base->cover;
    }
    std::erase_if(entries,[](const Provider& p){return p.adapter!=Adapter::Native;});
    for(const auto& p:entries) {
        if(registry.Find(p.edition))continue;
        if(p.title!=p.edition || !std::ranges::any_of(games,[&](const Game& g) {
            return g.id==p.edition && g.backend=="xbox360" && !g.coming_soon && g.id!="sdoj";
        }))throw std::runtime_error("Unknown native Xbox 360 edition: "+p.edition);
    }
    return registry;
}

const Provider* NativeChoice(const Providers& providers,const Ini& config,std::string_view edition,bool externalOnly) {
    const auto* value=config.Get("game."+std::string(edition),"linux_provider");
    if(!value || value->text.empty() || value->text=="evac") {
        if(!externalOnly)return nullptr;
        for(const auto& p:providers)if(p.edition==edition && p.builds.contains(kLinuxTarget))return &p;
        throw std::runtime_error("No provider for "+std::string(edition));
    }
    for(const auto& p:providers)
        if(p.edition==edition && p.id==value->text && p.builds.contains(kLinuxTarget))return &p;
    throw std::runtime_error("Unavailable linux_provider for "+std::string(edition)+": "+value->text);
}
}
