#pragma once
#include "common/ini.h"
#include <array>
#include <cstdio>
#include <string_view>
#include <stdexcept>

namespace cave::launcher {
enum class Language { Chinese, Japanese, English, Korean };
// Order of the language menu.
inline constexpr std::array kLanguageChoices{Language::Chinese,Language::English,Language::Japanese,Language::Korean};
inline constexpr auto kDefaultLanguage = Language::English;
inline Language ParseLanguage(std::string_view value) {
  if(value=="zh")return Language::Chinese;
  if(value=="ja")return Language::Japanese;
  if(value=="en")return Language::English;
  if(value=="ko")return Language::Korean;
  throw std::runtime_error("config.ini [collection].language: expected zh, ja, en or ko");
}
inline Language ReadLanguage(const Ini& ini) {
  const auto value=ini.Get("collection","language");
  return value?ParseLanguage(value->text):kDefaultLanguage;
}
inline const char* LanguageCode(Language language) {
  switch(language) {
    case Language::Chinese:return "zh";
    case Language::Japanese:return "ja";
    case Language::Korean:return "ko";
    default:return "en";
  }
}
inline const wchar_t* LanguageLabel(Language language) {
  switch(language) {
    case Language::Chinese:return L"中文 ▾";
    case Language::Japanese:return L"日本語 ▾";
    case Language::Korean:return L"한국어 ▾";
    default:return L"English ▾";
  }
}
struct Translation {std::wstring_view key; const wchar_t* japanese; const wchar_t* english; const wchar_t* korean;};
inline constexpr std::array kTranslations{
  Translation{L"X / F1　详情",L"X / F1　詳細",L"X / F1 · Details",L"X / F1 · 상세 정보"},
  Translation{L"↑↓ 滚动　←→ 切换　X 切换焦点　A 确认　B 返回",L"↑↓ スクロール　←→ 切替　X フォーカス　A 決定　B 戻る",L"↑↓ Scroll   ←→ Switch   X Focus   A Select   B Back",L"↑↓ 스크롤　←→ 전환　X 포커스　A 선택　B 뒤로"},
  Translation{L"详情",L"詳細",L"Details",L"상세 정보"},
  Translation{L"独立详情窗口",L"詳細を別ウィンドウで開く",L"Separate details window",L"상세 정보를 별도 창으로 열기"},
  Translation{L"游戏详情",L"ゲーム詳細",L"Game details",L"게임 상세 정보"},
  Translation{L"社区排行榜",L"オンラインランキング",L"Leaderboard",L"온라인 랭킹"},
  Translation{L"系统说明",L"システム解説",L"System Tips",L"시스템 해설"},
  Translation{L"奖命",L"エクステンド",L"Extends",L"익스텐드"},
  Translation{L"使用中",L"使用中",L"In use",L"사용 중"},
  Translation{L"选用",L"選択",L"Select",L"선택"},
  Translation{L"资料来源",L"参考資料",L"Sources",L"참고 자료"},
  Translation{L"返回游戏库",L"ライブラリに戻る",L"Back to library",L"라이브러리로 돌아가기"},
  Translation{L"暂无系统说明",L"システム解説はまだありません",L"No system tips available",L"시스템 해설이 아직 없습니다"},
  Translation{L"当前系统不支持",L"この環境では利用できません",L"Unsupported on this system",L"이 시스템에서는 지원되지 않습니다"},
  Translation{L"安装",L"インストール",L"Install",L"설치"},
  Translation{L"已安装",L"インストール済み",L"Installed",L"설치됨"},
  Translation{L"更新",L"更新",L"Update",L"업데이트"},
  Translation{L"最新版本的发布日期",L"最新版の公開日",L"Publication date of the latest release",L"최신 릴리스 공개일"},
  Translation{L"上次检查",L"最終確認",L"Last checked",L"마지막 확인"},
  Translation{L"最后更新",L"最終更新",L"Last updated",L"마지막 업데이트"},
  Translation{L"检查失败",L"確認失敗",L"Check failed",L"확인 실패"},
  Translation{L"安装失败",L"インストール失敗",L"Install failed",L"설치 실패"},
  Translation{L"更新失败",L"更新失敗",L"Update failed",L"업데이트 실패"},
  Translation{L"无法识别本地版本，无法比较更新。",L"ローカル版のバージョンを判別できません。",L"Cannot compare updates because the installed version is unknown.",L"설치된 버전을 알 수 없어 업데이트를 비교할 수 없습니다."},
  Translation{L"网络连接失败",L"ネットワーク接続に失敗しました",L"Network connection failed",L"네트워크 연결에 실패했습니다"},
  Translation{L"没有适用于当前系统的安装包",L"この環境に対応したパッケージがありません",L"No compatible package for this system",L"이 시스템과 호환되는 패키지가 없습니다"},
  Translation{L"下载文件校验失败",L"ダウンロードしたファイルの検証に失敗しました",L"Downloaded file failed verification",L"다운로드한 파일 검증에 실패했습니다"},
  Translation{L"正在安装…",L"インストール中…",L"Installing…",L"설치 중…"},
  Translation{L"安装完成",L"インストール完了",L"Installation complete",L"설치 완료"},
  Translation{L"运行版本",L"実行バージョン",L"Run with",L"실행 버전"},
  Translation{L"切换版本",L"バージョン切替",L"Switch version",L"버전 전환"},
  Translation{L"设置第三方版本",L"外部版を設定",L"Set up external version",L"외부 버전 설정"},
  Translation{L"请完整解压到以下目录，第三方版本使用独立存档。",L"次のフォルダーに展開してください。セーブは外部版専用です。",L"Extract the full release here. This version uses its own saves.",L"릴리스 전체를 이 폴더에 압축 해제하세요. 이 버전은 별도의 세이브를 사용합니다."},
  Translation{L"安装 SDOJ-Recomp",L"SDOJ-Recomp をセットアップ",L"Set up SDOJ-Recomp",L"SDOJ-Recomp 설치"},
  Translation{L"打开官方发布页",L"公式リリースページを開く",L"Open official releases",L"공식 릴리스 페이지 열기"},
  Translation{L"将 Linux x64 发布包解压到此目录，只保留一个版本。",L"Linux x64 版を次のフォルダーに展開してください。使用するバージョンを一つだけ置いてください。",L"Extract the Linux x64 release into this folder. Keep one version here.",L"Linux x64 릴리스를 이 폴더에 압축 해제하세요. 한 가지 버전만 두어야 합니다."},
  Translation{L"从 eandis 的官方发布页下载 Windows x64 ZIP，然后完整解压到：",L"eandis の公式リリースから Windows x64 ZIP をダウンロードし、すべてのファイルを次のフォルダーに展開してください。",L"Download the Windows x64 ZIP from eandis's official releases and extract all its files to this folder:",L"eandis의 공식 릴리스에서 Windows x64 ZIP을 내려받아 모든 파일을 다음 폴더에 압축 해제하세요."},
  Translation{L"SDOJ-Recomp 已退出，请查看其目录内的日志",L"SDOJ-Recomp が終了しました。インストール先のログを確認してください。",L"SDOJ-Recomp exited. Check the log in its installation folder.",L"SDOJ-Recomp가 종료되었습니다. 설치 폴더의 로그를 확인하세요."},
  Translation{L"安装街机版 ESP Ra.De.",L"ESP Ra.De.（アーケード）をセットアップ",L"Set up ESP Ra.De. Recomp",L"ESP Ra.De.(아케이드) 설치"},
  Translation{L"街机国际版／日版 · 1998",L"アーケード国際版／日本版 · 1998",L"Arcade World / Japan · 1998",L"아케이드 월드판 / 일본판 · 1998"},
  Translation{L"安装怒首領蜂",L"怒首領蜂をセットアップ",L"Set up DoDonPachi",L"도돈파치 설치"},
  Translation{L"请选择国际版或日版 ROM（ZIP）",L"国際版または日本版の ROM（ZIP）を選択してください",L"Select a World or Japan ROM set (ZIP)",L"월드판 또는 일본판 ROM(ZIP)을 선택하세요"},
  Translation{L"街机国际版／日版 · 1997",L"アーケード国際版／日本版 · 1997",L"Arcade World / Japan · 1997",L"아케이드 월드판 / 일본판 · 1997"},
  Translation{L"请在游戏内设置按键",L"キー設定はゲーム内で変更できます",L"Set controls in game",L"키 설정은 게임 안에서 변경하세요"},
  Translation{L"游戏异常退出，请查看外部程序安装目录内的日志",L"ゲームが異常終了しました。インストール先のログを確認してください。",L"Game exited unexpectedly. Check the log in its installation folder.",L"게임이 비정상 종료되었습니다. 설치 폴더의 로그를 확인하세요."},
  Translation{L"选择 ROM…",L"ROM を選択…",L"Select ROM…",L"ROM 선택…"},
  Translation{L"安装首領蜂",L"首領蜂をセットアップ",L"Set up DonPachi",L"돈파치 설치"},
  Translation{L"请安装 DonPachi Recomp",L"DonPachi Recomp をインストールしてください",L"Install DonPachi Recomp",L"DonPachi Recomp를 설치하세요"},
  Translation{L"请放置 donpachi.zip（美版）",L"米国版 donpachi.zip を配置してください",L"Add donpachi.zip (US)",L"donpachi.zip(미국판)을 넣어 주세요"},
  Translation{L"从官方发布页下载 Windows ZIP，完整解压到",L"公式リリースの Windows ZIP をすべて展開してください",L"Download the Windows ZIP from the official release page and extract it here",L"공식 릴리스 페이지에서 Windows ZIP을 내려받아 여기에 압축 해제하세요"},
  Translation{L"将美版 donpachi.zip 放到下面的目录，或直接选择 ZIP。",L"米国版 donpachi.zip を以下のフォルダーに置くか、ZIP を選択してください。",L"Place the US donpachi.zip in this folder or select the ZIP directly.",L"미국판 donpachi.zip을 이 폴더에 넣거나 ZIP 파일을 직접 선택하세요."},
  Translation{L"选择 donpachi.zip…",L"donpachi.zip を選択…",L"Select donpachi.zip…",L"donpachi.zip 선택…"},
  Translation{L"街机美版 · 1995",L"アーケード米国版 · 1995",L"Arcade US · 1995",L"아케이드 미국판 · 1995"},
  Translation{L"按键在首領蜂内设置",L"キー設定は首領蜂のゲーム内で変更できます",L"Set controls in DonPachi",L"키 설정은 돈파치 게임 안에서 변경하세요"},
  Translation{L"窗口模式",L"ウィンドウ",L"Windowed",L"창 모드"},
  Translation{L"A / Enter　安装",L"A / Enter　セットアップ",L"A / Enter · Set up",L"A / Enter · 설치"},
  Translation{L"DonPachi Recomp 已退出，请查看其安装目录内的日志",L"DonPachi Recomp が終了しました。インストール先のログを確認してください。",L"DonPachi Recomp exited. Check its installation folder for the log.",L"DonPachi Recomp가 종료되었습니다. 설치 폴더의 로그를 확인하세요."},
  Translation{L"设置",L"設定",L"Settings",L"설정"},
  Translation{L"语言",L"言語",L"Language",L"언어"},
  Translation{L"显示已隐藏的游戏",L"非表示のゲームを表示",L"Show hidden games",L"숨긴 게임 표시"},
  Translation{L"收起已隐藏的游戏",L"非表示のゲームを隠す",L"Hide hidden games",L"숨긴 게임 감추기"},
  Translation{L"大屏模式",L"大画面モード",L"Big Picture",L"큰 화면 모드"},
  Translation{L"桌面模式",L"デスクトップモード",L"Desktop mode",L"데스크톱 모드"},
  Translation{L"退出启动器",L"ランチャーを終了",L"Exit launcher",L"런처 종료"},
  Translation{L"没有可显示的游戏",L"表示できるゲームがありません",L"No visible games",L"표시할 게임이 없습니다"},
  Translation{L"方向键　选择",L"方向キー　選択",L"Arrows · Select",L"방향키 · 선택"},
  Translation{L"A / Enter　启动",L"A / Enter　起動",L"A / Enter · Play",L"A / Enter · 실행"},
  Translation{L"B / Esc　返回",L"B / Esc　戻る",L"B / Esc · Back",L"B / Esc · 뒤로"},
  Translation{L"上传日志",L"ログを送信",L"Upload logs",L"로그 전송"},
  Translation{L"上传文件",L"ファイル送信",L"Upload file",L"파일 전송"},
  Translation{L"选择文件…",L"ファイルを選択…",L"Choose file…",L"파일 선택…"},
  Translation{L"正在上传…",L"送信中…",L"Uploading…",L"전송 중…"},
  Translation{L"正在取消上传…",L"送信を中止中…",L"Cancelling upload…",L"전송 취소 중…"},
  Translation{L"复制编号",L"番号をコピー",L"Copy ID",L"번호 복사"},
  Translation{L"游玩记录",L"プレイ記録",L"Play session",L"플레이 기록"},
  Translation{L"问题描述（选填）",L"問題の説明（任意）",L"Describe the issue (optional)",L"문제 설명(선택 사항)"},
  Translation{L"查看本地日志",L"ローカルログ",L"Open local logs",L"로컬 로그 열기"},
  Translation{L"上传",L"送信",L"Upload",L"전송"},
  Translation{L"取消",L"キャンセル",L"Cancel",L"취소"},
  Translation{L"正在打包并上传…",L"圧縮して送信中…",L"Packaging and uploading…",L"압축 및 전송 중…"},
  Translation{L"已上传，编号：",L"送信完了、番号：",L"Uploaded. Report ID: ",L"전송 완료. 접수 번호: "},
  Translation{L"上传失败，可重试",L"送信失敗。再試行できます",L"Upload failed. You can retry.",L"전송하지 못했습니다. 다시 시도할 수 있습니다."},
  Translation{L"还没有游玩日志",L"プレイログがありません",L"No play sessions yet",L"플레이 기록이 없습니다"},
  Translation{L"启动游戏缺少运行库：%1",L"起動に必要なライブラリが見つかりません：%1",L"Missing runtime dependency: %1",L"실행에 필요한 라이브러리가 없습니다: %1"},
  Translation{L"现在上传日志？",L"ログを送信しますか？",L"Upload logs now?",L"지금 로그를 전송할까요?"},
  Translation{L"发现新版本 ",L"新バージョン ",L"New version ",L"새 버전 "},
  Translation{L"发布页提供更新说明和下载。",L"リリースページで更新内容とダウンロードを確認できます。",L"See the release page for notes and downloads.",L"변경 사항과 다운로드는 릴리스 페이지에서 확인하세요."},
  Translation{L"打开发布页",L"リリースページを開く",L"Open release page",L"릴리스 페이지 열기"},
  Translation{L"可更新到 ",L"アップデートできます ",L"Update ready · ",L"업데이트 준비 완료 · "},
  Translation{L"重启启动器以安装更新。",L"ランチャーを再起動してアップデートします。",L"Restart the launcher to install the update.",L"런처를 다시 시작하면 업데이트가 설치됩니다."},
  Translation{L"重启并更新",L"再起動して更新",L"Restart and update",L"다시 시작하고 업데이트"},
  Translation{L"查看更新说明",L"更新内容を表示",L"Show release notes",L"변경 사항 보기"},
  Translation{L"收起更新说明",L"更新内容を閉じる",L"Hide release notes",L"변경 사항 숨기기"},
  Translation{L"更新未完成。请关闭正在使用合集文件的程序，然后重新打开启动器。",L"更新が完了しませんでした。ファイルを使用中のアプリを閉じて、ランチャーを開き直してください。",L"The update could not finish. Close any apps using collection files, then reopen the launcher.",L"업데이트를 완료하지 못했습니다. 컬렉션 파일을 사용 중인 프로그램을 닫고 런처를 다시 열어 주세요."},
  Translation{L"关闭",L"閉じる",L"Close",L"닫기"},
  Translation{L"DLC 查找目录：",L"DLC の検索先：",L"DLC directory: ",L"DLC 폴더: "},
  Translation{L"已禁用",L"無効",L"Disabled",L"사용 안 함"},
  Translation{L"未安装",L"未インストール",L"Not installed",L"설치되지 않음"},
  Translation{L"资源不完整或不匹配",L"データが不足しているか一致しません",L"Files are missing or do not match",L"파일이 없거나 일치하지 않습니다"},
  Translation{L"导入 XBLA 内容包…",L"XBLA パッケージをインポート…",L"Import XBLA package…",L"XBLA 패키지 가져오기…"},
  Translation{L"导入 Xbox 360 光盘镜像…",L"Xbox 360 ディスクイメージをインポート…",L"Import Xbox 360 disc image…",L"Xbox 360 디스크 이미지 가져오기…"},
  Translation{L"游戏数据详情",L"ゲームデータの詳細",L"Game data details",L"게임 데이터 상세 정보"},
  Translation{L"无法显示详细信息，请检查日志。",L"詳細を表示できません。ログを確認してください。",L"Cannot show details. Please check the logs.",L"상세 정보를 표시할 수 없습니다. 로그를 확인하세요."},
  Translation{L"操作失败。详细信息：\n\n",L"操作に失敗しました。詳細：\n\n",L"The operation failed. Details:\n\n",L"작업에 실패했습니다. 상세 정보:\n\n"},
  Translation{L"已就绪",L"準備完了",L"Ready",L"준비 완료"},
  Translation{L"数据已找到 · 启动时校验",L"データ検出済み · 起動時に検証",L"Data found · verified on launch",L"데이터 확인됨 · 실행 시 검증"},
  Translation{L"未找到游戏数据",L"ゲームデータがありません",L"Game data not found",L"게임 데이터가 없습니다"},
  Translation{L"游戏数据不完整",L"ゲームデータが不足しています",L"Game data is incomplete",L"게임 데이터가 불완전합니다"},
  Translation{L"解压目录层级不正确",L"データフォルダーの階層を確認",L"Nested game-data folder",L"게임 데이터 폴더 구조 확인 필요"},
  Translation{L"请选择已解密的 PS4 游戏目录",L"復号済みの PS4 ゲームフォルダーを選択",L"Select the decrypted PS4 game folder",L"복호화된 PS4 게임 폴더를 선택하세요"},
  Translation{L"请检查游戏数据目录",L"ゲームデータのフォルダーを確認",L"Check game data folder",L"게임 데이터 폴더를 확인하세요"},
  Translation{L"数据版本不支持",L"未対応のデータバージョン",L"Unsupported data version",L"지원하지 않는 데이터 버전"},
  Translation{L"无法解包游戏更新 · 点击详情",L"ゲームの更新を展開できません · 詳細を確認",L"Could not extract game update · See details",L"게임 업데이트를 추출할 수 없음 · 상세 정보 확인"},
  Translation{L"此构建未包含这款游戏",L"このビルドにはこのゲームが含まれていません",L"This build does not include this game",L"이 빌드에는 이 게임이 포함되어 있지 않습니다"},
  Translation{L"缺少运行组件",L"実行ファイルが不足しています",L"Runtime files are missing",L"실행 파일이 없습니다"},
  Translation{L"运行组件不可用",L"実行ファイルを利用できません",L"Runtime unavailable",L"실행 파일을 사용할 수 없습니다"},
  Translation{L"无法读取以下运行组件：",L"次の実行ファイルを読み込めません：",L"Cannot read these runtime files:",L"다음 실행 파일을 읽을 수 없습니다:"},
  Translation{L"文件不存在",L"ファイルがありません",L"File not found",L"파일이 없습니다"},
  Translation{L"路径是文件夹",L"ファイルではなくフォルダーです",L"Expected a file, found a folder",L"파일이 아니라 폴더입니다"},
  Translation{L"文件无法访问",L"ファイルにアクセスできません",L"File cannot be accessed",L"파일에 접근할 수 없습니다"},
  Translation{L"请重新解压程序包并替换同名文件，然后按 F5。若文件存在但无法访问，请检查文件权限或占用。仍有问题可点击上传日志。",L"プログラムパッケージを再展開して上書きし、F5 キーを押してください。ファイルが存在する場合はアクセス権や使用中のアプリを確認してください。解決しない場合はログを送信できます。",L"Extract the program package again, replace existing files, then press F5. If a file exists but cannot be read, check its permissions or whether another app is using it. You can upload logs if the problem continues.",L"프로그램 패키지를 다시 압축 해제해 기존 파일을 덮어쓴 다음 F5 키를 누르세요. 파일이 있는데도 읽을 수 없다면 접근 권한이나 다른 프로그램의 사용 여부를 확인하세요. 문제가 계속되면 로그를 전송할 수 있습니다."},
  Translation{L"配置有误 · 请检查 config.ini",L"設定エラー · config.ini を確認",L"Configuration error · check config.ini",L"설정 오류 · config.ini 확인"},
  Translation{L"数据路径不可用",L"データの場所を利用できません",L"Data path is unavailable",L"데이터 경로를 사용할 수 없습니다"},
  Translation{L"正在接入",L"対応作業中",L"Integration in progress",L"지원 작업 중"},
  Translation{L"敬请期待",L"近日対応予定",L"Coming soon",L"출시 예정"},
  Translation{L"已隐藏",L"非表示",L"Hidden",L"숨김"},
  Translation{L"隐藏游戏",L"ゲームを非表示",L"Hide game",L"게임 숨기기"},
  Translation{L"切换到深色主题",L"ダークテーマに切り替え",L"Switch to dark theme",L"어두운 테마로 전환"},
  Translation{L"切换到浅色主题",L"ライトテーマに切り替え",L"Switch to light theme",L"밝은 테마로 전환"},
  Translation{L"取消隐藏",L"ゲームを再表示",L"Unhide game",L"게임 숨김 해제"},
  Translation{L"没有显示的游戏",L"表示中のゲームはありません",L"No games shown",L"표시 중인 게임이 없습니다"},
  Translation{L"正在检测…",L"確認中…",L"Checking…",L"확인 중…"},
  Translation{L"熟悉的弹幕，新的入口。",L"いつもの弾幕を、新しい入口から。",L"Familiar bullet patterns. A new way in.",L"익숙한 탄막, 새로운 시작."},
  Translation{L"配置文件",L"設定ファイル",L"Config file",L"설정 파일"},
  Translation{L"输入设置",L"入力設定",L"Controls",L"입력 설정"},
  Translation{L"日志",L"ログ",L"Logs",L"로그"},
  Translation{L"启动时全屏",L"全画面で起動",L"Start fullscreen",L"전체 화면으로 시작"},
  Translation{L"全屏",L"フルスクリーン",L"Fullscreen",L"전체 화면"},
  Translation{L"□ 启动时全屏",L"□ 全画面で起動",L"□ Start fullscreen",L"□ 전체 화면으로 시작"},
  Translation{L"保存",L"セーブ",L"Save",L"저장"},
  Translation{L"排行榜昵称",L"ランキング名",L"Nickname",L"닉네임"},
  Translation{L"确认排行榜昵称",L"ランキング名を確認",L"Check leaderboard nickname",L"순위표 닉네임 확인"},
  Translation{L"部分游戏无法原样显示此昵称。完整昵称仍会保留。",L"一部のゲームではこの名前をそのまま表示できません。元の名前は保持されます。",L"Some games cannot display this nickname as entered. Your full nickname will be kept.",L"일부 게임에서는 이 닉네임을 그대로 표시할 수 없습니다. 원래 닉네임은 그대로 보존됩니다."},
  Translation{L"不支持的字符：",L"未対応の文字：",L"Unsupported characters: ",L"지원하지 않는 문자: "},
  Translation{L"游戏内显示名：",L"ゲーム内の表示名：",L"In-game display name: ",L"게임 내 표시 이름: "},
  Translation{L"传入游戏的显示名：",L"ゲームに渡される表示名：",L"Name sent to the game: ",L"게임에 전달되는 이름: "},
  Translation{L"其中缺少字形的字符无法正常显示。",L"字形がない文字は正しく表示されません。",L"Characters missing from the font will not display correctly.",L"글꼴에 없는 문자는 올바르게 표시되지 않습니다."},
  Translation{L"超出游戏昵称长度的部分会截短。",L"ゲームの文字数制限を超える部分は省略されます。",L"The name is shortened to fit the game's name limit.",L"게임의 글자 수 제한을 넘는 부분은 잘립니다."},
  Translation{L"返回修改",L"戻って編集",L"Go back and edit",L"돌아가서 수정"},
  Translation{L"仍然保存",L"このまま保存",L"Save anyway",L"그대로 저장"},
  Translation{L"隐藏详情",L"詳細を隠す",L"Hide details",L"상세 정보 숨기기"},
  Translation{L"查看游戏内显示详情",L"ゲーム内の表示を確認",L"Show in-game display details",L"게임 내 표시 상세 보기"},
  Translation{L"请先退出正在运行的游戏",L"実行中のゲームを終了してください",L"Close the running game first",L"먼저 실행 중인 게임을 종료하세요"},
  Translation{L"正在读取／校验所选游戏…",L"選択したゲームを検証中…",L"Reading / verifying selected game…",L"선택한 게임을 읽고 검증하는 중…"},
  Translation{L"SDOJ-Recomp 仍在运行。结束进程并继续？尚未保存的进度可能会丢失。",L"SDOJ-Recomp はまだ実行中です。プロセスを終了して続けますか？保存していない進行状況は失われる可能性があります。",L"SDOJ-Recomp is still running. End the process and continue? Unsaved progress may be lost.",L"SDOJ-Recomp가 아직 실행 중입니다. 프로세스를 종료하고 계속할까요? 저장하지 않은 진행 상황은 사라질 수 있습니다."},
  Translation{L"游戏运行中",L"ゲーム実行中",L"Game running",L"게임 실행 중"},
  Translation{L"启动游戏",L"ゲームを起動",L"Launch game",L"게임 시작"},
  Translation{L"游戏数据…",L"ゲームデータ…",L"Game data…",L"게임 데이터…"},
  Translation{L"刷新",L"再読込",L"Refresh",L"새로 고침"},
  Translation{L"视觉预览 · 安装状态为示例",L"画面プレビュー · 状態はサンプル",L"Visual preview · sample installation states",L"화면 미리보기 · 설치 상태는 예시입니다"},
  Translation{L"快捷设置读取失败，请打开配置文件修正后刷新",L"設定を読み込めません。設定ファイルを修正し再読込してください",L"Cannot read settings. Fix the config file and refresh.",L"설정을 읽을 수 없습니다. 설정 파일을 수정한 뒤 새로 고치세요."},
  Translation{L"此游戏有独立的显示／昵称设置，请在配置文件中调整",L"このゲームには個別設定があります。設定ファイルで変更してください",L"This game has display / nickname overrides in the config file.",L"이 게임에는 별도의 화면 / 닉네임 설정이 있습니다. 설정 파일에서 변경하세요."},
  Translation{L"快捷设置已保存，下次启动生效",L"設定を保存しました。次回起動時に適用されます",L"Settings saved. Applies on next launch.",L"설정을 저장했습니다. 다음 실행부터 적용됩니다."},
  Translation{L"刷新将放弃尚未保存的快捷设置，重新读取 config.ini。继续吗？",L"未保存の設定を破棄し、config.ini を再読込します。続行しますか？",L"Discard unsaved settings and reload config.ini?",L"저장하지 않은 설정을 버리고 config.ini를 다시 읽을까요?"},
  Translation{L"刷新配置",L"設定を再読込",L"Refresh configuration",L"설정 새로 고침"},
  Translation{L"正在运行：",L"実行中：",L"Running: ",L"실행 중: "},
  Translation{L"数据已复制并逐文件校验，配置已更新",L"コピー・検証が完了し、設定を更新しました",L"Data copied and verified; configuration updated",L"데이터를 복사하고 검증했습니다. 설정이 업데이트되었습니다."},
  Translation{L"数据复制未完成，请查看详细信息",L"データをコピーできませんでした。詳細を確認してください",L"Data copy did not complete. See details.",L"데이터를 복사하지 못했습니다. 상세 정보를 확인하세요."},
  Translation{L"无法启动，请检查数据和运行组件",L"起動できません。データと実行ファイルを確認してください",L"Cannot launch. Check game data and runtime files.",L"실행할 수 없습니다. 게임 데이터와 실행 파일을 확인하세요."},
  Translation{L"游戏异常退出（退出码 ",L"ゲームが異常終了しました（終了コード ",L"Game exited unexpectedly (exit code ",L"게임이 비정상 종료되었습니다(종료 코드 "},
  Translation{L"）。\n\n日志目录：logs/",L"）。\n\nログ：logs/",L").\n\nLogs: logs/",L").\n\n로그: logs/"},
  Translation{L"/\n启动器可以继续使用。",L"/\nランチャーは引き続き利用できます。",L"/\nThe launcher is still available.",L"/\n런처는 계속 사용할 수 있습니다."},
  Translation{L"游戏异常退出，请查看该游戏的日志",L"ゲームが異常終了しました。ログを確認してください",L"Game exited unexpectedly. Check its logs.",L"게임이 비정상 종료되었습니다. 해당 게임의 로그를 확인하세요."},
  Translation{L"选择要复制到合集的游戏原始数据目录",L"コピーするゲームデータのフォルダーを選択",L"Select the game data folder to copy",L"복사할 게임 데이터 폴더를 선택하세요"},
  Translation{L"选择游戏数据目录",L"ゲームデータのフォルダーを選択",L"Select the game data folder",L"게임 데이터 폴더를 선택하세요"},
  Translation{L"将完整复制并校验游戏数据。\n\n来源：",L"ゲームデータをコピーして検証します。\n\nコピー元：",L"Copy and verify the complete game data.\n\nSource: ",L"게임 데이터 전체를 복사하고 검증합니다.\n\n원본: "},
  Translation{L"\n目标：",L"\nコピー先：",L"\nDestination: ",L"\n대상: "},
  Translation{L"\n\n源文件保持不变。目标须为空或只含放置说明；已有游戏数据不会被覆盖。\n继续吗？",L"\n\n元のファイルは変更しません。コピー先は空、または配置説明のみのフォルダーを選んでください。既存のゲームデータは上書きしません。\n続行しますか？",L"\n\nOriginal files stay unchanged. The destination must be empty or contain only its placement guide; existing game data will not be overwritten.\nContinue?",L"\n\n원본 파일은 변경되지 않습니다. 대상 폴더는 비어 있거나 배치 안내 파일만 있어야 하며, 기존 게임 데이터는 덮어쓰지 않습니다.\n계속할까요?"},
  Translation{L"\n\n导入会保留目标中的放置说明和 X Arrange 曲包。\n继续吗？",L"\n\nコピー先の配置説明と X Arrange の曲データは保持されます。\n続行しますか？",L"\n\nThe import keeps the placement guide and any X Arrange tracks in the destination.\nContinue?",L"\n\n대상 폴더의 배치 안내 파일과 X Arrange 곡 데이터는 그대로 유지됩니다.\n계속할까요?"},
  Translation{L"复制到合集",L"コレクションにコピー",L"Copy to collection",L"컬렉션으로 복사"},
  Translation{L"正在校验源数据…",L"元のデータを検証中…",L"Verifying source data…",L"원본 데이터 검증 중…"},
  Translation{L"导入记忆卡存档…",L"メモリーカードのセーブデータを取り込む…",L"Import memory card save…",L"메모리 카드 세이브 가져오기…"},
  Translation{L"导入到当前玩家的记忆卡？同名存档会先备份。",L"現在のメモリーカードに取り込みますか？同名のデータはバックアップします。",L"Import into the current profile’s memory card? An existing save will be backed up first.",L"현재 프로필의 메모리 카드로 가져올까요? 기존 세이브는 먼저 백업됩니다."},
  Translation{L"已导入记忆卡存档。",L"セーブデータを取り込みました。",L"Memory card save imported.",L"메모리 카드 세이브를 가져왔습니다."},
  Translation{L"旧档备份",L"バックアップ",L"Previous save backup",L"이전 세이브 백업"},
  Translation{L"eandis 手柄输入",L"eandis のコントローラー入力",L"eandis controller input",L"eandis 컨트롤러 입력"},
  Translation{L"自动",L"自動",L"Automatic",L"자동"},
  Translation{L"选择光盘镜像…",L"ディスクイメージを選択…",L"Choose disc image…",L"디스크 이미지 선택…"},
  Translation{L"导入 PS4 PKG…",L"PS4 PKG をインポート…",L"Import PS4 PKG…",L"PS4 PKG 가져오기…"},
  Translation{L"选择游戏本体 PKG，可同时选择更新包",L"ゲーム本体の PKG を選択（更新 PKG も選択可）",L"Select the base game PKG and optionally its update",L"게임 본편 PKG를 선택하세요(업데이트 PKG도 함께 선택 가능)"},
  Translation{L"请选择一个本体包，最多附带一个更新包。",L"本体 PKG と、必要に応じて更新 PKG を 1 つ選んでください。",L"Select one base game PKG and at most one update.",L"본편 PKG 하나와 업데이트 PKG를 최대 하나까지 선택하세요."},
  Translation{L"每个包的密码可留空，默认使用 32 个零。",L"パスコードが空欄の場合は 32 個のゼロを使います。",L"Leave a package passcode blank to use 32 zeros.",L"패키지 암호를 비워 두면 0 32개를 사용합니다."},
  Translation{L"导入到：",L"インポート先：",L"Import to: ",L"가져올 위치: "},
  Translation{L"PKG 密码须为 32 字节。",L"PKG パスコードは 32 バイトで入力してください。",L"A PKG passcode must be 32 bytes.",L"PKG 암호는 32바이트여야 합니다."},
  Translation{L"选择数据目录…",L"データフォルダーを選択…",L"Choose data folder…",L"데이터 폴더 선택…"},
  Translation{L"复制到合集…",L"コレクションにコピー…",L"Copy into collection…",L"컬렉션으로 복사…"},
  Translation{L"正在复制并校验数据… ",L"データをコピー・検証中… ",L"Copying and verifying data… ",L"데이터 복사 및 검증 중… "},
  Translation{L"X Arrange 未启用：缺少 ",L"X Arrange 無効：ファイルがありません — ",L"X Arrange unavailable: missing ",L"X Arrange 사용 불가: 누락된 파일 "},
  Translation{L"X Arrange 未启用：文件不匹配或无法读取 ",L"X Arrange 無効：ファイルが不一致、または読み込めません — ",L"X Arrange unavailable: invalid or unreadable file ",L"X Arrange 사용 불가: 일치하지 않거나 읽을 수 없는 파일 "},
  Translation{L"正在取消复制，请稍候…",L"コピーを中止しています…",L"Cancelling copy, please wait…",L"복사를 취소하는 중입니다. 잠시 기다려 주세요…"},
  Translation{L"正在检测游戏数据…",L"ゲームデータを確認中…",L"Checking game data…",L"게임 데이터 확인 중…"},
  Translation{L" 部作品 · 按需安装游戏数据",L" タイトル · 必要なゲームだけインストール",L" titles · install only the data you need",L"개 타이틀 · 필요한 게임만 설치"}
};
inline const wchar_t* LocalizedText(const Translation& row,Language language) {
  const auto* text=language==Language::Chinese?row.key.data():
                   language==Language::Japanese?row.japanese:
                   language==Language::Korean?row.korean:row.english;
  return text && *text?text:nullptr;
}
inline const Translation* FindTranslation(std::wstring_view key) {
  for(const auto& row:kTranslations)if(row.key==key)return &row;
  return nullptr;
}
inline const wchar_t* Translate(Language language,std::wstring_view key,
                                const wchar_t* englishFallback=L"Translation unavailable") {
  const auto* row=FindTranslation(key);
  if(row)if(const auto* text=LocalizedText(*row,language))return text;
  std::fprintf(stderr,"Missing launcher translation (%s): %.*ls\n",LanguageCode(language),
               static_cast<int>(key.size()),key.empty()?L"":key.data());
  if(row)if(const auto* english=LocalizedText(*row,Language::English))return english;
  return englishFallback;
}
} // namespace cave::launcher
