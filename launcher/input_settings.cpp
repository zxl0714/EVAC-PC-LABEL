#include "launcher/input_settings.h"
#include "launcher/qt_binding_key.h"
#include "common/config_update.h"
#include "common/controller_bindings.h"
#include "common/controller_ports.h"
#include "common/settings.h"
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <utility>

namespace cave::launcher::controls {
namespace {
QString Text(std::wstring_view text) { return QString::fromStdWString(std::wstring(text)); }
std::wstring Wide(std::string_view text) { return QString::fromUtf8(text.data(),qsizetype(text.size())).toStdWString(); }

struct Draft {
    std::string before;
    Ini original;
    std::vector<IniEdit> changes;
    explicit Draft(const fs::path& root):before(Ini::ReadText(EnsureConfig(root))),original(Ini::Parse(before)){}
    Ini Preview() const {return Ini::Parse(EditIni(before,changes));}
    void Put(std::string section,std::string_view key,std::string value={},bool erase=false) {
        const auto old=original.Get(section,key);
        std::erase_if(changes,[&](const auto& edit){return edit.section==section && edit.key==key;});
        if(erase ? old!=nullptr : !old || old->text!=value)
            changes.push_back({std::move(section),std::string(key),std::move(value),erase});
    }
    void Save(const fs::path& root) const {
        const auto preview=Preview();
        (void)ResolveSharedSettings(preview);
        for(const auto& game:Catalogue()) {
            (void)ResolveSettings(preview,game.id);
            (void)ControllerMappings(preview,game.id);
        }
        UpdateConfig(root,before,changes);
    }
};

struct Dialog final : QDialog {
    QTableWidget list;
    QComboBox device_control,player_control,scope,player_mode;
    QWidget* routing{};
    QPushButton keyboard_tab,controller_tab;
    QLabel status;
    QPushButton bind,clear,reset,swap,save,cancel;
    QTimer timer;
    fs::path root;
    const Game& game;
    Language language;
    Draft draft;
    bool game_only{},controller{},saved{},player_two{};
    int capture=-1;
    Settings keyboard_settings;
    Binding guide;
    unsigned shift{};
    std::string shiftSource;
    static constexpr std::array shiftSlots{0u,14u,15u,10u,11u};
    static constexpr std::array shiftNames{"off","l3","r3","l1","r1"};
    bool GuideRow(unsigned row) const {
        return !controller && !player_two && (!game_only || game.backend=="xbox360") && row==(ExtraKeys()?20u:16u);
    }
    bool ShiftRow(unsigned row) const {return controller && row==GameRowCount()-1;}
    std::string BindingSection(unsigned row) const {
        return Section(GuideRow(row)?"shortcuts":KeyboardCategory(player_two));
    }
    PadMap defaults,pad;
    std::unique_ptr<InputDevices> input;
    std::vector<InputDevices::Device> devices;
    SDL_JoystickID selected_device{};
    std::array<std::uint32_t,2> seats{};
    std::string guid,last_guid,device_error;
    PadSnapshot previous,baseline;
    std::uint16_t first_exit_key{};
    std::string first_exit_pad;
    Uint64 scan_at{};

    Dialog(QWidget* parent,const fs::path& path,const Game& title,Language lang)
        :QDialog(parent),root(path),game(title),language(lang),draft(root) {
        Setup();
    }
    const wchar_t* T(const wchar_t* zh,const wchar_t* en,const wchar_t* ja,const wchar_t* ko) const {
        switch(language){case Language::Chinese:return zh;case Language::Japanese:return ja;case Language::Korean:return ko;default:return en;}
    }
    std::string Section(std::string_view category) const {
        return game_only?"game."+std::string(game.id)+"."+std::string(category):std::string(category);
    }
    bool ExtraKeys() const {return game_only && game.id=="guwange";}
    static std::string_view KeyboardCategory(bool second) {return second?"keyboard_p2":"keyboard";}
    const Binding& KeyboardBinding(unsigned row) const {
        if(GuideRow(row))return guide;
        return row<16?keyboard_settings.Keyboard(player_two)[row]:keyboard_settings.KeyboardRightStick(player_two)[row-16];
    }
    unsigned GameRowCount() const {
        if(controller)return !game_only || game.backend=="xbox360"?23:game.backend=="ps4"?22:21;
        const unsigned keys=ExtraKeys()?20:16;
        return keys+GuideRow(keys);
    }
    bool ShowExit() const {return !game_only && (controller || !player_two);}
    unsigned RowCount() const {return GameRowCount()+(ShowExit()?2:0);}
    bool StateRow(unsigned row) const {return ShowExit() && row==GameRowCount()+1;}
    bool ShortcutRow(unsigned row) const {return ExitRow(row) || StateRow(row);}
    bool ExitRow(unsigned row) const {return ShowExit() && row==GameRowCount();}
    static bool Analog(unsigned row){return row>=16 && row<20;}
    std::string_view Key(unsigned row) const {if(GuideRow(row))return "xbox_guide";return row<16?kButtons[row]:kRightStickButtons[row-16];}
    std::wstring Label(unsigned row) const {
        if(StateRow(row))return T(L"PS2 即时存档菜单",L"PS2 save state menu",L"PS2 クイックセーブメニュー",L"PS2 빠른 저장 메뉴");
        if(ExitRow(row))return T(L"退出游戏",L"Exit game",L"ゲーム終了",L"게임 종료");
        if(GuideRow(row))return L"Xbox Guide";
        if(ShiftRow(row))return T(L"按住该键将左摇杆临时视为右摇杆",L"Hold to use the left stick as the right stick",L"押している間は左スティックを右スティックとして使用",L"누르는 동안 왼쪽 스틱을 오른쪽 스틱으로 사용");
        if(controller && Analog(row)) {
            const auto stick=row<18?T(L"左摇杆",L"Left stick",L"左スティック",L"왼쪽 스틱"):
                                    T(L"右摇杆",L"Right stick",L"右スティック",L"오른쪽 스틱");
            return std::wstring(stick)+(row%2?L" ↑↓":L" ←→");
        }
        return GameLabel(row);
    }
    std::wstring GameLabel(unsigned row) const {
        switch(row) {
        case 0:return T(L"方向上",L"Up",L"上",L"위");
        case 1:return T(L"方向下",L"Down",L"下",L"아래");
        case 2:return T(L"方向左",L"Left",L"左",L"왼쪽");
        case 3:return T(L"方向右",L"Right",L"右",L"오른쪽");
        case 4:case 5:case 6:case 7: {
            constexpr std::array xbox{L"A",L"B",L"X",L"Y"},playstation{L"×",L"○",L"□",L"△"};
            constexpr std::array common{L"A / ×",L"B / ○",L"X / □",L"Y / △"};
            return game_only?(game.backend=="xbox360"?xbox:playstation)[row-4]:common[row-4];
        }
        case 8:return game_only && game.backend=="ps4"?L"Options":L"Start";
        case 9:return !game_only?L"Back / Select":game.backend=="xbox360"?L"Back":
            game.backend=="ps4"?(controller?L"Share":T(L"触控板",L"Touchpad",L"タッチパッド",L"터치패드")):L"Select";
        case 10:case 11:case 12:case 13:case 14:case 15: {
            constexpr std::array xbox{L"LB",L"RB",L"LT",L"RT",L"LS",L"RS"},other{L"L1",L"R1",L"L2",L"R2",L"L3",L"R3"};
            return (game_only && game.backend=="xbox360"?xbox:other)[row-10];
        }
        case 20:return T(L"触控板",L"Touchpad",L"タッチパッド",L"터치패드");
        case 21:return L"Xbox Guide";
        default:
            if(controller) {
                const std::array axes{T(L"左摇杆 向右 →",L"Left stick X →",L"左スティック X →",L"왼쪽 스틱 X →"),T(L"左摇杆 向下 ↓",L"Left stick Y ↓",L"左スティック Y ↓",L"왼쪽 스틱 Y ↓"),
                    T(L"右摇杆 向右 →",L"Right stick X →",L"右スティック X →",L"오른쪽 스틱 X →"),T(L"右摇杆 向下 ↓",L"Right stick Y ↓",L"右スティック Y ↓",L"오른쪽 스틱 Y ↓")};
                return axes.at(row-16);
            }
            const std::array shikigami{T(L"式神 ↑",L"Shikigami ↑",L"式神 ↑",L"식신 ↑"),T(L"式神 ↓",L"Shikigami ↓",L"式神 ↓",L"식신 ↓"),
                T(L"式神 ←",L"Shikigami ←",L"式神 ←",L"식신 ←"),T(L"式神 →",L"Shikigami →",L"式神 →",L"식신 →")};
            return shikigami.at(row-16);
        }
    }
    std::wstring PadLabel(std::string_view value) const {
        if(value.empty())return L"—";
        const std::array directions{T(L"上",L"Up",L"上",L"위"),T(L"下",L"Down",L"下",L"아래"),
                                    T(L"左",L"Left",L"左",L"왼쪽"),T(L"右",L"Right",L"右",L"오른쪽")};
        for(unsigned i=0;i<4;++i) {
            const auto it=defaults.find(std::string(kPadKeys[i]));
            if(it!=defaults.end() && it->second==value)
                return std::wstring(T(L"十字键 ",L"D-pad ",L"方向キー ",L"방향 패드 "))+directions[i];
        }
        if(value.front()=='h') {
            const auto dot=value.find('.');
            if(dot!=value.npos) {
                const std::array<std::string_view,4> masks{"1","4","8","2"};
                for(unsigned i=0;i<4;++i)if(value.substr(dot+1)==masks[i]) {
                    std::wstring name=T(L"十字键",L"D-pad",L"方向キー",L"방향 패드");
                    if(value.substr(1,dot-1)!="0")name+=L" "+Wide(value.substr(1,dot-1));
                    return name+L" "+directions[i];
                }
            }
        }
        const bool half=value.front()=='+' || value.front()=='-';
        auto axis=value.substr(half?1:0);
        if(axis.starts_with('a')) {
            if(axis.ends_with('~'))axis.remove_suffix(1);
            const bool positive=value.front()!='-' && !value.ends_with('~');
            for(unsigned i=16;i<20;++i) {
                const auto it=defaults.find(std::string(kPadKeys[i]));
                if(it==defaults.end())continue;
                auto source=std::string_view(it->second);
                const bool reversed=source.ends_with('~');
                if(reversed)source.remove_suffix(1);
                if(source!=axis)continue;
                const bool forward=positive!=reversed;
                std::wstring name=i<18?T(L"左摇杆 ",L"Left stick ",L"左スティック ",L"왼쪽 스틱 "):
                                       T(L"右摇杆 ",L"Right stick ",L"右スティック ",L"오른쪽 스틱 ");
                if(half)return name+directions[(i%2?0:2)+int(forward)];
                return name+(i%2?(forward?L"↑↓":L"↓↑"):(forward?L"←→":L"→←"));
            }
            for(const auto key:{"lefttrigger","righttrigger"}) {
                const auto it=defaults.find(key);
                if(it!=defaults.end() && (it->second==value || (positive && it->second==axis)))
                    return it->first=="lefttrigger"?L"LT / L2":L"RT / R2";
            }
            return std::wstring(T(L"摇杆轴 ",L"Axis ",L"スティック軸 ",L"축 "))+Wide(axis.substr(1))+
                (half?(positive?L" +":L" −"):positive?L"":T(L"（反向）",L" (inverted)",L"（反転）",L" (반전)"));
        }
        if(value.front()=='b')return std::wstring(T(L"按键 ",L"Button ",L"ボタン ",L"버튼 "))+Wide(value.substr(1));
        return Wide(value);
    }
    std::wstring ShortcutLabel(const Ini& ini,bool state) const {
        if(!controller) {
            const auto* entry=state?ini.Get("collection",kStateMenuKey):ExitKeySetting(ini);
            const auto keys=entry?ParseExitKeys(entry->text).value_or(ExitKeys{}):(state?ExitKeys{kStateMenuDefaultKey}:ExitKeys{});
            return keys[0]?Wide(ExitKeyText(keys)):L"—";
        }
        if(guid.empty())return L"—";
        if(const auto* entry=ini.Get(state?kStateMenuController:kExitControllerSection,guid)) {
            const auto binding=ParseExitPadBinding(entry->text);
            if(!binding || binding->front().empty())return L"—";
            const auto label=PadLabel((*binding)[0]);
            return (*binding)[1].empty()?label:label+L" + "+PadLabel((*binding)[1]);
        }
        if(state)return L"—";
        const auto* entry=ini.Get("collection",kExitButtonsSetting);
        const auto buttons=entry?ParseExitButtons(entry->text).value_or(ExitButtons{}):ExitButtons{};
        std::wstring label;
        for(const auto button:buttons) {
            if(!pad.contains(std::string(button)))return L"—";
            if(!label.empty())label+=L" + ";
            label+=Label(unsigned(std::ranges::find(kPadKeys,button)-kPadKeys.begin()));
        }
        return label.empty()?L"—":label;
    }
    void Status(std::wstring_view text) {status.setText(Text(text));}
    void IdleStatus() {
        if(controller && !device_error.empty())Status(T(L"无法读取手柄设备",L"Controller input is unavailable",L"コントローラーを読み取れません",L"컨트롤러 입력을 읽을 수 없습니다"));
        else if(controller && guid.empty())Status(T(L"连接手柄或摇杆后即可配置",L"Connect a controller or arcade stick",L"コントローラーを接続してください",L"컨트롤러나 아케이드 스틱을 연결하세요"));
        else Status(T(L"双击绑定改键 · 按下设备按键试用",L"Double-click to edit · Press an input to test",L"ダブルクリックで変更 · 入力してテスト",L"더블 클릭으로 변경 · 입력하여 테스트"));
    }
    int SelectedRow() const {return list.currentRow();}
    void EnableActions() {
        const bool available=(!controller || !guid.empty()) && SelectedRow()>=0;
        bind.setEnabled(available);
        clear.setEnabled(available);
        save.setEnabled(!draft.changes.empty());
    }
    void Refresh(int selection=0) {
        const auto ini=draft.Preview();
        if(controller) {
            const auto mappings=ControllerMappings(ini,game_only?game.id:std::string_view{});
            const auto found=mappings.find(guid);
            pad=found==mappings.end()?defaults:ParsePadMap(found->second);
        } else {
            keyboard_settings=game_only?ResolveSettings(ini,game.id):ResolveSharedSettings(ini);
        }
        const auto cfg=game_only?ResolveSettings(ini,game.id):ResolveSharedSettings(ini);
        player_mode.setCurrentIndex(cfg.solo_auto?1:0);
        shift=cfg.stick_shift;
        shiftSource=shift && controller?StickModifier(ini,game_only?game.id:std::string_view{},guid):std::string{};
        guide=XboxGuideBinding(ini,game_only?game.id:std::string_view{});
        list.setUpdatesEnabled(false);
        list.setRowCount(int(RowCount()));
        list.setColumnHidden(2,!game_only);
        if(controller && GameRowCount()>20)list.setRowHidden(20,game_only && game.backend=="xbox360");
        else if(RowCount()>20)list.setRowHidden(20,false);
        for(unsigned row=0;row<RowCount();++row) {
            list.setItem(int(row),0,new QTableWidgetItem(Text(Label(row))));
            std::wstring value;
            if(ShortcutRow(row))value=ShortcutLabel(ini,StateRow(row));
            else if(ShiftRow(row)) {
                const auto found=shift?pad.find(std::string(kPadKeys[shiftSlots.at(shift)])):pad.end();
                value=!shiftSource.empty()?PadLabel(shiftSource):found==pad.end()?L"—":PadLabel(found->second);
            } else if(controller) {
                const auto found=pad.find(std::string(kPadKeys[row]));
                value=PadLabel(found==pad.end()?std::string_view{}:found->second);
            } else value=KeyboardBinding(row).keys.empty()?L"—":Wide(KeyboardBinding(row).text);
            list.setItem(int(row),1,new QTableWidgetItem(Text(value)));
            std::wstring source;
            if(game_only) {
                const bool override_value=ShiftRow(row)?(ini.Get(Section("stick_modifier"),guid) || ini.Get(Section("gamepad"),"stick_shift")):
                    (controller?ini.Get(Section("controller"),guid):ini.Get(BindingSection(row),Key(row)))!=nullptr;
                source=override_value?T(L"本游戏",L"This game",L"このゲーム",L"이 게임"):T(L"继承",L"Inherited",L"共通設定",L"공통 설정");
            }
            list.setItem(int(row),2,new QTableWidgetItem(Text(source)));
        }
        const int row=std::clamp(selection,0,int(RowCount())-1);
        list.setCurrentCell(row,0);
        list.setUpdatesEnabled(true);
        reset.setText(Text(game_only?T(L"恢复共用设置",L"Use shared bindings",L"共通設定に戻す",L"공통 설정 사용"):
                                     T(L"恢复默认",L"Reset to defaults",L"初期設定に戻す",L"기본값으로 초기화")));
        EnableActions();IdleStatus();
    }
    void SelectDevice(SDL_JoystickID id) {
        capture=-1;selected_device=0;guid.clear();defaults.clear();previous={};
        if(input && input->Select(id)) {
            const auto found=std::find_if(devices.begin(),devices.end(),[&](const auto& item){return item.id==id;});
            if(found!=devices.end() && ControllerGuid(found->guid)) {
                selected_device=id;last_guid=guid=found->guid;defaults=input->Defaults(id);previous=input->Read();
            }
        }
        Refresh(SelectedRow());
    }
    bool Swapped(const Ini& ini) const {
        return (game_only?ResolveSettings(ini,game.id):ResolveSharedSettings(ini)).swap_players;
    }
    void Scan(bool refresh=false) {
        if(!input)return;
        auto connected=input->List();
        if(!refresh && connected==devices)return;
        devices=std::move(connected);
        const auto ini=draft.Preview();
        const bool swapped=Swapped(ini);
        const bool solo=(game_only?ResolveSettings(ini,game.id):ResolveSharedSettings(ini)).solo_auto;
        const auto mappings=ControllerMappings(ini,game_only?game.id:std::string_view{});
        const auto eligible=[&](const auto& device){return device.gamepad || mappings.contains(device.guid);};
        for(auto& id:seats) {
            const auto found=std::ranges::find(devices,id,&InputDevices::Device::id);
            if(found==devices.end() || !eligible(*found))id=0;
        }
        for(const auto& device:devices) {
            if(!eligible(device) || std::ranges::find(seats,device.id)!=seats.end())continue;
            const auto slot=AvailableControllerPort(seats,device.player_index);
            if(slot<0)break;
            seats[slot]=device.id;
        }
        // A single device can change sides per game. Always allow undoing a swap.
        const bool can_swap=game_only ? (seats[0] || seats[1]) : (seats[0] && seats[1]);
        swap.setEnabled(!solo && (swapped || can_swap));
        int choice=-1;
        const QSignalBlocker block(device_control);
        device_control.clear();
        for(std::size_t index=0;index<devices.size();++index) {
            const auto& device=devices[index];
            auto name=Wide(device.name);
            for(unsigned seat=0;seat<seats.size();++seat)if(seats[seat]==device.id)
                name=(solo?std::wstring(L"1P · "):std::to_wstring(ControllerPort(seat,swapped)+1)+L"P · ")+name;
            device_control.addItem(Text(name));
            if(device.id==selected_device || (choice<0 && device.guid==last_guid))choice=int(index);
        }
        if(devices.empty())device_control.addItem(Text(T(L"未连接设备",L"No device connected",L"未接続",L"연결된 장치 없음")));
        choice=std::max(0,choice);
        device_control.setCurrentIndex(choice);
        const auto id=devices.empty()?0:devices[choice].id;
        if(id!=selected_device)SelectDevice(id);
    }
    void ChangeMode(bool pad_mode) {
        capture=-1;controller=pad_mode;
        device_control.setVisible(controller);
        swap.setVisible(controller);
        routing->setVisible(controller);
        player_control.setVisible(!controller);
        if(controller && !input && device_error.empty()) {
            try {input=std::make_unique<InputDevices>();input->Update();}
            catch(const std::exception& error){device_error=error.what();}
        }
        if(controller && input)Scan(true);
        if(controller && !input) {
            device_control.clear();
            device_control.addItem(Text(T(L"未连接设备",L"No device connected",L"未接続",L"연결된 장치 없음")));
            swap.setEnabled(false);
        }
        Refresh();
    }
    void ApplyBindings(int row,std::span<const IniEdit> edits) {
        auto old=draft.changes;
        try {
            for(const auto& edit:edits)draft.Put(edit.section,edit.key,edit.value,edit.erase);
            const auto preview=draft.Preview();
            if(game_only) (void)ResolveSettings(preview,game.id);
            else {
                (void)ResolveSharedSettings(preview);
                for(const auto& title:Catalogue()) {
                    try {(void)ResolveSettings(preview,title.id);}
                    catch(const std::exception& error) {
                        throw std::runtime_error(std::string(title.DisplayName())+" · "+error.what());
                    }
                }
            }
            Refresh(row);
        }
        catch(...) {draft.changes=std::move(old);Refresh(row);throw;}
    }
    void ResetBindings(int row) {
        const auto keyboard=Section("keyboard"), second=Section("keyboard_p2"), controllers=Section("controller");
        const auto preview=draft.Preview();
        std::vector<IniEdit> edits;
        for(const auto& [address,value]:preview.Values()) {
            const auto& [section,key]=address;
            const bool exit_binding=section==kExitControllerSection || section==kStateMenuController || (section=="collection" &&
                (key==kStateMenuKey || key==kExitKeySetting || key==kPreviousExitKeySetting || key==kExitButtonsSetting));
            if(section==Section("stick_modifier") || (section==Section("shortcuts") && (key=="xbox_guide" || key=="stick_shift")) || section==keyboard || section==second || section==controllers || (section==Section("gamepad") && (key=="swap_players" || key=="solo_auto" || key=="stick_shift")) || (!game_only && exit_binding))
                edits.push_back({address.first,address.second,{},true});
        }
        ApplyBindings(row,edits);
    }
    void MoveStatus(const std::wstring& key,unsigned row,const std::wstring& released) {
        Status(key+L"  →  "+Label(row)+T(L"  ·  原位置 ",L"  ·  Moved from ",L"  ·  移動元 ",L"  ·  이전 위치 ")+released);
    }
    void SetShift(std::string source,int row) {
        unsigned slot=0;
        if(!source.empty()) {
            // A physical mapping must be available to construct the child's
            // SDL hint, including for a previously unconfigured device.
            if(!ControllerMappings(draft.Preview(),game_only?game.id:std::string_view{}).contains(guid))
                draft.Put(Section("controller"),guid,SerializePadMap(pad));
            slot=shift?shift:1;
            if(!shift)for(unsigned i=1;i<shiftSlots.size();++i) {
                const auto found=pad.find(std::string(kPadKeys[shiftSlots[i]]));
                if(found==pad.end() || found->second==source){slot=i;break;}
            }
        }
        draft.Put(Section("stick_modifier"),guid,source.empty()?"none":source,source.empty() && !game_only);
        const auto inherited=game_only?ResolveSharedSettings(draft.Preview()).stick_shift:0u;
        draft.Put(Section("gamepad"),"stick_shift",{},true);
        draft.Put(Section("shortcuts"),"stick_shift",shiftNames.at(slot),slot==inherited);
        Refresh(row);
    }
    void SetPad(unsigned row,std::string source) {
        if(guid.empty())return;
        if(ShiftRow(row)){SetShift(std::move(source),int(row));return;}
        auto map=pad;
        const auto target=std::string(kPadKeys[row]);
        std::wstring released;
        if(!source.empty())for(unsigned i=0;i<kPadKeys.size();++i) {
            if(i==row)continue;
            const auto other=map.find(std::string(kPadKeys[i]));
            if(other!=map.end() && other->second==source) {
                if(!released.empty())released+=L" / ";
                released+=Label(i);
                map.erase(other);
            }
        }
        if(source.empty())map.erase(target);else map[target]=source;
        if(map==pad)return;
        draft.Put(Section("controller"),guid,SerializePadMap(map));
        Scan(true); // The first binding can give a raw arcade stick a player slot.
        Refresh(int(row));
        if(!released.empty())MoveStatus(PadLabel(source),row,released);
    }
    void Begin() {
        capture=SelectedRow();if(capture<0 || (controller && guid.empty())){capture=-1;return;}
        if(controller){input->Update();baseline=previous=input->Read();}
        if(ShortcutRow(capture)) {
            first_exit_key=0;
            first_exit_pad.clear();
            Status(T(L"按一下录入单键，按住一个再按另一个录入组合键",
                L"Tap one input, or hold one and press another",L"1つ押して離すか、押したまま別の入力を押してください",L"한 번 눌렀다 떼거나, 누른 채로 다른 입력을 누르세요"));
            return;
        }
        Status(controller && Analog(capture)?GameLabel(capture)+T(L"，请按箭头拨动",L" · Move in the shown direction",L" · 矢印の方向に操作",L" · 표시된 방향으로 움직이세요"):
            std::wstring(T(L"按下要绑定的键 · Esc 取消",L"Press an input · Esc cancels",L"入力してください · Esc で取消",L"입력하세요 · Esc로 취소")));
    }
    void SetShortcutBinding(int row,std::string value) {
        if(controller)draft.Put(std::string(StateRow(row)?kStateMenuController:kExitControllerSection),guid,std::move(value));
        else draft.Put("collection",StateRow(row)?kStateMenuKey:kExitKeySetting,std::move(value));
        Refresh(row);
    }
    void InputExitKey(std::uint16_t key,bool released) {
        key=ExitVirtualKey(key);
        if(released && key!=first_exit_key)return;
        if(KeyName(key).empty()) {
            Status(T(L"此键不可绑定",L"This key cannot be bound",L"このキーは割り当てできません",L"이 키는 지정할 수 없습니다"));
            return;
        }
        const ExitKeys held{first_exit_key?first_exit_key:key,key};
        const auto pressed=released?std::span<const std::uint16_t>{}:std::span<const std::uint16_t>{held};
        if(const auto binding=RecordExitBinding(first_exit_key,pressed))
            SetShortcutBinding(std::exchange(capture,-1),ExitKeyText(*binding));
    }
    void InputKey(unsigned code) {
        const auto name=KeyName(static_cast<std::uint16_t>(code));
        if(name.empty()){Status(T(L"此键不可绑定",L"This key cannot be bound",L"このキーは割り当てできません",L"이 키는 지정할 수 없습니다"));return;}
        const auto row=unsigned(std::exchange(capture,-1));
        try {
            const auto section=BindingSection(row);
            std::vector<IniEdit> edits{{section,std::string(Key(row)),name}};
            std::wstring released;
            const auto move=[&](const Settings& settings,std::string_view game_id,bool overrides_only) {
                const std::string prefix=game_id.empty()?"":"game."+std::string(game_id)+".";
                for(bool second:{false,true}) for(unsigned i=0;i<(game_id=="guwange"?20u:16u);++i) {
                    if(!GuideRow(row) && second==player_two && i==row)continue;
                    const auto& binding=i<16?settings.Keyboard(second)[i]:settings.KeyboardRightStick(second)[i-16];
                    if(overrides_only && !binding.section.starts_with(prefix))continue;
                    if(std::ranges::find(binding.keys,code)==binding.keys.end())continue;
                    std::string remaining;
                    for(const auto key:binding.keys)if(key!=code) {
                        if(!remaining.empty())remaining+=", ";
                        remaining+=KeyName(key);
                    }
                    edits.push_back({prefix+std::string(KeyboardCategory(second)),std::string(i<16?kButtons[i]:kRightStickButtons[i-16]),
                                     remaining.empty()?"none":std::move(remaining)});
                    released=(second?L"2P ":L"1P ")+GameLabel(i);
                }
            };
            if(!GuideRow(row) && (!game_only || game.backend=="xbox360") &&
               std::ranges::find(guide.keys,code)!=guide.keys.end()) {
                edits.push_back({Section("shortcuts"),"xbox_guide","none"});
                released=L"Xbox Guide";
            }
            move(keyboard_settings,game_only?game.id:std::string_view{},false);
            if(!game_only) {
                const auto ini=draft.Preview();
                for(const auto& title:Catalogue()) {
                    const auto scope="game."+std::string(title.id)+"."+section;
                    if(GuideRow(row) && title.backend!="xbox360")continue;
                    if(!ini.Get(scope,Key(row)))move(ResolveSettings(ini,title.id),title.id,true);
                }
            }
            ApplyBindings(int(row),edits);
            if(!released.empty())MoveStatus(Wide(name),row,released);
        }
        catch(const std::exception& error){Status(Wide(error.what()));}
    }
    void Tick() {
        if(!controller || !input)return;
        input->Update();
        const auto now=SDL_GetTicks();
        if(now>=scan_at){scan_at=now+250;Scan();}
        if(guid.empty())return;
        auto state=input->Read();
        if(isActiveWindow()) {
            if(capture>=0) {
                if(ShortcutRow(capture)) {
                    const auto pressed=PressedExitPadInputs(baseline,state);
                    if(const auto binding=RecordExitBinding<std::string>(first_exit_pad,pressed))
                        SetShortcutBinding(std::exchange(capture,-1),(*binding)[1].empty()?(*binding)[0]:(*binding)[0]+','+(*binding)[1]);
                } else {
                    const auto source=CapturePad(previous,state,baseline,Analog(capture),capture==12 || capture==13);
                    if(!source.empty())SetPad(unsigned(std::exchange(capture,-1)),source);
                }
            } else {
                bool matched=false;
                if(!shiftSource.empty() && PadSourceActive(shiftSource,state,false) &&
                   !PadSourceActive(shiftSource,previous,false)) {
                    Status(PadLabel(shiftSource)+L"  →  "+Label(GameRowCount()-1));
                    matched=true;
                }
                for(unsigned row=0;row<kPadKeys.size();++row) {
                    const auto mapped=pad.find(std::string(kPadKeys[row]));
                    if(!shiftSource.empty() && mapped!=pad.end() && mapped->second==shiftSource)continue;
                    if(mapped!=pad.end() && Analog(row)) {
                        const int direction=StickDirection(mapped->second,state);
                        if(direction && direction!=StickDirection(mapped->second,previous)) {
                            const bool physicalPositive=(direction>0)!=mapped->second.ends_with('~');
                            auto axis=mapped->second;
                            if(axis.ends_with('~'))axis.pop_back();
                            const auto stick=row<18?T(L"左摇杆 ",L"Left stick ",L"左スティック ",L"왼쪽 스틱 "):
                                T(L"右摇杆 ",L"Right stick ",L"右スティック ",L"오른쪽 스틱 ");
                            const auto logical=(row%2?0u:2u)+unsigned(direction>0);
                            Status(PadLabel((physicalPositive?"+":"-")+axis)+L"  →  "+stick+GameLabel(logical));
                            matched=true;
                        }
                        continue;
                    }
                    if(mapped!=pad.end() && PadSourceActive(mapped->second,state,row==12 || row==13) &&
                       !PadSourceActive(mapped->second,previous,row==12 || row==13)) {
                        const bool modifier=shiftSource.empty() && shift && row==shiftSlots.at(shift);
                        Status(PadLabel(mapped->second)+L"  →  "+(modifier?Label(GameRowCount()-1):GameLabel(row)));matched=true;
                    }
                }
                if(!matched)if(const auto source=CapturePad(previous,state,previous,false,false);!source.empty())
                    Status(PadLabel(source)+T(L"  ·  未绑定",L"  ·  Unassigned",L"  ·  未割り当て",L"  ·  지정 안 됨"));
            }
        }
        previous=std::move(state);
    }
    void ClearBinding() {
        const int row=SelectedRow();
        if(row<0)return;
        capture=-1;
        if(ShortcutRow(row))SetShortcutBinding(row,"none");
        else if(controller)SetPad(row,{});
        else {
            const std::array edits{IniEdit{BindingSection(row),std::string(Key(row)),"none"}};
            ApplyBindings(row,edits);
        }
    }
    void SwapPlayers() {
        capture=-1;
        const auto ini=draft.Preview();
        const bool swapped=!Swapped(ini);
        const bool inherited=game_only && ResolveSharedSettings(ini).swap_players;
        draft.Put(Section("gamepad"),"swap_players",swapped?"true":"false",swapped==inherited);
        Scan(true);Refresh(SelectedRow());
    }
    template<class Action> void Guard(Action&& action) {
        try {action();}
        catch(const std::exception& error){capture=-1;Status(Wide(error.what()));}
    }
    bool eventFilter(QObject* object,QEvent* event) override {
        if(!isVisible() || (object!=this && !isAncestorOf(qobject_cast<QWidget*>(object))))
            return false;
        if(capture>=0 && event->type()==QEvent::ShortcutOverride){event->accept();return true;}
        const bool down=event->type()==QEvent::KeyPress;
        if(!down && event->type()!=QEvent::KeyRelease)return false;
        const auto* input_event=static_cast<QKeyEvent*>(event);
        const auto code=QtBindingKey(*input_event);
        if(capture>=0) {
            if(input_event->isAutoRepeat())return true;
            Guard([&] {
                if(!controller && ShortcutRow(capture))InputExitKey(std::uint16_t(code),!down);
                else if(down && code==key::Escape){capture=-1;IdleStatus();}
                else if(down && !controller)InputKey(code);
            });
            return true;
        }
        if(down && !controller && code) {
            for(unsigned row=0;row<GameRowCount();++row)
                if(std::ranges::find(KeyboardBinding(row).keys,code)!=KeyboardBinding(row).keys.end())
                    Status(Wide(KeyName(std::uint16_t(code)))+L"  →  "+Label(row));
        }
        return false;
    }

    void hideEvent(QHideEvent* event) override {
        capture=-1;
        QDialog::hideEvent(event);
    }
    void reject() override {
        if(isWindow())QDialog::reject();
        else {for(auto* w=parentWidget();w;w=w->parentWidget())if(auto* outer=qobject_cast<QDialog*>(w)){outer->reject();break;}}
    }
    void Setup() {
        setWindowTitle(Text(T(L"输入设置",L"Input settings",L"入力設定",L"입력 설정")));
        setAttribute(Qt::WA_QuitOnClose,false);
        auto* column=new QVBoxLayout(this);
        auto* top=new QHBoxLayout;
        column->addLayout(top);
        keyboard_tab.setText(Text(T(L"键盘",L"Keyboard",L"キーボード",L"키보드")));
        controller_tab.setText(Text(T(L"手柄 / 摇杆",L"Controller / stick",L"コントローラー",L"컨트롤러 / 스틱")));
        for(auto* tab:{&keyboard_tab,&controller_tab}) {
            tab->setObjectName("inputTab");
            tab->setCheckable(true);
            tab->setAutoExclusive(true);
            tab->setAutoDefault(false);
            top->addWidget(tab);
        }
        top->addStretch();top->addWidget(&scope);
        scope.addItem(Text(T(L"所有游戏",L"All games",L"すべてのゲーム",L"모든 게임")));
        scope.addItem(Text(T(L"当前游戏",L"Current game",L"現在のゲーム",L"현재 게임")));
        auto* inputs=new QHBoxLayout;
        column->addLayout(inputs);
        player_control.addItem(Text(T(L"玩家 1（1P）",L"Player 1",L"プレイヤー 1",L"플레이어 1")));
        player_control.addItem(Text(T(L"玩家 2（2P）",L"Player 2",L"プレイヤー 2",L"플레이어 2")));
        swap.setText(Text(T(L"交换 1P / 2P",L"Swap 1P / 2P",L"1P / 2P 入替",L"1P / 2P 교체")));
        inputs->addWidget(&player_control);inputs->addWidget(&device_control,1);inputs->addWidget(&swap);
        routing=new QWidget(this);
        auto* controls=new QHBoxLayout(routing);
        controls->setContentsMargins(0,0,0,0);
        player_mode.addItem(Text(T(L"默认分配",L"Default ports",L"通常割り当て",L"기본 배정")));
        player_mode.addItem(Text(T(L"单人 · 自动切换 1P",L"Solo · Auto 1P",L"一人用 · 1P 自動切替",L"1인 플레이 · 1P 자동 전환")));
        controls->addWidget(&player_mode,1);
        column->addWidget(routing);
        connect(&player_mode,&QComboBox::activated,this,[this](int i){Guard([&]{
            capture=-1;
            const bool inherited=game_only && ResolveSharedSettings(draft.Preview()).solo_auto;
            draft.Put(Section("gamepad"),"solo_auto",i?"true":"false",bool(i)==inherited);
            Scan(true);Refresh(SelectedRow());
        });});
        list.setColumnCount(3);
        list.setHorizontalHeaderLabels({Text(T(L"操作",L"Action",L"操作",L"동작")),Text(T(L"绑定",L"Binding",L"割り当て",L"지정된 입력")),
                                        Text(T(L"来源",L"Source",L"適用範囲",L"적용 범위"))});
        list.verticalHeader()->hide();
        list.verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        list.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        list.setSelectionBehavior(QAbstractItemView::SelectRows);
        list.setSelectionMode(QAbstractItemView::SingleSelection);
        list.setEditTriggers(QAbstractItemView::NoEditTriggers);
        list.setShowGrid(false);
        column->addWidget(&list,1);
        auto* actions=new QHBoxLayout;
        column->addLayout(actions);
        bind.setText(Text(T(L"改键",L"Bind",L"変更",L"변경")));
        clear.setText(Text(T(L"清除",L"Clear",L"解除",L"지우기")));
        actions->addWidget(&bind);actions->addWidget(&clear);actions->addWidget(&reset);actions->addStretch();
        status.setTextFormat(Qt::PlainText);status.setWordWrap(true);
        column->addWidget(&status);
        auto* footer=new QHBoxLayout;
        column->addLayout(footer);
        cancel.setText(Text(T(L"取消",L"Cancel",L"キャンセル",L"취소")));
        save.setText(Text(T(L"保存",L"Save",L"保存",L"저장")));
        footer->addStretch();footer->addWidget(&cancel);footer->addWidget(&save);
        for(auto* button:{&bind,&clear,&reset,&swap,&cancel,&save})button->setAutoDefault(false);
        connect(&keyboard_tab,&QPushButton::clicked,this,[this]{Guard([&]{ChangeMode(false);});});
        connect(&controller_tab,&QPushButton::clicked,this,[this]{Guard([&]{ChangeMode(true);});});
        connect(&scope,&QComboBox::currentIndexChanged,this,[this](int i){Guard([&]{
            capture=-1;game_only=i==1;if(controller)Scan(true);Refresh();
        });});
        connect(&player_control,&QComboBox::currentIndexChanged,this,[this](int i){Guard([&]{capture=-1;player_two=i==1;Refresh();});});
        connect(&device_control,&QComboBox::activated,this,[this](int i){Guard([&]{if(i>=0 && size_t(i)<devices.size())SelectDevice(devices[i].id);});});
        connect(&swap,&QPushButton::clicked,this,[this]{Guard([&]{SwapPlayers();});});
        connect(&list,&QTableWidget::cellDoubleClicked,this,[this]{Guard([&]{Begin();});});
        connect(&list,&QTableWidget::currentCellChanged,this,[this]{capture=-1;EnableActions();});
        connect(&bind,&QPushButton::clicked,this,[this]{Guard([&]{Begin();});});
        connect(&clear,&QPushButton::clicked,this,[this]{Guard([&]{ClearBinding();});});
        connect(&reset,&QPushButton::clicked,this,[this]{Guard([&]{capture=-1;ResetBindings(SelectedRow());if(controller)Scan(true);});});
        connect(&save,&QPushButton::clicked,this,[this]{Guard([&]{draft.Save(root);saved=true;accept();});});
        connect(&cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(&timer,&QTimer::timeout,this,[this]{Guard([&]{Tick();});});
        keyboard_tab.setChecked(true);
        ChangeMode(false);
        resize(QSize(595,736).boundedTo(screen()->availableGeometry().size()));
        qApp->installEventFilter(this);
        timer.start(16);
    }
    ~Dialog() override {qApp->removeEventFilter(this);}
};
}

QWidget* InputPanel(QWidget* parent,const fs::path& root,const Game& game,Language lang,bool allowOverride) {
    auto* pane=new Dialog(parent,root,game,lang);
    pane->setWindowFlags(Qt::Widget);
    pane->layout()->setContentsMargins(0,0,0,0);
    pane->save.hide();
    pane->cancel.hide();
    if(!allowOverride)pane->scope.removeItem(1);
    return pane;
}

void AppendBindings(QWidget* panel,std::vector<IniEdit>& changes) {
    const auto& edits=static_cast<Dialog*>(panel)->draft.changes;
    changes.insert(changes.end(),edits.begin(),edits.end());
}

#ifdef _WIN32
bool Show(HWND owner,const fs::path& root,const Game& game,Language language) {
    auto parent=std::unique_ptr<QWindow>(QWindow::fromWinId(reinterpret_cast<WId>(owner)));
    Dialog dialog(nullptr,root,game,language);
    dialog.winId();
    dialog.windowHandle()->setTransientParent(parent.get());
    const bool enabled=IsWindowEnabled(owner);
    if(enabled)EnableWindow(owner,FALSE);
    dialog.exec();
    if(enabled && IsWindow(owner)){EnableWindow(owner,TRUE);SetForegroundWindow(owner);}
    return dialog.saved;
}
#else
bool Show(QWidget* owner,const fs::path& root,const Game& game,Language language) {
    Dialog dialog(owner,root,game,language);
    dialog.exec();
    return dialog.saved;
}
#endif
}
