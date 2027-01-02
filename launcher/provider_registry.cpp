#include "provider_registry.h"
#include "common/paths.h"
#include "common/settings.h"
#include "providers_generated.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace cave::launcher {
namespace {
using Json = nlohmann::json;
std::string Component(std::string value, bool spaces=false) {
    constexpr std::string_view valid="abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.";
    auto stem=value.substr(0,value.find('.'));
    for(auto& ch:stem)if(ch>='a' && ch<='z')ch=char(ch-'a'+'A');
    if(stem=="CON" || stem=="AUX" || stem=="PRN" || stem=="NUL" ||
       (stem.size()==4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
        stem[3]>='0' && stem[3]<='9'))throw std::runtime_error("Reserved device name");
    if(value.empty() || value.size()>100 || value.front()=='.' || value.back()=='.' ||
       value.front()==' ' || value.back()==' ' ||
       value.find_first_not_of(spaces?std::string(valid)+" ":std::string(valid))!=value.npos)
        throw std::runtime_error("Invalid provider path or identifier: "+value);
    return value;
}

void Append(Providers& entries,const Json& document,bool local) {
    if(document.at("format")!=1 || !document.at("providers").is_array())
        throw std::runtime_error("Unsupported provider registry");
    if(document.at("providers").size()>128)throw std::runtime_error("Too many providers");
    auto fold=[](std::string s) {
        for(auto& c:s)if(c>='A' && c<='Z')c=char(c-'A'+'a');
        return s;
    };
    for(const auto& item:document.at("providers")) {
        Provider p;
        p.id=Component(item.at("id").get<std::string>());
        if(p.id=="evac")throw std::runtime_error("Reserved provider ID");
        p.title=Component(item.at("title").get<std::string>());
        p.edition=Component(item.at("edition").get<std::string>());
        if(item.contains("saveFormat"))p.saveFormat=Component(item.at("saveFormat").get<std::string>());
        if(item.contains("replayFormat"))p.replayFormat=Component(item.at("replayFormat").get<std::string>());
        p.leaderboard=Component(item.value("leaderboard",p.title));
        if(item.contains("protocol")) {
            p.protocol=item.at("protocol").get<std::string>();
            if((p.protocol!="native-v1" && p.protocol!="ps4-v1" && p.protocol!="xstorage-v1") || p.replayFormat.empty() ||
               !item.value("community",false))throw std::runtime_error("Invalid community protocol");
        }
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
            p.community=item.value("community",false);
            p.managedSaves=item.value("managedSaves",false);
            p.playback=item.value("playback",false);
            if(p.managedSaves && p.saveFormat.empty())throw std::runtime_error("Managed saves require saveFormat");
            if(p.playback && (!p.community || p.replayFormat.empty()))
                throw std::runtime_error("Playback requires community and replayFormat");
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
            if(target=="windows-x64" && !file.ends_with(".exe"))
                throw std::runtime_error("Windows builds require an .exe file");
            if(target!="linux-x64" && target!="linux-arm64" &&
               target!="windows-x64")
                throw std::runtime_error("Unsupported build: "+target);
        }
        if(p.adapter!=Adapter::Native) {
            p.executable=p.Program(kProviderTarget);
        }
        for(const auto& other:entries) {
            if(!p.protocol.empty() && p.leaderboard==other.leaderboard && !other.protocol.empty() &&
               (p.protocol!=other.protocol || p.replayFormat!=other.replayFormat))
                throw std::runtime_error("Conflicting leaderboard formats");
            if(fold(other.id)==fold(p.id) || fold(other.directory)==fold(p.directory) ||
               (other.edition==p.edition && (other.title!=p.title || p.adapter!=Adapter::Native)))
                throw std::runtime_error("Conflicting provider: "+p.id);
        }
        entries.push_back(std::move(p));
    }
}
}

std::string ProviderCommunity(const Provider& provider,const Ini& config) {
    if(!provider.community)return {};
    const auto settings=ResolveSharedSettings(config);
    Json context={{"enabled",settings.community_enabled},{"game",provider.leaderboard.empty()?provider.title:provider.leaderboard}};
    if(settings.community_enabled) {
        if(!provider.protocol.empty())context["protocol"]=provider.protocol;
        if(!provider.replayFormat.empty())context["replayFormat"]=provider.replayFormat;
        if(!provider.saveFormat.empty())context["saveFormat"]=provider.saveFormat;
        context["nickname"]=settings.nickname;
        context["endpoint"]=settings.endpoint;
    }
    return context.dump(-1,' ',true); // ASCII even for non-Latin nicknames in a Windows CRT environment.
}

std::string ProviderSession(const Provider& p,const Ini& config,const fs::path& root,std::string_view watch) {
    auto initial=ProviderCommunity(p,config);
    if(!p.managedSaves && watch.empty())return initial;
    auto context=initial.empty()?Json{{"enabled",false}}:Json::parse(initial);
    auto safe=[&](const std::string& rel) {
        auto path=DataChild(root,rel);
        if(path!=root/FromUtf8(rel) || IsLinkedPath(path))throw std::runtime_error("Redirected provider path");
        return path;
    };
    if(p.managedSaves) {
        const auto* owner=&p;
        if(auto v=config.Get("provider."+p.id,"save_owner");v && !v->text.empty() && v->text!=p.id) {
            auto& entries=nativeRegistry.providers;
            auto it=std::find_if(entries.begin(),entries.end(),[&](const auto& other){return other.id==v->text;});
            if(it==entries.end() || !CompatibleSaves(p,*it))
                throw std::runtime_error("Incompatible save owner. Reset provider saves in Backups.");
            owner=&*it;
        }
        auto path=safe("user-data/provider-saves/"+p.title+"/"+p.saveFormat+"/"+owner->id);
        fs::create_directories(path);
        context["saveRoot"]=Utf8(path);
        context["saveFormat"]=p.saveFormat;
    }
    if(!watch.empty()) {
        const auto prefix=p.id+":";
        const auto split=watch.find(':',prefix.size());
        if(!p.playback || !watch.starts_with(prefix) || split==watch.npos)
            throw std::runtime_error("Replay player does not match selected provider");
        auto ticket=Component(std::string(watch.substr(prefix.size(),split-prefix.size())));
        auto name=std::string(watch.substr(split+1));
        if(!ticket.starts_with("watch-") || !name.ends_with(".replay") || name.size()>240 ||
           name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")!=name.npos)
            throw std::runtime_error("Invalid replay request");
        auto base="user-data/replays/"+p.leaderboard+"/";
        auto reply=safe(base+ticket),file=safe(base+name),meta=safe(base+name+".json");
        if(!fs::is_directory(reply) || !fs::is_empty(reply) || !fs::is_regular_file(file) ||
           !fs::is_regular_file(meta) || fs::file_size(meta)>16384 ||
           !fs::file_size(file) || fs::file_size(file)>8*1024*1024)
            throw std::runtime_error("Missing or invalid replay");
        auto info=Json::parse(std::ifstream(meta));
        if(info.at("game")!=p.leaderboard || info.at("format")!=p.replayFormat ||
           name!=p.replayFormat+"-"+info.at("id").get<std::string>()+".replay" ||
           info.at("size")!=fs::file_size(file) || info.at("sha256")!=Sha256(file))
            throw std::runtime_error("Incompatible or corrupt replay");
        context["playback"]={{"path",Utf8(file)},{"reply",Utf8(reply)},{"game",p.leaderboard},
            {"format",p.replayFormat},{"size",fs::file_size(file)},{"sha256",info.at("sha256")}};
    }
    return context.dump(-1,' ',true);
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
    for(const auto& p:ActiveBundled())if(p.edition==edition && p.adapter==adapter)return p;
    throw std::runtime_error("Missing provider for "+std::string(edition));
}

const LocalEdition* Registry::Find(std::string_view id) const {
    for(const auto& edition:editions)if(edition.id==id)return &edition;
    return nullptr;
}

std::string CatalogueUrl(const fs::path& root) {
    auto config=Ini::Load(ConfigPath(root));
    if(auto* url=config.Get("collection","provider_catalogue"))return url->text;
    return std::string(kCatalogueUrl);
}

// Only the online catalogue can amend compiled providers. Local IDs and
// persistent paths are never patched. Keep the original release owner.
static Providers OnlineDefaults(const Json& extra) {
    if(!extra.contains("bundled"))return BundledProviders();
    const auto& patches=extra.at("bundled");
    if(!patches.is_array() || patches.size()>128)throw std::runtime_error("Invalid bundled updates");
    auto base=Json::parse(kBundledProviders);
    std::set<std::string> seen;
    for(const auto& patch:patches) {
        const auto id=patch.at("id").get<std::string>();
        if(!seen.insert(id).second)throw std::runtime_error("Duplicate bundled update");
        auto& items=base.at("providers");
        auto match=std::find_if(items.begin(),items.end(),[&](const auto& v){return v.at("id")==id;});
        if(match==items.end())throw std::runtime_error("Unknown bundled provider: "+id);
        for(auto& [key,value]:patch.items()) {
            if(key=="id")continue;
            if(key=="repository") {
                auto old=match->at(key).get<std::string>();
                if(!value.get<std::string>().starts_with(old.substr(0,old.find('/')+1)))
                    throw std::runtime_error("Cannot change bundled project owner");
            } else if(key=="builds") {
                if(!value.is_object())throw std::runtime_error("Invalid builds");
                match->at(key).update(value);
                continue;
            } else if(match->at("adapter")!="native" ||
                      (key!="community" && key!="saveFormat" && key!="managedSaves" && key!="replayFormat" &&
                       key!="protocol" && key!="leaderboard" && key!="playback" && key!="dataMode"))
                throw std::runtime_error("Immutable bundled field: "+key);
            (*match)[key]=value;
        }
    }
    Providers providers;
    Append(providers,base,false);
    return providers;
}

static Registry ParseRegistry(const fs::path& root,std::span<const Game> games,const Json& document,
                              const Providers& bundled=BundledProviders()) {
    Registry registry;
    auto& entries=registry.providers;
    registry.bundled=bundled;
    entries=bundled;
    if(!document.is_null()) {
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
            if(item.contains("tips")) {
                const auto& tips=item.at("tips");
                if(!tips.is_array() || tips.size()>64)throw std::runtime_error("Invalid tips");
                std::set<std::pair<std::string,std::string>> seen;
                for(const auto& t:tips) {
                    Tip tip{t.at("edition").get<std::string>(),t.value("mode",""),t.at("text").get<std::map<std::string,std::string>>()};
                    if(tip.edition.empty() || tip.edition.size()>96 || tip.mode.size()>96 || tip.text["en"].empty() ||
                       !seen.emplace(tip.edition,tip.mode).second)throw std::runtime_error("Invalid tip or missing English fallback");
                    e.tips.push_back(std::move(tip));
                }
            }
            if(item.contains("cover"))
                e.cover=DataChild(root,"user-data/covers/"+Component(item.at("cover").get<std::string>()));
            if(!std::ranges::any_of(entries,[&](const Provider& p){
                return p.edition==e.id && p.title==e.title;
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
    // A shared manifest may include editions exclusive to a different OS.
    std::erase_if(registry.editions,[&](const LocalEdition& e) {
        return !std::ranges::any_of(entries,[&](const Provider& p) {
            return p.edition==e.id && p.builds.contains(kProviderTarget);
        });
    });
    return registry;
}

Registry ReadRegistry(const fs::path& root,std::span<const Game> games,std::string_view online) {
    const auto local=root/"user-data/providers.json";
    Json document;
    if(fs::exists(local)) {
        if(!fs::is_regular_file(local) || fs::file_size(local)>256*1024)
            throw std::runtime_error("Invalid user-data/providers.json");
        document=Json::parse(std::ifstream(local));
        if(!document.is_object())throw std::runtime_error("Invalid provider manifest");
    }
    auto combine=[&](std::string_view bytes) {
        if(bytes.size()>256*1024)throw std::runtime_error("Catalogue is too large");
        auto extra=Json::parse(bytes);
        if(!extra.is_object())throw std::runtime_error("Invalid catalogue");
        // Each directory must stand alone. Remote entries cannot redefine local IDs or paths.
        const auto defaults=OnlineDefaults(extra);
        auto result=ParseRegistry(root,games,extra,defaults);
        if(document.is_null())return result;
        auto merged=document;
        for(const auto& p:extra.at("providers"))merged.at("providers").push_back(p);
        for(const auto& e:extra.value("editions",Json::array()))merged["editions"].push_back(e);
        return ParseRegistry(root,games,merged,defaults);
    };
    if(!online.empty())return combine(online);
    auto result=ParseRegistry(root,games,document);
    try {
        const auto cache=root/"user-data/providers-online.cache";
        if(fs::is_regular_file(cache) && fs::file_size(cache)<=260*1024) {
            std::ifstream input(cache,std::ios::binary);
            std::string source;
            if(std::getline(input,source) && !source.empty() && source==CatalogueUrl(root))
                return combine(std::string(std::istreambuf_iterator<char>(input),{}));
        }
    }catch(const std::exception&) {} // Broken or conflicting caches never disable local projects.
    return result;
}

const Provider* NativeChoice(const Providers& providers,const Ini& config,std::string_view edition,bool externalOnly) {
    const auto* value=config.Get("game."+std::string(edition),kProviderKey);
    if(!value || value->text.empty() || value->text=="evac") {
        if(!externalOnly)return nullptr;
        for(const auto& p:providers)if(p.edition==edition && p.builds.contains(kProviderTarget))return &p;
        throw std::runtime_error("No provider for "+std::string(edition));
    }
    for(const auto& p:providers)
        if(p.edition==edition && p.id==value->text && p.builds.contains(kProviderTarget))return &p;
    throw std::runtime_error(std::string("Unavailable ")+kProviderKey+" for "+std::string(edition)+": "+value->text);
}
}
