#include "character.h"
#include "device_palette.h"
#include "service.h"
#include <QtWidgets>
#include <QLocalServer>
#include <QSslSocket>
#include <QLocalSocket>
#include <QAudioOutput>
#include <windows.h>
#include <functional>
#include <cstdio>

using Json = QJsonObject;
using Action = std::function<void()>;
const QString version = "1.0.0";
QString root, assets;
QString petName;
bool testing;
QPushButton *button(QString title, Action action, QString style = {}) {
    auto b = new QPushButton(title);
    b->setCursor(Qt::PointingHandCursor);
    b->setObjectName(style);
    QObject::connect(b, &QPushButton::clicked, b, [action] { action(); });
    return b;
}
QLabel *label(QString title = {}, QString style = {}) {
    auto l = new QLabel(title);
    l->setObjectName(style);
    l->setTextFormat(Qt::PlainText);
    l->setAlignment(Qt::AlignCenter);
    l->setWordWrap(true);
    return l;
}
QString clockText(int ms) {
    return QString("%1:%2").arg(ms / 60000, 2, 10, QChar('0')).arg(ms / 1000 % 60, 2, 10, QChar('0'));
}
class Pet : public QLabel {
  public:
    QPoint down, origin;
    bool locked = true, dragged = false;
    Action clicked, moved, context, dropped;
    Pet() : QLabel(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setCursor(Qt::PointingHandCursor);
        setObjectName("sprite");
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::RightButton) {
            context();
            return;
        }
        down = e->globalPos();
        origin = pos();
        dragged = false;
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton))
            return;
        auto delta = e->globalPos() - down;
        if (delta.manhattanLength() > 5)
            dragged = true;
        if (dragged && !locked) {
            move(origin + delta);
            moved();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        if (!dragged)
            clicked();
        else if (!locked)
            dropped();
    }
};
class ChatTitle final : public QLabel {
  public:
    ChatTitle() : QLabel(petName) {
        setObjectName("title");
        setCursor(Qt::SizeAllCursor);
    }

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && window()->windowHandle()->startSystemMove()) {
            event->accept();
            return;
        }
        QLabel::mousePressEvent(event);
    }
};

class Assistant : public QWidget {
    QSettings prefs;
    std::unique_ptr<Service> backend;
    Json cfg;
    bool initialized = false, linked = false, closing = false, petWanted = false, chatWanted = false,
         blocked = false;
    Pet pet;
    QDialog chat{nullptr, Qt::Tool | Qt::FramelessWindowHint}, files{this}, settings{this}, help{this};
    QMenu menu;
    QSystemTrayIcon tray;
    QAudioOutput *player = nullptr;
    QFile audio;
    void silence() {
        if (player) {
            player->stop();
            delete player;
            player = nullptr;
        }
        audio.close();
    }
    void play(const QString &path, qreal gain) {
        silence();
        audio.setFileName(path);
        if (!audio.open(QIODevice::ReadOnly))
            return;
        // All local synthesis files are PCM16 mono WAVs from the native voice worker.
        auto header = audio.read(44);
        if (header.size() != 44 || header.mid(36, 4) != "data") {
            audio.close();
            return;
        }
        QAudioFormat format;
        format.setCodec("audio/pcm");
        format.setChannelCount(1);
        format.setSampleSize(16);
        format.setSampleRate(qFromLittleEndian<quint32>(header.constData() + 24));
        format.setSampleType(QAudioFormat::SignedInt);
        format.setByteOrder(QAudioFormat::LittleEndian);
        player = new QAudioOutput(format, this);
        player->setVolume(testing ? 0 : gain);
        connect(player, &QAudioOutput::stateChanged, player, [this](QAudio::State state) {
            if (state == QAudio::IdleState)
                player->stop();
            if (state == QAudio::StoppedState)
                audio.close();
        });
        player->start(&audio);
        if (player->error() != QAudio::NoError)
            status->setText("电脑音频输出不可用");
    }
    QTimer active, foreground;
    QLabel *song = label("等待音乐播放", "song"), *artist = label("", "muted"),
           *elapsed = label("00:00 / 00:00", "muted");
    QLabel *status = label("正在启动", "muted"), *offset = label(), *lines[5],
           *chatStatus = label("", "muted");
    QProgressBar *progress = new QProgressBar;
    QPushButton *linkButton, *submit;
    QLineEdit *address = new QLineEdit, *input = new QLineEdit;
    QTextBrowser *history = new QTextBrowser;
    QPushButton *logButton = nullptr;
    QPlainTextEdit *log = new QPlainTextEdit;
    QString emotion = "neutral";
    QPixmap picture;
    QString acceleration, voiceModel;
    bool voiceAvailable = false;
    bool hasKey = false;
    void send(QString cmd, Json data = {}) {
        data.insert("cmd", cmd);
        if (backend)
            backend->dispatch(data);
    }
    void sync() {
        prefs.sync();
        auto n = prefs.value("offset_ms", 0).toInt();
        offset->setText(QString("%1%2 ms").arg(n > 0 ? "+" : "").arg(n));
        send("sync", {{"address", address->text().trimmed()},
                      {"dir", prefs.value("lyrics_dir").toString()},
                      {"recursive", prefs.value("lyrics_recursive", false).toBool()},
                      {"interval", prefs.value("lyrics_scan_seconds", 2).toInt()},
                      {"mode", prefs.value("language_mode", "original").toString()},
                      {"offset", n},
                      {"connected", linked}});
        address->setEnabled(!linked);
        linkButton->setText(linked ? "断开" : "连接");
    }
    void adjust(int delta) {
        int value = delta ? qBound(-60000,
                                   prefs.value("offset_ms", 0).toInt() +
                                       delta * prefs.value("offset_step_ms", 100).toInt(),
                                   60000)
                          : 0;
        prefs.setValue("offset_ms", value);
        sync();
    }
    void showMain() {
        showNormal();
        raise();
        activateWindow();
    }
    void collapse() {
        settings.hide();
        files.hide();
        help.hide();
        hide();
        setPetVisible(false);
    }
    // Remember explicit user actions only. Fullscreen suppression is temporary.
    void setPetVisible(bool visible) {
        if (petWanted != visible) {
            petWanted = visible;
            prefs.setValue("auto_pet", visible);
            prefs.sync();
            if (settings.isVisible() && categories->currentRow() == 1 && !settingsDetail)
                settingsPage();
        }
        if (!visible)
            chatWanted = false;
        refreshPet();
    }
    void togglePet() { setPetVisible(!petWanted); }
    void placeChat() {
        auto area = QGuiApplication::screenAt(pet.geometry().center());
        auto r =
            (area ? area : QGuiApplication::primaryScreen())->availableGeometry().adjusted(12, 12, -12, -12);
        auto g = pet.frameGeometry();
        int x = g.left() - chat.width() - 20;
        if (x < r.left())
            x = g.right() + 20;
        int y = g.center().y() - chat.height() / 2;
        if (x + chat.width() > r.right()) {
            x = g.center().x() - chat.width() / 2;
            y = g.top() - chat.height() - 35;
        }
        chat.move(qBound(r.left(), x, qMax(r.left(), r.right() - chat.width())),
                  qBound(r.top(), y, qMax(r.top(), r.bottom() - chat.height())));
    }
    void toggleChat(bool force = false) {
        if (!initialized)
            return;
        if (chat.isVisible() && !force) {
            chatWanted = false;
            chat.hide();
            return;
        }
        chatWanted = true;
        setPetVisible(true);
        placeChat();
        if (!blocked) {
            chat.show();
            chat.raise();
            chat.activateWindow();
            input->setFocus();
        }
    }
    void character(bool choose = true) {
        if (choose || picture.isNull()) {
            QDir dir(assets + "/character_chibi/" + emotion);
            auto options = dir.entryList({"*.png"}, QDir::Files);
            if (options.isEmpty() && emotion != "neutral") {
                dir.setPath(assets + "/character_chibi/neutral");
                options = dir.entryList({"*.png"}, QDir::Files);
            }
            if (options.isEmpty())
                return;
            QImageReader r(dir.filePath(options.at(QRandomGenerator::global()->bounded(options.size()))));
            QSize size = r.size();
            size.scale(700, 720, Qt::KeepAspectRatio);
            r.setScaledSize(size);
            picture = QPixmap::fromImage(r.read());
        }
        int height = cfg["character_height"].toInt(440);
        auto img = picture.scaledToHeight(height, Qt::SmoothTransformation);
        pet.setPixmap(img);
        pet.setFixedSize(img.size());
        pet.setMask(img.mask());
        pet.locked = cfg["lock_bottom_right"].toBool(true);
        auto area = QGuiApplication::primaryScreen()->availableGeometry();
        QPoint corner(area.right() - pet.width() - 12, area.bottom() - height - 6);
        QPoint pos(cfg["window_x"].toInt(corner.x()), cfg["window_y"].toInt(corner.y()));
        pet.move(pet.locked || !QGuiApplication::screenAt(pos + pet.rect().center()) ? corner : pos);
        placeChat();
    }
    void refreshPet() {
        if (!initialized)
            return;
        RECT bounds{};
        HWND front = GetForegroundWindow();
        DWORD pid = 0;
        GetWindowThreadProcessId(front, &pid);
        MONITORINFO info{sizeof(MONITORINFO)};
        bool full = pid != GetCurrentProcessId() && front != GetShellWindow() &&
                    front != GetDesktopWindow() && GetWindowRect(front, &bounds) &&
                    GetMonitorInfo(MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST), &info) &&
                    bounds.left <= info.rcMonitor.left && bounds.top <= info.rcMonitor.top &&
                    bounds.right >= info.rcMonitor.right && bounds.bottom >= info.rcMonitor.bottom;
        auto behavior = cfg["fullscreen_behavior"].toString();
        blocked = full && behavior == "hide";
        if (blocked || !petWanted) {
            chat.hide();
            pet.hide();
            return;
        }
        bool bottom = (full && behavior == "bottom") || cfg["window_level"] == "bottom";
        bool top = !bottom && cfg["window_level"] == "top";
        pet.setWindowFlag(Qt::WindowStaysOnTopHint, top);
        pet.setWindowFlag(Qt::WindowStaysOnBottomHint, bottom);
        if (!pet.isVisible())
            pet.show();
        if (chatWanted && !chat.isVisible()) {
            placeChat();
            chat.show();
        }
    }
    void updateLogVisibility() {
        const bool enabled = cfg.value("debug_enabled").toBool();
        logButton->setVisible(enabled);
        if (!enabled) log->hide();
    }
    void setPet(QString name, QJsonValue v) {
        cfg[name] = v;
        send("set", {{"name", name}, {"value", v}});
        if (name == "debug_enabled")
            updateLogVisibility();
        if (name == "character_height" || name == "lock_bottom_right")
            character(false);
        if (name == "follow_device_palette" || name == "theme_mode" || name == "accent_color")
            theme();
        if (name == "window_level" || name == "fullscreen_behavior")
            refreshPet();
    }
    void theme() {
        auto mode = cfg["theme_mode"].toString();
        QSettings win("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      QSettings::NativeFormat);
        bool dark = mode == "dark" || (mode == "system" && !win.value("AppsUseLightTheme", 1).toBool());
        QString accent = cfg["accent_color"] == "green"  ? "#357960"
                         : cfg["accent_color"] == "blue" ? "#466da5"
                                                         : "#995477";
        QString ink = dark ? "#f6edf4" : "#332936", bg = dark ? "#1b1921" : "#f8f5f7",
                card = dark ? "#292631" : "#ffffff", edge = dark ? "#413b4b" : "#e7dfe6",
                muted = dark ? "#c5b8c9" : "#746876";
        QString currentInk = dark ? "#efbddc" : accent, contrast = "#ffffff", control = card;
        if (cfg["follow_device_palette"].toBool(true)) {
            auto rgb = [](uint32_t color) { return QColor::fromRgb(color).name(); };
            bg = rgb(device_palette::background);
            card = rgb(device_palette::panel);
            edge = rgb(device_palette::border);
            ink = rgb(device_palette::foreground);
            muted = rgb(device_palette::muted);
            control = rgb(device_palette::control);
            currentInk = accent = rgb(device_palette::accent);
            contrast = bg;
        }
        qApp->setStyleSheet(QString(R"(
        QWidget{color:%1;font:10pt "Microsoft YaHei UI";}
        QWidget#home,QDialog,QMenu{background:%2;}
        QDialog#chat{background:transparent;}
        QFrame#chatPanel{background:%2;border:1px solid %4;border-radius:14px;}
        QPushButton#chatClose{background:transparent;border:0;color:%5;font-size:16pt;padding:0;}
        QPushButton#chatClose:hover{background:%6;color:%8;}
        QLabel#sprite{background:transparent;}
        QFrame#card,QLineEdit,QSpinBox,QDoubleSpinBox,QTextEdit,QPlainTextEdit,QListWidget,QComboBox,QScrollArea{background:%3;border:1px solid %4;border-radius:10px;padding:8px;}
        QLineEdit:focus,QTextEdit:focus{border-color:%6;}
        QPushButton,QToolButton{border:1px solid %4;border-radius:9px;padding:8px 13px;background:%9;}
        QPushButton:hover,QToolButton:hover{border-color:%6;}
        QPushButton#primary,QListWidget::item:selected,QMenu::item:selected{background:%6;color:%8;border-color:%6;}
        QPushButton:disabled{color:%5;} QLabel#title{font-size:14pt;font-weight:600;}
        QLabel#song{font-size:17pt;font-weight:600;} QLabel#muted{color:%5;}
        QLabel#current{font-size:15pt;font-weight:600;color:%7;}
        QTabWidget::pane{border:0;background:%2;} QTabBar::tab{background:%3;color:%1;border-radius:7px;padding:9px 16px;margin:0 5px 8px 0;}
        QTabBar::tab:selected{background:%6;color:%8;} QComboBox QAbstractItemView{background:%3;color:%1;selection-background-color:%6;selection-color:%8;}
        QProgressBar{background:%4;border:0;border-radius:2px;}
        QProgressBar::chunk{background:%6;border-radius:2px;}
        QScrollArea{padding:0;} QScrollArea QWidget#rows{background:%3;}
        QListWidget::item,QMenu::item{padding:10px 12px;border-radius:7px;}
        QScrollBar:vertical{width:8px;background:transparent;} QScrollBar::handle:vertical{background:%5;min-height:24px;border-radius:4px;}
        QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}
        )")
                                .arg(ink, bg, card, edge, muted, accent, currentInk, contrast, control));
    }
    void showStatus(const QString &message) {
        const auto text = status->fontMetrics().elidedText(message.simplified(), Qt::ElideRight, 190);
        status->setText(text);
        status->setToolTip(text == message ? QString() : message);
    }
    void connectionStatus(const QString &code, const QString &message) {
        if (code == "connected")
            showStatus("已连接");
        else if (code == "connecting")
            showStatus("连接中");
        else if (code == "idle")
            showStatus("未连接");
        else
            showStatus(message);
    }
    void mainUi() {
        setWindowTitle(petName + " · EX桌宠");
        setObjectName("home");
        resize(660, 650);
        auto box = new QVBoxLayout(this);
        box->setContentsMargins(22, 20, 22, 20);
        box->setSpacing(14);
        auto header = new QHBoxLayout;
        box->addLayout(header);
        auto icon = new QLabel;
        icon->setPixmap(qApp->windowIcon().pixmap(38));
        header->addWidget(icon);
        header->addWidget(label(petName, "title"));
        status->setWordWrap(false);
        header->addWidget(status);
        header->addStretch();
        header->addWidget(button("设置", [this] { showSettings(); }));
        header->addWidget(button("帮助", [this] { showHelp(); }));
        header->addWidget(button("全部收起", [this] { collapse(); }));
        auto connection = new QHBoxLayout;
        box->addLayout(connection);
        if (!testing) address->setText(qEnvironmentVariable("YUESHEFEI_DEVICE", prefs.value("websocket_url").toString()));
        address->setPlaceholderText("屏幕 IP 地址");
        connection->addWidget(address);
        connect(address, &QLineEdit::editingFinished, this, [this] {
            if (address->text().trimmed().isEmpty())
                linked = false;
            sync();
        });
        linkButton = button(
            "连接",
            [this] {
                if (address->text().trimmed().isEmpty()) {
                    address->setFocus();
                    status->setText("请先输入屏幕 IP 地址");
                    return;
                }
                linked = !linked;
                sync();
            },
            "primary");
        connection->addWidget(linkButton);
        connection->addWidget(button("Wi-Fi 文件", [this] { showFiles(); }));
        auto card = new QFrame;
        card->setObjectName("card");
        box->addWidget(card, 1);
        auto body = new QVBoxLayout(card);
        body->setContentsMargins(14, 18, 14, 14);
        body->addWidget(song);
        body->addWidget(artist);
        body->addStretch();
        for (int i = 0; i < 5; i++) {
            lines[i] = label(i == 2 ? "等待歌词" : "", i == 2 ? "current" : "muted");
            lines[i]->setMinimumHeight(i == 2 ? 46 : 28);
            lines[i]->setMaximumHeight(i == 2 ? 94 : 58);
            body->addWidget(lines[i]);
        }
        body->addStretch();
        progress->setRange(0, 1000);
        progress->setTextVisible(false);
        progress->setFixedHeight(4);
        body->addWidget(progress);
        body->addWidget(elapsed);
        auto controls = new QHBoxLayout;
        box->addLayout(controls);
        controls->addWidget(button("−", [this] { adjust(-1); }));
        controls->addWidget(offset);
        controls->addWidget(button("+", [this] { adjust(1); }));
        controls->addWidget(button("归零", [this] { adjust(0); }));
        controls->addStretch();
        controls->addWidget(button("显示 / 隐藏桌宠", [this] { togglePet(); }));
        controls->addWidget(button(
            "桌宠对话", [this] { toggleChat(true); }, "primary"));
        logButton = button("日志", [this] { log->setVisible(!log->isVisible()); });
        box->addWidget(logButton, 0, Qt::AlignRight);
        logButton->hide();
        log->setMaximumBlockCount(150);
        log->setReadOnly(true);
        log->setFixedHeight(105);
        box->addWidget(log);
        log->hide();
    }

    QListWidget *categories = nullptr;
    QScrollArea *page = nullptr;
    QVBoxLayout *rows = nullptr;
    bool settingsDetail = false;
    void newPage(QString title, bool back = false) {
        settingsDetail = back;
        auto old = page->takeWidget();
        if (old)
            old->deleteLater();
        auto w = new QWidget;
        w->setObjectName("rows");
        rows = new QVBoxLayout(w);
        rows->setContentsMargins(18, 16, 18, 16);
        rows->setSpacing(13);
        auto head = new QHBoxLayout;
        if (back)
            head->addWidget(button("‹  返回", [this] { settingsPage(); }));
        head->addWidget(label(title, "title"));
        head->addStretch();
        rows->addLayout(head);
        page->setWidget(w);
        page->verticalScrollBar()->setValue(0);
    }
    void row(QString title, QWidget *field) {
        auto h = new QHBoxLayout;
        h->addWidget(label(title));
        h->addStretch();
        field->setMinimumWidth(164);
        field->setMaximumWidth(264);
        h->addWidget(field);
        rows->addLayout(h);
    }
    using Options = QList<QPair<QString, QJsonValue>>;
    void choice(QString title, QString key, Options list, bool local = false, QJsonValue fallback = false) {
        auto v = local ? QJsonValue::fromVariant(prefs.value(key, fallback.toVariant())) : cfg.value(key);
        if (local && fallback.isBool())
            v = prefs.value(key, fallback.toBool()).toBool();
        if (local && fallback.isDouble())
            v = prefs.value(key, fallback.toInt()).toInt();
        choiceRow(title, list, v, [=](QJsonValue value) {
            if (local) {
                prefs.setValue(key, value.toVariant());
                sync();
            } else
                setPet(key, value);
        });
    }
    void choiceRow(QString title, Options list, QJsonValue v, std::function<void(QJsonValue)> apply,
                   QString current = {}) {
        for (auto item : list)
            if (item.second == v)
                current = item.first;
        auto b = button(current + "   ›", [=] {
            newPage(title, true);
            for (auto item : list) {
                auto opt = button(
                    item.first + (item.second == v ? "    ✓" : ""),
                    [=] {
                        apply(item.second);
                        settingsPage();
                    },
                    item.second == v ? "primary" : "");
                opt->setStyleSheet("text-align:left;padding:12px 16px;");
                rows->addWidget(opt);
            }
            rows->addStretch();
        });
        b->setStyleSheet("text-align:right;");
        row(title, b);
    }
    void startupChoice() {
        // The self-test exercises the same registry operations under its isolated test profile.
        const QString key = testing ? "HKEY_CURRENT_USER\\Software\\LyricsScreenTests\\SyncAssistant\\Run"
                                    : "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        const QString name = "EX-Pet";
        const QString launcher = QDir::toNativeSeparators(root + "/ex-pet.exe");
        const QString command = "\"" + launcher + "\" --autostart";
        QSettings run(key, QSettings::NativeFormat);
        run.setFallbacksEnabled(false);
        const QString saved = run.value(name).toString();
        if (run.status() != QSettings::NoError) {
            row("开机自启", label("无法读取启动项", "muted"));
            return;
        }
        const bool other = !saved.isEmpty() && saved.compare(command, Qt::CaseInsensitive) != 0;
        const QString enable = other ? "开启（使用当前目录）" : "开启";
        choiceRow("开机自启", {{"关闭", false}, {enable, true}},
                  other ? QJsonValue() : QJsonValue(!saved.isEmpty()), [=](QJsonValue value) {
            if (value.toBool() && !QFileInfo(launcher).isFile()) {
                QMessageBox::warning(&settings, "开机自启", "未找到 ex-pet.exe，请先完整解压上位机。");
                return;
            }
            if (value.toBool() && command.size() > 260) {
                QMessageBox::warning(&settings, "开机自启", "启动路径过长，请将上位机移到较短的目录后重试。");
                return;
            }
            QSettings entry(key, QSettings::NativeFormat);
            entry.setFallbacksEnabled(false);
            if (value.toBool())
                entry.setValue(name, command);
            else
                entry.remove(name);
            entry.sync();
            if (entry.status() != QSettings::NoError ||
                entry.value(name).toString() != (value.toBool() ? command : QString()))
                QMessageBox::warning(&settings, "开机自启", "无法更新当前用户的 Windows 启动项，请检查系统权限。");
        }, "其他目录");
    }
    void toggle(QString title, QString key, bool local = false, bool initial = false) {
        choice(title, key, {{"关闭", false}, {"开启", true}}, local, initial);
    }
    void number(QString title, QString key, double low, double high, double step = 1, bool local = false) {
        auto n = new QDoubleSpinBox;
        n->setDecimals(step < 1 ? 2 : 0);
        n->setRange(low, high);
        n->setSingleStep(step);
        n->setKeyboardTracking(false);
        n->setAlignment(Qt::AlignRight);
        n->setValue(local ? prefs.value(key, 2).toDouble() : cfg.value(key).toDouble());
        connect(n, QOverload<double>::of(&QDoubleSpinBox::valueChanged), n, [=](double value) {
            if (local) {
                prefs.setValue(key, int(value));
                sync();
            } else
                setPet(key, value);
        });
        row(title, n);
    }
    void edit(QString title, QString key) {
        auto field = new QLineEdit(cfg.value(key).toString());
        field->setAlignment(Qt::AlignRight);
        field->setMinimumWidth(230);
        connect(field, &QLineEdit::editingFinished, field, [=] {
            auto value = field->text().trimmed();
            if (value.isEmpty() || (key == "api_base_url" && QUrl(value).scheme() != "https")) {
                field->setText(cfg.value(key).toString());
                return;
            }
            if (value != cfg.value(key).toString())
                setPet(key, value);
        });
        row(title, field);
    }
    void settingsPage() {
        newPage(categories->currentItem()->text());
        switch (categories->currentRow()) {
        case 0: {
            QString path = prefs.value("lyrics_dir").toString();
            auto b =
                button(path.isEmpty() ? "自动查找   ›"
                                      : QFontMetrics(font()).elidedText(path, Qt::ElideMiddle, 200) + "   ›",
                       [=] {
                           newPage("歌词目录", true);
                           auto value = label(path.isEmpty() ? "自动查找" : path);
                           value->setAlignment(Qt::AlignRight);
                           row("当前目录", value);
                           rows->addWidget(button("浏览文件夹", [=] {
                               auto p = QFileDialog::getExistingDirectory(&settings, "选择歌词目录", path);
                               if (!p.isEmpty()) {
                                   prefs.setValue("lyrics_dir", p);
                                   sync();
                                   settingsPage();
                               }
                           }));
                           rows->addWidget(button("自动查找", [this] {
                               prefs.setValue("lyrics_dir", "");
                               sync();
                               settingsPage();
                           }));
                           rows->addStretch();
                       });
            b->setToolTip(path);
            b->setStyleSheet("text-align:right;");
            row("歌词目录", b);
            toggle("搜索子目录", "lyrics_recursive", true);
            number("扫描间隔（秒）", "lyrics_scan_seconds", 1, 300, 1, true);
            choice("歌词语言", "language_mode", {{"原文", "original"}, {"中文", "chinese"}, {"双语", "both"}},
                   true, "original");
            choice("时间步长", "offset_step_ms",
                   {{"10 ms", 10},
                    {"50 ms", 50},
                    {"100 ms", 100},
                    {"200 ms", 200},
                    {"500 ms", 500},
                    {"1000 ms", 1000}},
                   true, 100);
            toggle("启动时连接屏幕", "auto_connect", true);
            break;
        }
        case 1:
            startupChoice();
            choiceRow("显示桌宠", {{"关闭", false}, {"开启", true}}, petWanted,
                      [this](QJsonValue value) { setPetVisible(value.toBool()); });
            choice("桌宠大小", "character_height",
                   {{"迷你 · 220", 220}, {"小号 · 310", 310}, {"中号 · 440", 440}, {"原大 · 620", 620}});
            toggle("锁定右下角", "lock_bottom_right");
            choice("窗口层级", "window_level", {{"置顶", "top"}, {"普通", "normal"}, {"置底", "bottom"}});
            choice("遇到全屏窗口", "fullscreen_behavior",
                   {{"隐藏", "hide"}, {"置底", "bottom"}, {"保持", "none"}});
            toggle("使用屏幕配色", "follow_device_palette");
            if (!cfg["follow_device_palette"].toBool(true)) {
                choice("主题", "theme_mode", {{"跟随系统", "system"}, {"浅色", "light"}, {"深色", "dark"}});
                choice("强调色", "accent_color", {{"莓果", "berry"}, {"雾蓝", "blue"}, {"松绿", "green"}});
            }
            break;
        case 2: {
            edit("称呼", "user_name");
            edit("接口地址", "api_base_url");
            edit("模型", "model");
            auto secret = new QLineEdit;
            secret->setEchoMode(QLineEdit::Password);
            secret->setAlignment(Qt::AlignRight);
            secret->setPlaceholderText(hasKey ? "已配置" : "输入 API Key");
            connect(secret, &QLineEdit::editingFinished, secret, [=] {
                if (!secret->text().trimmed().isEmpty()) {
                    send("set", {{"name", "api_key"}, {"value", secret->text().trimmed()}});
                    secret->clear();
                    secret->setPlaceholderText("已提交");
                }
            });
            row("API Key", secret);
            if (hasKey)
                rows->addWidget(button("清除保存的密钥", [this] {
                    if (QMessageBox::question(&settings, "密钥", "清除本机保存的密钥？") == QMessageBox::Yes)
                        send("set", {{"name", "api_key"}, {"value", ""}});
                }));
            number("温度", "temperature", 0, 2, 0.05);
            number("回复上限", "max_tokens", 64, 8192);
            number("上下文消息数", "context_message_limit", 1, 100);
            toggle("回忆相关旧对话", "recall_history");
            rows->addWidget(button("清空聊天记录", [this] {
                if (QMessageBox::question(&settings, "聊天记录", "永久清空聊天记录？") == QMessageBox::Yes)
                    send("clear");
            }));
            break;
        }
        case 3:
            if (!voiceAvailable) {
                row("语音资源", label("未安装", "muted"));
                break;
            }
            toggle("启用语音", "tts_enabled");
            number("语速调整", "tts_rate", -1, 1, 0.05);
            number("电脑音量", "tts_volume", 0, 1, 0.05);
            row("语音模型", label(voiceModel, "muted"));
            row("CPU 加速", label(acceleration, "muted"));
            row("播放位置", label(address->text().isEmpty() ? "电脑" : "歌词屏", "muted"));
            break;
        case 4:
            toggle("主动搭话", "active_enabled");
            if (voiceAvailable)
                toggle("主动时朗读", "active_voice");
            toggle("允许搭话时发送屏幕截图", "active_screen_enabled");
            edit("视觉模型", "vision_model");
            number("最短间隔（分钟）", "active_min_minutes", 1, 1440);
            number("最长间隔（分钟）", "active_max_minutes", 1, 1440);
            number("每日上限", "active_daily_limit", 1, 100);
            number("免打扰开始（时）", "quiet_start_hour", 0, 23);
            number("免打扰结束（时）", "quiet_end_hour", 0, 23);
            break;
        case 5:
            row("版本", label(version));
            row("界面", label("C++ · Qt " + QString(qVersion())));
            toggle("调试日志", "debug_enabled");
            rows->addWidget(button("打开使用帮助", [this] { showHelp(); }));
            break;
        }
        rows->addStretch();
    }
    void showSettings() {
        if (!initialized) {
            status->setText("正在加载设置");
            return;
        }
        if (!categories) {
            settings.setWindowTitle(petName + " · 设置");
            settings.resize(740, 530);
            auto layout = new QHBoxLayout(&settings);
            layout->setContentsMargins(16, 16, 16, 16);
            categories = new QListWidget;
            categories->setFixedWidth(155);
            categories->addItems({"歌词与同步", "桌宠与外观", "对话", "语音", "主动搭话", "关于"});
            layout->addWidget(categories);
            page = new QScrollArea;
            page->setWidgetResizable(true);
            page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            layout->addWidget(page);
            categories->setCurrentRow(0);
            connect(categories, &QListWidget::currentRowChanged, this, [this] { settingsPage(); });
        }
        settingsPage();
        settings.show();
        settings.raise();
        settings.activateWindow();
    }
    void showHelp() {
        if (!help.layout()) {
            help.setWindowTitle(petName + " · 帮助");
            help.resize(680, 510);
            auto layout = new QVBoxLayout(&help);
            auto tabs = new QTabWidget;
            layout->addWidget(tabs);
            auto add = [&](QString name, QString body) {
                auto view = new QTextBrowser;
                view->setHtml("<style>p,li{line-height:150%}h3{margin-top:18px}</style>" + body);
                tabs->addTab(view, name);
            };
            add("快速开始",
                R"(<h2>歌词同步</h2><ol><li>将电脑和屏幕连接到同一局域网。在屏幕的设置 → 文件管理中查看本机 IP。</li><li>在主窗口输入 IP，点击连接。打开 QQ 音乐并播放歌曲。</li><li>没有歌词时，在设置 → 歌词与同步中选择 QQ 音乐的 QRC 缓存目录。分目录存放请开启搜索子目录。</li></ol><h3>时间校准</h3><p>正偏移让歌词提前，负偏移让歌词延后。点击归零恢复。语言和步长在设置中选择，修改直接生效。</p><h3>开机自启</h3><p>在「设置 → 桌宠与外观」开启后，登录 Windows 时助手会进入托盘。助手会记住上次手动选择的桌宠显示状态。全屏时临时隐藏不会改变设置。移动程序目录后，请在新目录重新开启。如果 Windows 禁用了启动项，请在系统的「应用 → 启动」中允许 EX-Pet。</p><h3>窗口与托盘</h3><p>关闭或最小化主窗口会保留后台同步。全部收起隐藏桌宠和对话。单击托盘恢复助手，右键可完全退出。</p>)");
            add("桌宠与语音",
                QString("<h2>") + petName.toHtmlEscaped() + R"(</h2><p>在对话设置填入 API Key。点击桌宠展开对话，关闭锁定右下角后可拖动角色。右键打开菜单。</p><p>主动搭话不会打开窗口。连续两次搭话无人回应，会暂缓打扰。开启「回忆相关旧对话」后，手动聊天可额外发送最多三条相关用户原话给对话服务。允许屏幕截图后，主动搭话会把当前屏幕图像发给已配置的视觉模型。关闭该选项即停止发送。免打扰开始和结束相同时不限制时段。</p><p>本机 CPU 生成日语音频。填有设备地址时向歌词屏发送台词和语音，清空地址后使用电脑扬声器。设备音量可在屏幕「设置 → 系统 → 扬声器音量」调节，单句最长 40 秒。</p>)");
            add("Wi-Fi 文件",
                R"(<h2>管理内存卡</h2><p>打开屏幕设置 → 文件管理，开启 10 分钟远程管理。在电脑的 Wi-Fi 文件窗口输入六位连接码，刷新目录。仅在可信局域网操作，传输未加密。</p><p>支持上传、下载、改名和删除。不能覆盖同名文件。旧版音乐目录仍可管理，屏幕已移除本地播放器。</p><p>选择“首页壁纸”上传 JPG、PNG 或 BMP，电脑会自动居中裁剪为 1280 × 452。上传后在屏幕“设置 → 显示与省电 → 首页壁纸”点选使用。</p><p>请先备份原资源，替换字体或立绘后重启屏幕。USB 仅保留调试和烧录。缺少启动字体时使用读卡器恢复。</p>)");
            add("版本记录",
                R"(<h2>1.0.0　首个发布版本</h2><ul><li>C++ Qt 桌面界面，统一托盘、桌宠和歌词同步。</li><li>分层设置、即时保存和外接电源常亮。</li><li>低内存 CPU 语音与设备流式播放。</li><li>主动搭话保持原有窗口状态。</li><li>Wi-Fi 文件管理取代 USB 大容量存储。</li></ul>)");
        }
        help.show();
        help.raise();
        help.activateWindow();
    }

    QLineEdit *pin = nullptr;
    QComboBox *folder = nullptr;
    QListWidget *items = nullptr;
    QLabel *fileStatus = nullptr;
    QWidget *fileControls = nullptr;
    void fileBusy(bool busy, QString message) {
        if (!pin)
            return;
        fileControls->setEnabled(!busy);
        pin->setEnabled(!busy);
        folder->setEnabled(!busy);
        fileStatus->setText(message);
    }
    void fileRequest(QString action, Json extra = {}) {
        if (address->text().trimmed().isEmpty()) {
            fileStatus->setText("请在主窗口填写屏幕 IP");
            return;
        }
        if (pin->text().size() != 6) {
            pin->setFocus();
            fileStatus->setText("请填写屏幕上显示的六位连接码");
            return;
        }
        auto dir = folder->currentData().toString();
        extra.insert("folder", dir);
        extra.insert("pin", pin->text().toInt());
        if (action == "upload" && !extra.contains("paths")) {
            auto paths = QFileDialog::getOpenFileNames(
                &files, "上传文件", {},
                dir == "wallpapers" ? "首页壁纸 (*.jpg *.jpeg *.png *.bmp)" :
                dir == "musics" ? "音乐与歌词 (*.mp3 *.wav *.lrc *.json *.qrc)" : "所有文件 (*)");
            if (paths.isEmpty())
                return;
            extra.insert("paths", QJsonArray::fromStringList(paths));
            extra.insert("targets", Json());
            if (dir == "musics")
                action = "prepare";
        }
        if (action == "rename" || action == "remove" || action == "read") {
            if (!items->currentItem()) {
                fileStatus->setText("请选择文件");
                return;
            }
            auto name = items->currentItem()->text();
            extra.insert("name", name);
            if (action == "rename") {
                auto target = QInputDialog::getText(&files, "重命名", "新文件名", QLineEdit::Normal, name);
                if (target.isEmpty() || target == name)
                    return;
                if (dir == "wallpapers" && !target.endsWith(".bmp", Qt::CaseInsensitive))
                    target += ".bmp";
                extra.insert("target", target);
            } else if (action == "remove") {
                if (QMessageBox::warning(&files, "删除文件", "从 SD 卡永久删除「" + name + "」？",
                                         QMessageBox::Yes | QMessageBox::Cancel,
                                         QMessageBox::Cancel) != QMessageBox::Yes)
                    return;
            } else {
                auto dest = QFileDialog::getSaveFileName(&files, "下载到电脑", name);
                if (dest.isEmpty())
                    return;
                extra.insert("dest", dest);
            }
        }
        fileBusy(true, "正在处理…");
        extra.insert("action", action);
        send(action == "prepare" || action == "upload" ? action : "file", extra);
    }
    void showFiles() {
        if (!initialized)
            return;
        if (!pin) {
            files.resize(680, 490);
            files.setWindowTitle("Wi-Fi 文件管理");
            auto box = new QVBoxLayout(&files);
            auto bar = new QHBoxLayout;
            box->addLayout(bar);
            folder = new QComboBox;
            folder->addItem("桌宠", "pet");
            folder->addItem("首页壁纸", "wallpapers");
            folder->addItem("字体", "fonts");
            folder->addItem("时钟", "clocks/nixie");
            folder->addItem("旧版音乐与歌词", "musics");
            bar->addWidget(folder, 1);
            pin = new QLineEdit;
            pin->setEchoMode(QLineEdit::Password);
            pin->setMaxLength(6);
            pin->setPlaceholderText("六位连接码");
            pin->setValidator(new QIntValidator(0, 999999, pin));
            bar->addWidget(pin);
            auto refresh = button(
                "刷新",
                [this] {
                    if (pin->isEnabled())
                        fileRequest("list");
                },
                "primary");
            bar->addWidget(refresh);
            connect(pin, &QLineEdit::returnPressed, refresh, &QPushButton::click);
            items = new QListWidget;
            box->addWidget(items, 1);
            fileStatus = label("屏幕设置 → 文件管理 → 开启远程管理", "muted");
            box->addWidget(fileStatus);
            auto foot = new QHBoxLayout;
            box->addLayout(foot);
            fileControls = new QWidget;
            foot->addWidget(fileControls);
            auto actions = new QHBoxLayout(fileControls);
            actions->setContentsMargins(0, 0, 0, 0);
            for (auto entry : QStringList{"上传:upload", "下载:read", "重命名:rename", "删除:remove"}) {
                auto p = entry.split(':');
                actions->addWidget(button(p[0], [=] { fileRequest(p[1]); }));
            }
            foot->addStretch();
            foot->addWidget(button("取消传输", [this] { send("cancelUpload"); }));
            connect(folder, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
                items->clear();
                if (pin->text().size() == 6)
                    fileRequest("list");
            });
        }
        files.show();
        files.raise();
        files.activateWindow();
    }
    void message(QString who, QString value) {
        history->append("<p><b>" + who.toHtmlEscaped() + "</b><br>" +
                        value.toHtmlEscaped().replace("\n", "<br>") + "</p>");
        history->verticalScrollBar()->setValue(history->verticalScrollBar()->maximum());
    }
    void petUi() {
        chat.setWindowTitle(petName);
        chat.setObjectName("chat");
        chat.setAttribute(Qt::WA_TranslucentBackground);
        chat.resize(392, 330);
        auto outer = new QVBoxLayout(&chat);
        outer->setContentsMargins(0, 0, 0, 0);
        auto panel = new QFrame;
        panel->setObjectName("chatPanel");
        outer->addWidget(panel);
        auto layout = new QVBoxLayout(panel);
        layout->setContentsMargins(12, 10, 12, 12);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        bar->addWidget(new ChatTitle, 1);
        bar->addWidget(button("回放", [this] { send("replay"); }));
        bar->addWidget(button("停止", [this] { send("stop"); }));
        bar->addWidget(button("设置", [this] { showSettings(); }));
        auto closeChat = button(
            "×", [this] { chat.reject(); }, "chatClose");
        closeChat->setFixedSize(30, 30);
        closeChat->setToolTip("关闭对话");
        closeChat->setAccessibleName("关闭对话");
        bar->addWidget(closeChat);
        history->document()->setMaximumBlockCount(120);
        layout->addWidget(history);
        layout->addWidget(chatStatus);
        chatStatus->hide();
        auto composer = new QHBoxLayout;
        layout->addLayout(composer);
        composer->addWidget(input);
        input->setPlaceholderText("和" + petName + "说点什么……");
        submit = button(
            "发送",
            [this] {
                auto s = input->text().trimmed();
                if (s.isEmpty())
                    return;
                if (!hasKey) {
                    chatStatus->setText("请先在对话设置中填写 API Key");
                    chatStatus->show();
                    return;
                }
                input->clear();
                message(cfg["user_name"].toString(), s);
                submit->setEnabled(false);
                send("chat", {{"text", s}});
            },
            "primary");
        connect(input, &QLineEdit::returnPressed, submit, &QPushButton::click);
        composer->addWidget(submit);
        // QLineEdit emits returnPressed and lets the dialog process the same key.
        // No chat button should become the dialog's implicit Enter action.
        for (auto *b : chat.findChildren<QPushButton *>())
            b->setAutoDefault(false);
        connect(&chat, &QDialog::rejected, this, [this] { chatWanted = false; });
        pet.clicked = [this] { toggleChat(); };
        pet.context = [this] { menu.popup(QCursor::pos()); };
        pet.moved = [this] { placeChat(); };
        pet.dropped = [this] {
            setPet("window_x", pet.x());
            setPet("window_y", pet.y());
        };
        menu.addAction("打开同步助手", this, [this] { showMain(); });
        menu.addAction("显示 / 隐藏桌宠", this, [this] { togglePet(); });
        menu.addAction("桌宠对话", this, [this] { toggleChat(true); });
        menu.addAction("全部收起", this, [this] { collapse(); });
        menu.addSeparator();
        menu.addAction("设置", this, [this] { showSettings(); });
        menu.addAction("帮助", this, [this] { showHelp(); });
        menu.addAction("停止语音", this, [this] { send("stop"); });
        menu.addAction("退出", this, [this] { shutdown(); });
        tray.setIcon(qApp->windowIcon());
        tray.setToolTip(petName + " · EX桌宠");
        tray.setContextMenu(&menu);
        connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
            if (reason == QSystemTrayIcon::Trigger)
                showMain();
        });
        if (!testing || qApp->arguments().contains("--autostart"))
            tray.show();
        connect(&active, &QTimer::timeout, this, [this] {
            if (!testing && input->text().trimmed().isEmpty() && submit->isEnabled())
                send("tick");
        });
        connect(&foreground, &QTimer::timeout, this, [this] { refreshPet(); });
    }
    QString errorText(QString msg) {
        const QMap<QString, QString> messages = {
            {"access_denied", "连接码无效或授权已过期，请查看屏幕上的文件管理页"},
            {"file_busy", "文件正在使用或不可修改，请先停止播放该文件"},
            {"file_exists", "已存在同名文件，请先改名"},
            {"missing_file", "文件不存在，请刷新目录"},
            {"sd_unavailable", "SD 卡不可用"},
            {"invalid_file", "不支持该文件名或格式"}};
        for (auto i = messages.begin(); i != messages.end(); ++i)
            if (msg.endsWith(i.key()))
                return i.value();
        return msg;
    }
    void receive(Json m) {
        auto event = m["event"].toString(), msg = errorText(m["message"].toString());
        if (event == "init") {
            cfg = m["settings"].toObject();
            updateLogVisibility();
            initialized = true;
            voiceAvailable = m["voiceAvailable"].toBool();
            acceleration = m["cpu"].toString();
            voiceModel = m["voiceModel"].toString();
            hasKey = m["key"].toBool();
            theme();
            character();
            for (auto entry : m["history"].toArray()) {
                auto o = entry.toObject();
                message(o["role"] == "assistant" ? petName : cfg["user_name"].toString(),
                        o["content"].toString());
            }
            petWanted = prefs.value("auto_pet", true).toBool();
            refreshPet();
            linked = prefs.value("auto_connect", false).toBool() && !address->text().isEmpty();
            sync();
            active.start(30000);
            foreground.start(900);
            if (testing) {
                QTimer::singleShot(0, this, [this] {
                    const bool trayStart = qApp->arguments().contains("--autostart") &&
                                           QSystemTrayIcon::isSystemTrayAvailable();
                    if (isVisible() == trayStart || (trayStart && !tray.isVisible()))
                        qFatal("unexpected startup window state");
                    selfTest();
                });
            }
        } else if (event == "invalidAddress") {
            linked = false;
            address->setEnabled(true);
            linkButton->setText("连接");
        } else if (event == "address") {
            auto saved = m["address"].toString();
            if (saved != prefs.value("websocket_url").toString()) {
                prefs.setValue("websocket_url", saved);
                if (pin) {
                    pin->clear();
                    items->clear();
                }
            }
        } else if (event == "key") {
            hasKey = m["key"].toBool();
            if (settings.isVisible())
                settingsPage();
        } else if (event == "connection") {
            connectionStatus(m["code"].toString(), msg);
        } else if (event == "log") {
            log->appendPlainText(QTime::currentTime().toString("hh:mm:ss ") + msg);
        } else if (event == "media") {
            auto track = m["track"].toObject();
            auto title = track["title"].toString();
            song->setText(title.isEmpty()
                              ? "等待音乐播放"
                              : QFontMetrics(song->font()).elidedText(title, Qt::ElideRight, width() - 112));
            song->setToolTip(title);
            artist->setText(track["artist"].toString());
            auto pos = track["position_ms"].toInt(), duration = track["duration_ms"].toInt();
            progress->setValue(duration ? qBound(0, int(pos * 1000. / duration), 1000) : 0);
            elapsed->setText(clockText(pos) + "  /  " + clockText(duration));
            auto text = m["lines"].toArray();
            for (int i = 0; i < 5; i++) {
                lines[i]->setVisible(!m["bilingual"].toBool() || (i > 0 && i < 4));
                lines[i]->setText(i == 2 && !m["count"].toInt() ? "等待歌词" : text.at(i).toString());
            }
        } else if (event == "busy") {
            bool busy = m["busy"].toBool();
            submit->setEnabled(!busy);
            chatStatus->setText("正在思考…");
            chatStatus->setVisible(busy);
        } else if (event == "reply") {
            // A background reply may update an existing view but never changes visibility or focus.
            emotion = m["emotion"].toString();
            character();
            message(petName, m["text"].toString());
        } else if (event == "cleared")
            history->clear();
        else if (event == "play") {
            play(m["path"].toString(), m["volume"].toDouble());
        } else if (event == "silence") {
            silence();
        } else if (event == "capture" && !testing && cfg["active_screen_enabled"].toBool()) {
            auto screen = QGuiApplication::screenAt(QCursor::pos());
            Json data;
            if (screen) {
                auto shot = screen->grabWindow(0);
                if (shot.width() > 1600 || shot.height() > 1600)
                    shot = shot.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                QByteArray bytes;
                QBuffer buffer(&bytes);
                buffer.open(QIODevice::WriteOnly);
                if (shot.save(&buffer, "JPEG", 75))
                    data.insert("image", "data:image/jpeg;base64," + QString::fromLatin1(bytes.toBase64()));
            }
            send("active", data);
        } else if (event == "targets") {
            auto targets = m["targets"].toObject();
            for (auto it = targets.begin(); it != targets.end(); ++it) {
                auto name = QInputDialog::getText(&files, "QRC 配套歌曲",
                                                  QFileInfo(it.key()).fileName() + " 对应的歌曲名",
                                                  QLineEdit::Normal, it.value().toString());
                if (name.isEmpty()) {
                    fileBusy(false, "已取消");
                    return;
                }
                it.value() = name;
            }
            fileRequest("upload", {{"paths", m["paths"]}, {"targets", targets}});
        } else if (event == "files") {
            items->clear();
            for (auto item : m["items"].toArray())
                items->addItem(item.toString());
            fileBusy(false, QString("%1 个文件").arg(items->count()));
        } else if (event == "progress")
            fileStatus->setText(msg);
        else if (event == "uploaded") {
            fileBusy(false, msg);
            fileRequest("list");
        } else if (event == "fileError")
            fileBusy(false, msg);
        else if (event == "error") {
            if (pin && !pin->isEnabled())
                fileBusy(false, msg);
            showStatus(msg);
            log->appendPlainText(msg);
            chatStatus->setText(msg);
            chatStatus->show();
            submit->setEnabled(true);
        }
        if (testing && (event == "error" || event == "synthesized" || event == "connection" || event == "play")) {
            if (event == "play") {
                m = {{"event", "play"}, {"model", voiceModel},
                     {"active", player && player->state() == QAudio::ActiveState},
                     {"rate", player ? player->format().sampleRate() : 0}};
            }
            QFile out(root + "/.cache/native-result.txt");
            out.open(QIODevice::WriteOnly | QIODevice::Append);
            out.write(QJsonDocument(m).toJson(QJsonDocument::Compact) + "\n");
            if (event == "synthesized")
                testVoice();
            else if (event == "error")
                QTimer::singleShot(0, this, [this] {
                    shutdown();
                    QCoreApplication::exit(1);
                });
        }
    }

    int testIndex = 0;
    void testVoice() {
        if (!voiceAvailable) {
            shutdown();
            return;
        }
        const QStringList texts = {"おかえり。今日も一日、お疲れさま。",
                                   "ねえ、少し休憩しない？温かいお茶を用意したから、一緒にゆっくりしようよ。",
                                   "窓の外を見て。雨が上がって、空にきれいな虹が出ているよ。今日は少し遠回り"
                                   "して、駅のそばにある小さな花屋さんまで、一緒に歩いてみない？"};
        QTimer::singleShot(550, this, [this, texts] {
            if (testIndex == 4) {
                shutdown();
                return;
            }
            auto phrase = testIndex == 3 ? texts[2].repeated(3) : texts[testIndex];
            ++testIndex;
            send("testVoice", {{"text", phrase}});
        });
    }
    bool testChatEnter() {
        // Exercise the actual dialog's key propagation without sending a network request.
        auto service = std::move(backend);
        const bool savedKey = hasKey;
        hasKey = true;
        QStringList clicks;
        QObject scope;
        for (auto *b : chat.findChildren<QPushButton *>())
            connect(b, &QPushButton::clicked, &scope, [&, b] { clicks << b->text(); });
        auto press = [&](int key) {
            QKeyEvent event(QEvent::KeyPress, key, key == Qt::Key_Enter ? Qt::KeypadModifier : Qt::NoModifier, "\r");
            QApplication::sendEvent(input, &event);
        };
        input->setText("测试回车发送");
        press(Qt::Key_Return);
        const bool sent = input->text().isEmpty() && !submit->isEnabled() && clicks == QStringList{"发送"};
        input->setText("下一条");
        press(Qt::Key_Return);
        const bool pending = input->text() == "下一条" && clicks.size() == 1;
        submit->setEnabled(true);
        press(Qt::Key_Enter);
        const bool keypad = input->text().isEmpty() && !submit->isEnabled() && clicks == QStringList{"发送","发送"};
        submit->setEnabled(true);
        const auto before = history->toPlainText();
        press(Qt::Key_Return);
        const bool empty = history->toPlainText() == before && !clicks.contains("回放");
        clicks.clear();
        for (auto *b : chat.findChildren<QPushButton *>()) {
            if (b->text() == "回放") {
                b->click();
                break;
            }
        }
        hasKey = savedKey;
        backend = std::move(service);
        return sent && pending && keypad && empty && clicks == QStringList{"回放"};
    }
    void selfTest() {
        if (chat.windowTitle() != petName || !windowTitle().startsWith(petName))
            qFatal("character name mismatch");
        if (!QSslSocket::supportsSsl())
            qFatal("missing TLS backend");
        if ((voiceAvailable && !acceleration.endsWith("（自动）")) || cfg["model"].toString().isEmpty() ||
            !cfg.contains("active_enabled"))
            qFatal("missing engine or settings");
        auto checkVisibility = [this](bool expected) {
            QSettings saved("LyricsScreenTests", "SyncAssistant");
            if (petWanted != expected || saved.value("auto_pet", !expected).toBool() != expected)
                qFatal("desktop pet visibility not persisted");
        };
        if (qApp->arguments().contains("--autostart")) {
            checkVisibility(false);
            if (pet.isVisible() || chat.isVisible()) qFatal("hidden pet shown at login");
            togglePet();
        } else if (!petWanted) {
            qFatal("desktop pet should be visible by default");
        }
        togglePet();
        checkVisibility(false);
        togglePet();
        checkVisibility(true);
        collapse();
        checkVisibility(false);
        receive({{"event", "reply"}, {"active", true}, {"text", "测试"}, {"emotion", "happy"}});
        if (pet.isVisible() || chat.isVisible())
            qFatal("active reply opened windows");
        checkVisibility(false);
        adjust(1);
        if (prefs.value("offset_ms").toInt() != 100)
            qFatal("offset setting");
        adjust(0);
        showMain();
        connectionStatus("connected", "已连接 ws://127.0.0.1/ws · 正在同步");
        if (status->text() != "已连接" || !status->toolTip().isEmpty() || status->y() >= address->y())
            qFatal("unexpected connection header");
        connectionStatus("idle", "等待连接屏幕");
        if (logButton->isVisible() || log->isVisible()) qFatal("log visible by default");
        setPet("debug_enabled", true);
        if (!logButton->isVisible() || log->isVisible()) qFatal("log toggle missing");
        logButton->click();
        if (!log->isVisible()) qFatal("log did not expand");
        setPet("debug_enabled", false);
        if (logButton->isVisible() || log->isVisible()) qFatal("disabled log still visible");
        toggleChat(true);
        if (GetWindowLongPtrW(reinterpret_cast<HWND>(chat.winId()), GWL_STYLE) & WS_CAPTION)
            qFatal("chat has a native caption");
        if (!testChatEnter()) {
            QTimer::singleShot(0, this, [] { QCoreApplication::exit(2); });
            return;
        }
        chat.findChild<QPushButton *>("chatClose")->click();
        refreshPet();
        if (chat.isVisible() || chatWanted || !petWanted)
            qFatal("chat close changed pet state or reopened the chat");
        checkVisibility(true);
        toggleChat(true);
        showSettings();
        for (int i = 0; i < categories->count(); i++)
            categories->setCurrentRow(i);
        categories->setCurrentRow(1);
        auto startupButton = [this](const QString &expected) {
            auto buttons = page->widget()->findChildren<QPushButton *>();
            if (buttons.size() < 6 || !buttons.first()->text().startsWith(expected))
                qFatal("unexpected startup status");
            return buttons.first();
        };
        auto selectStartup = [this, &startupButton](const QString &expected, bool on) {
            startupButton(expected)->click();
            auto options = page->widget()->findChildren<QPushButton *>();
            if (options.size() != 3) qFatal("startup options missing");
            options[on ? 2 : 1]->click();
        };
        selectStartup("关闭", true);
        const QString command = "\"" + QDir::toNativeSeparators(root + "/ex-pet.exe") + "\" --autostart";
        if (prefs.value("Run/EX-Pet").toString() != command) qFatal("invalid startup command");
        startupButton("开启");
        prefs.setValue("Run/EX-Pet", "\"C:\\Old Folder\\ex-pet.exe\" --autostart");
        prefs.sync();
        settingsPage();
        selectStartup("其他目录", true);
        if (prefs.value("Run/EX-Pet").toString() != command) qFatal("startup path not updated");
        selectStartup("开启", false);
        if (prefs.contains("Run/EX-Pet")) qFatal("startup entry not removed");
        startupButton("关闭");
        for (bool visible : {false, true}) {
            page->widget()->findChildren<QPushButton *>()[1]->click();
            page->widget()->findChildren<QPushButton *>()[visible ? 2 : 1]->click();
            checkVisibility(visible);
            if (chatWanted || chat.isVisible()) qFatal("visibility change reopened chat");
        }
        toggleChat(true);
        page->widget()->findChildren<QPushButton *>()[2]->click();
        auto options = page->widget()->findChildren<QPushButton *>();
        if (options.size() != 5)
            qFatal("choice detail missing");
        options[1]->click();
        if (cfg["character_height"].toInt() != 220)
            qFatal("setting not applied");
        const bool follow = cfg["follow_device_palette"].toBool(true);
        cfg["follow_device_palette"] = true;
        theme();
        if (!qApp->styleSheet().contains(QColor::fromRgb(device_palette::background).name()))
            qFatal("screen palette missing");
        cfg["follow_device_palette"] = false;
        theme();
        if (qApp->styleSheet().contains(QColor::fromRgb(device_palette::background).name()))
            qFatal("custom palette missing");
        cfg["follow_device_palette"] = follow;
        theme();
        showHelp();
        showFiles();
        if (folder->findData("wallpapers") < 0) qFatal("wallpaper upload missing");
        QTimer::singleShot(1300, this, [this] {
            grab().save(root + "/.cache/native-home.png");
            chat.grab().save(root + "/.cache/native-chat.png");
            settings.grab().save(root + "/.cache/native-settings.png");
            help.grab().save(root + "/.cache/native-help.png");
            files.grab().save(root + "/.cache/native-files.png");
            testVoice();
        });
    }

  public:
    Assistant() : prefs(testing ? "LyricsScreenTests" : "LyricsScreen", "SyncAssistant") {
        if (testing) {
            prefs.clear();
            // Test the default on manual launch and a previously hidden pet at login.
            if (qApp->arguments().contains("--autostart"))
                prefs.setValue("auto_pet", false);
            QFile::remove(root + "/.cache/native-result.txt");
        }
        mainUi();
        petUi();
        theme();
        backend = std::make_unique<Service>(root, testing, [this](Json event) { receive(event); });
        backend->init();
        if (testing)
            QTimer::singleShot(190000, this, [this] { qFatal("self-test timeout"); });
    }
    void shutdown() {
        if (closing)
            return;
        closing = true;
        active.stop();
        foreground.stop();
        tray.hide();
        silence();
        backend.reset();
        qApp->quit();
    }
    void restore() { showMain(); }
    void closeEvent(QCloseEvent *event) override {
        if (QSystemTrayIcon::isSystemTrayAvailable() && !closing) {
            hide();
            event->ignore();
        } else
            shutdown();
    }
    void changeEvent(QEvent *event) override {
        if (event->type() == QEvent::WindowStateChange && isMinimized() &&
            QSystemTrayIcon::isSystemTrayAvailable())
            hide();
        QWidget::changeEvent(event);
    }
};

int main(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=gdi");
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationVersion(version);
    root = QDir::cleanPath(app.applicationDirPath() + "/..");
    petName = builtinName;
    assets = ":/builtin/resources/assets";
    app.setWindowIcon(QIcon(assets + "/icon.png"));
    testing = app.arguments().contains("--self-test");
    if (testing)
        QDir().mkpath(root + "/.cache");
    QString instance = testing ? "LyricsScreen.NativeTest" : "LyricsScreen.SyncAssistant.v1";
    const bool autostart = app.arguments().contains("--autostart");
    QLocalSocket socket;
    socket.connectToServer(instance);
    if (socket.waitForConnected(250)) {
        if (!autostart) {
            socket.write("show");
            socket.waitForBytesWritten(300);
        }
        return 0;
    }
    QLocalServer server;
    if (!server.listen(instance))
        return 1;
    Assistant window;
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (auto s = server.nextPendingConnection()) {
            auto receive = [s, &window] {
                if (s->bytesAvailable() < 4) return;
                if (s->read(4) == "show") window.restore();
                s->disconnectFromServer();
            };
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QLocalSocket::readyRead, &window, receive);
            receive();
            if (s->state() == QLocalSocket::UnconnectedState) s->deleteLater();
        }
    });
    if (!autostart || !QSystemTrayIcon::isSystemTrayAvailable())
        window.show();
    return app.exec();
}
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return main(__argc, __argv); }
