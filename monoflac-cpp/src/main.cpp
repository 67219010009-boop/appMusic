#include <QApplication>
#include <QIcon>
#include <filesystem>
#include <string>
#include <vector>

#include "ui/main_window.hpp"
#include "ui/theme.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MonoFLAC"));
    app.setOrganizationName(QStringLiteral("MonoFLAC"));
    app.setStyleSheet(QString::fromUtf8(monoflac::kAudaciousMonochromeQss));

    // Set window icon if present nearby or relative to executable
    std::string app_dir = QCoreApplication::applicationDirPath().toStdString();
    std::error_code ec;
    for (const std::string& icon_path : {
             std::string("monoflac.svg"),
             app_dir + "/../monoflac.svg",
             app_dir + "/monoflac.svg",
             std::string("monoflac.png"),
             app_dir + "/../monoflac.png"}) {
        if (std::filesystem::is_regular_file(icon_path, ec)) {
            app.setWindowIcon(QIcon(QString::fromStdString(icon_path)));
            break;
        }
    }

    monoflac::MainWindow win;

    if (argc > 1) {
        std::vector<std::string> paths;
        for (int i = 1; i < argc; ++i) {
            if (std::filesystem::exists(argv[i], ec)) {
                paths.emplace_back(argv[i]);
            }
        }
        if (!paths.empty()) {
            win.addPathsAndOptionallyPlay(paths, true);
        }
    }

    win.show();
    return app.exec();
}
