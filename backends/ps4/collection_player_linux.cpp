#include "collection_config.h"
#include "daioujou_death_label.h"
#include "common/death_label_gadgets.h"
#include "common/game_session_linux.h"
#include "common/launch.h"
#include "loader/guest_process_linux.h"
#include "loader/preparation_policy.h"
#include "native_async_log.h"
#include "native_community_rounds.h"
#include "native_content.h"
#include "native_host_timing.h"
#include "native_np.h"
#include "native_resident_gpu.h"
#include "native_user.h"
#include "native_storage.h"
#include "native_time.h"
#include "video/sdl_window.h"
#include <array>
#include <cstdio>
#include <map>
#include <unistd.h>

namespace {
using namespace cave;
using namespace cave::ps4;

struct Request {
    std::string game;
    GamePaths paths;
};

Request ParseRequest(int argc, char **argv) {
    constexpr std::array<std::string_view, 5> keys{"--collection_root", "--game_id", "--launch_contract",
                                                   "--game_data_root", "--user_data_root"};
    std::map<std::string_view, std::string_view> args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto pos = arg.find('=');
        if (pos == arg.npos || pos + 1 == arg.size() ||
            std::ranges::find(keys, arg.substr(0, pos)) == keys.end() ||
            !args.emplace(arg.substr(0, pos), arg.substr(pos + 1)).second)
            throw std::runtime_error("Invalid or repeated collection argument");
    }
    if (args.size() != keys.size() || args.at("--launch_contract") != "1")
        throw std::runtime_error("The PS4 runtime requires launch contract 1 from evac-pc-label");
    const auto game = args.at("--game_id");
    if (FindGame(game).backend != "ps4")
        throw std::runtime_error("Expected a PS4 game");
    const fs::path root(args.at("--collection_root")), data(args.at("--game_data_root")),
        profile(args.at("--user_data_root"));
    if (!root.is_absolute() || !data.is_absolute() || !profile.is_absolute())
        throw std::runtime_error("Collection paths must be absolute");
    auto paths = Paths(fs::canonical(root), game, data, Utf8(profile.filename()));
    ValidateOutputs(paths);
    if (paths.profile != Resolve(paths.root, profile))
        throw std::runtime_error("Incorrect profile for selected game");
    return {std::string(game), std::move(paths)};
}

void ConfigureCommunity(kt::community::Config config, const PreparedGame &game, const fs::path &profile) {
    config.enabled = CommunityEnabledForData(
        config.enabled, game.cache.receipt.at("recipe").value("communityOffline", false));
    if (!kt::community::SupportsContentTitle(config.game, NativeContentTitleId()))
        throw std::runtime_error("Community game does not match selected PS4 content");
    if (!config.enabled)
        return;
    if (!kt::community::ParseEndpoint(config.endpoint, config.game).secure)
        throw std::runtime_error("Community server requires HTTPS");
    const bool rounds = config.game == "ketsui";
    auto client = std::make_shared<kt::community::Client>(config, profile, rounds);
    if ((rounds && !ConfigureNativeCommunityRounds(client)) || !ConfigureNativeCommunity(client))
        throw std::runtime_error("Could not configure community provider");
}

void OpenLog(const fs::path &directory) {
    fs::create_directories(directory);
    const auto file =
        directory / ("ps4-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) +
                     "-" + std::to_string(getpid()) + ".log");
    std::fprintf(stderr, "PS4 log: %s\n", file.c_str());
    if (!std::freopen(file.c_str(), "w", stdout) || dup2(fileno(stdout), STDERR_FILENO) < 0)
        throw std::runtime_error("Could not open PS4 game log");
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--user-self-test")
            return UserSelfTest() ? 0 : 1;
        if (argc == 2 && std::string_view(argv[1]) == "--time-self-test")
            return TimeSelfTest() ? 0 : 1;
        const auto [game, paths] = ParseRequest(argc, argv);
        GameSession session(paths.root);
        fs::create_directories(paths.profile);
        const int profile_lock = LockLinuxDirectory(paths.profile);
        OpenLog(paths.logs);
        const auto ini =
            Ini::Parse(WithPackageDisplayDefaults(paths.root, Ini::ReadText(EnsureConfig(paths.root))));
        const auto config = ResolveCollectionConfiguration(ini, game);
        ApplyCollectionConfiguration(config);
        DaioujouDeathLabel death_label;
        const bool death_label_ready = game == "daioujou" &&
            death_label.Prepare(paths.root, ini, Utf8(paths.profile.filename()));
        const auto prepared = PreparePs4Game(paths.root, paths.data, game,
            {.death_label = death_label_ready, .garegga_english_translation = config.garegga_english_translation});
        if (death_label_ready)
            death_label.SetGadgetSprites(prepared.cache.directory / cave::death_label::GadgetCachePath);
        const auto &recipe = prepared.cache.receipt.at("recipe");
        std::printf("PS4 %s: %s (%s)\n", game.c_str(), recipe.at("dataVariant").get<std::string>().c_str(),
                    prepared.cache.reused ? "reused verified cache" : "prepared game data");
        ConfigureNativeContent(paths.data, {}, {}, paths.profile, prepared.read_fixes,
                               recipe.at("mergedApp").get<bool>(), prepared.arrange_archive);
        ConfigureNativeStorage(paths.profile, NativeContentTitleId());
        ConfigureCommunity(config.community, prepared, paths.profile);
        InstallGuestFaultDiagnostics();
        if (!StartNativeAsyncLog() || !ConfigureNativeAllocationTiming(false))
            throw std::runtime_error("Could not start native diagnostics");
        NativeVideoSession video;
        NativeResidentGpu gpu(paths.root / "runtime/ps4/libKetsuiGpuRuntime.so", false,
                              paths.cache / "pipelines");
        const int result = video.Run([&] { return RunGuestProcess(prepared); }, &ini, game);
        StopNativeAsyncLog();
        close(profile_lock);
        return result;
    } catch (const std::exception &e) {
        StopNativeAsyncLog();
        std::fprintf(stderr, "PS4 launch failed: %s\n", e.what());
        return 1;
    }
}
