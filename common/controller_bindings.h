#pragma once
#include "common/ini.h"
#include <map>
#include "common/settings.h"
#include <stdexcept>

namespace cave {
inline bool ControllerGuid(std::string_view guid) {
    return guid.size()==32 && guid.find_first_not_of("0123456789abcdef")==guid.npos;
}

inline std::map<std::string,std::string> ControllerMappings(const Ini& ini,std::string_view game={}) {
    std::map<std::string,std::string> mappings;
    const auto apply=[&](std::string_view section) {
        for(const auto& [address,entry]:ini.Values()) {
            if(address.first!=section)continue;
            if(!ControllerGuid(address.second) || entry.text.size()>2048 || entry.text.empty() ||
               entry.text.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ,.:_+-~")!=entry.text.npos)
                throw std::runtime_error("Invalid controller mapping in config.ini line "+std::to_string(entry.line));
            if(entry.text=="default")mappings.erase(address.second);
            else mappings[address.second]=entry.text;
        }
    };
    apply("controller");
    if(!game.empty())apply("game."+std::string(game)+".controller");
    return mappings;
}

// Keep the physical modifier separate from the player's SDL mapping.
// Only the child game sees the temporary logical button assignment.
inline std::string StickModifier(const Ini& ini,std::string_view game,std::string_view guid) {
    const auto* entry=game.empty()?nullptr:ini.Get("game."+std::string(game)+".stick_modifier",guid);
    if(!entry)entry=ini.Get("stick_modifier",guid);
    if(!entry || entry->text=="none")return {};
    const auto& value=entry->text;
    if(value.size()<2 || value.size()>12 || value.find_first_not_of("0123456789bah.+-~")!=value.npos)
        throw std::runtime_error("Invalid stick modifier");
    return value;
}
inline std::string WithStickModifier(std::string_view mapping,unsigned slot,std::string_view source) {
    constexpr std::string_view names[]{"","leftstick","rightstick","leftshoulder","rightshoulder"};
    if(!slot || slot>=5 || source.empty())return std::string(mapping);
    std::string result;
    while(!mapping.empty()) {
        auto comma=mapping.find(',');
        auto item=mapping.substr(0,comma);
        auto colon=item.find(':');
        if(colon!=item.npos && item.substr(0,colon)!=names[slot] && item.substr(colon+1)!=source) {
            result+=item;
            result+=',';
        }
        if(comma==mapping.npos)break;
        mapping.remove_prefix(comma+1);
    }
    return result+std::string(names[slot])+":"+std::string(source)+",";
}
inline std::string ControllerMappingHint(const Ini& ini,std::string_view game) {
    std::string hint;
    const auto shift=ResolveSettings(ini,game).stick_shift;
    for(const auto& [guid,mapping]:ControllerMappings(ini,game)) {
        if(!hint.empty())hint+='\n';
        hint+=guid+",EVAC Controller,"+WithStickModifier(mapping,shift,StickModifier(ini,game,guid));
    }
    return hint;
}
}
