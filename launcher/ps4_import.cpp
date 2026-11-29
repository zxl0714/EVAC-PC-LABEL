#include "launcher/ps4_import.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <stdexcept>

namespace cave::launcher {
CopyResult ImportPs4Game(const fs::path& root, const Game& game,
                         const std::vector<Ps4PkgInput>& inputs, const CopyProgress& progress,
                         const std::atomic_bool& cancelled) {
    if (game.backend != "ps4" || inputs.empty() || inputs.size() > 2)
        throw std::invalid_argument("Select a game PKG and optionally its update");
    const auto helper = fs::absolute(root) / "runtime/ps4-pkg";
    const auto framework = helper / "lib/mono/4.5";
    const auto program = helper / "bin/mono-sgen";
    const auto reader = framework / "ImportPkg.exe";
    if (!fs::is_regular_file(program) || !fs::is_regular_file(reader))
        throw std::runtime_error("The PS4 PKG import tool is missing from this installation");

    QStringList packages;
    QByteArray passcodes;
    for (const auto& input : inputs) {
        if (!fs::is_regular_file(input.file)) throw std::runtime_error("PKG file not found");
        const auto path = QString::fromStdString(fs::canonical(input.file).string());
        if (packages.contains(path)) throw std::invalid_argument("Select each PKG only once");
        packages.append(path);
        passcodes.append(QByteArray::fromStdString(input.passcode.empty() ? std::string(32, '0') : input.passcode));
        passcodes.append('\n');
    }
    return ExtractDataToCollection(root, game, inputs.front().file, [&](const fs::path& directory) {
        QProcess process;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("MONO_PATH", QString::fromStdString(framework.string()));
        env.insert("MONO_CFG_DIR", QString::fromStdString((helper / "etc").string()));
        process.setProcessEnvironment(env);
        QStringList args{QString::fromStdString(reader.string()), QString::fromStdString(directory.string())};
        args.append(packages);
        process.start(QString::fromStdString(program.string()), args);
        if (!process.waitForStarted()) throw std::runtime_error(process.errorString().toStdString());
        process.write(passcodes);
        process.closeWriteChannel();
        while (process.state() != QProcess::NotRunning) {
            if (cancelled.load()) {
                process.kill();
                process.waitForFinished(-1);
                throw std::runtime_error("Game-data copy cancelled");
            }
            process.waitForFinished(100);
            while (process.canReadLine()) {
                bool ok = false;
                int value = process.readLine().trimmed().toInt(&ok);
                if (ok && value >= 0 && value <= 100 && progress) progress(value, 100);
            }
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            const auto detail = process.readAllStandardError().trimmed();
            throw std::runtime_error(detail.isEmpty() ? "PS4 PKG extraction failed" : detail.toStdString());
        }
    }, [&] { return cancelled.load(); });
}
}
