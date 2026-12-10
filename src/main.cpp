#include <QApplication>
#include <QFont>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QWindow>
#include <QQmlContext>
#include <QStandardPaths>
#include <QDir>
#include <QTimer>

#include "core/Logger.h"
#include "core/ConfigManager.h"
#include "core/AppIndexer.h"
#include "core/FileEventDispatcher.h"
#include "core/FileIndex.h"
#include "core/FileScanner.h"
#include "core/FileWatcher.h"
#include "core/inbox/IDownloadSource.h"
#include "core/inbox/ImSource.h"
#include "core/inbox/IngestEngine.h"
#include "core/inbox/TrackingEngine.h"
#include "database/HistoryDatabase.h"
#include "database/DownloadsDatabase.h"
#include "database/TodoDatabase.h"
#include "database/NotesDatabase.h"
#include "database/ClipboardDatabase.h"
#include "ui/TrayManager.h"
#include "core/HotkeyManager.h"
#include "ui/AppBridge.h"
#include "ui/PanelBridge.h"
#include "ui/PluginBridge.h"
#include "ui/InboxBridge.h"
#include "ui/AuthBridge.h"
#include "ui/SecurityBridge.h"
#include "ui/MetricsBridge.h"
#include "core/plugin/PluginCatalog.h"
#include "core/plugin/PluginInstaller.h"
#include "core/plugin/PluginLoader.h"
#include "core/plugin/PluginManager.h"
#include "core/plugin/PluginRegistry.h"
#include "ui/SyncBridge.h"
#include "core/net/AccountClient.h"
#include "ui/AccountBridge.h"

// CMake 通过 target_compile_definitions 注入（project VERSION）
#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

int main(int argc, char *argv[])
{
    // 走 Fusion 样式：Windows11 原生样式自己画浅色控件底、基本无视 palette，
    // 深色主题下会变成"白底浅字"。Fusion 是纯 QML 自绘，完全跟随窗口 palette。
    QQuickStyle::setStyle(QStringLiteral("Fusion"));

    // Required by QStandardPaths::AppConfigLocation (used by ConfigManager)
    // --instance <名字>：同机跑第二个实例时用。配置/数据库/日志目录随应用名分开，
    // 于是两台"设备"能在只有一台电脑的场合互相同步（答辩演示常用）。
    QApplication::setApplicationName("Assistant");
    for (int i = 1; i + 1 < argc; ++i) {
        if (qstrcmp(argv[i], "--instance") == 0) {
            QApplication::setApplicationName(QStringLiteral("Assistant-")
                                             + QString::fromLocal8Bit(argv[i + 1]));
        }
    }
    QApplication::setOrganizationName("AssistantTeam");
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));

    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);

    // UI 改版：统一默认字体。QML 里大多显式写了 font.family，但菜单、对话框、
    // 原生控件仍会读 QGuiApplication::font；不设的话 Win10/Win11 的默认字号不一致。
    {
        QFont uiFont(QStringLiteral("Segoe UI Variable Text"));
        uiFont.setPointSize(10);
        app.setFont(uiFont);
    }

    // ---- config (load before anything that needs it) ----
    ConfigManager config;
    AuthBridge auth;
    config.load();

    // ---- logging (init after config so we can read logLevel) ----
    QString logDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                     + "/logs";
    Logger::init(logDir.toStdString(), config.logLevel().toStdString());
    Logger::get().info("Assistant v{} starting", APP_VERSION);
    Logger::get().info("argv: {}", QCoreApplication::arguments().join(QLatin1Char(' ')).toStdString());

    // ---- database ----
    HistoryDatabase historyDb;
    QString dbPath = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                     + "/history.db";
    historyDb.open(dbPath);

    // ---- Phase 3 databases (Step 2) ----
    const QString dbDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    TodoDatabase todoDb;      todoDb.open(dbDir + "/todo.db");
    NotesDatabase notesDb;    notesDb.open(dbDir + "/notes.db");
    ClipboardDatabase clipDb; clipDb.open(dbDir + "/clipboard.db");

    PanelBridge panel;
    panel.setTodoDatabase(&todoDb);
    panel.setNotesDatabase(&notesDb);
    panel.setClipboardDatabase(&clipDb);
    panel.startClipboardMonitor();

    AppBridge    backend;
    backend.setHistoryDatabase(&historyDb);

    // ---- 设备同步（联网功能）----
    // 桥独立于 PanelBridge，避免把主面板桥变成上帝对象；
    // 具体通道与工作线程都在 SyncBridge 内部按需创建。
    SyncBridge syncBridge;
    syncBridge.setConfigManager(&config);
    syncBridge.init(dbDir + "/sync.db");

    // ---- 账号（A8）：只做身份与设备名册，不参与同步传输 ----
    // 凭据用 DPAPI 加密后落 account.bin，只绑定当前 Windows 用户。
    Account::TokenStore accountStore(dbDir + "/account.bin");
    Account::Client     accountClient;
    accountClient.setTokenStore(&accountStore);
    accountClient.useBundledCa();
    accountClient.setServerUrl(QUrl(qEnvironmentVariable(
        "ASSISTANT_ACCOUNT_URL", "https://223.4.210.31:8443")));
    AccountBridge accountBridge(&accountClient, config.syncPort());

    // ---- 下载接管（Phase C：收件箱）----
    // 权威库：downloads.db（独立连接 `downloads`）。收件箱是索引根之一，
    // 所以接管后的文件能被搜索到；引擎只在新下载上工作，绝不搬历史文件。
    DownloadsDatabase downloadsDb;
    downloadsDb.open(dbDir + "/downloads.db");

    BrowserSource browserSource;
    IngestEngine  ingest(&downloadsDb);
    ingest.setSource(&browserSource);
    ingest.setBoxPath(config.inboxPath());
    ingest.setEnabled(config.inboxEnabled());
    ingest.setSettleMs(config.inboxSettleMs());

    DownloadRules downloadRules;
    downloadRules.load(config.inboxRules());
    ingest.setRules(downloadRules);
    ingest.setAutoOrganize(config.inboxAutoOrganize());

    // IM 源（S11）：目录由用户显式配置，默认关闭；每个目录递归监听。
    // 独立引擎共享 downloads.db / box / 规则；收件箱对账只由 browser 引擎负责。
    ImSource     imSource(config.imDirs());
    IngestEngine imIngest(&downloadsDb);
    imIngest.setSource(&imSource);
    imIngest.setBoxPath(config.inboxPath());
    imIngest.setEnabled(config.inboxEnabled() && config.imEnabled());
    imIngest.setAutoReconcileBox(false);
    imIngest.setRules(downloadRules);
    imIngest.setAutoOrganize(config.inboxAutoOrganize());

    // ---- app indexer (Step 5): register launchable Start Menu apps ----
    for (const AppIndexer::Entry &app : AppIndexer::scan())
        backend.addApp(app.name, app.path);

    // ---- file indexer（A7 起只有 v2 一条实现） ----
    // v2 = FileIndex 门面 + 后台扫描（FileScanner + FileIndexDatabase 差量）+ A6 冷启动。
    // 旧 FileSearcher 已从产品路径删除，只剩测试里的对照实现。
    FileIndex fileIndex;
    fileIndex.setDatabasePath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                              + QStringLiteral("/file_index.db"));
    fileIndex.setEntryLimit(config.fileIndexHardLimitEntries());
    // Phase B：治理三件套必须在 startAsync() 之前注入 —— 扫描 worker 拿到的是拷贝。
    fileIndex.setClassifier(config.fileClassifier());
    fileIndex.setExcludeRules(config.excludeRules());
    fileIndex.setKindFilter(config.kindFilter());
    // 收件箱也是索引根：接管后立刻能搜到（`:dl` / `in:box` 由路径段匹配）
    {
        QStringList roots = FileScanner::defaultRoots();
        const QString inboxPath = config.inboxPath();
        if (!inboxPath.isEmpty() && !roots.contains(inboxPath))
            roots.append(inboxPath);
        fileIndex.setRoots(roots);
    }
    backend.setFileIndex(&fileIndex);

    // S10 去向追踪接管 box 幽灵条目：先尝试 FileId / quickSig 反查，再落 Unknown
    ingest.setAutoReconcileBox(false);
    TrackingEngine tracking(&downloadsDb, &fileIndex);
    tracking.setBoxPath(config.inboxPath());
    tracking.setWindowMs(config.inboxTrackingWindowSec() * 1000);

    // 设置页改白名单 → 立即生效（查询期过滤，不重建快照、不扫盘）
    QObject::connect(&config, &ConfigManager::fileKindFilterChanged, &app, [&] {
        fileIndex.setKindFilter(config.kindFilter());
    });
    // 工程策略是采集规则，必须重扫；refresh() 在后台线程完成，不卡界面
    QObject::connect(&config, &ConfigManager::fileProjectPolicyChanged, &app, [&] {
        fileIndex.setExcludeRules(config.excludeRules());
        fileIndex.refresh();
    });

    // A5b：扫描完之后接上增量事件源。
    FileEventDispatcher fileEvents;
    FileEventDispatcher downloadEvents;
    FileEventDispatcher trackingEvents;
    FileWatcher         fileWatcher;
    fileIndex.setEventSource(&fileEvents);
    ingest.setEventSource(&downloadEvents);
    imIngest.setEventSource(&downloadEvents);
    tracking.setEventSource(&trackingEvents);
    QObject::connect(&fileWatcher, &FileWatcher::batchReady,
                     [&fileEvents, &downloadEvents, &trackingEvents](const QVector<FileSystemEvent> &batch) {
                         // 同一个 watcher、三个消费者：索引 / 接管 / 去向，互不认识
                         fileEvents.publish(batch);
                         downloadEvents.publish(batch);
                         trackingEvents.publish(batch);
                     });

    QStringList watchRoots = fileIndex.roots();
    for (const QString &extra : config.inboxExtraWatchDirs()) {
        if (!extra.isEmpty() && !watchRoots.contains(extra))
            watchRoots.append(extra);   // 只监听、不索引（tracking.extraWatchDirs）
    }
    if (config.inboxEnabled() && config.imEnabled()) {
        for (const IDownloadSource::WatchRoot &root : imSource.roots()) {
            if (!watchRoots.contains(root.dir))
                watchRoots.append(root.dir);
        }
    }

    // 顺序有讲究：先让 IngestEngine 建好收件箱目录，否则 FileWatcher 会跳过不存在的根、
    // FileIndex 首次扫描也会漏掉 box（收件箱文件就搜不到）。
    ingest.start();                  // 双对账（journal intent + box 幽灵条目）+ 建 box
    imIngest.start();                // IM 源（共享 box，只做接管，不做 box 对账）
    fileIndex.startAsync();          // 放在 engine.load() 之前，但不再阻塞
    fileWatcher.start(watchRoots);
    tracking.start();                // 去向追踪（实时 + 索引就绪后的离线反查）

    // 设置页切换接管开关 / 路径
    QObject::connect(&config, &ConfigManager::inboxChanged, &app, [&] {
        ingest.setEnabled(config.inboxEnabled());
        ingest.setBoxPath(config.inboxPath());
        ingest.setSettleMs(config.inboxSettleMs());
        ingest.setAutoOrganize(config.inboxAutoOrganize());
        imIngest.setEnabled(config.inboxEnabled() && config.imEnabled());
        imIngest.setBoxPath(config.inboxPath());
        imIngest.setAutoOrganize(config.inboxAutoOrganize());
    });
    QObject::connect(&config, &ConfigManager::imChanged, &app, [&] {
        // 目录变化需要重启才能重建 watcher；开关可以立即生效
        imIngest.setEnabled(config.inboxEnabled() && config.imEnabled());
    });
    QObject::connect(&config, &ConfigManager::inboxRulesChanged, &app, [&] {
        DownloadRules rules;
        rules.load(config.inboxRules());
        ingest.setRules(rules);
        ingest.setAutoOrganize(config.inboxAutoOrganize());
        imIngest.setRules(rules);
        imIngest.setAutoOrganize(config.inboxAutoOrganize());
    });

    Logger::get().info("FileIndex: engine = v2（硬上限 {} 条）",
                       config.fileIndexHardLimitEntries());

    TrayManager   tray;

    // 对端投递的文件收进收件箱后弹一条托盘通知
    QObject::connect(&syncBridge, &SyncBridge::filesReceived,
                     &tray, [&tray](int count, const QString &inboxDir) {
        if (count <= 0)
            return;
        tray.notify(QStringLiteral("收到 %1 个文件").arg(count),
                    QStringLiteral("收件箱：") + inboxDir);
    });
    // 接管成功后弹一条托盘通知（Phase C；IM 源同样）
    const auto notifyCaptured = [&tray](int, const QString &name, qint64 size) {
        const QString sizeText = size >= 1024 * 1024
                                     ? QStringLiteral("%1 MB").arg(size / (1024.0 * 1024.0), 0, 'f', 1)
                                     : QStringLiteral("%1 KB").arg(size / 1024.0, 0, 'f', 1);
        tray.notify(QStringLiteral("已接管 %1").arg(name),
                    sizeText + QStringLiteral(" · 已放入收件箱"));
    };
    QObject::connect(&ingest, &IngestEngine::captured, &tray, notifyCaptured);
    QObject::connect(&imIngest, &IngestEngine::captured, &tray, notifyCaptured);
    HotkeyManager hotkey;

    // 设置页改热键需要（先注册失败要能回滚，见 PanelBridge::applyHotkey）
    panel.setConfigManager(&config);
    panel.setHotkeyManager(&hotkey);

    // QML 警告默认走 stderr / OutputDebugString；WIN32 程序没有控制台，
    // 加载失败会变成"窗口不出现但不报错"。接进日志才查得到。
    const auto logQmlWarnings = [](QQmlApplicationEngine *eng, const char *tag) {
        QObject::connect(eng, &QQmlApplicationEngine::warnings,
                         [tag](const QList<QQmlError> &warnings) {
                             for (const QQmlError &warning : warnings) {
                                 Logger::get().error("QML[{}]: {}", tag,
                                                     warning.toString().toStdString());
                             }
                         });
    };

    QQmlApplicationEngine engine;
    logQmlWarnings(&engine, "search");

    // ---- expose objects to QML ----
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("config",  &config);
    engine.rootContext()->setContextProperty("auth",    &auth);
    engine.rootContext()->setContextProperty("appVersion", QCoreApplication::applicationVersion());
    engine.load(QUrl(QStringLiteral("qrc:/qml/MainWindow.qml")));

    if (engine.rootObjects().isEmpty())
        return -1;

    QObject *rootObject = engine.rootObjects().first();
    QWindow *window = qobject_cast<QWindow *>(rootObject);

    // ---- C++ signal/slot wiring ----

    // Tray "Show/Hide" → toggle window via bridge
    QObject::connect(&tray, &TrayManager::toggleWindowRequested,
                     &backend, &AppBridge::toggleWindow);

    // Tray "Quit" → exit application
    QObject::connect(&tray, &TrayManager::quitRequested,
                     qApp, &QApplication::quit);

    // Global hotkey → toggle window via bridge
    QObject::connect(&hotkey, &HotkeyManager::hotkeyPressed,
                     &backend, &AppBridge::toggleWindow);

    // Window hidden → persist position
    QObject::connect(&backend, &AppBridge::visibleChanged, [&]() {
        if (!backend.isVisible() && window) {
            config.saveWindowPosition(window->position().x(),
                                      window->position().y());
        }
    });

    // Register global hotkey (from config, not hardcoded)
    void *hwnd = nullptr;
    if (window)
        hwnd = reinterpret_cast<void *>(window->winId());

    if (hwnd) {
        hotkey.registerHotkey(config.hotkeyModifiers(),
                              config.hotkeyKey(),
                              hwnd);
        app.installNativeEventFilter(&hotkey);
    }

    // Restore window position (if previously saved)
    if (config.windowX() >= 0 && config.windowY() >= 0) {
        window->setPosition(config.windowX(), config.windowY());
    }

    // ---- plugin subsystem (插件市场 M0：本地插件管理) ----
    // 装配点是唯一的：四个能力模块彼此不认识，只有 PluginManager 持有它们。
    PluginRegistry pluginRegistry;
    {
        QString warning;
        if (!pluginRegistry.load(&warning)) {
            // Not fatal: the app runs without plugins, the market page just stays empty.
            Logger::get().error("Plugins: cannot prepare {}",
                                pluginRegistry.rootDir().toStdString());
        } else if (!warning.isEmpty()) {
            Logger::get().warn("Plugins: {}", warning.toStdString());
        }
    }

    PluginLoader    pluginLoader;
    PluginCatalog   pluginCatalog(&pluginRegistry);
    PluginInstaller pluginInstaller(&pluginRegistry);
    PluginManager   pluginManager(&pluginRegistry, &pluginLoader);
    PluginBridge    pluginBridge(&pluginManager);

    pluginManager.setInstaller(&pluginInstaller);
    pluginManager.setCatalog(&pluginCatalog);

    // 市场索引地址。默认留空 = 只用内置 seed：离线也能看到内容，答辩现场不怕断网。
    // 想接真服务器：设环境变量 ASSISTANT_MARKET_URL 指向一个 index.json。
    pluginCatalog.setMarketUrl(qEnvironmentVariable("ASSISTANT_MARKET_URL"));

    // ---- 插件 → 搜索框（M4 × A7）----
    // 插件可以贡献 `search.providers`；PluginManager 把贡献包成 ISearchProvider，
    // 这里整体推给 AppBridge 的 k-way merge。插件卸载/停用后列表自动变短。
    auto syncPluginSearchProviders = [&]() {
        backend.setPluginProviders(pluginManager.searchProviders());
    };
    QObject::connect(&pluginManager, &PluginManager::searchProvidersChanged,
                     &backend, syncPluginSearchProviders);
    syncPluginSearchProviders();   // 启动时可能已有插件在注册（加载顺序靠后，这里先置空）

    InboxBridge inboxBridge(&downloadsDb, &ingest);
    inboxBridge.setTodoDatabase(&todoDb);
    inboxBridge.setClipboardDatabase(&clipDb);
    inboxBridge.setTrackingEngine(&tracking);
    QObject::connect(&tracking, &TrackingEngine::changed, &inboxBridge, &InboxBridge::refresh);
    QObject::connect(&imIngest, &IngestEngine::changed, &inboxBridge, &InboxBridge::refresh);

    // ---- main panel window (Phase 3 Step 1) ----
    // 常驻主面板：独立 engine，初始隐藏，由 🏠 按钮 / 托盘菜单触发显示。
    MetricsBridge metricsBridge(dbDir);
    SecurityBridge security;
    QQmlApplicationEngine panelEngine;
    logQmlWarnings(&panelEngine, "panel");
    panelEngine.rootContext()->setContextProperty("config", &config);
    panelEngine.rootContext()->setContextProperty("auth", &auth);
    // 主面板也要用 backend：设置页「重建文件索引」是 AppBridge 的 Q_INVOKABLE
    panelEngine.rootContext()->setContextProperty("backend", &backend);
    panelEngine.rootContext()->setContextProperty("panel", &panel);
    panelEngine.rootContext()->setContextProperty("sync", &syncBridge);
    panelEngine.rootContext()->setContextProperty("account", &accountBridge);
    panelEngine.rootContext()->setContextProperty("inbox", &inboxBridge);
    panelEngine.rootContext()->setContextProperty("metrics", &metricsBridge);
    panelEngine.rootContext()->setContextProperty("security", &security);
    panelEngine.rootContext()->setContextProperty("appVersion", QCoreApplication::applicationVersion());

    // Must be registered BEFORE the QML loads: MainPanel binds `pluginApi` to
    // `plugins` at creation time and falls back to mock data when it is absent.
    panelEngine.rootContext()->setContextProperty("plugins", &pluginBridge);
    pluginManager.setEngine(&panelEngine);

    panelEngine.load(QUrl(QStringLiteral("qrc:/qml/MainPanel.qml")));
    if (panelEngine.rootObjects().isEmpty())
        Logger::get().error("MainPanel.qml 加载失败：rootObjects 为空");
    // 安全中心首屏不抢启动：延迟刷新；Python 缺失时静默降级。
    QTimer::singleShot(800, &security, &SecurityBridge::refresh);

    // Plugins load after the engine exists but before the window is shown, so the
    // navigation list is complete on first paint instead of popping in later.
    // A failing plugin is recorded as its own problem and never blocks the rest.
    pluginManager.setDark(config.theme() == QLatin1String("dark"));
    pluginManager.loadEnabledAtStartup();

    QWindow *panelWindow = nullptr;
    if (!panelEngine.rootObjects().isEmpty())
        panelWindow = qobject_cast<QWindow *>(panelEngine.rootObjects().first());

    // 🏠 按钮 / 托盘「主面板」 → 显示主面板 + 隐藏搜索浮窗
    // （第二个实例抢不到全局热键，托盘菜单是它打开主面板的唯一入口）
    auto showMainPanel = [&]() {
        Logger::get().info("showMainPanel: window={} visible={}",
                           panelWindow != nullptr,
                           panelWindow ? panelWindow->isVisible() : false);
        if (panelWindow) {
            panelWindow->show();
            panelWindow->raise();
            panelWindow->requestActivate();
        }
        backend.hideWindow();
    };
    QObject::connect(&backend, &AppBridge::mainPanelRequested, &app, showMainPanel);
    QObject::connect(&tray, &TrayManager::mainPanelRequested, &app, showMainPanel);

    // 调试开关：带 --show-panel 启动时立即弹主面板（界面检查/截图用）；
    // 附加 --page=N 可直接打开指定页（0 待办 / 1 记事本 / 2 剪贴板 / 3 最近下载 /
    // 4 设备同步 / 5 数据看板 / 6 设置 / 7 插件市场 / 8 安全中心）。主面板导航用 key，不再用索引。
    if (qApp->arguments().contains(QStringLiteral("--show-panel"))) {
        Logger::get().info("--show-panel：400ms 后显示主面板（panelWindow={}）",
                           panelWindow != nullptr);
        QTimer::singleShot(400, &app, [&]() {
            static const char *kPageKeys[] = { "todo", "notes", "clip", "downloads",
                                               "sync", "insight", "settings", "plugins",
                                               "security" };
            for (const QString &arg : qApp->arguments()) {
                if (!arg.startsWith(QStringLiteral("--page=")))
                    continue;
                bool ok = false;
                const int page = arg.mid(7).toInt(&ok);
                if (ok && page >= 0 && page < int(sizeof(kPageKeys) / sizeof(kPageKeys[0])) && panelWindow)
                    panelWindow->setProperty("selectedKey", QString::fromLatin1(kPageKeys[page]));
            }
            showMainPanel();
        });
    }

    tray.init();

    // 有保存的凭据就后台续期；没有时 restoreSession 静默返回，UI 保持"未登录"。
    QTimer::singleShot(900, &accountClient, &Account::Client::restoreSession);

    const int exitCode = app.exec();

    // Plugin objects must be destroyed while the engine is still alive.
    pluginManager.unloadAll();

    return exitCode;
}
