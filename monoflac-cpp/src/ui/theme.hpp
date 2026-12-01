#pragma once

namespace monoflac {

inline constexpr const char* kAudaciousMonochromeQss = R"QSS(
* {
    font-family: "Inter", "Segoe UI", "Noto Sans", sans-serif;
    font-size: 12px;
    color: #e8ecf2;
}

QMainWindow, QWidget {
    background-color: #090a0e;
}

/* Elevated Top Transport Deck */
QWidget#topBar {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #1d212b, stop:0.5 #151820, stop:1 #101218);
    border-top: 1px solid #2e3444;
    border-bottom: 1px solid #050608;
}

/* Recessed Playlist Tab Shelf */
QWidget#tabBarRow {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #12151c, stop:1 #0c0e13);
    border-top: 1px solid #222733;
    border-bottom: 1px solid #232836;
}

/* Elevated Bottom Status Deck */
QWidget#statusBarRow {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #181c24, stop:1 #0f1117);
    border-top: 1px solid #2a303e;
}

/* Studio EQ Rack Drawer */
QWidget#eqPanel {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #141720, stop:1 #0c0e14);
    border-top: 1px solid #2f3647;
    border-bottom: 1px solid #06070a;
}

/* Sculpted Tactile Buttons */
QPushButton {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #262b38, stop:1 #191c25);
    color: #e4e9f2;
    border: 1px solid #2e3445;
    border-top: 1px solid #3f475d;
    border-radius: 3px;
    padding: 3px 9px;
    font-weight: 500;
}

QPushButton:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #32394a, stop:1 #222734);
    border-color: #4c5670;
    border-top-color: #637091;
    color: #ffffff;
}

QPushButton:pressed {
    background: #101218;
    border: 1px solid #222734;
    border-top: 1px solid #141720;
    color: #cfd6e3;
}

/* Hero Play / Pause Button */
QPushButton#playPauseBtn {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #363e52, stop:1 #232836);
    border: 1px solid #4d5873;
    border-top: 1px solid #6b799e;
    color: #ffffff;
    font-weight: bold;
    min-width: 36px;
}

QPushButton#playPauseBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #434d66, stop:1 #2c3345);
    border-color: #6c7ba1;
}

QPushButton#playPauseBtn:pressed {
    background: #171b24;
    border-color: #363e52;
}

/* Active Toggle Pills (EQ, LRC, Shuf, Rpt) */
QPushButton[active="true"] {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #ffffff, stop:1 #d8dfe9);
    color: #090b0f;
    border: 1px solid #ffffff;
    font-weight: bold;
}

QPushButton[active="true"]:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #ffffff, stop:1 #e8edf5);
    color: #000000;
}

/* DAC Output Pill */
QPushButton#dacBtn {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #202430, stop:1 #151821);
    color: #cdd5e3;
    border: 1px solid #303749;
    border-top: 1px solid #414a61;
    border-radius: 3px;
    font-family: monospace;
    font-size: 11px;
    padding: 2px 9px;
}

QPushButton#dacBtn:hover {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #2b3140, stop:1 #1d212d);
    color: #ffffff;
}

/* Dimensional Playlist Tabs */
QTabBar::tab {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #181c24, stop:1 #11131a);
    color: #8892a6;
    border: 1px solid #242937;
    border-bottom: none;
    border-top-left-radius: 4px;
    border-top-right-radius: 4px;
    padding: 5px 13px;
    margin-right: 3px;
}

QTabBar::tab:selected {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #212633, stop:1 #0b0d12);
    color: #ffffff;
    border: 1px solid #373f54;
    border-top: 2px solid #ffffff;
    border-bottom: none;
    font-weight: bold;
}

QTabBar::tab:hover:!selected {
    background: #1f2430;
    color: #d4dce8;
}

/* Recessed Playlist Well with Subtle Depth */
QTableWidget {
    background-color: #0a0b0f;
    alternate-background-color: #0e1016;
    color: #dce2ec;
    border: none;
    gridline-color: #161922;
    selection-background-color: #242b3b;
    selection-color: #ffffff;
    outline: none;
}

QTableWidget::item {
    padding: 4px 8px;
    border-bottom: 1px solid #11131a;
}

QTableWidget::item:hover {
    background-color: #171b24;
}

QTableWidget::item:selected {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #283042, stop:1 #1e2433);
    color: #ffffff;
}

QHeaderView::section {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #171b24, stop:1 #101219);
    color: #8b95aa;
    border: none;
    border-bottom: 1px solid #272d3d;
    border-right: 1px solid #1a1e28;
    padding: 5px 8px;
    font-size: 11px;
    font-weight: bold;
}

/* Synced Lyrics Pane */
QListWidget#lyricsList {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #0c0e14, stop:1 #08090d);
    border: none;
    border-left: 1px solid #232836;
    padding: 10px;
    outline: none;
}

QListWidget#lyricsList::item {
    padding: 6px 10px;
    border-radius: 3px;
    color: #6b7488;
}

QListWidget#lyricsList::item:hover {
    background-color: #161a24;
    color: #d0d7e3;
}

/* Precision Recessed Sliders */
QSlider::groove:horizontal {
    background: #08090c;
    border: 1px solid #272d3c;
    height: 6px;
    border-radius: 3px;
}

QSlider::sub-page:horizontal {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #ffffff, stop:1 #b8c4d8);
    border: 1px solid #d0d8e6;
    height: 6px;
    border-radius: 3px;
}

QSlider::handle:horizontal {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #ffffff, stop:1 #cfd7e6);
    border: 1px solid #49546e;
    width: 12px;
    height: 12px;
    margin: -4px 0;
    border-radius: 6px;
}

QSlider::handle:horizontal:hover {
    background: #ffffff;
    border: 1px solid #ffffff;
}

QSlider::groove:vertical {
    background: #08090c;
    border: 1px solid #272d3c;
    width: 6px;
    border-radius: 3px;
}

QSlider::add-page:vertical {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
        stop:0 #ffffff, stop:1 #b8c4d8);
    width: 6px;
    border-radius: 3px;
}

QSlider::handle:vertical {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #ffffff, stop:1 #cfd7e6);
    border: 1px solid #49546e;
    width: 14px;
    height: 9px;
    margin: 0 -5px;
    border-radius: 3px;
}

QSlider::handle:vertical:hover {
    background: #ffffff;
    border: 1px solid #ffffff;
}

QComboBox {
    background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
        stop:0 #232834, stop:1 #161922);
    color: #e8ecf2;
    border: 1px solid #32394b;
    border-top: 1px solid #434c64;
    border-radius: 3px;
    padding: 2px 9px;
}

QComboBox QAbstractItemView {
    background-color: #141720;
    color: #e8ecf2;
    border: 1px solid #343c4f;
    selection-background-color: #283042;
}

QMenu {
    background-color: #13161f;
    border: 1px solid #323a4d;
    padding: 4px;
}

QMenu::item {
    padding: 5px 14px;
    border-radius: 2px;
}

QMenu::item:selected {
    background-color: #293145;
    color: #ffffff;
}

QMenu::item:disabled {
    color: #5b6478;
}

QLabel#timeLabel, QLabel#metaLabel {
    font-family: monospace;
    font-size: 11px;
    color: #9ba5ba;
}

QLabel#trackLabel {
    font-size: 12px;
    font-weight: bold;
    color: #ffffff;
}

QLabel#eqLabel {
    font-family: monospace;
    font-size: 10px;
    color: #8f99ad;
}

QLabel#eqDbLabel {
    font-family: monospace;
    font-size: 10px;
    color: #d6dde8;
}

QFrame#vSep {
    background-color: #262c3b;
    max-width: 1px;
    margin: 2px 3px;
}

QSplitter::handle {
    background-color: #232836;
    width: 2px;
}

QScrollBar:vertical {
    background: #0a0b0f;
    width: 8px;
}

QScrollBar::handle:vertical {
    background: #2c3344;
    min-height: 22px;
    border-radius: 3px;
}

QScrollBar::handle:vertical:hover {
    background: #49546e;
}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}
)QSS";

}  // namespace monoflac
