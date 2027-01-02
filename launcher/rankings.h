#pragma once
#include "strings.h"
class QVBoxLayout;
class QWidget;
class QSettings;
class QScrollArea;
namespace cave::launcher {
struct Provider;
void AddRankings(QVBoxLayout* layout,QWidget* guide,const fs::path& root,std::string_view game,
                 Language language,QSettings* state,QScrollArea* scroll,QVBoxLayout* sidebar,const Provider* active=nullptr);
}
