#include "common/settings.h"
#include "common/config_update.h"
#include "common/paths.h"
#include "default_config.h"
#ifdef _WIN32
#include <Windows.h>
#else
#include <fcntl.h>
#endif
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace cave {
namespace {
std::string_view Trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r");
    if (begin == text.npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r") - begin + 1);
}
std::string Lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}
[[noreturn]] void Error(std::size_t line, std::string_view section, std::string_view key, std::string_view reason) {
    throw std::runtime_error("config.ini line " + std::to_string(line) + " [" + std::string(section) + "]." +
                             std::string(key) + ": " + std::string(reason));
}
const std::map<std::string, std::uint16_t>& KeyNames() {
    static const auto names = [] {
        std::map<std::string, std::uint16_t> result{
            {"enter",13}, {"return",13}, {"space",32}, {"tab",9}, {"backspace",8}, {"escape",27},
            {"up",38}, {"down",40}, {"left",37}, {"right",39}, {"shift",16}, {"control",17}, {"alt",18},
            {"insert",45}, {"delete",46}, {"home",36}, {"end",35}, {"pageup",33}, {"pagedown",34},
            {"minus",189}, {"plus",187}, {"comma",188}, {"period",190}, {"semicolon",186},
            {"slash",191}, {"backslash",220}, {"lbracket",219}, {"rbracket",221}, {"quote",222},
            {"backtick",192}, {"numpadplus",107}, {"numpadminus",109}, {"numpadstar",106},
            {"numpadslash",111}, {"pause",19}, {"capslock",20}, {"numlock",144}, {"scrolllock",145}};
        for (int c = 'a'; c <= 'z'; ++c) result[std::string(1, char(c))] = c - 'a' + 'A';
        for (int c = '0'; c <= '9'; ++c) result[std::string(1, char(c))] = c;
        for (int n = 1; n <= 24; ++n) result["f" + std::to_string(n)] = 111 + n;
        for (int n = 0; n <= 9; ++n) result["numpad" + std::to_string(n)] = 96 + n;
        return result;
    }();
    return names;
}
void ParseBinding(Binding& binding, std::string_view value, std::size_t line, std::string_view button, std::string_view section) {
    binding = Binding{{}, std::string(value), line, std::string(section)};
    if (Lower(value) == "none") return;
    if (value.empty()) Error(line,section,button,"use none to disable a binding");
    std::set<std::uint16_t> seen;
    while (true) {
        const auto comma = value.find(',');
        const auto token = Trim(value.substr(0, comma));
        const auto code = KeyCode(token);
        if (!code) Error(line,section,button,"unknown key: " + std::string(token));
        if (code == 114 || code == 115 || code == 118 || code == 119 || code == 122 || code == 192)
            Error(line,section,button,"key is reserved for host diagnostics or fullscreen");
        if (!seen.insert(code).second) Error(line,section,button,"duplicate key or key alias");
        binding.keys.push_back(code);
        if (binding.keys.size() > 8) Error(line,section,button,"at most eight keys per button");
        if (comma == value.npos) break;
        value.remove_prefix(comma + 1);
    }
}
}

bool ValidUtf8(std::string_view value) {
    for (std::size_t pos = 0; pos < value.size();) {
        const auto start = static_cast<unsigned char>(value[pos++]);
        if (start < 128) {
            if (!start || (start < 32 && start != '\n' && start != '\r' && start != '\t')) return false;
            continue;
        }
        unsigned count{}, code{}, minimum{};
        if (start >= 0xc2 && start <= 0xdf) { count=1; code=start&31; minimum=0x80; }
        else if (start >= 0xe0 && start <= 0xef) { count=2; code=start&15; minimum=0x800; }
        else if (start >= 0xf0 && start <= 0xf4) { count=3; code=start&7; minimum=0x10000; }
        else return false;
        if (pos + count > value.size()) return false;
        for (unsigned n = 0; n < count; ++n) {
            const auto next = static_cast<unsigned char>(value[pos++]);
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 63);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    }
    return true;
}
std::uint16_t KeyCode(std::string_view name) {
    auto it = KeyNames().find(Lower(name));
    return it == KeyNames().end() ? 0 : it->second;
}
std::string KeyName(std::uint16_t code) {
    for(const auto& [name,value]:KeyNames()) if(value==code) {
        auto result=name;
        if(result.front()>='a' && result.front()<='z') result.front()-='a'-'A';
        return result;
    }
    return {};
}

Binding XboxGuideBinding(const Ini& ini,std::string_view game) {
    Binding binding;
    ParseBinding(binding,"F10",0,"xbox_guide","shortcuts");
    auto apply=[&](const std::string& section) {
        if(const auto* entry=ini.Get(section,"xbox_guide"))
            ParseBinding(binding,entry->text,entry->line,"xbox_guide",section);
    };
    apply("shortcuts");
    if(!game.empty())apply("game."+std::string(game)+".shortcuts");
    return binding;
}

static Settings ResolveSettingsImpl(const Ini& ini, std::string_view game_id) {
    Settings result;
    constexpr std::array<std::string_view,16> defaults{
        "Up","Down","Left","Right","Z","X","C","V","Enter","Backspace","A","S","Q","W","none","none"};
    for (std::size_t n=0; n<defaults.size(); ++n) {
        ParseBinding(result.keyboard[n],defaults[n],0,kButtons[n],"keyboard");
        ParseBinding(result.keyboard_p2[n],"none",0,kButtons[n],"keyboard_p2");
    }
    constexpr std::array<std::string_view,4> right_stick_defaults{"I","K","J","L"};
    for (std::size_t n=0; n<right_stick_defaults.size(); ++n)
        ParseBinding(result.keyboard_right_stick[n],game_id=="guwange"?right_stick_defaults[n]:"none",
                     0,kRightStickButtons[n],"game.guwange.keyboard");
    auto apply = [&](std::string_view section, std::string_view category, std::string_view key, const IniValue& entry) {
        const auto value=std::string_view(entry.text);
        const auto line=entry.line;
        auto boolean = [&] {
            const auto token=Lower(value);
            if (token!="true" && token!="false") Error(line,section,key,"expected true or false");
            return token=="true";
        };
        auto number = [&](bool exclusiveOne) {
            double output{};
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),output);
            if (parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size() || !std::isfinite(output) ||
                output<0 || (exclusiveOne ? output>=1 : output>1))
                Error(line,section,key,exclusiveOne ? "expected a finite number in [0, 1)" : "expected a finite number in [0, 1]");
            return output;
        };
        if (category=="keyboard" || category=="keyboard_p2") {
            const bool second=category=="keyboard_p2";
            const auto button=std::find(kButtons.begin(),kButtons.end(),key);
            if (button!=kButtons.end())
                ParseBinding((second?result.keyboard_p2:result.keyboard)[button-kButtons.begin()],value,line,key,section);
            else {
                const auto direction=std::find(kRightStickButtons.begin(),kRightStickButtons.end(),key);
                if (game_id!="guwange" || !section.starts_with("game.guwange.") || direction==kRightStickButtons.end())
                    Error(line,section,key,"unknown controller button");
                ParseBinding((second?result.keyboard_p2_right_stick:result.keyboard_right_stick)[direction-kRightStickButtons.begin()],value,line,key,section);
            }
        } else if (category=="display" && key=="fullscreen") result.fullscreen=boolean();
        else if (category=="xbox360_intro" && key=="enabled") result.xbox360_fast_intro=boolean();
        else if (category=="xbox360" && key=="fast_save_reads") result.fast_save_reads=boolean();
        else if (category=="ps4" && key=="fast_startup") result.ps4_fast_startup=boolean();
        else if (category=="display" && key=="vsync") result.vsync=boolean();
        else if (category=="display" && key=="amd_anti_lag") result.amd_anti_lag=boolean();
        else if (category=="display" && key=="reflex") {
            const auto mode = Lower(value);
            if (mode != "auto" && mode != "off") Error(line,section,key,"expected auto or off");
            result.xbox360_reflex = mode == "auto";
        }
        else if (category=="display" && (key=="window_width" || key=="window_height")) {
            unsigned dimension{};
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),dimension);
            const auto minimum=key=="window_width"?320u:180u;
            const auto maximum=key=="window_width"?7680u:4320u;
            if(parsed.ec!=std::errc{} || parsed.ptr!=value.data()+value.size() || dimension<minimum || dimension>maximum)
                Error(line,section,key,key=="window_width"?"expected 320..7680 physical pixels":"expected 180..4320 physical pixels");
            (key=="window_width"?result.window_width:result.window_height)=dimension;
        }
        else if (category=="gamepad" && key=="solo_auto") result.solo_auto=boolean();
        else if (category=="gamepad" && key=="stick_shift") {
            constexpr std::array modes{"off","l3","r3","l1","r1"};
            const auto mode=Lower(value);
            const auto it=std::find(modes.begin(),modes.end(),mode);
            if(it==modes.end()) Error(line,section,key,"expected off, l3, r3, l1 or r1");
            result.stick_shift=unsigned(it-modes.begin());
        }
        else if (category=="gamepad" && key=="enabled") result.gamepad_enabled=boolean();
        else if (category=="gamepad" && key=="swap_players") result.swap_players=boolean();
        else if (category=="gamepad" && key=="deadzone") result.deadzone=number(true);
        else if (category=="audio" && key=="volume") result.volume=number(false);
        else if (category=="logging" && key=="level") {
            result.log_level=Lower(value);
            if (result.log_level!="info" && result.log_level!="warn" && result.log_level!="error" &&
                result.log_level!="debug" && result.log_level!="trace" && result.log_level!="critical")
                Error(line,section,key,"expected info, warn, error, debug, trace or critical");
        } else if (category=="community" && key=="enabled") result.community_enabled=boolean();
        else if (category=="community" && key=="endpoint") {
            result.endpoint=value;
            if (value.empty() || ((!value.starts_with("https://") && !value.starts_with("http://")) ||
                value.find_first_of(" \t\r\n")!=value.npos))
                Error(line,section,key,"expected an HTTP(S) API root");
        } else if (category=="community" && key=="nickname") {
            result.nickname=value;
            if (value.empty() || value.size()>64 || !ValidUtf8(value) || value.find('\t')!=value.npos)
                Error(line,section,key,"use 1..64 UTF-8 bytes without control characters");
        } else Error(line,section,key,"unknown key");
    };
    constexpr std::array<std::string_view,10> categories{"xbox360_intro","ps4","xbox360","display","audio","gamepad","keyboard","keyboard_p2","community","logging"};
    // Validate public values first; an override does not hide malformed public
    // configuration. Other games' values are not interpreted by this launch.
    for (bool override : {false,true}) for (auto category : categories) {
        if (override && game_id.empty()) continue;
        const auto section=override ? "game."+std::string(game_id)+"."+std::string(category) : std::string(category);
        // New bindings live outside the strictly validated legacy gamepad section.
        if(category=="gamepad") {
            const auto shortcuts=override?"game."+std::string(game_id)+".shortcuts":"shortcuts";
            if(const auto* entry=ini.Get(shortcuts,"stick_shift"))
                apply(shortcuts,category,"stick_shift",*entry);
        }
        for (const auto& [address,entry] : ini.Values())
            if (address.first==section) apply(section,category,address.second,entry);
    }
    if (game_id == "sdoj") if (const auto* entry = ini.Get("game.sdoj", "frame_delay")) {
        const auto& value = entry->text;
        const auto parsed = std::from_chars(value.data(), value.data()+value.size(), result.sdoj_frame_delay);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data()+value.size() ||
            result.sdoj_frame_delay > 3)
            Error(entry->line, "game.sdoj", "frame_delay", "expected 0, 1, 2 or 3");
    }
    if (SupportsEnglishMenu(game_id)) {
        const auto section="game."+std::string(game_id);
        if (const auto* entry = ini.Get(section, "english_translation")) {
            const auto value = Lower(entry->text);
            if (value!="true" && value!="false")
                Error(entry->line,section,"english_translation","expected true or false");
            result.english_translation = value=="true";
        }
    }
    if (game_id == "espgaluda2") if (const auto* entry = ini.Get("game.espgaluda2", "frame_delay")) {
        const auto& value = entry->text;
        const auto parsed = std::from_chars(value.data(), value.data()+value.size(), result.g2_frame_delay);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data()+value.size() ||
            result.g2_frame_delay > 2)
            Error(entry->line, "game.espgaluda2", "frame_delay", "expected 0, 1 or 2");
    }
    if (game_id == "guwange") if (const auto* entry = ini.Get("game.guwange", "language")) {
        if (entry->text != "ja" && entry->text != "en")
            Error(entry->line, "game.guwange", "language", "expected en or ja");
        result.guwange_japanese = entry->text == "ja";
    }
    if (game_id == "guwange") if (const auto* entry = ini.Get("game.guwange", "frame_delay")) {
        if (entry->text != "2" && entry->text != "0" && entry->text != "original")
            Error(entry->line, "game.guwange", "frame_delay", "expected 0 or 2");
        result.guwange_post_swap_wait = entry->text == "0";
    }
    if (game_id=="ketsui" || game_id=="daioujou" || game_id=="esprade" || game_id=="feveron" || game_id=="garegga") {
        const auto section="game."+std::string(game_id);
        if (const auto* entry=ini.Get(section,"neo")) {
            const auto value=Lower(entry->text);
            if (value!="true" && value!="false") Error(entry->line,section,"neo","expected true or false");
            result.neo=value=="true";
        }
    }
    std::map<std::uint16_t,std::pair<const Binding*,std::string_view>> occupied;
    auto check_binding=[&](const Binding& binding,std::string_view name) {
      for (auto code : binding.keys) {
        auto [previous,inserted]=occupied.emplace(code,std::pair{&binding,name});
        if (!inserted) {
            const auto& changed=binding.line?binding:*previous->second.first;
            const auto changed_name=binding.line?name:previous->second.second;
            const auto other=binding.line?previous->second.second:name;
            Error(changed.line,changed.section,changed_name,"binding conflicts with "+std::string(other));
        }
      }
    };
    for (std::size_t n=0; n<kButtons.size(); ++n) check_binding(result.keyboard[n],kButtons[n]);
    for (std::size_t n=0; n<kRightStickButtons.size(); ++n)
        check_binding(result.keyboard_right_stick[n],kRightStickButtons[n]);
    for (std::size_t n=0; n<kButtons.size(); ++n) check_binding(result.keyboard_p2[n],kButtons[n]);
    for (std::size_t n=0; n<kRightStickButtons.size(); ++n)
        check_binding(result.keyboard_p2_right_stick[n],kRightStickButtons[n]);
    return result;
}
bool Settings::HasSecondKeyboardPlayer() const {
    const auto assigned=[](const Binding& binding){return !binding.keys.empty();};
    return std::ranges::any_of(keyboard_p2,assigned) || std::ranges::any_of(keyboard_p2_right_stick,assigned);
}
Settings ResolveSettings(const Ini& ini, std::string_view game_id) {
    (void)FindGame(game_id);
    return ResolveSettingsImpl(ini,game_id);
}
Settings ResolveSharedSettings(const Ini& ini) { return ResolveSettingsImpl(ini,{}); }
Settings PreviewSharedPreferences(std::string_view before, bool fullscreen, std::string_view nickname) {
    const std::array edits{IniEdit{"display","fullscreen",fullscreen?"true":"false"},
                           IniEdit{"community","nickname",std::string(nickname)}};
    const auto candidate=ResolveSharedSettings(Ini::Parse(EditIni(before,edits)));
    if(candidate.nickname!=nickname)
        throw std::runtime_error("Nickname must not start or end with whitespace.");
    return candidate;
}
void SaveSharedPreferences(const fs::path& root, std::string_view before, bool fullscreen, std::string_view nickname) {
    (void)PreviewSharedPreferences(before,fullscreen,nickname);
    const std::array edits{IniEdit{"display","fullscreen",fullscreen?"true":"false"},
                           IniEdit{"community","nickname",std::string(nickname)}};
    UpdateConfig(root,before,edits);
}
Settings PreviewSharedPreferences(std::string_view before, DisplaySelection display, std::string_view nickname) {
    const std::array edits{IniEdit{"display","fullscreen",display.fullscreen?"true":"false"},
        IniEdit{"display","window_width",std::to_string(display.width)},
        IniEdit{"display","window_height",std::to_string(display.height)},
        IniEdit{"community","nickname",std::string(nickname)}};
    const auto candidate=ResolveSharedSettings(Ini::Parse(EditIni(before,edits)));
    if(candidate.nickname!=nickname)throw std::runtime_error("Nickname must not start or end with whitespace.");
    return candidate;
}
void SaveSharedPreferences(const fs::path& root, std::string_view before, DisplaySelection display, std::string_view nickname) {
    (void)PreviewSharedPreferences(before,display,nickname);
    const std::array edits{IniEdit{"display","fullscreen",display.fullscreen?"true":"false"},
        IniEdit{"display","window_width",std::to_string(display.width)},
        IniEdit{"display","window_height",std::to_string(display.height)},
        IniEdit{"community","nickname",std::string(nickname)}};
    UpdateConfig(root,before,edits);
}
void SaveSharedDisplay(const fs::path& root, std::string_view before, DisplaySelection display) {
    (void)PreviewSharedPreferences(before,display,ResolveSharedSettings(Ini::Parse(before)).nickname);
    const std::array edits{IniEdit{"display","fullscreen",display.fullscreen?"true":"false"},
        IniEdit{"display","window_width",std::to_string(display.width)},
        IniEdit{"display","window_height",std::to_string(display.height)}};
    UpdateConfig(root,before,edits);
}
Settings ParseSettings(std::string_view text, std::string_view game_id) {
    return ResolveSettings(Ini::Parse(text),game_id);
}
Settings LoadSettings(const fs::path& path, std::string_view game_id) {
    return ResolveSettings(Ini::Load(path),game_id);
}
// Edition defaults only fill an absent setting in the per-run snapshot.
std::string WithPackageDisplayDefaults(const fs::path& root, std::string snapshot) {
    const auto preset=root/"runtime"/"display-defaults.ini";
    if (!fs::is_regular_file(preset) || Ini::Parse(snapshot).Get("display","amd_anti_lag")) return snapshot;
    const auto defaults=Ini::Load(preset);
    const auto* value=defaults.Get("display","amd_anti_lag");
    if (!value || Lower(value->text)!="true") return snapshot;
    const std::array edits{IniEdit{"display","amd_anti_lag","true"}};
    return EditIni(snapshot,edits);
}
std::string_view DefaultConfig() { return kDefaultConfig; }
namespace {
fs::path CheckedConfigPath(const fs::path& root,const fs::path& relative) {
    const auto literal=root/relative;
#ifdef _WIN32
    const auto attributes=GetFileAttributesW(literal.c_str());
    if (attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
#else
    if(fs::is_symlink(fs::symlink_status(literal)))
#endif
        throw std::runtime_error("config.ini must be a local file, not a file link");
    const auto path=Resolve(root,relative);
    if (!Within(path,root)) throw std::runtime_error("config.ini must stay inside the collection");
    if (fs::exists(path) && !fs::is_regular_file(path))
        throw std::runtime_error("config.ini is not a regular file");
    return path;
}
}
fs::path ConfigPath(const fs::path& requested_root) {
    const auto root=fs::canonical(requested_root);
    const auto path=CheckedConfigPath(root,L"user-data/config.ini");
    if (fs::exists(path)) return path;
    const auto legacy=CheckedConfigPath(root,L"config.ini");
    return fs::exists(legacy)?legacy:path;
}
fs::path EnsureConfig(const fs::path& requested_root) {
    const auto root=fs::canonical(requested_root);
    const auto path=CheckedConfigPath(root,L"user-data/config.ini");
    if (fs::exists(path)) return path;
    const auto legacy=CheckedConfigPath(root,L"config.ini");
    fs::create_directories(path.parent_path());
    if (fs::exists(legacy)) {
        // Same-volume move publishes the exact original bytes without replacing
        // an existing new-format config. Relative data paths still use root.
#ifdef _WIN32
        if (MoveFileExW(legacy.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)) return path;
#else
        if (!renameat2(AT_FDCWD,legacy.c_str(),AT_FDCWD,path.c_str(),RENAME_NOREPLACE)) return path;
#endif
        if (fs::is_regular_file(path)) return path;
        throw std::runtime_error("Cannot migrate config.ini to user-data/config.ini");
    }
#ifdef _WIN32
    const auto file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) {
        if (GetLastError()==ERROR_FILE_EXISTS && fs::is_regular_file(path)) return path;
        throw std::runtime_error("Cannot create default config.ini");
    }
    const auto text=DefaultConfig();
    DWORD written{};
    const bool okay=WriteFile(file,text.data(),DWORD(text.size()),&written,nullptr) && written==text.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!okay) throw std::runtime_error("Cannot write default config.ini");
#else
    try { PublishIniFile(path,std::nullopt,DefaultConfig()); }
    catch (...) { if(!fs::is_regular_file(path))throw; }
#endif
    return path;
}
}  // namespace cave
