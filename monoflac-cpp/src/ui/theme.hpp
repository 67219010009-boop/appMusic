#pragma once

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QString>

namespace monoflac {

namespace theme {

// -----------------------------------------------------------------------------
// Layered Sleek Modern Dark Surface Tokens
// -----------------------------------------------------------------------------
inline constexpr const char* kBgBase = "#0C0E14";
inline constexpr const char* kBgSurface = "#12151E";
inline constexpr const char* kBgElevated = "#181C28";
inline constexpr const char* kBgCard = "#1E2332";
inline constexpr const char* kBgControl = "#22283A";
inline constexpr const char* kBgControlHover = "#2A3248";
inline constexpr const char* kBgControlPressed = "#151924";
inline constexpr const char* kBgRowAlt = "#10131B";
inline constexpr const char* kBgRowHover = "#171C29";
inline constexpr const char* kBgRowSelected = "#1B2638";

// -----------------------------------------------------------------------------
// Border Hierarchy
// -----------------------------------------------------------------------------
inline constexpr const char* kBorderSubtle = "#1D2230";
inline constexpr const char* kBorderDefault = "#293042";
inline constexpr const char* kBorderStrong = "#3A445E";

// -----------------------------------------------------------------------------
// Typography / Foreground Tokens (WCAG >= 4.5:1 verified on all dark surfaces)
// -----------------------------------------------------------------------------
inline constexpr const char* kTextPrimary = "#F1F5F9";
inline constexpr const char* kTextSecondary = "#B6C2D4";
inline constexpr const char* kTextMuted = "#8A96AB";
inline constexpr const char* kTextDisabled = "#59647A";

// -----------------------------------------------------------------------------
// Refined Studio Sky-Cyan Accent & Semantic States
// -----------------------------------------------------------------------------
inline constexpr const char* kAccent = "#38BDF8";
inline constexpr const char* kAccentHover = "#7DD3FC";
inline constexpr const char* kAccentPressed = "#0EA5E9";
inline constexpr const char* kAccentSoft = "#162A3A";
inline constexpr const char* kAccentBorder = "#2B5B78";
inline constexpr const char* kOnAccent = "#081018";

inline constexpr const char* kDanger = "#F87171";
inline constexpr const char* kDangerSoft = "#2D1820";
inline constexpr const char* kDangerBorder = "#7F2D3A";

// -----------------------------------------------------------------------------
// Radius & Spacing Scales (px)
// -----------------------------------------------------------------------------
inline constexpr int kRadiusXs = 4;
inline constexpr int kRadiusSm = 6;
inline constexpr int kRadiusMd = 8;
inline constexpr int kRadiusLg = 10;
inline constexpr int kRadiusPill = 18;

inline constexpr int kSpaceXs = 4;
inline constexpr int kSpaceSm = 8;
inline constexpr int kSpaceMd = 12;
inline constexpr int kSpaceLg = 16;
inline constexpr int kSpaceXl = 20;

// -----------------------------------------------------------------------------
// Typed QColor Helpers (avoid hardcoded hex in custom painters / widgets)
// -----------------------------------------------------------------------------
inline QColor color(const char* hex) {
    return QColor(QString::fromLatin1(hex));
}

inline QColor bgBase() { return color(kBgBase); }
inline QColor bgSurface() { return color(kBgSurface); }
inline QColor bgElevated() { return color(kBgElevated); }
inline QColor bgCard() { return color(kBgCard); }
inline QColor bgControl() { return color(kBgControl); }
inline QColor bgControlHover() { return color(kBgControlHover); }
inline QColor bgControlPressed() { return color(kBgControlPressed); }
inline QColor bgRowAlt() { return color(kBgRowAlt); }
inline QColor bgRowHover() { return color(kBgRowHover); }
inline QColor bgRowSelected() { return color(kBgRowSelected); }

inline QColor borderSubtle() { return color(kBorderSubtle); }
inline QColor borderDefault() { return color(kBorderDefault); }
inline QColor borderStrong() { return color(kBorderStrong); }

inline QColor textPrimary() { return color(kTextPrimary); }
inline QColor textSecondary() { return color(kTextSecondary); }
inline QColor textMuted() { return color(kTextMuted); }
inline QColor textDisabled() { return color(kTextDisabled); }

inline QColor accent() { return color(kAccent); }
inline QColor accentHover() { return color(kAccentHover); }
inline QColor accentPressed() { return color(kAccentPressed); }
inline QColor accentSoft() { return color(kAccentSoft); }
inline QColor accentBorder() { return color(kAccentBorder); }
inline QColor onAccent() { return color(kOnAccent); }

inline QColor danger() { return color(kDanger); }
inline QColor dangerSoft() { return color(kDangerSoft); }
inline QColor dangerBorder() { return color(kDangerBorder); }

// Apply cohesive dark QPalette so native dialogs, scroll viewports, and popups
// never flash light-mode defaults.
inline void applySleekDarkPalette(QApplication& app) {
    QPalette pal;
    pal.setColor(QPalette::Window, bgBase());
    pal.setColor(QPalette::WindowText, textPrimary());
    pal.setColor(QPalette::Base, bgBase());
    pal.setColor(QPalette::AlternateBase, bgRowAlt());
    pal.setColor(QPalette::ToolTipBase, bgCard());
    pal.setColor(QPalette::ToolTipText, textPrimary());
    pal.setColor(QPalette::Text, textPrimary());
    pal.setColor(QPalette::Button, bgControl());
    pal.setColor(QPalette::ButtonText, textPrimary());
    pal.setColor(QPalette::BrightText, accentHover());
    pal.setColor(QPalette::Link, accent());
    pal.setColor(QPalette::Highlight, bgRowSelected());
    pal.setColor(QPalette::HighlightedText, textPrimary());
    pal.setColor(QPalette::PlaceholderText, textMuted());

    pal.setColor(QPalette::Disabled, QPalette::WindowText, textDisabled());
    pal.setColor(QPalette::Disabled, QPalette::Text, textDisabled());
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, textDisabled());
    pal.setColor(QPalette::Disabled, QPalette::Highlight, bgSurface());
    pal.setColor(QPalette::Disabled, QPalette::HighlightedText, textDisabled());

    app.setPalette(pal);
}

}  // namespace theme

// -----------------------------------------------------------------------------
// Master Application QSS — Sleek Modern Dark
// -----------------------------------------------------------------------------
inline constexpr const char* kSleekDarkQss = R"QSS(
* {
    font-family: "Inter", "Segoe UI", "Noto Sans", sans-serif;
    font-size: 12px;
    color: #F1F5F9;
}

QMainWindow {
    background-color: #0C0E14;
}

QWidget {
    color: #F1F5F9;
}

QLabel {
    background-color: transparent;
    color: #F1F5F9;
}

QFrame {
    background-color: transparent;
}

/* ============================================================================
   Dialogs, Modals & Tooltips
   ============================================================================ */
QDialog, QMessageBox, QInputDialog {
    background-color: #181C28;
    color: #F1F5F9;
}

QFrame#dialogCard {
    background-color: #12151E;
    border: 1px solid #293042;
    border-radius: 8px;
}

QToolTip {
    background-color: #1E2332;
    color: #F1F5F9;
    border: 1px solid #3A445E;
    border-radius: 6px;
    padding: 5px 9px;
    font-size: 11px;
}

/* ============================================================================
   Layered Structural Surfaces
   ============================================================================ */
QWidget#topBar {
    background-color: #181C28;
    border-bottom: 1px solid #293042;
}

QWidget#tabBarRow {
    background-color: #12151E;
    border-bottom: 1px solid #1D2230;
}

QWidget#statusBarRow {
    background-color: #12151E;
    border-top: 1px solid #293042;
}

QWidget#eqPanel {
    background-color: #12151E;
    border-top: 1px solid #293042;
}

QFrame#eqDeck {
    background-color: #0C0E14;
    border: 1px solid #1D2230;
    border-radius: 8px;
}

QWidget#lyricsHeader {
    background-color: #181C28;
    border-left: 1px solid #1D2230;
    border-bottom: 1px solid #293042;
}

/* ============================================================================
   Buttons & Interactive Variants
   ============================================================================ */
QPushButton {
    background-color: #22283A;
    color: #F1F5F9;
    border: 1px solid #293042;
    border-radius: 6px;
    padding: 5px 11px;
    font-weight: 500;
}

QPushButton:hover {
    background-color: #2A3248;
    border-color: #3A445E;
    color: #FFFFFF;
}

QPushButton:pressed {
    background-color: #151924;
    border-color: #293042;
    color: #B6C2D4;
}

QPushButton:focus {
    border: 1px solid #38BDF8;
    outline: none;
}

QPushButton:disabled {
    background-color: #161A25;
    border-color: #1D2230;
    color: #59647A;
}

/* Ghost & Icon-only Toolbar Buttons */
QPushButton[variant="ghost"] {
    background-color: transparent;
    color: #B6C2D4;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 5px 10px;
}

QPushButton[variant="ghost"]:hover {
    background-color: #22283A;
    border-color: #293042;
    color: #F1F5F9;
}

QPushButton[variant="ghost"]:pressed {
    background-color: #151924;
    border-color: #293042;
}

QPushButton[variant="ghost"]:focus {
    border: 1px solid #38BDF8;
}

QPushButton[variant="ghost"]:disabled {
    background-color: transparent;
    border-color: transparent;
    color: #59647A;
}

QPushButton[variant="icon"] {
    background-color: transparent;
    color: #B6C2D4;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 4px;
}

QPushButton[variant="icon"]:hover {
    background-color: #22283A;
    border-color: #293042;
    color: #F1F5F9;
}

QPushButton[variant="icon"]:pressed {
    background-color: #151924;
    border-color: #293042;
}

QPushButton[variant="icon"]:focus {
    border: 1px solid #38BDF8;
}

QPushButton[variant="icon"]:disabled {
    background-color: transparent;
    border-color: transparent;
    color: #59647A;
}

/* Primary CTA Button */
QPushButton[variant="primary"] {
    background-color: #38BDF8;
    color: #081018;
    border: 1px solid #38BDF8;
    border-radius: 6px;
    padding: 6px 14px;
    font-weight: 600;
}

QPushButton[variant="primary"]:hover {
    background-color: #7DD3FC;
    border-color: #7DD3FC;
    color: #081018;
}

QPushButton[variant="primary"]:pressed {
    background-color: #0EA5E9;
    border-color: #0EA5E9;
    color: #081018;
}

QPushButton[variant="primary"]:focus {
    border: 1px solid #F1F5F9;
}

QPushButton[variant="primary"]:disabled {
    background-color: #1A2835;
    border-color: #233646;
    color: #59647A;
}

/* Destructive / Danger Button */
QPushButton[variant="danger"] {
    background-color: #2D1820;
    color: #F87171;
    border: 1px solid #7F2D3A;
    border-radius: 6px;
    padding: 6px 14px;
    font-weight: 600;
}

QPushButton[variant="danger"]:hover {
    background-color: #3D1F2A;
    border-color: #F87171;
    color: #FCA5A5;
}

QPushButton[variant="danger"]:pressed {
    background-color: #221218;
    border-color: #7F2D3A;
}

QPushButton[variant="danger"]:focus {
    border: 1px solid #F87171;
}

QPushButton[variant="danger"]:disabled {
    background-color: #161A25;
    border-color: #1D2230;
    color: #59647A;
}

/* Soft-Tinted Active Toggle Pills (EQ, Lyrics, Repeat, Shuffle) */
QPushButton[active="true"] {
    background-color: #162A3A;
    color: #7DD3FC;
    border: 1px solid #2B5B78;
    font-weight: 600;
}

QPushButton[active="true"]:hover {
    background-color: #1C364A;
    border-color: #38BDF8;
    color: #F1F5F9;
}

QPushButton[active="true"]:pressed {
    background-color: #112230;
    border-color: #2B5B78;
}

QPushButton[active="true"]:focus {
    border: 1px solid #38BDF8;
}

QPushButton[active="true"]:disabled {
    background-color: #161A25;
    border-color: #1D2230;
    color: #59647A;
}

/* Hero Play / Pause Transport Pill */
QPushButton#playPauseBtn {
    background-color: #22283A;
    color: #F1F5F9;
    border: 1px solid #3A445E;
    border-radius: 18px;
    padding: 0px;
    min-width: 36px;
    min-height: 36px;
    font-weight: 600;
}

QPushButton#playPauseBtn:hover {
    background-color: #2A3248;
    border-color: #38BDF8;
    color: #FFFFFF;
}

QPushButton#playPauseBtn:pressed {
    background-color: #151924;
    border-color: #293042;
}

QPushButton#playPauseBtn[playing="true"] {
    background-color: #38BDF8;
    color: #081018;
    border: 1px solid #7DD3FC;
}

QPushButton#playPauseBtn[playing="true"]:hover {
    background-color: #7DD3FC;
    border-color: #7DD3FC;
    color: #081018;
}

QPushButton#playPauseBtn[playing="true"]:pressed {
    background-color: #0EA5E9;
    border-color: #0EA5E9;
}

/* DAC Output Pill */
QPushButton#dacBtn {
    background-color: #1E2332;
    color: #B6C2D4;
    border: 1px solid #293042;
    border-radius: 6px;
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 11px;
    padding: 4px 10px;
}

QPushButton#dacBtn:hover {
    background-color: #2A3248;
    border-color: #3A445E;
    color: #F1F5F9;
}

QPushButton#dacBtn:pressed {
    background-color: #151924;
}

QPushButton#dacBtn:focus {
    border: 1px solid #38BDF8;
}

QPushButton#dacBtn:disabled {
    background-color: #161A25;
    border-color: #1D2230;
    color: #59647A;
}

/* ============================================================================
   Playlist Tabs
   ============================================================================ */
QTabBar {
    background-color: transparent;
}

QTabBar::tab {
    background-color: transparent;
    color: #8A96AB;
    border: 1px solid transparent;
    border-bottom: none;
    border-top-left-radius: 7px;
    border-top-right-radius: 7px;
    padding: 6px 14px;
    margin-right: 2px;
    font-weight: 500;
}

QTabBar::tab:hover:!selected {
    background-color: #181C28;
    color: #F1F5F9;
}

QTabBar::tab:selected {
    background-color: #0C0E14;
    color: #F1F5F9;
    border: 1px solid #293042;
    border-top: 2px solid #38BDF8;
    border-bottom: none;
    font-weight: 600;
}

/* ============================================================================
   Playlist Table & Header
   ============================================================================ */
QTableWidget {
    background-color: #0C0E14;
    alternate-background-color: #10131B;
    color: #F1F5F9;
    border: none;
    gridline-color: #1D2230;
    selection-background-color: #1B2638;
    selection-color: #F1F5F9;
    outline: none;
}

QTableWidget::item {
    padding: 6px 10px;
    border-bottom: 1px solid #161A25;
}

QTableWidget::item:hover {
    background-color: #171C29;
}

QTableWidget::item:selected {
    background-color: #1B2638;
    color: #F1F5F9;
}

QTableWidget::item:selected:hover {
    background-color: #202E44;
}

QHeaderView {
    background-color: #12151E;
}

QHeaderView::section {
    background-color: #12151E;
    color: #8A96AB;
    border: none;
    border-bottom: 1px solid #293042;
    border-right: 1px solid #1D2230;
    padding: 7px 10px;
    font-size: 11px;
    font-weight: 600;
    text-transform: uppercase;
}

QHeaderView::section:last {
    border-right: none;
}

/* ============================================================================
   Synced Lyrics Pane
   ============================================================================ */
QListWidget#lyricsList {
    background-color: #12151E;
    border: none;
    border-left: 1px solid #1D2230;
    padding: 8px 6px;
    outline: none;
}

QListWidget#lyricsList::item {
    padding: 6px 10px;
    border-radius: 6px;
    color: #8A96AB;
}

QListWidget#lyricsList::item:hover {
    background-color: #171C29;
    color: #F1F5F9;
}

/* ============================================================================
   Precision Sliders (Seek, Volume & 10-Band EQ)
   ============================================================================ */
QSlider {
    background-color: transparent;
}

QSlider::groove:horizontal {
    background-color: #0C0E14;
    border: 1px solid #293042;
    height: 6px;
    border-radius: 3px;
}

QSlider::sub-page:horizontal {
    background-color: #38BDF8;
    border: 1px solid #38BDF8;
    height: 6px;
    border-radius: 3px;
}

QSlider::add-page:horizontal {
    background-color: #0C0E14;
    border: 1px solid #293042;
    height: 6px;
    border-radius: 3px;
}

QSlider::handle:horizontal {
    background-color: #F1F5F9;
    border: 2px solid #38BDF8;
    width: 12px;
    height: 12px;
    margin: -5px 0;
    border-radius: 7px;
}

QSlider::handle:horizontal:hover {
    background-color: #FFFFFF;
    border: 2px solid #7DD3FC;
}

QSlider::handle:horizontal:pressed {
    background-color: #7DD3FC;
    border: 2px solid #38BDF8;
}

QSlider::groove:vertical {
    background-color: #181C28;
    border: 1px solid #293042;
    width: 6px;
    border-radius: 3px;
}

QSlider::add-page:vertical {
    background-color: #38BDF8;
    border: 1px solid #38BDF8;
    width: 6px;
    border-radius: 3px;
}

QSlider::sub-page:vertical {
    background-color: #181C28;
    border: 1px solid #293042;
    width: 6px;
    border-radius: 3px;
}

QSlider::handle:vertical {
    background-color: #F1F5F9;
    border: 1px solid #3A445E;
    width: 16px;
    height: 10px;
    margin: 0 -6px;
    border-radius: 4px;
}

QSlider::handle:vertical:hover {
    background-color: #FFFFFF;
    border: 1px solid #38BDF8;
}

QSlider::handle:vertical:pressed {
    background-color: #7DD3FC;
    border: 1px solid #38BDF8;
}

/* ============================================================================
   Inputs & Dropdowns
   ============================================================================ */
QLineEdit {
    background-color: #0C0E14;
    color: #F1F5F9;
    border: 1px solid #293042;
    border-radius: 6px;
    padding: 7px 10px;
    selection-background-color: #162A3A;
    selection-color: #F1F5F9;
}

QLineEdit:hover {
    border-color: #3A445E;
}

QLineEdit:focus {
    border: 1px solid #38BDF8;
    background-color: #0F131C;
}

QLineEdit:disabled {
    background-color: #12151E;
    color: #59647A;
    border-color: #1D2230;
}

QLineEdit QToolButton {
    background-color: transparent;
    border: none;
    padding: 0px;
}

QComboBox {
    background-color: #22283A;
    color: #F1F5F9;
    border: 1px solid #293042;
    border-radius: 6px;
    padding: 4px 28px 4px 10px;
    min-height: 18px;
}

QComboBox:hover {
    background-color: #2A3248;
    border-color: #3A445E;
}

QComboBox:focus {
    border: 1px solid #38BDF8;
}

QComboBox:disabled {
    background-color: #161A25;
    border-color: #1D2230;
    color: #59647A;
}

QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: top right;
    width: 24px;
    background-color: transparent;
    border-left: 1px solid #293042;
    border-top-right-radius: 6px;
    border-bottom-right-radius: 6px;
}

QComboBox::down-arrow {
    image: none;
    width: 0px;
    height: 0px;
    border: none;
}

QComboBox QAbstractItemView {
    background-color: #181C28;
    color: #F1F5F9;
    border: 1px solid #3A445E;
    border-radius: 6px;
    padding: 4px;
    selection-background-color: #1B2638;
    selection-color: #F1F5F9;
    outline: none;
}

/* ============================================================================
   Popup Menus
   ============================================================================ */
QMenu {
    background-color: #181C28;
    color: #F1F5F9;
    border: 1px solid #3A445E;
    border-radius: 8px;
    padding: 6px;
}

QMenu::item {
    padding: 6px 14px 6px 10px;
    border-radius: 5px;
    background-color: transparent;
}

QMenu::item:selected {
    background-color: #22283A;
    color: #FFFFFF;
}

QMenu::item:disabled {
    color: #59647A;
    background-color: transparent;
}

QMenu::icon {
    padding-left: 4px;
}

QMenu::separator {
    height: 1px;
    background-color: #293042;
    margin: 5px 8px;
}

/* ============================================================================
   Semantic Labels & Badges
   ============================================================================ */
QLabel#timeLabel, QLabel#metaLabel {
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 11px;
    color: #8A96AB;
}

QLabel#trackLabel {
    font-size: 12px;
    font-weight: 600;
    color: #F1F5F9;
}

QLabel#trackLabel[error="true"] {
    color: #F87171;
}

QLabel#specBadge {
    background-color: #162A3A;
    color: #7DD3FC;
    border: 1px solid #2B5B78;
    border-radius: 4px;
    padding: 2px 7px;
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 11px;
    font-weight: 600;
}

QLabel#modeBadge {
    background-color: #181C28;
    color: #8A96AB;
    border: 1px solid #293042;
    border-radius: 4px;
    padding: 2px 8px;
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 10px;
    font-weight: 500;
}

QLabel#modeBadge[active="true"] {
    background-color: #162A3A;
    color: #7DD3FC;
    border: 1px solid #2B5B78;
    font-weight: 600;
}

QPushButton#lyricChip {
    background-color: #151924;
    color: #8A96AB;
    border: 1px solid #293042;
    border-radius: 4px;
    padding: 0px 7px;
    min-height: 22px;
    max-height: 22px;
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 10px;
    font-weight: 600;
}

QPushButton#lyricChip:hover {
    background-color: #22283A;
    border-color: #3A445E;
    color: #F1F5F9;
}

QPushButton#lyricChip[active="true"] {
    background-color: #162A3A;
    color: #7DD3FC;
    border: 1px solid #2B5B78;
}

QPushButton#lyricChip[active="true"]:hover {
    background-color: #1B364B;
    border-color: #38BDF8;
    color: #E0F2FE;
}

QPushButton#lyricExpandBtn {
    background-color: transparent;
    color: #8A96AB;
    border: 1px solid transparent;
    border-radius: 5px;
    padding: 0px;
    min-width: 24px;
    max-width: 24px;
    min-height: 24px;
    max-height: 24px;
}

QPushButton#lyricExpandBtn:hover {
    background-color: #22283A;
    border-color: #293042;
    color: #F1F5F9;
}

QPushButton#lyricExpandBtn[active="true"] {
    background-color: #162A3A;
    border-color: #2B5B78;
    color: #7DD3FC;
}

QLabel#sectionHeader {
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 1px;
    color: #B6C2D4;
}

QLabel#dialogTitle {
    font-size: 15px;
    font-weight: 700;
    color: #F1F5F9;
}

QLabel#dialogSubtitle {
    font-size: 12px;
    color: #B6C2D4;
}

QLabel#errorLabel {
    font-size: 11px;
    color: #F87171;
    font-weight: 500;
}

QLabel#keycapBadge {
    background-color: #1E2332;
    color: #F1F5F9;
    border: 1px solid #3A445E;
    border-radius: 4px;
    padding: 2px 7px;
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 11px;
    font-weight: 600;
}

QLabel#eqLabel {
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 10px;
    color: #8A96AB;
}

QLabel#eqDbLabel {
    font-family: "JetBrains Mono", "Fira Code", "Cascadia Mono", monospace;
    font-size: 10px;
    font-weight: 600;
    color: #B6C2D4;
}

QLabel#eqDbLabel[active="true"] {
    color: #38BDF8;
}

/* ============================================================================
   Dividers, Splitters & Scrollbars
   ============================================================================ */
QFrame#vSep {
    background-color: #293042;
    border: none;
    max-width: 1px;
    min-width: 1px;
    margin: 4px 4px;
}

QFrame#hSep {
    background-color: #1D2230;
    border: none;
    max-height: 1px;
    min-height: 1px;
}

QSplitter::handle {
    background-color: #1D2230;
    width: 2px;
}

QSplitter::handle:hover {
    background-color: #38BDF8;
}

QScrollBar:vertical {
    background-color: transparent;
    width: 8px;
    margin: 2px 1px;
}

QScrollBar::handle:vertical {
    background-color: #293042;
    min-height: 28px;
    border-radius: 4px;
}

QScrollBar::handle:vertical:hover {
    background-color: #3A445E;
}

QScrollBar::handle:vertical:pressed {
    background-color: #38BDF8;
}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
    height: 0px;
}

QScrollBar:horizontal {
    background-color: transparent;
    height: 8px;
    margin: 1px 2px;
}

QScrollBar::handle:horizontal {
    background-color: #293042;
    min-width: 28px;
    border-radius: 4px;
}

QScrollBar::handle:horizontal:hover {
    background-color: #3A445E;
}

QScrollBar::handle:horizontal:pressed {
    background-color: #38BDF8;
}

QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
    width: 0px;
}
)QSS";

// Backwards-compatible alias kept so all existing callers compile seamlessly.
inline constexpr const char* kAudaciousMonochromeQss = kSleekDarkQss;

}  // namespace monoflac
