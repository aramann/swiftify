/*
 * Swiftify, a spotify player for desktop
 * Copyright (C) 2026  shred0s
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "soloist/SoloistSetup.h"

#include "app/Paths.h"
#include "app/Settings.h"
#include "core/Async.h"
#ifdef SWIFTIFY_HAS_SOLOIST
#include "soloist/SoloistCore.h"
#endif

#include <QCoreApplication>
#include <QCoroNetworkReply>
#include <QCoroProcess>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimeZone>

#ifdef Q_OS_MACOS
#include <Security/Security.h>
#endif

Q_LOGGING_CATEGORY(lcSoloistSetup, "swiftify.soloist.setup")

namespace swiftify {

namespace {

SoloistSetup *s_instance = nullptr;

/// spotify's builds stop working this long after they are made
constexpr qint64 kBuildLifeDays = 90;
/// a build this old is replaced, well before it stops
constexpr qint64 kRefreshAfterDays = 60;
/// how often a build's age is looked at again
constexpr int kUpdateCheckMs = 6 * 60 * 60 * 1000;
/// a download that failed is tried again by itself after this long
constexpr qint64 kRetryInstallSecs = 60 * 60;
/// a download that goes quiet this long has failed
constexpr int kDownloadStallMs = 30'000;

#ifdef Q_OS_WIN
const QString kProgramName = QStringLiteral("soloist.exe");
#else
const QString kProgramName = QStringLiteral("soloist");
#endif

/// spotify's signature on its macos build: notarized, signed by spotify's
/// developer id as com.spotify.soloist
#ifdef Q_OS_MACOS
bool signedBySpotify(const QString &program, QString *error)
{
    const QByteArray path = QFile::encodeName(program);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()),
                                                           path.size(), false);
    SecStaticCodeRef code = nullptr;
    SecRequirementRef requirement = nullptr;
    OSStatus status = SecStaticCodeCreateWithPath(url, kSecCSDefaultFlags, &code);
    if (status == errSecSuccess) {
        status = SecRequirementCreateWithString(
            CFSTR("anchor apple generic and identifier \"com.spotify.soloist\" "
                  "and certificate leaf[subject.OU] = \"2FNC3A47ZF\""),
            kSecCSDefaultFlags, &requirement);
    }
    if (status == errSecSuccess) {
        status = SecStaticCodeCheckValidity(code, SecCSFlags(kSecCSCheckAllArchitectures | kSecCSStrictValidate),
                                            requirement);
    }
    if (status != errSecSuccess && error) {
        CFStringRef message = SecCopyErrorMessageString(status, nullptr);
        *error = message ? QString::fromCFString(message) : QString::number(status);
        if (message) {
            CFRelease(message);
        }
    }
    if (requirement) {
        CFRelease(requirement);
    }
    if (code) {
        CFRelease(code);
    }
    if (url) {
        CFRelease(url);
    }
    return status == errSecSuccess;
}
#endif

/// soloist installed by hand: named in SWIFTIFY_SOLOIST, or on the PATH
QString programInstalledByHand()
{
    QString program = qEnvironmentVariable("SWIFTIFY_SOLOIST");
    if (!program.isEmpty()) {
        return program;
    }
    program = QStandardPaths::findExecutable(QStringLiteral("soloist"));
    if (!program.isEmpty()) {
        return program;
    }
    // a launcher's PATH often leaves out ~/.local/bin, where soloist's guide
    // installs it without sudo, and homebrew's bin on macos
    const QStringList extraPaths{
        QCoreApplication::applicationDirPath(),
        QDir::homePath() + QStringLiteral("/.local/bin"),
#ifdef Q_OS_MACOS
        QStringLiteral("/opt/homebrew/bin"),
        QStringLiteral("/usr/local/bin"),
#elif defined(Q_OS_WIN)
        QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/soloist"),
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Programs/soloist"),
#endif
    };
    return QStandardPaths::findExecutable(QStringLiteral("soloist"), extraPaths);
}

} // namespace

SoloistSetup::SoloistSetup(SoloistCore *core, Settings *settings, QNetworkAccessManager *network, QObject *parent)
    : QObject(parent)
    , m_core(core)
    , m_settings(settings)
    , m_network(network)
{
    if (!s_instance) {
        s_instance = this;
    }
#ifdef SWIFTIFY_HAS_SOLOIST
    if (m_core) {
        connect(m_core, &SoloistCore::stateChanged, this, [this] {
            // a build past its 90 days is replaced at once
            if (m_core->expired()) {
                updateIfDue();
            }
            emit changed();
        });
    }
#endif
    connect(m_settings, &Settings::soloistEnabledChanged, this, [this] {
        apply();
        updateIfDue();
        emit changed();
    });
    m_updateCheck.setInterval(kUpdateCheckMs);
    connect(&m_updateCheck, &QTimer::timeout, this, &SoloistSetup::updateIfDue);
    m_updateCheck.start();

    if (!m_core) {
        // nothing to set up: soloist isn't used
        return;
    }
    refresh();
    apply();
    if (!m_program.isEmpty()) {
        detach(readBuild(m_program));
    }
}

SoloistSetup::~SoloistSetup()
{
    if (s_instance == this) {
        s_instance = nullptr;
    }
}

SoloistSetup *SoloistSetup::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

// --- what there is ------------------------------------------------------------------

QUrl SoloistSetup::downloadUrl()
{
    const QString cpu = QSysInfo::currentCpuArchitecture();
    QString build;
#if defined(Q_OS_MACOS)
    // apple silicon only; there is no intel build
    if (cpu == QLatin1StringView("arm64")) {
        build = QStringLiteral("osx_arm64.tar.gz");
    }
#elif defined(Q_OS_WIN)
    // windows on arm runs the x64 build
    if (cpu == QLatin1StringView("x86_64") || cpu == QLatin1StringView("arm64")) {
        build = QStringLiteral("windows_x86_64.zip");
    }
#elif defined(Q_OS_LINUX)
    if (cpu == QLatin1StringView("x86_64")) {
        build = QStringLiteral("x86_64.tar.gz");
    } else if (cpu == QLatin1StringView("arm64")) {
        build = QStringLiteral("arm64.tar.gz");
    } else if (cpu == QLatin1StringView("arm")) {
        build = QStringLiteral("arm32.tar.gz");
    }
#endif
    Q_UNUSED(cpu)
    return build.isEmpty() ? QUrl() : QUrl(QStringLiteral("https://soloist-builds.spotifycdn.com/soloist_release_") + build);
}

QUrl SoloistSetup::keyPage()
{
    return QUrl(QStringLiteral("https://developer.spotify.com/dashboard/soloist"));
}

std::optional<SoloistSetup::BuildInfo> SoloistSetup::parseVersion(const QString &output)
{
    // soloist 2.0.0.24 build 1797012125 (20261211) (g9ed23c064a) (macos/aarch64)
    static const QRegularExpression pattern(QStringLiteral(R"(soloist\s+(\S+)\s+build\s+(\d+))"));
    const QRegularExpressionMatch match = pattern.match(output);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    return BuildInfo{match.captured(1), QDateTime::fromSecsSinceEpoch(match.captured(2).toLongLong(), QTimeZone::UTC)};
}

QString SoloistSetup::dataDirectory() const
{
    return paths::dataDirectory() + QStringLiteral("/soloist");
}

QString SoloistSetup::buildsDirectory() const
{
    return paths::dataDirectory() + QStringLiteral("/soloist-builds");
}

bool SoloistSetup::hasStoredKey() const
{
    return QFile::exists(dataDirectory() + QStringLiteral("/credentials/api_key"));
}

QString SoloistSetup::legacyKey() const
{
    const QString fromEnvironment = qEnvironmentVariable("SOLOIST_API_KEY").trimmed();
    if (!fromEnvironment.isEmpty()) {
        return fromEnvironment;
    }
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString dotConfig = QDir::homePath() + QStringLiteral("/.config");
    const QStringList candidates{
        configDir + QStringLiteral("/soloist/api-key"),
        dotConfig + QStringLiteral("/soloist/api-key"),
#ifdef Q_OS_WIN
        configDir + QStringLiteral("/soloist/api-key.txt"),
        dotConfig + QStringLiteral("/soloist/api-key.txt"),
#endif
    };
    for (const QString &path : candidates) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QString key = QString::fromUtf8(file.readAll()).trimmed();
            if (!key.isEmpty()) {
                return key;
            }
        }
    }
    return {};
}

void SoloistSetup::refresh()
{
    const QString byHand = qEnvironmentVariable("SWIFTIFY_SOLOIST");
    QString program = byHand;
    bool managed = false;
    if (program.isEmpty()) {
        // the newest build downloaded here, by its build time
        qint64 newest = 0;
        const QDir builds(buildsDirectory());
        for (const QString &name : builds.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool ok = false;
            const qint64 builtAt = name.toLongLong(&ok);
            const QString candidate = builds.filePath(name + u'/' + kProgramName);
            if (ok && builtAt > newest && QFileInfo(candidate).isExecutable()) {
                newest = builtAt;
                program = candidate;
                managed = true;
            }
        }
    }
    if (program.isEmpty()) {
        program = programInstalledByHand();
    }
    if (program != m_program) {
        m_program = program;
        m_managed = managed;
        m_version.clear();
        m_builtAt = {};
    }
}

void SoloistSetup::apply()
{
#ifdef SWIFTIFY_HAS_SOLOIST
    if (!m_core) {
        return;
    }
    // a key set here wins over one left in ~/.config, but not over one in
    // the environment
    const QString environmentKey = qEnvironmentVariable("SOLOIST_API_KEY").trimmed();
    const QString key = !environmentKey.isEmpty() ? environmentKey : hasStoredKey() ? QString() : legacyKey();
    if (!m_settings->soloistEnabled() || m_program.isEmpty() || (key.isEmpty() && !hasStoredKey())) {
        m_core->setConfig(std::nullopt);
        return;
    }
    m_core->setConfig(SoloistConfig{m_program, key, dataDirectory()});
#endif
}

// --- the state shown -----------------------------------------------------------------

bool SoloistSetup::available() const
{
#ifdef SWIFTIFY_HAS_SOLOIST
    return m_core && (!downloadUrl().isEmpty() || !m_program.isEmpty());
#else
    return false;
#endif
}

SoloistSetup::State SoloistSetup::state() const
{
#ifdef SWIFTIFY_HAS_SOLOIST
    if (!available()) {
        return State::Unavailable;
    }
    if (!m_settings->soloistEnabled()) {
        return State::Off;
    }
    if (m_installing && (m_program.isEmpty() || m_core->expired())) {
        return State::Installing;
    }
    if (m_program.isEmpty()) {
        return State::NotInstalled;
    }
    if (!m_core->config() || m_core->keyRejected()) {
        return State::NeedsKey;
    }
    if (!m_core->failure().isEmpty()) {
        return State::Failed;
    }
    if (m_core->loggedIn()) {
        return State::Ready;
    }
    if (!m_core->daemonRunning() || m_core->pairing()) {
        return State::Starting;
    }
    return State::NeedsLogin;
#else
    return State::Unavailable;
#endif
}

QString SoloistSetup::problem() const
{
    if (!m_problem.isEmpty()) {
        return m_problem;
    }
#ifdef SWIFTIFY_HAS_SOLOIST
    if (m_core) {
        if (m_core->keyRejected()) {
            return tr("Spotify didn't accept this key. Make a new one and paste it here.");
        }
        if (!m_core->failure().isEmpty()) {
            return m_core->failure();
        }
        if (m_core->daemonRunning() && !m_core->loggedIn() && !m_core->pairing()) {
            return m_core->hasLogin() ? m_core->pairingFailure()
                                      : tr("Connect playback above, and Soloist logs in with it.");
        }
    }
#endif
    return {};
}

int SoloistSetup::daysLeft() const
{
    if (!m_builtAt.isValid()) {
        return -1;
    }
    return int(std::max<qint64>(0, kBuildLifeDays - m_builtAt.daysTo(QDateTime::currentDateTimeUtc())));
}

bool SoloistSetup::updatesItself() const
{
    // one installed by hand is updated by hand, until one is downloaded
    // here; one named in SWIFTIFY_SOLOIST always
    return qEnvironmentVariable("SWIFTIFY_SOLOIST").isEmpty() && !downloadUrl().isEmpty();
}

QString SoloistSetup::deviceName() const
{
#ifdef SWIFTIFY_HAS_SOLOIST
    return SoloistConfig().deviceName;
#else
    return {};
#endif
}

void SoloistSetup::setProblem(const QString &problem)
{
    m_problem = problem;
    emit changed();
}

// --- doing ----------------------------------------------------------------------------

void SoloistSetup::install()
{
    if (m_installing || downloadUrl().isEmpty()) {
        return;
    }
    detach(installBuild());
}

void SoloistSetup::updateIfDue()
{
    if (!available() || !m_settings->soloistEnabled() || m_installing || !updatesItself()) {
        return;
    }
    // one that failed waits a while, rather than downloading on every check
    if (m_failedInstallAt.isValid() && m_failedInstallAt.secsTo(QDateTime::currentDateTimeUtc()) < kRetryInstallSecs) {
        return;
    }
    // soloist is set up once it is asked for; after that it is kept working
    if (m_program.isEmpty()) {
        return;
    }
#ifdef SWIFTIFY_HAS_SOLOIST
    const bool expired = m_core && m_core->expired();
#else
    const bool expired = false;
#endif
    const bool old = m_builtAt.isValid() && m_builtAt.daysTo(QDateTime::currentDateTimeUtc()) >= kRefreshAfterDays;
    if (expired || old) {
        qCInfo(lcSoloistSetup) << "Soloist" << m_version << "is" << (expired ? "past its 90 days" : "getting old")
                               << "; downloading a new one";
        install();
    }
}

void SoloistSetup::openKeyPage() const
{
    QDesktopServices::openUrl(keyPage());
}

bool SoloistSetup::saveApiKey(const QString &text)
{
#ifdef SWIFTIFY_HAS_SOLOIST
    const QString key = text.trimmed();
    static const QRegularExpression shape(QStringLiteral(R"(^spak_[A-Za-z0-9_\-]{8,256}$)"));
    if (!shape.match(key).hasMatch()) {
        setProblem(tr("That isn't a Soloist key. It starts with spak_."));
        return false;
    }
    if (!m_core || m_program.isEmpty()) {
        return false;
    }
    // soloist keeps it in its data directory, which a running soloist holds
    m_core->setConfig(std::nullopt);
    QProcess setup;
    setup.start(m_program, {QStringLiteral("setup-api-key"), QStringLiteral("--data-dir"), dataDirectory()});
    setup.write(key.toUtf8() + '\n');
    setup.closeWriteChannel();
    const bool saved = setup.waitForFinished(10'000) && setup.exitStatus() == QProcess::NormalExit
        && setup.exitCode() == 0 && hasStoredKey();
    if (!saved) {
        qCWarning(lcSoloistSetup).noquote() << "soloist setup-api-key failed:" << setup.readAll();
        setProblem(tr("Soloist couldn't keep the key."));
        apply();
        return false;
    }
    m_problem.clear();
    apply();
    emit changed();
    return true;
#else
    Q_UNUSED(text)
    return false;
#endif
}

void SoloistSetup::retry()
{
#ifdef SWIFTIFY_HAS_SOLOIST
    m_problem.clear();
    if (m_core && m_core->config()) {
        m_core->restart();
    }
    emit changed();
#endif
}

QCoro::Task<> SoloistSetup::readBuild(QString program)
{
    QPointer<SoloistSetup> self(this);
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, {QStringLiteral("--version")});
    const bool finished = co_await qCoro(process).waitForFinished(std::chrono::seconds(10));
    if (!self || program != m_program) {
        co_return;
    }
    const auto build = finished ? parseVersion(QString::fromUtf8(process.readAll())) : std::nullopt;
    if (build) {
        m_version = build->version;
        m_builtAt = build->builtAt;
        qCInfo(lcSoloistSetup).noquote() << "Soloist" << m_version << "at" << m_program << "," << daysLeft()
                                         << "days left";
    }
    emit changed();
    updateIfDue();
}

QCoro::Task<> SoloistSetup::installBuild()
{
    QPointer<SoloistSetup> self(this);
    m_installing = true;
    m_progress = 0.0;
    m_problem.clear();
    emit changed();

    QString failure;
    const QDir builds(buildsDirectory());
    builds.mkpath(QStringLiteral("."));
    // fetched and unpacked beside where it goes, and moved in once checked
    QDir staging(builds.filePath(QStringLiteral(".download")));
    staging.removeRecursively();
    staging.mkpath(QStringLiteral("unpacked"));
    const QUrl url = downloadUrl();
    QFile archive(staging.filePath(url.fileName()));

    qCInfo(lcSoloistSetup).noquote() << "Downloading" << url.toString();
    if (!archive.open(QIODevice::WriteOnly)) {
        failure = tr("Couldn't write the download: %1").arg(archive.errorString());
    } else {
        QNetworkRequest request(url);
        request.setTransferTimeout(kDownloadStallMs);
        std::unique_ptr<QNetworkReply> reply(m_network->get(request));
        connect(reply.get(), &QNetworkReply::readyRead, &archive, [&archive, &reply] { archive.write(reply->readAll()); });
        connect(reply.get(), &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
            if (total > 0) {
                m_progress = double(received) / double(total);
                emit changed();
            }
        });
        co_await qCoro(reply.get()).waitForFinished();
        if (!self) {
            co_return;
        }
        archive.write(reply->readAll());
        archive.close();
        if (reply->error() != QNetworkReply::NoError) {
            failure = tr("The download failed: %1").arg(reply->errorString());
        }
    }

    const QString unpacked = staging.filePath(QStringLiteral("unpacked"));
    const QString program = unpacked + u'/' + kProgramName;
    if (failure.isEmpty()) {
        // tar unpacks the macos and linux .tar.gz, and windows' own tar the .zip
        QProcess tar;
        tar.setProcessChannelMode(QProcess::MergedChannels);
        tar.start(QStringLiteral("tar"), {QStringLiteral("-xf"), archive.fileName(), QStringLiteral("-C"), unpacked});
        const bool finished = co_await qCoro(tar).waitForFinished(std::chrono::minutes(2));
        if (!self) {
            co_return;
        }
        if (!finished || tar.exitStatus() != QProcess::NormalExit || tar.exitCode() != 0 || !QFile::exists(program)) {
            failure = tr("Couldn't unpack the download. %1").arg(QString::fromUtf8(tar.readAll()).trimmed());
        }
    }
#ifdef Q_OS_MACOS
    if (failure.isEmpty()) {
        QString why;
        if (!signedBySpotify(program, &why)) {
            failure = tr("The download isn't signed by Spotify (%1).").arg(why);
        }
    }
#endif
    std::optional<BuildInfo> build;
    if (failure.isEmpty()) {
        QFile(program).setPermissions(QFile(program).permissions() | QFile::ExeOwner | QFile::ExeUser);
        QProcess version;
        version.setProcessChannelMode(QProcess::MergedChannels);
        version.start(program, {QStringLiteral("--version")});
        const bool finished = co_await qCoro(version).waitForFinished(std::chrono::seconds(10));
        if (!self) {
            co_return;
        }
        build = finished ? parseVersion(QString::fromUtf8(version.readAll())) : std::nullopt;
        if (!build) {
            failure = tr("The downloaded Soloist doesn't run on this computer.");
        }
    }
    if (failure.isEmpty()) {
        const QString destination = builds.filePath(QString::number(build->builtAt.toSecsSinceEpoch()));
        QDir(destination).removeRecursively();
        if (!QDir().rename(unpacked, destination)) {
            failure = tr("Couldn't move the download into place.");
        } else {
            // older builds go; one still running stays where it can't be
            // removed, and goes next time
            for (const QString &name : builds.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                if (builds.filePath(name) != destination) {
                    QDir(builds.filePath(name)).removeRecursively();
                }
            }
            qCInfo(lcSoloistSetup).noquote() << "Installed Soloist" << build->version;
        }
    }
    staging.removeRecursively();

    m_installing = false;
    m_progress = 0.0;
    if (failure.isEmpty()) {
        m_failedInstallAt = {};
        refresh();
        m_version = build->version;
        m_builtAt = build->builtAt;
        apply();
    } else {
        qCWarning(lcSoloistSetup).noquote() << "Couldn't install Soloist:" << failure;
        m_failedInstallAt = QDateTime::currentDateTimeUtc();
        m_problem = failure;
    }
    emit changed();
}

} // namespace swiftify
