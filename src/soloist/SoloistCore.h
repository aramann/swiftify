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

#include "core/PlaybackCore.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QTimer>
#include <QWebSocket>

#include <atomic>
#include <memory>
#include <optional>

namespace swiftify {

class SoloistAudioRoute;
class SoloistLoopback;

/// where soloist is and the key it starts with
struct SoloistConfig {
    QString program;
    /// passed to soloist for the run; empty for the key soloist keeps in its
    /// data directory (soloist setup-api-key)
    QString apiKey;
    QString dataDirectory;
    QString deviceName = QStringLiteral("Swiftify");

    bool operator==(const SoloistConfig &) const = default;
};

/// plays spotify songs through spotify soloist, spotify's own connect client,
/// for accounts spotify no longer gives librespot the keys for. soloist runs
/// as a child process and is driven over its local websocket api.
///
/// what soloist can't do is left to `fallback`, the rust core: the login,
/// lyrics, and the person's own music files. where the sound server allows,
/// soloist plays into a sink of swiftify's own, recorded and played on through
/// the rust core, so the equalizer and the visualizers reach it too; tempo
/// and pitch can't apply to audio that arrives as it plays. on windows soloist
/// plays to the speakers, and a process loopback of it reaches the
/// visualizers alone.
/// swiftify keeps its own queue, so soloist is handed one song at a time, and
/// the next one goes in as the last ends, before soloist's autoplay would.
///
/// soloist logs in as a spotify app logs a connect device in: spotify makes
/// a login for it from the rust core's session, handed over its zeroconf
/// server, so nobody has to pick it in another app.
///
/// with no config (soloist not set up, or turned off) everything plays
/// through `fallback`, so setting soloist up takes effect without a restart.
class SoloistCore : public PlaybackCore {
    Q_OBJECT

public:
    explicit SoloistCore(PlaybackCore *fallback, QObject *parent = nullptr);
    ~SoloistCore() override;

    /// starts soloist with `config`, or stops it and plays through the
    /// fallback with none. a new program alone waits for soloist's next start,
    /// so an update doesn't cut a song short
    void setConfig(std::optional<SoloistConfig> config);
    /// starts soloist again, after it stopped
    void restart();
    const std::optional<SoloistConfig> &config() const { return m_config; }

    /// soloist is running and has opened its socket
    bool daemonRunning() const { return m_socketOpen; }
    /// soloist is logged in to spotify
    bool loggedIn() const { return m_socketOpen && m_loggedIn; }
    /// the rust core has a session to log soloist in with
    bool hasLogin() const { return m_fallback->sessionIsValid(); }
    /// the login is being handed to soloist
    bool pairing() const { return m_pairing; }
    /// why soloist stopped or could not start, empty while it runs
    QString failure() const { return m_failure; }
    /// soloist stopped because its build ran past its 90 days
    bool expired() const { return m_expired; }
    /// spotify turned soloist's api key down
    bool keyRejected() const { return m_keyRejected; }
    /// why the login could not be handed to soloist, empty if it was
    QString pairingFailure() const { return m_pairingFailure; }

    QCoro::Task<QString> connectSession(QString accessToken, QString clientId) override;
    QCoro::Task<QString> connectStoredSession(QString login, QString clientId) override;
    void disconnectSession() override;
    void reset() override;
    quint64 generation() const override;

    QCoro::Task<> playTrack(QString spotifyUri) override;
    void preloadTrack(const QString &spotifyUri, bool preloadStandby) override;
    QCoro::Task<> crossfadeTrack(QString spotifyUri, quint32 durationMs) override;
    QCoro::Task<> playFile(QString path) override;
    QCoro::Task<> restartAudioOutput() override;
    QCoro::Task<QString> findLyricsJson(QString request) override;
    QCoro::Task<QString> playlistJson(QString playlistUri) override;
    QCoro::Task<QString> artistTopTracksJson(QString artistUri) override;
    QCoro::Task<QString> soloistAddUserJson(QString authInfo) override;
    QCoro::Task<QString> browseCategoriesJson(QString locale) override;
    QCoro::Task<QString> browsePageJson(QString pageUri, QString locale) override;
    QCoro::Task<QString> homeJson(QString locale, QString timeZone) override;
    QCoro::Task<QString> trackRadioJson(QString trackUri) override;
    QCoro::Task<QString> audioFeaturesJson(QStringList ids) override;

    void play() override;
    void pause() override;
    void seek(quint32 positionMs) override;
    void setVolume(float volume) override;
    float volume() const override { return m_volume; }
    void setStreamQuality(int kbps) override;
    void setVolumeNormalization(bool enabled) override;
    void setAudioCache(const QString &path, qint64 limitBytes) override;
    void setPlaybackShaping(float tempo, float pitchSemitones, bool preservesPitch) override;
    void setPreampGain(float gainDb) override;
    void setEqualizer(const QList<float> &gainsDb) override;

    bool sessionIsValid() const override;
    bool audioOutputStalled() const override;
    quint32 playbackPositionMs() const override;
    quint32 playbackDurationMs() const override;
    bool takeEndOfTrack() override;

    bool playLiveBuffer(SwiftifyLiveBuffer *buffer) override;
    void stopLiveBuffer() override;
    quint32 liveOutputRate() const override;
    void analyseLive(const float *samples, qsizetype count, float outputGain) override;
    void setSpectrumEnabled(bool enabled) override;
    int spectrumLevels(float *out, int capacity) const override;

    bool skipRemote(bool forward) override;

signals:
    /// anything soloist reported, or a reset; what waiting calls wake on
    void stateChanged();

private:
    enum class Status { Idle, Playing, Paused, Buffering };

    void startDaemon();
    void stopDaemon();
    void connectSocket();
    /// soloist is set up, and plays spotify's songs rather than the fallback
    bool engaged() const { return m_config.has_value(); }
    /// the rust core plays from here on (a file of the person's own, or every
    /// song while soloist isn't set up): soloist is paused and stays quiet
    void handToFallback();
    /// the rust core connected, and has a session to log soloist in with
    void sessionConnected();
    /// the rust core has a session, and this soloist hasn't been handed a
    /// login from it yet
    bool canPair() const;
    /// hands the login to soloist if it is waiting for one
    void pairIfWaiting();
    /// finds soloist's zeroconf server and logs it in with a login spotify
    /// makes for it from the rust core's session
    QCoro::Task<> pair(quint64 daemonRun);
    /// looks for soloist's port until the socket opens or time runs out
    void watchForSocket(bool restartClock);
    void handleMessage(const QString &text);
    void applyPlaybackState(const QJsonObject &state);
    void applyItem(const QJsonObject &item);
    void applyPosition(const QJsonObject &position);
    void send(const QString &command, QJsonObject fields = {});
    /// starts soloist if it is not running and waits until it is logged in
    QCoro::Task<> ensureReady(quint64 resets);
    /// waits for the next stateChanged, at most `timeoutMs`; false on timeout
    QCoro::Task<bool> waitForChange(int timeoutMs);
    void throwIfReset(quint64 resets) const;
    /// the position now, from soloist's last anchor
    qint64 estimatedPositionMs() const;
    /// the song swiftify asked for has played to its end
    bool endReached() const;
    /// keeps whatever soloist plays between a song's end and the next one's
    /// start (its autoplay) from being heard, where swiftify plays it on
    void gate(bool closed);
    void stopSoloist();
    /// notices soloist playing something swiftify didn't ask for (picked in
    /// spotify on a phone), and play or pause pressed elsewhere
    void followRemote();
    /// the song soloist is playing, from what it says of it
    Song songFromItem() const;
    /// soloist's volume as 0-100 integer
    int soloistVolume() const;
    /// how loud soloist plays at `volume` (0...1), as a gain on its full level
    static float heardGain(float volume);
    /// hands what soloist plays to the rust core, if it is routed through it
    void playRouted();

    PlaybackCore *m_fallback;
    std::optional<SoloistConfig> m_config;
    /// the config soloist was started with, which a new program alone leaves
    /// running
    std::optional<SoloistConfig> m_started;
    QNetworkAccessManager m_network;
    std::unique_ptr<SwiftifyLiveBuffer, void (*)(SwiftifyLiveBuffer *)> m_liveBuffer;
#ifdef SWIFTIFY_DESKTOP_INTEGRATION
    std::unique_ptr<SoloistAudioRoute> m_route;
#endif
#ifdef Q_OS_WIN
    void *m_job = nullptr;
    /// what soloist plays, recorded for the visualizers
    std::unique_ptr<SoloistLoopback> m_loopback;
#endif
    /// soloist plays into m_route's sink
    bool m_routed = false;
    QProcess m_process;
    QWebSocket m_socket;
    QTimer m_portWatch;
    QElapsedTimer m_portWait;
    QString m_processOutput;

    bool m_socketOpen = false;
    /// soloist has said whether it is logged in, which it does on connecting
    bool m_authKnown = false;
    bool m_loggedIn = false;
    bool m_active = false;
    Status m_status = Status::Idle;
    QString m_itemUri;
    QJsonObject m_item;
    qint64 m_durationMs = 0;
    qint64 m_anchorPositionMs = 0;
    qint64 m_anchorTimestampMs = 0;
    double m_anchorSpeed = 0.0;
    QString m_repeat;
    QString m_lastError;
    QString m_failure;
    bool m_expired = false;
    /// soloist is being stopped on purpose, so its end is no failure
    bool m_stopping = false;
    bool m_keyRejected = false;
    bool m_pairing = false;
    QString m_pairingFailure;
    /// soloist runs started, so a pairing knows whether its soloist still runs
    quint64 m_daemonRuns = 0;
    /// the run a login was last handed to, which is not tried twice
    quint64 m_pairedRun = 0;
    /// bumped by every message, so a wait can tell old state from new
    quint64 m_messages = 0;

    float m_volume = 0.75f;
    /// heardGain(m_volume), for the loopback's thread to undo soloist's
    /// volume by
    std::atomic<float> m_heardGain = heardGain(0.75f);
    /// the rust core plays (a file of the person's own, or any song while
    /// soloist isn't set up) and soloist keeps quiet; so until soloist has
    /// played a song. read by the loopback's thread too
    std::atomic<bool> m_fallbackPlays = true;
    /// the song swiftify last asked soloist for, and whether it has started
    QString m_expectedUri;
    bool m_expectedStarted = false;
    bool m_endOfTrack = false;
    /// when the audio of the song ends, worked out once soloist stops its
    /// clock to buffer what follows, about 0.8s before; 0 until then
    qint64 m_endAtMs = 0;
    bool m_gated = false;
    /// when the song swiftify asked for last ended, 0 once swiftify plays
    /// another: what soloist starts soon after is its autoplay
    qint64 m_endedAtMs = 0;
    /// something else started what plays, and soloist goes on by its queue
    bool m_remote = false;
    /// swiftify's own plays still waiting for their song to start: soloist's
    /// state meanwhile is the old song's, and nobody else's doing
    int m_playsInFlight = 0;
    /// the playing state last reported, so a report is made on a change only
    std::optional<bool> m_reportedPlaying;
    quint64 m_requests = 0;
    quint64 m_resets = 0;
};

} // namespace swiftify
