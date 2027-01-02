#pragma once
#include "strings.h"
#include <QDialog>
#include <QFileSystemModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace cave::launcher {
inline QString DialogText(Language lang,const char* zh,const char* en,const char* ja,const char* ko) {
  return QString::fromUtf8(lang==Language::Chinese?zh:lang==Language::Japanese?ja:lang==Language::Korean?ko:en);
}

class Notice final:public QDialog {
  QHBoxLayout* buttons=new QHBoxLayout;
  QPushButton* clicked{};
 public:
  Notice(QWidget* parent,const QString& style,QString title,QString text):
      QDialog(parent,Qt::Dialog|Qt::FramelessWindowHint) {
    setObjectName("preferences");
    setStyleSheet(style);
    setWindowTitle(title);
    auto* column=new QVBoxLayout(this);
    column->setContentsMargins(24,20,24,20);
    column->setSpacing(14);
    auto* heading=new QLabel(title);
    heading->setObjectName("title");
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    column->addWidget(heading);
    auto* body=new QPlainTextEdit;
    body->setReadOnly(true);
    body->setFocusPolicy(Qt::ClickFocus);
    for(auto key:{Qt::Key_Left,Qt::Key_Right}) {
      auto* move=new QShortcut(QKeySequence(key),this);
      connect(move,&QShortcut::activated,this,[this,key]{focusNextPrevChild(key==Qt::Key_Right);});
    }
    body->setPlainText(text);
    column->addWidget(body);
    buttons->addStretch();
    column->addLayout(buttons);
    resize(520,300);
  }
  QPushButton* add(const QString& name,bool primary=false) {
    auto* button=new QPushButton(name);
    buttons->addWidget(button);
    button->setAutoDefault(false);
    if(primary)button->setObjectName("primary");
    else {button->setDefault(true);button->setFocus();}
    connect(button,&QPushButton::clicked,this,[this,button,primary]{
      clicked=button;
      done(primary?Accepted:Rejected);
    });
    return button;
  }
  QPushButton* clickedButton() const {return clicked;}
};

class FilePicker final:public QDialog {
 public:
  enum Mode {File,Folder,Multiple};
  FilePicker(QWidget* parent,Language lang,const QString& style,const QString& title,
             Mode kind,QString initial={},QStringList patterns={}):
      QDialog(parent,Qt::Dialog|Qt::FramelessWindowHint),language(lang),mode(kind) {
    setObjectName("preferences");
    setStyleSheet(style);
    setWindowTitle(title);
    auto* column=new QVBoxLayout(this);
    column->setContentsMargins(20,18,20,18);
    column->setSpacing(12);
    auto* heading=new QLabel(title);
    heading->setTextFormat(Qt::PlainText);
    heading->setObjectName("title");
    heading->setWordWrap(true);
    column->addWidget(heading);
    auto* nav=new QHBoxLayout;
    column->addLayout(nav);
    auto link=[&](QString name,auto action){
      auto* button=new QPushButton(name);
      button->setAutoDefault(false);
      connect(button,&QPushButton::clicked,this,action);
      nav->addWidget(button);
    };
#ifdef _WIN32
    link(t("磁盘","Drives","ドライブ","드라이브"),[this]{navigate({});});
#endif
    link(t("主目录","Home","ホーム","홈"),[this]{navigate(QDir::homePath());});
    link(t("上一级","Up","上へ","위로"),[this]{
      QDir dir(current);
      if(!current.isEmpty() && dir.cdUp())navigate(dir.absolutePath());
    });
    path->setObjectName("pickerPath");
    nav->addWidget(path,1);
    auto* address=new QShortcut(QKeySequence("Ctrl+L"),this);
    connect(address,&QShortcut::activated,this,[this]{path->setFocus();path->selectAll();});
    connect(path,&QLineEdit::returnPressed,this,[this]{submit();});
    model->setFilter(QDir::NoDotAndDotDot|QDir::AllDirs|QDir::Drives|QDir::Hidden|
                     (mode==Folder?QDir::Dirs:QDir::Files));
    model->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    model->setNameFilterDisables(false);
    if(!patterns.isEmpty())model->setNameFilters(patterns);
    list->setObjectName("pickerList");
    list->setModel(model);
    list->setUniformItemSizes(true);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->setSelectionMode(mode==Multiple?QAbstractItemView::ExtendedSelection:QAbstractItemView::SingleSelection);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideMiddle);
    column->addWidget(list,1);
    connect(list,&QListView::pressed,this,[this]{
      path->setText(QDir::toNativeSeparators(current));
      hint->setText(filters);
    });
    connect(list,&QListView::activated,this,[this](const QModelIndex& index){
      if(model->isDir(index))navigate(model->filePath(index));
      else submit();
    });
    auto* row=new QHBoxLayout;
    column->addLayout(row);
    hint->setObjectName("hint");
    hint->setTextFormat(Qt::PlainText);
    hint->setWordWrap(true);
    filters=patterns.join("  ");
    if(mode==Multiple)filters+=t("   Ctrl / Shift 多选","   Ctrl / Shift to select multiple","   Ctrl / Shift で複数選択","   Ctrl / Shift로 여러 개 선택");
    row->addWidget(hint,1);
    auto* cancel=new QPushButton(QString::fromWCharArray(Translate(lang,L"取消")));
    auto* ok=new QPushButton(mode==Folder?t("选择目录","Select folder","フォルダーを選択","폴더 선택"):t("打开","Open","開く","열기"));
    ok->setObjectName("primary");
    for(auto* b:{cancel,ok}){b->setAutoDefault(false);row->addWidget(b);}
    connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
    connect(ok,&QPushButton::clicked,this,[this]{submit();});
    if(initial.isEmpty())initial=QDir::homePath();
    QFileInfo start(initial);
    while(!start.isDir() && start.absoluteFilePath()!=start.absolutePath())start=QFileInfo(start.absolutePath());
    navigate(start.isDir()?start.absoluteFilePath():QDir::homePath());
    list->setFocus();
  }
  QSize sizeHint() const override {return {720,490};}
  QStringList selectedFiles() const {return chosen;}
 private:
  Language language;
  Mode mode;
  QFileSystemModel* model=new QFileSystemModel(this);
  QListView* list=new QListView;
  QLineEdit* path=new QLineEdit;
  QLabel* hint=new QLabel;
  QString current,filters;
  QStringList chosen;
  QString t(const char* zh,const char* en,const char* ja,const char* ko) const {return DialogText(language,zh,en,ja,ko);}
  void navigate(QString dir) {
    current=dir;
    path->setText(QDir::toNativeSeparators(dir));
    hint->setText(filters);
    list->clearSelection();
    list->setRootIndex(model->setRootPath(dir));
    list->scrollToTop();
  }
  void submit() {
    QStringList paths;
    if(path->isModified()) {
      const auto typed=QDir::fromNativeSeparators(path->text());
      if(!typed.isEmpty())paths<<QDir(current).absoluteFilePath(typed);
    } else {
      for(const auto& i:list->selectionModel()->selectedRows())paths<<model->filePath(i);
      if(paths.isEmpty() && mode==Folder && !current.isEmpty())paths<<current;
    }
    if(paths.size()==1 && QFileInfo(paths.front()).isDir() && (mode!=Folder || path->hasFocus())) {
      navigate(paths.front());
      return;
    }
    for(const auto& item:paths) {
      const QFileInfo info(item);
      if(mode==Folder?info.isDir():info.isFile() && (model->nameFilters().isEmpty() || QDir::match(model->nameFilters(),info.fileName())))continue;
      hint->setText(t("路径或文件类型不正确","Check the path and file type","パスとファイル形式を確認してください","경로와 파일 형식을 확인하세요"));
      return;
    }
    if(paths.isEmpty())return;
    chosen=paths;
    accept();
  }
};
}
