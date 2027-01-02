#pragma once
#include "common/paths.h"
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

namespace cave::launcher::controls {
using PadMap=std::map<std::string,std::string>;
inline constexpr std::array<std::string_view,22> kPadKeys{
    "dpup","dpdown","dpleft","dpright","a","b","x","y","start","back",
    "leftshoulder","rightshoulder","lefttrigger","righttrigger","leftstick","rightstick",
    "leftx","lefty","rightx","righty","touchpad","guide"};

inline PadMap ParsePadMap(std::string_view text) {
    PadMap map;
    while(!text.empty()) {
        const auto comma=text.find(',');
        const auto entry=text.substr(0,comma);
        const auto colon=entry.find(':');
        if(colon!=entry.npos && colon && colon+1<entry.size()) {
            const auto name=entry.substr(0,colon);
            if(name!="platform" && name!="crc" && name!="hint" &&
               entry.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ,.:_+-~")==entry.npos)
                map[std::string(name)]=entry.substr(colon+1);
        }
        if(comma==text.npos)break;
        text.remove_prefix(comma+1);
    }
    return map;
}

inline std::string SerializePadMap(const PadMap& map) {
    std::string value;
    for(const auto& [name,source]:map)value+=name+':'+source+',';
    // An explicit empty mapping must not be confused with restoring SDL defaults.
    return value.empty()?",":value;
}

struct PadSnapshot {
    std::vector<int> buttons,axes,hats;
};

inline std::string CapturePad(const PadSnapshot& previous,const PadSnapshot& now,
                              const PadSnapshot& baseline,bool analog,bool trigger) {
    if(!analog) {
        for(std::size_t i=0;i<now.buttons.size() && i<previous.buttons.size();++i)
            if(now.buttons[i] && !previous.buttons[i])return "b"+std::to_string(i);
        for(std::size_t i=0;i<now.hats.size() && i<previous.hats.size();++i) {
            const auto added=now.hats[i]&~previous.hats[i];
            for(const int direction:{1,2,4,8}) if(added==direction)
                return "h"+std::to_string(i)+'.'+std::to_string(direction);
        }
    }
    std::size_t axis=now.axes.size();
    int strongest=15000;
    for(std::size_t i=0;i<now.axes.size() && i<baseline.axes.size();++i) {
        const auto difference=std::abs(now.axes[i]-baseline.axes[i]);
        if(difference>strongest && std::abs(now.axes[i])>15000){axis=i;strongest=difference;}
    }
    if(axis==now.axes.size())return {};
    const bool positive=now.axes[axis]>baseline.axes[axis];
    const auto name="a"+std::to_string(axis);
    if(analog || (trigger && std::abs(baseline.axes[axis])>24576))return positive?name:name+'~';
    return (positive?"+":"-")+name;
}

inline bool PadSourceActive(std::string_view source,const PadSnapshot& state,bool trigger) {
    if(source.empty())return false;
    const auto sign=source.front()=='-'?-1:source.front()=='+'?1:0;
    if(sign)source.remove_prefix(1);
    if(source.size()<2)return false;
    const auto type=source.front();source.remove_prefix(1);
    unsigned index{};
    const auto parsed=std::from_chars(source.data(),source.data()+source.size(),index);
    if(parsed.ec!=std::errc{})return false;
    const std::string_view suffix(parsed.ptr,source.data()+source.size());
    if(type=='b')return index<state.buttons.size() && state.buttons[index];
    if(type=='h' && index<state.hats.size() && suffix.size()==2 && suffix.front()=='.')
        return (state.hats[index]&(suffix.back()-'0'))!=0;
    if(type!='a' || index>=state.axes.size())return false;
    const auto value=state.axes[index]*(suffix=="~"?-1:1);
    if(sign)return value*sign>15000;
    return trigger?value>15000:std::abs(value)>15000;
}

// A stick binding describes both halves. Compare signed directions so a
// reversal between two polls is also an edge, even without a neutral sample.
inline int StickDirection(std::string_view source,const PadSnapshot& state) {
    if(source.size()<2 || source.front()!='a')return 0;
    const bool inverted=source.ends_with('~');
    if(inverted)source.remove_suffix(1);
    unsigned index{};
    const auto end=source.data()+source.size();
    const auto parsed=std::from_chars(source.data()+1,end,index);
    if(parsed.ec!=std::errc{} || parsed.ptr!=end || index>=state.axes.size())return 0;
    const int v=state.axes[index];
    return (v>15000?1:v< -15000?-1:0)*(inverted?-1:1);
}

class InputDevices {
public:
    InputDevices() {
        SDL_SetMainReady();
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
        if(!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            throw std::runtime_error(std::string("Cannot initialize controller input: ")+SDL_GetError());
    }
    ~InputDevices() {
        if(joystick_)SDL_CloseJoystick(joystick_);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
    InputDevices(const InputDevices&)=delete;
    InputDevices& operator=(const InputDevices&)=delete;
    struct Device {SDL_JoystickID id{};std::string name,guid;int player_index=-1;bool gamepad{};bool operator==(const Device&)const=default;};
    void Update() {SDL_UpdateJoysticks();SDL_FlushEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST);}
    std::vector<Device> List() {
        int count{};
        auto ids=std::unique_ptr<SDL_JoystickID,decltype(&SDL_free)>(SDL_GetJoysticks(&count),SDL_free);
        std::vector<Device> result;
        for(int i=0;ids && i<count;++i) {
            const auto id=ids.get()[i];
            char guid[33]{};SDL_GUIDToString(SDL_GetJoystickGUIDForID(id),guid,sizeof(guid));
            const char* name=SDL_GetJoystickNameForID(id);
            result.push_back({id,name?name:"Controller",guid,SDL_GetGamepadPlayerIndexForID(id),SDL_IsGamepad(id)});
        }
        return result;
    }
    bool Select(SDL_JoystickID id) {
        if(joystick_)SDL_CloseJoystick(joystick_);
        joystick_=id?SDL_OpenJoystick(id):nullptr;
        return joystick_!=nullptr;
    }
    using Joystick=std::unique_ptr<SDL_Joystick,decltype(&SDL_CloseJoystick)>;
    Joystick Open(SDL_JoystickID id) {
        return Joystick(SDL_OpenJoystick(id),SDL_CloseJoystick);
    }
    PadMap Defaults(SDL_JoystickID id) {
        auto mapping=std::unique_ptr<char,decltype(&SDL_free)>(SDL_GetGamepadMappingForID(id),SDL_free);
        if(!mapping)return {};
        std::string_view text(mapping.get());
        const auto first=text.find(',');if(first==text.npos)return {};
        const auto second=text.find(',',first+1);if(second==text.npos)return {};
        return ParsePadMap(text.substr(second+1));
    }
    PadSnapshot Read() {return Read(joystick_);}
    PadSnapshot Read(SDL_Joystick* joystick) {
        PadSnapshot result;
        if(!joystick || !SDL_JoystickConnected(joystick))return result;
        for(int i=0,n=std::min(256,SDL_GetNumJoystickButtons(joystick));i<n;++i)result.buttons.push_back(SDL_GetJoystickButton(joystick,i));
        for(int i=0,n=std::min(64,SDL_GetNumJoystickAxes(joystick));i<n;++i)result.axes.push_back(SDL_GetJoystickAxis(joystick,i));
        for(int i=0,n=std::min(32,SDL_GetNumJoystickHats(joystick));i<n;++i)result.hats.push_back(SDL_GetJoystickHat(joystick,i));
        return result;
    }
private:
    SDL_Joystick* joystick_{};
};
}
