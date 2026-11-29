#include "common/config_update.h"
#include "common/paths.h"
#include "common/title_update.h"
#include <algorithm>
#include "common/settings.h"
#include "arcade_recomp.h"
#include <gtk/gtk.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace cave;

fs::path Runtime(const fs::path& root, const Game& game) {
    auto path = root / FromUtf8(game.executable);
    return path.replace_extension();
}

fs::path LaunchRuntime(const fs::path& root,const Game& game) {
    if(!game.title_update)return Runtime(root,game);
    const auto settings=Ini::Load(EnsureConfig(root));
    const auto paths=Paths(root,game.id,settings.DataDirectory(game));
    ValidateOutputs(paths);
    InstallTitleUpdate(game,paths.data);
    if(std::ranges::any_of(game.title_update->patches,[&](const auto& patch) {
        return fs::exists(DataChild(paths.data,patch.file.path));
    })) {
        auto updated=root/FromUtf8(game.title_update->executable);
        return updated.replace_extension();
    }
    return Runtime(root,game);
}

struct Command {
    fs::path directory;
    std::vector<std::string> arguments;
    std::vector<char*> Argv() {
        std::vector<char*> argv;
        for (auto& argument : arguments) argv.push_back(argument.data());
        argv.push_back(nullptr);
        return argv;
    }
};
Command LaunchCommand(const fs::path& root,const Game& game) {
    if (const auto* arcade=launcher::FindArcadeRecomp(game.id)) {
        const auto config=Ini::Load(EnsureConfig(root));
        const auto launch=launcher::PrepareArcadeRecomp(*arcade,root,config,"default");
        launcher::SetArcadeFullscreen(launch,ResolveSharedSettings(config).fullscreen);
        Command command{launch.executable.parent_path(),{launch.executable.string()}};
        command.arguments.insert(command.arguments.end(),launch.arguments.begin(),launch.arguments.end());
        return command;
    }
    Command command{root,{LaunchRuntime(root,game).string()}};
    if (game.backend=="ps2" || game.backend=="ps4") {
        const auto ini=Ini::Load(EnsureConfig(root));
        const auto paths=Paths(root,game.id,ini.DataDirectory(game));
        ValidateOutputs(paths);
        command.arguments.insert(command.arguments.end(),{"--collection_root="+root.string(),
            "--game_id="+std::string(game.id),"--launch_contract=1",
            "--game_data_root="+paths.data.string(),"--user_data_root="+paths.profile.string()});
    }
    return command;
}

struct Library {
    fs::path root;
    std::vector<const Game*> games;
    GtkWidget* window{};
    GtkWidget* list{};
    GtkWidget* status{};
    GtkWidget* cover{};

    const Game& Selected() const {
        return *games.at(gtk_combo_box_get_active(GTK_COMBO_BOX(list)));
    }
    void Refresh() const {
        const auto& game = Selected();
        const auto config = Ini::Load(EnsureConfig(root));
        auto data = Resolve(root, config.DataDirectory(game));
        gtk_label_set_text(GTK_LABEL(status), data.c_str());
        auto image = root / "share/covers" / (std::string(game.id) + ".jpg");
        if (!fs::is_regular_file(image)) image.replace_extension(".png");
        auto* pixels = gdk_pixbuf_new_from_file_at_scale(image.c_str(), 230, 320, TRUE, nullptr);
        gtk_image_set_from_pixbuf(GTK_IMAGE(cover), pixels);
        if (pixels) g_object_unref(pixels);
    }
    void Error(const char* text) const {
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", text);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
    }
    void ChooseDirectory() const {
        auto* dialog = gtk_file_chooser_dialog_new("Select game data", GTK_WINDOW(window),
            GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "_Cancel", GTK_RESPONSE_CANCEL,
            "_Select", GTK_RESPONSE_ACCEPT, nullptr);
        if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
            auto* selected = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
            if (selected) {
                const std::string path(selected);
                g_free(selected);
                try {
                    const auto before = Ini::ReadText(EnsureConfig(root));
                    const IniEdit edit{"game." + std::string(Selected().id), "data_dir", path};
                    UpdateConfig(root, before, {&edit, 1});
                    Refresh();
                } catch (const std::exception& ex) { Error(ex.what()); }
            }
        }
        gtk_widget_destroy(dialog);
    }
    void Launch() {
        auto command = LaunchCommand(root, Selected());
        auto argv = command.Argv();
        GError* error{};
        GPid child{};
        if (!g_spawn_async(command.directory.c_str(), argv.data(), nullptr, G_SPAWN_DO_NOT_REAP_CHILD,
                           nullptr, nullptr, &child, &error)) {
            Error(error->message);
            g_error_free(error);
            return;
        }
        gtk_widget_hide(window);
        g_child_watch_add(child, [](GPid pid, gint status, gpointer context) {
            g_spawn_close_pid(pid);
            auto& library = *static_cast<Library*>(context);
            gtk_window_present(GTK_WINDOW(library.window));
            if (!g_spawn_check_wait_status(status, nullptr))
                library.Error("The game closed with an error. Check the game data folder and the latest game log.");
        }, this);
    }
    void Show() {
        window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(window), "EVAC PC LABEL v" EVAC_PACKAGE_VERSION);
        gtk_window_set_icon_from_file(GTK_WINDOW(window), (root / "share/evac-icon.png").c_str(), nullptr);
        gtk_container_set_border_width(GTK_CONTAINER(window), 22);
        auto* column = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
        gtk_container_add(GTK_CONTAINER(window), column);
        list = gtk_combo_box_text_new();
        for (const auto* game : games)
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(list), std::string(game->name).c_str());
        gtk_combo_box_set_active(GTK_COMBO_BOX(list), 0);
        gtk_box_pack_start(GTK_BOX(column), list, FALSE, FALSE, 0);
        cover = gtk_image_new();
        gtk_box_pack_start(GTK_BOX(column), cover, TRUE, TRUE, 0);
        status = gtk_label_new(nullptr);
        gtk_label_set_max_width_chars(GTK_LABEL(status), 48);
        gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_MIDDLE);
        gtk_box_pack_start(GTK_BOX(column), status, FALSE, FALSE, 0);
        auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_pack_start(GTK_BOX(column), row, FALSE, FALSE, 0);
        auto* data = gtk_button_new_with_label("Game data…");
        auto* launch = gtk_button_new_with_label("Launch game");
        gtk_style_context_add_class(gtk_widget_get_style_context(launch), GTK_STYLE_CLASS_SUGGESTED_ACTION);
        gtk_box_pack_start(GTK_BOX(row), data, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), launch, TRUE, TRUE, 0);
        g_signal_connect(data, "clicked", G_CALLBACK(+[](GtkButton*, Library* self) { self->ChooseDirectory(); }), this);
        g_signal_connect(launch, "clicked", G_CALLBACK(+[](GtkButton*, Library* self) { try {self->Launch();} catch(const std::exception& error) {self->Error(error.what());} }), this);
        g_signal_connect(list, "changed", G_CALLBACK(+[](GtkComboBox*, Library* self) {
            try { self->Refresh(); } catch (const std::exception& ex) { self->Error(ex.what()); }
        }), this);
        g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);
        Refresh();
        gtk_widget_show_all(window);
        gtk_main();
    }
};
}  // namespace

int main(int argc, char** argv) {
    try {
        Library library{std::filesystem::canonical("/proc/self/exe").parent_path()};
        if (argc == 3 && std::string_view(argv[1]) == "--game") {
            auto command = LaunchCommand(library.root,cave::launcher::FindLauncherGame(argv[2]));
            auto arguments = command.Argv();
            std::filesystem::current_path(command.directory);
            execv(arguments.front(),arguments.data());
            throw std::runtime_error(command.arguments.front() + ": " + std::strerror(errno));
        }
        if (argc != 1) throw std::runtime_error("Usage: evac-pc-label [--game GAME_ID]");
        for (const auto& game : cave::launcher::LauncherCatalogue())
            if ((game.integrated || game.backend=="arcade") && access(Runtime(library.root, game).c_str(), X_OK) == 0)
                library.games.push_back(&game);
        if (library.games.empty()) throw std::runtime_error("No native game runtimes found in this installation");
        gtk_init(&argc, &argv);
        library.Show();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        return 1;
    }
}
