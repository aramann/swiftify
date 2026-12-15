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

#pragma once

#include <QDateTime>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QUrl>

#include <QCoroTask>

#include <optional>

class QNetworkAccessManager;

namespace swiftify {

class Settings;
class SoloistCore;

/// what it takes to play through spotify soloist, done from the app: soloist
/// is downloaded from spotify, checked and kept up to date (its builds stop
/// working 90 days after they are made), its api key is pasted in once, and
/// SoloistCore logs it in with the account's own login. what is ready is
/// handed to SoloistCore as its config; the settings page shows the rest.
///
/// a soloist named in SWIFTIFY_SOLOIST, or one on the PATH (as the readme
/// once had people install it), is used as it is until one downloaded here
/// takes over; a key in SOLOIST_API_KEY or ~/.config/soloist/api-key too.
class SoloistSetup : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Soloist)
    QML_SINGLETON

    Q_PROPERTY(State state READ state NOTIFY changed FINAL)
    /// spotify makes soloist for this computer, or one is installed already
    Q_PROPERTY(bool available READ available NOTIFY changed FINAL)
    /// the download, 0...1
    Q_PROPERTY(double progress READ progress NOTIFY changed FINAL)
    Q_PROPERTY(QString version READ version NOTIFY changed FINAL)
    /// days until the build in use stops working; -1 if not known
    Q_PROPERTY(int daysLeft READ daysLeft NOTIFY changed FINAL)
    /// soloist's build is kept up to date here, not by hand
    Q_PROPERTY(bool updatesItself READ updatesItself NOTIFY changed FINAL)
    /// what went wrong, for the state it left things in
    Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)
    Q_PROPERTY(QString deviceName READ deviceName CONSTANT FINAL)
    Q_PROPERTY(QUrl keyPage READ keyPage CONSTANT FINAL)

public:
    enum class State {
        /// no soloist for this computer, or swiftify was built without it
        Unavailable,
        /// turned off in the settings
        Off,
        NotInstalled,
        Installing,
        /// soloist is there, its api key isn't (or spotify turned it down)
        NeedsKey,
        /// soloist is starting, or logging in
        Starting,
        /// soloist runs, but has no login: none to hand it yet, or handing
        /// it over failed and it waits to be picked in another spotify app
        NeedsLogin,
        Ready,
        /// soloist stopped, or would not start
        Failed,
    };
    Q_ENUM(State)

    /// `core` is null where soloist is not used at all
    /// (SWIFTIFY_PLAYBACK=librespot). no default arguments: qml builds a
    /// singleton with a default constructor in preference to create()
    SoloistSetup(SoloistCore *core, Settings *settings, QNetworkAccessManager *network, QObject *parent);
    ~SoloistSetup() override;

    static SoloistSetup *create(QQmlEngine *, QJSEngine *);

    State state() const;
    bool available() const;
    double progress() const { return m_progress; }
    QString version() const { return m_version; }
    int daysLeft() const;
    bool updatesItself() const;
    QString problem() const;
    QString deviceName() const;
    static QUrl keyPage();

    /// downloads soloist (again)
    Q_INVOKABLE void install();
    /// opens the developer dashboard page the key is made on
    Q_INVOKABLE void openKeyPage() const;
    /// keeps the key soloist starts with; false, with `problem` set, if it
    /// is no soloist key
    Q_INVOKABLE bool saveApiKey(const QString &key);
    /// starts soloist again after it stopped
    Q_INVOKABLE void retry();

    /// where spotify publishes soloist for this computer, empty if it doesn't
    static QUrl downloadUrl();
    /// "2.0.0.31" and its build time, from `soloist --version`
    struct BuildInfo {
        QString version;
        QDateTime builtAt;
    };
    static std::optional<BuildInfo> parseVersion(const QString &output);

signals:
    void changed();

private:
    /// the program, key and build in use, as found now
    void refresh();
    /// hands SoloistCore the config, or none
    void apply();
    /// what is missing is fetched: a build past its prime, or one expired
    void updateIfDue();
    QCoro::Task<> installBuild();
    QCoro::Task<> readBuild(QString program);
    QString dataDirectory() const;
    QString buildsDirectory() const;
    /// a key soloist keeps in its data directory (setup-api-key)
    bool hasStoredKey() const;
    /// a key from SOLOIST_API_KEY or ~/.config/soloist/api-key, passed on
    /// the command line
    QString legacyKey() const;
    void setProblem(const QString &problem);

    SoloistCore *m_core;
    Settings *m_settings;
    QNetworkAccessManager *m_network;
    QTimer m_updateCheck;
    QString m_program;
    /// m_program is one downloaded here, not one named or on the PATH
    bool m_managed = false;
    QString m_version;
    QDateTime m_builtAt;
    bool m_installing = false;
    double m_progress = 0.0;
    QString m_problem;
    /// the last download failed; it isn't tried again by itself until later
    QDateTime m_failedInstallAt;
};

} // namespace swiftify
