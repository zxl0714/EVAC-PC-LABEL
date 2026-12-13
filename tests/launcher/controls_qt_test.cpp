#include "launcher/input_settings.h"
#include "launcher/game_exit.h"
#include "common/paths.h"
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QEventLoop>
#include <QKeyEvent>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

using namespace cave;
using namespace cave::launcher;

namespace {
void Check(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}
void Wait(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    loop.exec();
}
void Click(QDialog& dialog,const QString& text) {
    for(auto* button:dialog.findChildren<QAbstractButton*>())if(button->text()==text && button->isVisible()) {
        Check(button->isEnabled(),"Action unexpectedly disabled");
        button->click();
        return;
    }
    throw std::runtime_error(("Missing action: "+text).toStdString());
}
void Choose(QDialog& dialog,const QString& value) {
    for(auto* combo:dialog.findChildren<QComboBox*>())if(combo->isVisible() && combo->findText(value)>=0) {
        combo->setCurrentText(value);
        return;
    }
    throw std::runtime_error(("Missing choice: "+value).toStdString());
}
void SelectTestStick(QDialog& dialog) {
    for (auto* combo : dialog.findChildren<QComboBox*>()) {
        const int index=combo->findText("EVAC controls test",Qt::MatchContains);
        if (!combo->isVisible() || index<0) continue;
        combo->setCurrentIndex(index);
        combo->activated(index);
        return;
    }
    throw std::runtime_error("Virtual stick missing from device list");
}
QTableWidgetItem* SelectBinding(QDialog& dialog,const QString& action) {
    auto* table=dialog.findChild<QTableWidget*>();
    for(int i=0;table && i<table->rowCount();++i)if(table->item(i,0)->text()==action) {
        table->setCurrentCell(i,0);
        return table->item(i,1);
    }
    throw std::runtime_error(("Missing binding: "+action).toStdString());
}
void Key(QDialog& dialog,int key,bool down,Qt::KeyboardModifiers modifiers={}) {
    QKeyEvent event(down?QEvent::KeyPress:QEvent::KeyRelease,key,modifiers);
    QApplication::sendEvent(&dialog,&event);
}
template<class Action> bool Open(const fs::path& root,Action action,const Game& game=FindGame("futari")) {
    std::exception_ptr failure;
    QTimer::singleShot(0,[&] {
        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        try {
            Check(dialog,"Settings dialog did not open");
            dialog->activateWindow();
            Wait(35);
            action(*dialog);
        } catch(...) {failure=std::current_exception();if(dialog)dialog->reject();else QApplication::exit(1);}
    });
    QWidget owner;
#ifdef _WIN32
    const auto parent=reinterpret_cast<HWND>(owner.winId());
#else
    auto* parent=&owner;
#endif
    const bool saved=controls::Show(parent,root,game,Language::English);
    if(failure)std::rethrow_exception(failure);
    return saved;
}

void Test(const fs::path& root) {
    Check(SDL_InitSubSystem(SDL_INIT_GAMEPAD),SDL_GetError());
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.name="EVAC controls test";
    desc.type=SDL_JOYSTICK_TYPE_ARCADE_STICK;
    desc.nbuttons=4;
    SDL_JoystickID id=SDL_AttachVirtualJoystick(&desc);
    Check(id!=0,SDL_GetError());
    controls::InputDevices::Joystick stick(SDL_OpenJoystick(id),SDL_CloseJoystick);
    Check(bool(stick),SDL_GetError());
    char guid[33]{};
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id),guid,sizeof(guid));
    Check(Open(root,[&](QDialog& dlg) {
        Check(SelectBinding(dlg,"Exit game")->text()=="—","Fresh exit binding was set");
        Click(dlg,"Bind");
        Key(dlg,Qt::Key_Control,true);Key(dlg,Qt::Key_P,true);Key(dlg,Qt::Key_P,false);Key(dlg,Qt::Key_Control,false);
        SelectBinding(dlg,"PS2 save state menu");Click(dlg,"Bind");
        Key(dlg,Qt::Key_F12,true);Key(dlg,Qt::Key_F12,false);
        Choose(dlg,"Player 2");Choose(dlg,"Current game");
        SelectBinding(dlg,"A");Click(dlg,"Bind");
        Key(dlg,Qt::Key_2,true,Qt::KeypadModifier);Key(dlg,Qt::Key_2,false,Qt::KeypadModifier);
        Choose(dlg,"All games");Click(dlg,"Controller / stick");
        SelectTestStick(dlg);
        SelectBinding(dlg,"Exit game");Click(dlg,"Bind");
        SDL_SetJoystickVirtualButton(stick.get(),0,true);Wait(80);
        SDL_SetJoystickVirtualButton(stick.get(),2,true);Wait(80);
        SDL_SetJoystickVirtualButton(stick.get(),0,false);
        SDL_SetJoystickVirtualButton(stick.get(),2,false);Wait(50);
        Check(SelectBinding(dlg,"Exit game")->text()=="Button 0 + Button 2","Stick chord not captured");
        stick.reset();
        SDL_DetachVirtualJoystick(id);Wait(350);
        Check(SelectBinding(dlg,"Exit game")->text()=="—","Removed device still selected");
        id=SDL_AttachVirtualJoystick(&desc);Check(id!=0,SDL_GetError());Wait(350);
        stick.reset(SDL_OpenJoystick(id));Check(bool(stick),SDL_GetError());
        SelectTestStick(dlg);
        Check(SelectBinding(dlg,"Exit game")->text()=="Button 0 + Button 2","Reconnect lost the binding");
        Choose(dlg,"Current game");
        SelectBinding(dlg,"Up");Click(dlg,"Bind");
        SDL_SetJoystickVirtualButton(stick.get(),1,true);Wait(80);
        SDL_SetJoystickVirtualButton(stick.get(),1,false);Wait(50);
        Click(dlg,"Swap 1P / 2P");
        Click(dlg,"Swap 1P / 2P");
        Click(dlg,"Save");
    }),"Save was not accepted");
    const auto ini=Ini::Load(ConfigPath(root));
    const auto* keys=ExitKeySetting(ini);
    Check(keys && ParseExitKeys(keys->text)==ExitKeys{key::Control,'P'},"Exit shortcut was not saved");
    const auto* menu=ini.Get("collection",kStateMenuKey);
    Check(menu && ParseExitKeys(menu->text)==ExitKeys{key::F1+11},"Single shortcut was not saved");
    const auto* pad=ini.Get(kExitControllerSection,guid);
    Check(pad && pad->text=="b0,b2","Raw stick chord was not saved");
    const auto settings=ResolveSettings(ini,"futari");
    Check(settings.Keyboard(true)[4].keys==std::vector<std::uint16_t>{key::Numpad0+2},"Player 2 override failed");
    const auto before=Ini::ReadText(ConfigPath(root));
    Check(!Open(root,[&](QDialog& dlg) {
        Click(dlg,"Reset to defaults");Click(dlg,"Cancel");
    }),"Cancelled edits were accepted");
    Check(Ini::ReadText(ConfigPath(root))==before,"Cancel modified configuration");
    stick.reset();
    SDL_DetachVirtualJoystick(id);
    desc.type=SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons=SDL_GAMEPAD_BUTTON_COUNT;
    desc.button_mask=(1u<<SDL_GAMEPAD_BUTTON_COUNT)-1;
    id=SDL_AttachVirtualJoystick(&desc);
    Check(id!=0,SDL_GetError());
    for(const auto& game:Catalogue())for(bool swapped : {true,false}) {
        Check(Open(root,[&](QDialog& dlg) {
            Click(dlg,"Controller / stick");
            Choose(dlg,"Current game");
            SelectTestStick(dlg);
            Click(dlg,"Swap 1P / 2P");
            Click(dlg,"Save");
        },game),"Controller side selection was not saved");
        const auto current=Ini::Load(ConfigPath(root));
        Check(!ResolveSharedSettings(current).swap_players,"Solo swap changed shared settings");
        for(const auto& title:Catalogue())
            Check(ResolveSettings(current,title.id).swap_players==(swapped && title.id==game.id),
                  "Solo swap did not stay local to the selected game");
    }
    SDL_DetachVirtualJoystick(id);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}
}

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    QTemporaryDir dir;
    try {Check(dir.isValid(),"Cannot create test collection");Test(dir.path().toStdString());}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
