#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QSize>
#include <QUrl>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "core/fs_utf8.hpp"
#include "ui/main_window.hpp"
#include "ui/theme.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MonoFLAC"));
    app.setOrganizationName(QStringLiteral("MonoFLAC"));
    app.setDesktopFileName(QStringLiteral("monoflac"));

    QFont default_font(QStringLiteral("Inter"));
    default_font.setPixelSize(12);
    app.setFont(default_font);

    monoflac::theme::applySleekDarkPalette(app);
    app.setStyleSheet(QString::fromUtf8(monoflac::kSleekDarkQss));

    // Set window icon from repo/local assets first, then installed icon theme
    std::string app_dir = QCoreApplication::applicationDirPath().toStdString();
    const char* home_env = std::getenv("HOME");
    std::string home_dir = home_env ? std::string(home_env) : std::string();
    std::error_code ec;
    bool icon_set = false;
    for (const std::string& icon_path : {
             app_dir + "/../monoflac.svg",
             app_dir + "/monoflac.svg",
             std::string("monoflac.svg"),
             app_dir + "/../monoflac.png",
             app_dir + "/monoflac.png",
             std::string("monoflac.png"),
             home_dir.empty() ? std::string() : (home_dir + "/.local/share/icons/hicolor/scalable/apps/monoflac.svg"),
             home_dir.empty() ? std::string() : (home_dir + "/.local/share/icons/hicolor/128x128/apps/monoflac.png")}) {
        if (!icon_path.empty() && std::filesystem::is_regular_file(monoflac::utf8Path(icon_path), ec)) {
            QIcon candidate(QString::fromStdString(icon_path));
            if (!candidate.pixmap(QSize(64, 64)).isNull()) {
                app.setWindowIcon(candidate);
                icon_set = true;
                break;
            }
        }
    }
    if (!icon_set) {
        app.setWindowIcon(QIcon::fromTheme(QStringLiteral("monoflac")));
    }

    monoflac::MainWindow win;

    const QStringList cli_args = QCoreApplication::arguments();
    if (cli_args.size() > 1) {
        std::vector<std::string> paths;
        for (int i = 1; i < cli_args.size(); ++i) {
            const QString& arg = cli_args[i];
            std::string resolved;
            if (arg.startsWith(QStringLiteral("file://"))) {
                QUrl u(arg);
                if (u.isLocalFile()) resolved = u.toLocalFile().toStdString();
            } else {
                resolved = arg.toStdString();
            }
            if (!resolved.empty() && std::filesystem::exists(monoflac::utf8Path(resolved), ec)) {
                paths.emplace_back(std::move(resolved));
            }
        }
        if (!paths.empty()) {
            win.addPathsAndOptionallyPlay(paths, true);
        }
    }

    win.show();
    return app.exec();
}
