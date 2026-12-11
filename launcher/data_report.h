#pragma once
#include "launcher/arcade_recomp.h"
#include <algorithm>

namespace cave::launcher::reports {
// A failed data scan can leave a title with no launch session to attach.
inline std::string DataReport(const fs::path& root,std::string_view id) {
    const auto& game=FindLauncherGame(id);
    const auto path=Ini::Load(ConfigPath(root)).DataDirectory(game);
    const auto* arcade=FindArcadeRecomp(id);
    const auto scan=arcade?InspectArcadeRecomp(*arcade,root,path):Inspect(game,root,path,CheckLevel::Quick);
    std::string text="Launcher data check\ngame="+std::string(id)+"\nstate="+scan.state+
        "\ndata="+Utf8(scan.data_dir)+"\nreason="+scan.reason+"\n";
    for(const auto& problem:scan.problems)text+="problem="+problem+"\n";
    for(const auto& candidate:scan.candidate_roots)text+="candidate="+candidate+"\n";
    for(const auto& missing:scan.missing_runtime)text+="missing_runtime="+missing+"\n";
    return text;
}
}
