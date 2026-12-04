#pragma once

inline constexpr auto panelStyle = R"QSS(
    QWidget#dashboard, QDialog { background: #10171d; color: #e5edf3; }
    QWidget { color: #e5edf3; font-size: 14px; }
    QWidget#panel { background: #19232c; border: 1px solid #31404d; border-radius: 10px; }
    QLabel#title { color: #f4f7f9; font-size: 27px; font-weight: 700; }
    QLabel#sectionTitle { color: #f4f7f9; font-size: 17px; font-weight: 700; }
    QLabel#currentAlarm { color: #f4f7f9; font-size: 18px; font-weight: 600; }
    QLabel[muted="true"] { color: #a5b9c9; }
    QLabel#statusPill {
        background: #24323e; color: #d1dee9; border: 1px solid #3d5060;
        border-radius: 7px; padding: 8px 12px; font-weight: 700;
    }
    QLabel#statusPill[state="active"] { background: #123d39; color: #91f3df; border-color: #318a7e; }
    QLabel#statusPill[state="warning"] { background: #492e24; color: #ffd3ab; border-color: #8b5c42; }
    QPushButton, QComboBox, QTimeEdit, QLineEdit, QSpinBox {
        background: #26343f; color: #e5edf3; border: 1px solid #435768;
        border-radius: 6px; min-height: 38px; padding: 0 10px;
    }
    QPushButton:hover, QComboBox:hover, QTimeEdit:hover, QLineEdit:hover, QSpinBox:hover {
        background: #334652; border-color: #739aad;
    }
    QPushButton:pressed { background: #17232d; }
    QPushButton[accent="true"] {
        background: #4cd3bd; color: #0d2927; border-color: #4cd3bd; font-weight: 700;
    }
    QPushButton[accent="true"]:hover { background: #80e5d3; }
    QPushButton[accent="true"]:pressed { background: #2bb49e; }
    QPushButton:disabled, QComboBox:disabled, QTimeEdit:disabled, QLineEdit:disabled, QSpinBox:disabled {
        background: #1d2933; color: #8296a6; border-color: #324351;
    }
    QPushButton:focus, QComboBox:focus, QTimeEdit:focus, QLineEdit:focus, QSpinBox:focus, QListWidget:focus {
        border-color: #6bdcca;
    }
    QComboBox QAbstractItemView { background: #23313c; border: 1px solid #567282; selection-background-color: #327d75; outline: none; }
    QListWidget {
        background: #121b23; alternate-background-color: #15212a; border: 1px solid #324350;
        border-radius: 6px; outline: none; padding: 3px; color: #e5edf3;
    }
    QListWidget::item { padding: 6px 8px; }
    QListWidget::item:hover { background: #253641; }
    QListWidget::item:selected { background: #245951; color: #f4fff9; border-radius: 4px; }
    QSlider::groove:horizontal { background: #3d5261; height: 6px; border-radius: 3px; }
    QSlider::sub-page:horizontal { background: #4cd3bd; border-radius: 3px; }
    QSlider::handle:horizontal {
        background: #9aebdd; width: 19px; margin: -7px 0; border-radius: 9px;
    }
    QSlider::handle:horizontal:disabled { background: #637985; }
    QCheckBox { spacing: 8px; min-height: 32px; }
    QCheckBox::indicator { width: 19px; height: 19px; }
    QScrollBar:vertical { background: #1b2731; width: 12px; margin: 0; }
    QScrollBar::handle:vertical { background: #536b7d; min-height: 24px; border-radius: 5px; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    QMenu { background: #21303b; border: 1px solid #435768; padding: 4px; }
    QMenu::item { padding: 9px 30px 9px 12px; }
    QMenu::item:selected { background: #245951; }
    QStatusBar { background: #10171d; color: #a5b9c9; }
)QSS";
