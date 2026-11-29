#include "common/game_session_linux.h"
#include "run_context.h"
#include "community/http_client.h"
#include <glib.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <array>
#include <chrono>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace cave {
namespace xbox360 {
namespace {
fs::path ReportDirectory(const GamePaths& paths,std::string_view prefix) {
    ValidateOutputs(paths);
    fs::create_directories(paths.logs);
    const auto now=std::chrono::system_clock::now().time_since_epoch();
    const auto timestamp=std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    auto pattern=(paths.logs/(std::string(prefix)+"-"+std::to_string(timestamp)+"-XXXXXX")).string();
    if(!mkdtemp(pattern.data()))throw std::runtime_error("Cannot create game log directory");
    return pattern;
}
void WriteReport(const fs::path& path,std::string_view value) {
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open(path,std::ios::binary);
    out.write(value.data(),static_cast<std::streamsize>(value.size()));
    out.close();
}
}
std::string Sha256File(const fs::path& path) { return cave::Sha256(path); }
std::string Sha256Text(std::string_view text) {
    std::unique_ptr<char,decltype(&g_free)> hash(g_compute_checksum_for_data(G_CHECKSUM_SHA256,
        reinterpret_cast<const guchar*>(text.data()),text.size()),g_free);
    if(!hash)throw std::bad_alloc();
    return hash.get();
}
RunContext PrepareRun(const fs::path& requested_root,const BuildIdentity& build,
                      const fs::path& requested_profile,const fs::path& requested_data) {
    RunContext run;
    run.root=fs::canonical(requested_root);
    run.game=build.game;
    const auto& game=FindGame(build.game);
    const auto snapshot=WithPackageDisplayDefaults(run.root,Ini::ReadText(EnsureConfig(run.root)));
    const auto ini=Ini::Parse(snapshot);
    run.settings=ResolveSettings(ini,build.game);
    run.settings.community_enabled &= game.community_supported;
    if(run.settings.community_enabled) {
        run.settings.nickname=community::NormalizeNickname(run.settings.nickname);
        if(!community::ValidNickname(run.settings.nickname) || !community::ValidEndpoint(run.settings.endpoint))
            throw std::runtime_error("Invalid community nickname or endpoint");
    }
    run.paths=Paths(run.root,build.game,requested_data.empty()?ini.DataDirectory(game):requested_data);
    if(!requested_profile.empty())run.paths.profile=Resolve(run.root,requested_profile);
    ValidateOutputs(run.paths);
    for(const auto forbidden:game.forbidden_files)
        if(fs::exists(DataChild(run.paths.data,forbidden)))
            throw std::runtime_error("Unsupported companion: "+std::string(forbidden));
    for(const auto& file:game.files) {
        const auto path=DataChild(run.paths.data,file.path);
        if(!fs::is_regular_file(path) || fs::file_size(path)!=file.bytes || Sha256File(path)!=file.sha256)
            throw std::runtime_error("Missing or unsupported game data: "+std::string(file.path));
    }
    if(game.title_update) {
        bool found=false;
        for(const auto& patch:game.title_update->patches) {
            const auto path=DataChild(run.paths.data,patch.file.path);
            if(!fs::exists(path))continue;
            found=true;
            if(!fs::is_regular_file(path) || patch.HashForSize(fs::file_size(path))!=Sha256File(path))
                throw std::runtime_error("Unsupported title update file: "+Utf8(path));
        }
        if(found)for(const auto& patch:game.title_update->patches)
            if(!fs::is_regular_file(DataChild(run.paths.data,patch.file.path)))
                throw std::runtime_error("Missing title update file: "+std::string(patch.file.path));
        if(found!=(build.data_variant==game.title_update->id))
            throw std::runtime_error("Title update and runtime edition differ");
    }
    if (const auto dlc=ini.ContentDirectory(game,run.paths.data);!dlc.empty()) {
        const auto source=cave::Resolve(run.root,dlc);
        if (fs::exists(source)) {
            if (!fs::is_directory(source)) throw std::runtime_error("DLC source must be a directory");
            auto protected_paths=run.paths;protected_paths.data=source;cave::ValidateOutputs(protected_paths);
            run.content_source=source;
        }
    }
    run.content=cave::InspectContent(game,run.content_source,cave::CheckLevel::Full);
    run.profile=run.paths.profile;
    fs::create_directories(run.profile);
    run.game_session=std::make_shared<GameSession>(run.root);
    auto fd=std::make_unique<int>(-1);
    *fd=LockLinuxDirectory(run.profile);
    run.profile_lock=std::shared_ptr<int>(fd.release(),[](int* value){close(*value);delete value;});
    run.directory=ReportDirectory(run.paths,"run");
    run.source_build=std::string(build.commit)+(build.dirty=="true"?"+dirty":"");
    nlohmann::json record{{"format",1},{"game",build.game},{"launchContract",1},{"sourceCommit",build.commit},
        {"sourceDirty",build.dirty=="true"},{"root",Utf8(run.root)},{"dataDirectory",Utf8(run.paths.data)},
        {"profile",Utf8(run.profile)},{"pid",getpid()},{"communityEnabled",run.settings.community_enabled}};
    record["contentSource"]=Utf8(run.content_source);
    record["optionalContent"]=nlohmann::json::array();
    for (const auto& package:run.content)
        record["optionalContent"].push_back({{"id",package.id},{"name",package.name},
            {"directory",Utf8(package.directory)},
            {"container",Utf8(package.container)},
            {"state",cave::Name(package.state)},{"filesChecked",package.files_checked},
            {"hashesChecked",package.hashes_checked},{"problems",package.problems}});
    WriteReport(run.directory/"run.json",record.dump(2)+"\n");
    WriteReport(run.directory/"config.ini",snapshot);
    return run;
}
void RecordStartupError(const RunContext& run,std::string_view error) {
    WriteReport(run.directory/"startup-error.txt",error);
}
void RecordEarlyStartupError(const fs::path& root,std::string_view game,std::string_view error) {
    const auto paths=Paths(root,game,root/"game-data"/FromUtf8(game));
    WriteReport(ReportDirectory(paths,"startup-error")/"startup-error.txt",error);
}
}  // namespace xbox360
}  // namespace cave
