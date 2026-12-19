#pragma once
#include "common/catalogue.h"
#include "common/config_update.h"
class QWidget;
#include "launcher/strings.h"
#ifdef _WIN32
#include <Windows.h>
#else
class QWidget;
#endif

namespace cave::launcher::controls {
QWidget* InputPanel(QWidget* parent,const fs::path& root,const Game& game,Language language,bool allowOverride);
void AppendBindings(QWidget* panel,std::vector<IniEdit>& changes);
#ifdef _WIN32
bool Show(HWND owner,const fs::path& root,const Game& game,Language language);
#else
bool Show(QWidget* owner,const fs::path& root,const Game& game,Language language);
#endif
}
