#include "core/plugin/PluginServices.h"

#include "core/Logger.h"
#include "core/plugin/PluginHost.h"
#include "core/plugin/PluginManifest.h"

#include "contract/IHostApi.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStringList>

#ifdef Q_OS_WIN
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <mmsystem.h>
#endif

namespace {

/// Capability names live in the contract; keeping the checks in one place stops the
/// "declared in one file, checked in another" drift.
bool hasCapability(const PluginManifest &manifest, const char *name)
{
    for (const QString &declared : manifest.permissions) {
        if (declared == QLatin1String(name))
            return true;
    }
    return false;
}

bool wantsClipboard(const PluginManifest &manifest)
{
    return hasCapability(manifest, contract::capability::kClipboardRead)
        || hasCapability(manifest, contract::capability::kClipboardWrite);
}

} // namespace

// ---------------------------------------------------------------------------
// registry
// ---------------------------------------------------------------------------

PluginServiceRegistry::PluginServiceRegistry(QObject *parent)
    : QObject(parent)
{
}

void PluginServiceRegistry::registerService(const QString &name, Factory factory,
                                            Available available)
{
    if (name.trimmed().isEmpty() || !factory) {
        Logger::get().warn("PluginServiceRegistry: refused to register a nameless/empty service");
        return;
    }

    Entry entry;
    entry.factory   = std::move(factory);
    entry.available = std::move(available);

    m_services.insert(name.trimmed(), entry);
}

bool PluginServiceRegistry::isRegistered(const QString &name) const
{
    return m_services.contains(name);
}

bool PluginServiceRegistry::isAvailable(const QString &name,
                                        const PluginManifest &manifest) const
{
    const auto it = m_services.constFind(name);
    if (it == m_services.constEnd())
        return false;

    if (!it->available)
        return true;

    return it->available(manifest);
}

QStringList PluginServiceRegistry::names() const
{
    QStringList out = m_services.keys();
    out.sort(Qt::CaseSensitive);
    return out;
}

QStringList PluginServiceRegistry::availableFor(const PluginManifest &manifest) const
{
    QStringList out;
    for (const QString &name : names()) {
        if (isAvailable(name, manifest))
            out.append(name);
    }
    return out;
}

QObject *PluginServiceRegistry::create(const QString &name, PluginHost *host,
                                       const PluginManifest &manifest) const
{
    if (!host)
        return nullptr;

    const auto it = m_services.constFind(name);
    if (it == m_services.constEnd())
        return nullptr;

    if (!isAvailable(name, manifest))
        return nullptr;

    return it->factory(host, manifest);
}

QStringList PluginServiceRegistry::unavailableFor(const PluginManifest &manifest,
                                                  const QStringList &requested) const
{
    QStringList out;
    for (const QString &name : requested) {
        if (!isAvailable(name, manifest))
            out.append(name);
    }
    return out;
}

// ---------------------------------------------------------------------------
// settings
// ---------------------------------------------------------------------------

PluginSettingsService::PluginSettingsService(PluginHost *host, QObject *parent)
    : QObject(parent)
    , m_host(host)
{
}

QVariant PluginSettingsService::get(const QString &key, const QVariant &fallback) const
{
    return m_host ? m_host->setting(key, fallback) : fallback;
}

bool PluginSettingsService::set(const QString &key, const QVariant &value)
{
    return m_host ? m_host->setSetting(key, value) : false;
}

// ---------------------------------------------------------------------------
// notify
// ---------------------------------------------------------------------------

PluginNotifyService::PluginNotifyService(PluginHost *host, QObject *parent)
    : QObject(parent)
    , m_host(host)
{
}

void PluginNotifyService::show(const QString &text)
{
    if (m_host)
        m_host->toast(text);
}

// ---------------------------------------------------------------------------
// logger
// ---------------------------------------------------------------------------

PluginLoggerService::PluginLoggerService(PluginHost *host, QObject *parent)
    : QObject(parent)
    , m_host(host)
{
}

void PluginLoggerService::debug(const QString &message) { write(QStringLiteral("debug"), message); }
void PluginLoggerService::info(const QString &message)  { write(QStringLiteral("info"), message); }
void PluginLoggerService::warn(const QString &message)  { write(QStringLiteral("warn"), message); }
void PluginLoggerService::error(const QString &message) { write(QStringLiteral("error"), message); }

void PluginLoggerService::write(const QString &level, const QString &message)
{
    if (m_host)
        m_host->log(level, message);
}

// ---------------------------------------------------------------------------
// clipboard
// ---------------------------------------------------------------------------

PluginClipboardService::PluginClipboardService(bool canRead, bool canWrite, QObject *parent)
    : QObject(parent)
    , m_canRead(canRead)
    , m_canWrite(canWrite)
{
}

QString PluginClipboardService::read() const
{
    if (!m_canRead)
        return QString();

    // QClipboard needs a QGuiApplication. Tests run with QCoreApplication, so this
    // must stay lazy and null-safe rather than cached at construction.
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return QGuiApplication::clipboard()->text();

    return QString();
}

bool PluginClipboardService::write(const QString &text)
{
    if (!m_canWrite)
        return false;

    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        QGuiApplication::clipboard()->setText(text);
        return true;
    }

    return false;
}

// ---------------------------------------------------------------------------
// open
// ---------------------------------------------------------------------------

PluginOpenService::PluginOpenService(PluginHost *host, QObject *parent)
    : QObject(parent)
    , m_host(host)
{
}

bool PluginOpenService::url(const QString &value)
{
    // Deliberately reusing PluginHost::openPath: one restriction list, not two.
    return m_host ? m_host->openPath(value) : false;
}

// ---------------------------------------------------------------------------
// sound（MCI / winmm，不引 Qt Multimedia）
// ---------------------------------------------------------------------------

namespace {

int g_soundInstanceCounter = 0;

#ifdef Q_OS_WIN
/// MCI 的命令是字符串协议，别名只能由我们自己拼（不含用户输入）。
QString soundAlias(int id)
{
    return QStringLiteral("assistant_plugin_sound_%1").arg(id);
}

bool mciSend(const QString &command)
{
    return mciSendStringW(reinterpret_cast<LPCWSTR>(command.utf16()),
                          nullptr, 0, nullptr) == 0;
}
#endif

} // namespace

PluginSoundService::PluginSoundService(QObject *parent)
    : QObject(parent)
    , m_instanceId(++g_soundInstanceCounter)
{
}

PluginSoundService::~PluginSoundService()
{
    stop();
}

bool PluginSoundService::play(const QString &path)
{
#ifdef Q_OS_WIN
    // 单实例单曲：换曲前先关掉上一首，避免两个 MCI 设备抢音频。
    stop();

    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        // 系统提示音：不需要文件，也没有"文件不存在"的问题。
        return PlaySoundW(L"SystemNotification", nullptr,
                          SND_ALIAS | SND_ASYNC | SND_NODEFAULT) != FALSE;
    }

    const QString native = QDir::toNativeSeparators(trimmed);
    if (!QFileInfo::exists(native))
        return false;

    const QString alias = soundAlias(m_instanceId);

    // mpegvideo 能吃 mp3/wma；失败再按 waveaudio 打开 wav。
    const bool opened =
        mciSend(QStringLiteral("open \"%1\" type mpegvideo alias %2").arg(native, alias))
        || mciSend(QStringLiteral("open \"%1\" type waveaudio alias %2").arg(native, alias));
    if (!opened)
        return false;

    if (!mciSend(QStringLiteral("play %1").arg(alias))) {
        mciSend(QStringLiteral("close %1").arg(alias));
        return false;
    }
    return true;
#else
    Q_UNUSED(path);
    return false;
#endif
}

void PluginSoundService::stop()
{
#ifdef Q_OS_WIN
    // close 一个不存在的别名会返回错误，这里不需要区分——目的只是"确保停了"。
    mciSend(QStringLiteral("close %1").arg(soundAlias(m_instanceId)));
    PlaySoundW(nullptr, nullptr, 0);
#endif
}

QString PluginSoundService::pick()
{
    // 测试进程是 QCoreApplication，没有事件循环可供模态对话框使用。
    if (!qobject_cast<QApplication *>(QCoreApplication::instance()))
        return QString();

    return QFileDialog::getOpenFileName(
        nullptr,
        QStringLiteral("选择提示音乐"),
        QString(),
        QStringLiteral("音频文件 (*.wav *.mp3 *.wma);;所有文件 (*)"));
}
