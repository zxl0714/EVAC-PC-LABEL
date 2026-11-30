#include "launcher/external_game_exit_linux.h"
#include "launcher/big_picture.h"
#include <X11/keysym.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cave::launcher {
namespace {
template<class T> auto Reply(T* ptr) {
    return std::unique_ptr<T, decltype(&std::free)>(ptr, &std::free);
}

xcb_atom_t Atom(xcb_connection_t* conn, std::string_view name) {
    auto reply=Reply(xcb_intern_atom_reply(conn, xcb_intern_atom(conn, false, name.size(), name.data()), nullptr));
    return reply ? reply->atom : XCB_ATOM_NONE;
}

unsigned BindingKey(xcb_keysym_t symbol) {
    if (symbol >= XK_a && symbol <= XK_z) return 'A' + symbol - XK_a;
    if ((symbol >= XK_A && symbol <= XK_Z) || (symbol >= XK_0 && symbol <= XK_9)) return symbol;
    if (symbol >= XK_F1 && symbol <= XK_F24) return key::F1 + symbol - XK_F1;
    if (symbol >= XK_KP_0 && symbol <= XK_KP_9) return key::Numpad0 + symbol - XK_KP_0;
    switch (symbol) {
    case XK_Shift_L: case XK_Shift_R: return key::Shift;
    case XK_Control_L: case XK_Control_R: return key::Control;
    case XK_Alt_L: case XK_Alt_R: return key::Alt;
    case XK_Return: case XK_KP_Enter: return key::Enter;
    case XK_Tab: return key::Tab;
    case XK_Escape: return key::Escape;
    case XK_space: return key::Space;
    case XK_BackSpace: return key::Backspace;
    case XK_Left: return key::Left;
    case XK_Right: return key::Right;
    case XK_Up: return key::Up;
    case XK_Down: return key::Down;
    case XK_Insert: return key::Insert;
    case XK_Delete: return key::Delete;
    case XK_Home: return key::Home;
    case XK_End: return key::End;
    case XK_Page_Up: return key::PageUp;
    case XK_Page_Down: return key::PageDown;
    case XK_Pause: return key::Pause;
    case XK_Caps_Lock: return key::CapsLock;
    case XK_Num_Lock: return key::NumLock;
    case XK_Scroll_Lock: return key::ScrollLock;
    case XK_KP_Add: return key::Add;
    case XK_KP_Subtract: return key::Subtract;
    case XK_KP_Multiply: return key::Multiply;
    case XK_KP_Divide: return key::Divide;
    case XK_equal: case XK_plus: return key::Plus;
    case XK_minus: return key::Minus;
    case XK_comma: return key::Comma;
    case XK_period: return key::Period;
    case XK_semicolon: return key::Semicolon;
    case XK_slash: return key::Slash;
    case XK_backslash: return key::Backslash;
    case XK_grave: return key::Backtick;
    case XK_bracketleft: return key::LBracket;
    case XK_bracketright: return key::RBracket;
    case XK_apostrophe: return key::Quote;
    default: return 0;
    }
}
bool HasController(const GameExitShortcuts& bindings) {
    return !bindings.buttons.empty() || std::ranges::any_of(bindings.controller_bindings,
        [](const auto& item) { return !item.second.front().empty(); });
}

xcb_window_t InputFocus(xcb_connection_t* conn) {
    auto reply=Reply(xcb_get_input_focus_reply(conn,xcb_get_input_focus(conn),nullptr));
    return reply ? reply->focus : static_cast<xcb_window_t>(XCB_WINDOW_NONE);
}
}

std::unique_ptr<ExternalGameExit> ExternalGameExit::Create(const Ini& ini, std::string_view game) {
    auto bindings=ReadGameExitShortcuts(ini,game,[](std::string_view error){std::fprintf(stderr,"%.*s\n",int(error.size()),error.data());});
    if (!bindings.keyboard[0] && !HasController(bindings)) return {};
    auto monitor=std::unique_ptr<ExternalGameExit>(new ExternalGameExit(std::move(bindings)));
    if (xcb_connection_has_error(monitor->connection_.get())) {
        std::fprintf(stderr,"External game exit shortcut requires an X11 or XWayland display.\n");
        return {};
    }
    return monitor;
}

ExternalGameExit::ExternalGameExit(GameExitShortcuts bindings)
    :bindings_(std::move(bindings)), connection_(xcb_connect(nullptr,nullptr),xcb_disconnect),
     usesController_(HasController(bindings_)) {
    if (xcb_connection_has_error(connection_.get())) return;
    pidAtom_=Atom(connection_.get(),"_NET_WM_PID");
    protocols_=Atom(connection_.get(),"WM_PROTOCOLS");
    deleteWindow_=Atom(connection_.get(),"WM_DELETE_WINDOW");
    MapKeys();
}

void ExternalGameExit::MapKeys() {
    for (auto& codes:codes_) codes.clear();
    if (!bindings_.keyboard[0]) return;
    auto* conn=connection_.get();
    const auto* setup=xcb_get_setup(conn);
    const unsigned first=setup->min_keycode, last=setup->max_keycode;
    auto map=Reply(xcb_get_keyboard_mapping_reply(conn,xcb_get_keyboard_mapping(conn,first,last-first+1),nullptr));
    if (!map || !map->keysyms_per_keycode) return;
    auto* symbols=xcb_get_keyboard_mapping_keysyms(map.get());
    for (unsigned code=first;code<=last;++code,symbols+=map->keysyms_per_keycode) {
        auto key=BindingKey(symbols[0]);
        // Number rows on French layouts and a NumLock keypad have a shifted digit.
        if (!key && map->keysyms_per_keycode>1) key=BindingKey(symbols[1]);
        for (size_t i=0;i<codes_.size();++i)
            if (key && key==bindings_.keyboard[i]) codes_[i].push_back(code);
    }
}

xcb_window_t ExternalGameExit::GameWindow(uint32_t pid,xcb_window_t window) {
    auto* conn=connection_.get();
    // GTK can give keyboard focus to a child of its managed top-level window.
    while (window>XCB_INPUT_FOCUS_POINTER_ROOT) {
        auto prop=Reply(xcb_get_property_reply(conn,
            xcb_get_property(conn,false,window,pidAtom_,XCB_ATOM_CARDINAL,0,1),nullptr));
        if (prop && prop->format==32 && xcb_get_property_value_length(prop.get())==sizeof(uint32_t)) {
            uint32_t owner;
            std::memcpy(&owner,xcb_get_property_value(prop.get()),sizeof(owner));
            return owner==pid ? window : XCB_WINDOW_NONE;
        }
        auto tree=Reply(xcb_query_tree_reply(conn,xcb_query_tree(conn,window),nullptr));
        if (!tree || tree->parent==tree->root) break;
        window=tree->parent;
    }
    return XCB_WINDOW_NONE;
}

void ExternalGameExit::RequestClose(xcb_window_t window) {
    xcb_client_message_event_t event{};
    event.response_type=XCB_CLIENT_MESSAGE;
    event.format=32;
    event.window=window;
    event.type=protocols_;
    event.data.data32[0]=deleteWindow_;
    event.data.data32[1]=XCB_CURRENT_TIME;
    xcb_send_event(connection_.get(),false,window,XCB_EVENT_MASK_NO_EVENT,reinterpret_cast<const char*>(&event));
    xcb_flush(connection_.get());
}

void ExternalGameExit::WatchKeys(xcb_window_t window, bool enabled) {
    const uint32_t mask=enabled ? XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE : 0;
    xcb_change_window_attributes(connection_.get(),window,XCB_CW_EVENT_MASK,&mask);
}

bool ExternalGameExit::ReadPressedKeys() {
    auto* conn=connection_.get();
    auto keys=Reply(xcb_query_keymap_reply(conn,xcb_query_keymap(conn),nullptr));
    if (!keys) return false;
    for (const auto& keysForBinding : codes_) {
        for (auto code : keysForBinding)
            pressed_.set(code,(keys->keys[code/8] & (1u << (code%8)))!=0);
    }
    return true;
}

bool ExternalGameExit::ChordDown() const {
    const auto down=[this](const auto& codes) {
        return std::ranges::any_of(codes,[this](auto code){ return pressed_.test(code); });
    };
    return down(codes_[0]) && (!bindings_.keyboard[1] || down(codes_[1]));
}

void ExternalGameExit::Poll(uint32_t pid,MenuController* controller) {
    if (!pid) return;
    auto* conn=connection_.get();
    const auto focus=InputFocus(conn);
    const bool keyboard=bindings_.keyboard[0]!=0;
    bool reset=false;
    const auto now=std::chrono::steady_clock::now();
    // Some clients publish their PID just after their window receives focus.
    if (focus!=focus_ || (!window_ && focus>XCB_INPUT_FOCUS_POINTER_ROOT && now>=nextOwnerCheck_)) {
        const auto next=GameWindow(pid,focus);
        nextOwnerCheck_=now+std::chrono::milliseconds(250);
        if (next!=window_ || (next && focus!=focus_)) {
            reset=true;
            if (keyboard) {
                if (window_) WatchKeys(focus_,false);
                if (next) WatchKeys(focus,true);
            }
            if (controller) controller->ResetGameExit();
        }
        focus_=focus;
        window_=next;
    }
    bool close=false;
    const auto updateChord=[&] {
        const bool down=ChordDown();
        if (down && keyboardArmed_) close=true;
        keyboardArmed_=!down;
    };
    // Receive quick taps on the focused game window between polls. A keyboard grab
    // in the game can suppress these events, so also sample the bound keys below.
    while (auto event=Reply(xcb_poll_for_event(conn))) {
        const auto type=event->response_type & 0x7f;
        if (type==XCB_MAPPING_NOTIFY) {
            MapKeys();
            continue;
        }
        if (!window_ || reset || (type!=XCB_KEY_PRESS && type!=XCB_KEY_RELEASE)) continue;
        const auto* keyEvent=reinterpret_cast<const xcb_key_press_event_t*>(event.get());
        if (keyEvent->event!=focus_) continue;
        for (const auto& codes : codes_) {
            if (std::ranges::find(codes,keyEvent->detail)!=codes.end()) {
                pressed_.set(keyEvent->detail,type==XCB_KEY_PRESS);
                updateChord();
                break;
            }
        }
    }
    if (!window_) return;
    if (reset) keyboardArmed_=false;
    if (keyboard && ReadPressedKeys()) updateChord();
    if (controller && usesController_ && controller->PollGameExit(bindings_)) close=true;
    if (close && InputFocus(conn)==focus_) RequestClose(window_);
}
}
