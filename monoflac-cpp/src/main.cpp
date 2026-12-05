#include <QApplication>
#include <QIcon>
#include <QUrl>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "ui/main_window.hpp"
#include "ui/theme.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MonoFLAC"));
    app.setOrganizationName(QStringLiteral("MonoFLAC"));
    app.setDesktopFileName(QStringLiteral("monoflac"));
    app.setStyleSheet(QString::fromUtf8(monoflac::kAudaciousMonochromeQss));

    // Set window icon from installed icon theme or local files
    std::string app_dir = QCoreApplication::applicationDirPath().toStdString();
    const char* home_env = std::getenv("HOME");
    std::string home_dir = home_env ? std::string(home_env) : std::string();
    std::error_code ec;
    bool icon_set = false;
    for (const std::string& icon_path : {
             home_dir.empty() ? std::string() : (home_dir + "/.local/share/icons/hicolor/scalable/apps/monoflac.svg"),
             home_dir.empty() ? std::string() : (home_dir + "/.local/share/icons/hicolor/128x128/apps/monoflac.png"),
             std::string("monoflac.svg"),
             app_dir + "/../monoflac.svg",
             app_dir + "/monoflac.svg",
             std::string("monoflac.png"),
             app_dir + "/../monoflac.png"}) {
        if (!icon_path.empty() && std::filesystem::is_regular_file(icon_path, ec)) {
            app.setWindowIcon(QIcon(QString::fromStdString(icon_path)));
            icon_set = true;
            break;
        }
    }
    if (!icon_set) {
        app.setWindowIcon(QIcon::fromTheme(QStringLiteral("monoflac")));
    }

    monoflac::MainWindow win;

    if (argc > 1) {
        std::vector<std::string> paths;
        for (int i = 1; i < argc; ++i) {
            QString arg = QString::fromLocal8Bit(argv[i]);
            std::string resolved;
            if (arg.startsWith(QStringLiteral("file://"))) {
                QUrl u(arg);
                if (u.isLocalFile()) resolved = u.toLocalFile().toStdString();
            } else {
                resolved = arg.toStdString();
            }
            if (!resolved.empty() && std::filesystem::exists(resolved, ec)) {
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
