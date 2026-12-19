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

#include "station/StationStore.h"

#include "app/ErrorCenter.h"
#include "app/Paths.h"
#include "app/Settings.h"
#include "core/PlaybackCore.h"
#include "library/BrowseStore.h"
#include "library/LibraryStore.h"
#include "playback/PlaybackController.h"
#include "spotify/SpotifyError.h"
#include "spotify/SpotifyJson.h"
#include "spotify/SpotifySession.h"
#include "stats/PlayHistory.h"

#include <QFile>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace swiftify {

namespace {

Q_LOGGING_CATEGORY(lcFlow, "swiftify.flow")

StationStore *s_instance = nullptr;

const QString kMoodKey = QStringLiteral("flow/mood");

/// songs queued to start with, and each time the queue runs low
constexpr int kFirstSongs = 12;
constexpr int kMoreSongs = 15;
/// the queue is topped up when this few are left to play
constexpr int kLowWater = 5;
/// a top-up that added nothing is tried again this long after, twice as
/// long each time it fails again, up to the most
constexpr int kRetryFirstMs = 5'000;
constexpr int kRetryMostMs = 60'000;
/// a top-up still waiting on spotify this long is given up on: a request on
/// a connection that died may never be answered, and would hold every
/// top-up after it
constexpr int kTopUpStallMs = 45'000;
/// the share of new songs; the rest are saved ones
constexpr double kFreshShare = 0.7;
/// no artist again within this many songs, where that can be helped
constexpr int kArtistSpacing = 4;
/// from one radio, no more than this many songs by one artist
constexpr int kPerArtistPerRadio = 3;
/// a new song heard here this recently is not new
constexpr qint64 kHeardLatelySeconds = 30LL * 24 * 60 * 60;
/// a song heard this much of was heard out
constexpr double kHeardOutShare = 0.85;
/// new songs are chosen from this many of the latest radios
constexpr qsizetype kRadiosKept = 6;
/// the radios of songs the person wants more like give this share of the
/// new songs, before taking their turns with the others for the rest
constexpr double kWantedMoreShare = 0.5;
/// with fewer songs saved than this, spotify's mixes are seeds too
constexpr qsizetype kFewSaved = 20;
/// an artist with this many songs saved is not left out over one of them
constexpr int kLovedArtistSongs = 3;
/// an artist turned down sits out this many songs
constexpr int kRestingSongs = 25;
/// how close to the mood a song has to be, and how much further each
/// time there are too few
constexpr double kMoodSlack = 0.18;
constexpr double kMoodSlackStep = 0.08;
/// a mood this close to the middle is no mood
constexpr double kMoodDeadZone = 0.12;
/// songs known before ranking among them means anything
constexpr qsizetype kFewestToRank = 40;
/// how close to the mood a seed has to be, where that is known
constexpr double kSeedMoodSlack = 0.2;

QList<Song> songsFromItems(const QString &payload)
{
    QList<Song> songs;
    const QJsonObject page = QJsonDocument::fromJson(payload.toUtf8()).object();
    for (const QJsonValue &value : page.value(QStringLiteral("items")).toArray()) {
        if (const auto song = json::wrappedTrack(value.toObject())) {
            songs.append(*song);
        }
    }
    return songs;
}

/// spotify's mixes made for the account (daily mixes, discover weekly,
/// release radar, daylist, ...) rather than its editors' playlists
bool isPersonalMix(const QString &playlistId)
{
    return playlistId.startsWith(QLatin1StringView("37i9dQZF1E")) || playlistId.startsWith(QLatin1StringView("37i9dQZEVX"));
}

} // namespace

StationStore::StationStore(SpotifySession *session, Settings *settings, LibraryStore *library, BrowseStore *browse,
                           PlaybackController *player, PlayHistory *history, ErrorCenter *errors, QObject *parent)
    : QObject(parent)
    , m_session(session)
    , m_settings(settings)
    , m_library(library)
    , m_browse(browse)
    , m_player(player)
    , m_history(history)
    , m_errors(errors)
    , m_random(QRandomGenerator::global())
    , m_livelinessPath(history->path().isEmpty() ? QString() : paths::dataDirectory() + QStringLiteral("/flow-liveliness.json"))
    , m_tastePath(history->path().isEmpty() ? QString() : paths::dataDirectory() + QStringLiteral("/flow-taste.json"))
{
    if (!s_instance) {
        s_instance = this;
    }
    m_mood = std::clamp(m_settings->value(kMoodKey, 0.0).toDouble(), -1.0, 1.0);
    m_livelinessSave.setSingleShot(true);
    m_livelinessSave.setInterval(2'000);
    connect(&m_livelinessSave, &QTimer::timeout, this, &StationStore::saveLiveliness);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &StationStore::topUpIfLow);
    m_stall.setSingleShot(true);
    m_stall.setInterval(kTopUpStallMs);
    connect(&m_stall, &QTimer::timeout, this, [this] {
        if (!m_work.isRunning()) {
            return;
        }
        qCWarning(lcFlow) << "gave up waiting on spotify for more songs";
        m_work.cancel();
        topUpFailed();
    });
    loadLiveliness();
    loadTaste();

    m_wasActive = isActive();
    if (m_player->hasSong()) {
        m_playing = m_player->currentSong();
    }
    connect(m_player, &PlaybackController::queueChanged, this, &StationStore::followPlayer);
    connect(m_player, &PlaybackController::currentSongChanged, this, &StationStore::followPlayer);
    connect(m_player, &PlaybackController::positionChanged, this, [this] {
        if (m_player->hasSong() && m_player->currentSong().isSameInstance(m_playing)) {
            m_heardMs = std::max<qint64>(m_heardMs, m_player->positionMs());
        }
    });
    connect(m_library, &LibraryStore::savedChanged, this, &StationStore::noteSaved);
}

StationStore::~StationStore()
{
    m_work.cancel();
    m_learning.cancel();
    *m_gone = true;
    if (m_livelinessSave.isActive()) {
        saveLiveliness();
    }
    if (s_instance == this) {
        s_instance = nullptr;
    }
}

StationStore *StationStore::instance()
{
    return s_instance;
}

StationStore *StationStore::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

bool StationStore::isActive() const
{
    return m_player->queueContext() == QLatin1StringView(kContext);
}

void StationStore::setMood(double mood)
{
    mood = std::clamp(mood, -1.0, 1.0);
    if (std::abs(mood) < kMoodDeadZone) {
        mood = 0;
    }
    if (qFuzzyCompare(1.0 + mood, 1.0 + m_mood)) {
        return;
    }
    m_mood = mood;
    m_settings->setValue(kMoodKey, mood);
    emit moodChanged();
    if (!isActive() || m_starting) {
        return;
    }
    // what is queued was chosen for the old mood
    chooseAgain();
}

void StationStore::chooseAgain()
{
    m_work.cancel();
    for (const Song &song : m_player->trimContext(QLatin1StringView(kContext), 1)) {
        m_queued.remove(song.uri);
        const QString seed = m_seedOf.take(song.uri);
        if (!seed.isEmpty()) {
            m_pool.append({song, seed});
        }
    }
    topUpIfLow();
}

void StationStore::start()
{
    if (!m_session->core()) {
        return;
    }
    m_starting = true;
    emit startingChanged();
    detach(runStart(m_work.renew()));
}

double StationStore::liveliness(double energy, double danceability, double tempo, double acousticness)
{
    const double pace = std::clamp((tempo - 70.0) / 110.0, 0.0, 1.0);
    return std::clamp(0.6 * energy + 0.2 * danceability + 0.1 * pace + 0.1 * (1.0 - acousticness), 0.0, 1.0);
}

bool StationStore::suits(double mood, std::optional<double> rank, double slack)
{
    if (mood == 0) {
        return true;
    }
    if (!rank) {
        return false;
    }
    const double mark = 0.5 + 0.45 * mood;
    return std::abs(*rank - mark) <= slack;
}

// --- the run --------------------------------------------------------------------------

QCoro::Task<> StationStore::runStart(CancelToken token)
{
    try {
        co_await m_session->ensureFreshPlaybackConnection();
        throwIfCancelled(token);
        resetRun();
        // spotify's mixes for the account are among the seeds
        m_browse->loadHome();
        const QList<Song> songs = co_await nextSongs(kFirstSongs, {}, token);
        throwIfCancelled(token);
        if (songs.isEmpty()) {
            m_errors->show(tr("Couldn't find anything to play in the flow. Try again in a moment."));
        } else {
            qCInfo(lcFlow) << "starting with" << songs.size() << "songs," << m_pool.size() << "more to choose from";
            m_failures = 0;
            m_player->playContext(QLatin1StringView(kContext), songs);
            detach(runLearnSaved(m_learning.renew()));
        }
    } catch (const Cancelled &) {
        // replaced by a newer start, or the flow is gone: either way not ours to finish
        co_return;
    } catch (const SpotifyError &error) {
        qCWarning(lcFlow) << "could not start:" << error.message();
        m_errors->show(tr("Couldn't start the flow: %1").arg(error.message()));
    }
    m_work.finish(token);
    if (!isCancelled(token)) {
        m_starting = false;
        emit startingChanged();
    }
}

QCoro::Task<> StationStore::runTopUp(CancelToken token)
{
    bool added = false;
    try {
        // the session the radios are asked of plays nothing while soloist
        // does, and can die unnoticed in an hour of it. after a top-up that
        // failed it is made anew, whatever it says of itself
        co_await m_session->ensureFreshPlaybackConnection(m_failures > 0);
        throwIfCancelled(token);
        // after a restart the queue is the flow's, but what it played is not known here
        if (m_queued.isEmpty()) {
            for (const Song &song : m_player->activeQueue()) {
                m_queued.insert(song.uri);
            }
        }
        QStringList recentArtists;
        QList<Song> lately = m_player->upNextSongs();
        if (m_player->hasSong()) {
            lately.prepend(m_player->currentSong());
        }
        for (auto it = lately.crbegin(); it != lately.crend() && recentArtists.size() < kArtistSpacing; ++it) {
            recentArtists.append(station::leadArtist(*it));
        }
        const QList<Song> songs = co_await nextSongs(kMoreSongs, recentArtists, token);
        throwIfCancelled(token);
        if (!songs.isEmpty() && m_player->extendContext(QLatin1StringView(kContext), songs)) {
            qCInfo(lcFlow) << "added" << songs.size() << "songs," << m_pool.size() << "more to choose from";
            added = true;
        }
    } catch (const Cancelled &) {
        co_return;
    } catch (const SpotifyError &error) {
        qCWarning(lcFlow) << "could not add songs:" << error.message();
    }
    m_work.finish(token);
    m_stall.stop();
    if (!added) {
        topUpFailed();
        co_return;
    }
    m_failures = 0;
    // a queue still low after it, songs played meanwhile, gets more
    topUpIfLow();
}

void StationStore::topUpFailed()
{
    ++m_failures;
    if (!isActive()) {
        return;
    }
    // not left until the next song: the queue may run out before it, and
    // the flow ends with it
    const int delay = std::min(kRetryMostMs, kRetryFirstMs << std::min(m_failures - 1, 4));
    qCInfo(lcFlow) << "found no more songs, trying again in" << delay / 1000 << "s";
    m_retry.start(delay);
}

QCoro::Task<QList<Song>> StationStore::nextSongs(int count, QStringList recentArtists, CancelToken token)
{
    const QList<Song> saved = m_library->savedSongList();
    const QHash<QString, station::Listening> listening = station::listeningByUri(m_history->records());
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int freshWanted = saved.isEmpty() ? count : int(std::lround(count * kFreshShare));
    const int familiarWanted = count - freshWanted;

    const auto resting = [&](const Song &song) { return m_restingArtists.contains(station::leadArtist(song)); };
    double slack = kMoodSlack;
    const auto fits = [&](const station::Candidate &candidate) {
        return !resting(candidate.song) && suits(m_mood, rankOf(candidate.song), slack);
    };

    // new radios with every batch, for the flow not to live off the first few
    if (!m_usedSeeds.isEmpty()) {
        co_await growPool(token);
        throwIfCancelled(token);
        dropOldRadios();
    }

    // enough new songs to choose from, asking spotify for more while there
    // are too few, and being less particular about the mood each time
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (std::count_if(m_pool.cbegin(), m_pool.cend(), fits) >= freshWanted) {
            break;
        }
        const bool grew = co_await growPool(token);
        throwIfCancelled(token);
        if (!grew || attempt >= 1) {
            slack += kMoodSlackStep;
        }
    }
    QList<station::Candidate> fitting;
    QList<station::Candidate> rest;
    for (const station::Candidate &candidate : std::as_const(m_pool)) {
        (fits(candidate) ? fitting : rest).append(candidate);
    }
    const QList<station::Candidate> fresh =
        station::takeFresh(fitting, freshWanted, *m_random, m_wantedMore, kWantedMoreShare);
    m_pool = rest + fitting;

    // saved songs, the forgotten ones most, as lively as the mood asks
    QList<Song> familiar;
    if (familiarWanted > 0) {
        const int drawn = m_mood == 0 ? familiarWanted * 2 : familiarWanted * 6;
        QList<Song> choices = station::pickFamiliar(saved, listening, drawn, m_queued, now, *m_random, &m_taste);
        choices.removeIf(resting);
        if (m_mood != 0) {
            co_await learnLiveliness(choices, token);
            throwIfCancelled(token);
            choices.removeIf([&](const Song &song) { return !suits(m_mood, rankOf(song), slack + kMoodSlackStep); });
        }
        familiar = choices.mid(0, familiarWanted);
    }

    QList<Song> freshSongs;
    for (const station::Candidate &candidate : fresh) {
        freshSongs.append(candidate.song);
        m_seedOf.insert(candidate.song.uri, candidate.seed);
    }
    const QList<Song> songs = station::arrange(freshSongs, familiar, recentArtists, kArtistSpacing);
    for (const Song &song : songs) {
        m_queued.insert(song.uri);
    }
    qCDebug(lcFlow) << "chose" << freshSongs.size() << "new and" << familiar.size() << "saved songs, mood" << m_mood
                    << "slack" << slack;
    co_return songs;
}

QCoro::Task<bool> StationStore::growPool(CancelToken token)
{
    const QStringList seeds = nextSeeds(m_usedSeeds.isEmpty() ? 3 : 2);
    if (seeds.isEmpty()) {
        co_return false;
    }
    PlaybackCore *core = m_session->core();
    if (!core) {
        co_return false;
    }
    const QHash<QString, station::Listening> listening = station::listeningByUri(m_history->records());
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QSet<QString> pooled;
    for (const station::Candidate &candidate : std::as_const(m_pool)) {
        pooled.insert(candidate.song.uri);
    }

    QList<Song> added;
    for (const QString &seed : seeds) {
        throwIfCancelled(token);
        m_usedSeeds.insert(seed);
        m_seedOrder.append(seed);
        try {
            QString list = seed;
            if (seed.startsWith(QLatin1StringView("spotify:track:"))) {
                const QString radio = co_await core->trackRadioJson(seed);
                list = QJsonDocument::fromJson(radio.toUtf8()).object().value(QStringLiteral("uri")).toString();
            }
            throwIfCancelled(token);
            if (list.isEmpty()) {
                continue;
            }
            const QList<Song> songs = songsFromItems(co_await core->playlistJson(list));
            throwIfCancelled(token);
            QHash<QString, int> byArtist;
            int kept = 0;
            for (const Song &song : songs) {
                if (!song.isPlayable || song.uri == seed || m_library->isSaved(song.uri) || m_queued.contains(song.uri)
                    || pooled.contains(song.uri)) {
                    continue;
                }
                // a new song is one not heard here lately
                if (const auto heard = listening.constFind(song.uri);
                    heard != listening.cend() && heard->lastPlayed.secsTo(now) < kHeardLatelySeconds) {
                    continue;
                }
                if (++byArtist[station::leadArtist(song)] > kPerArtistPerRadio) {
                    continue;
                }
                // not one the person turned down, and an artist they skip
                // a lot only now and then
                if (m_taste.rejects(song, now) || m_random->generateDouble() > m_taste.welcome(song, now)) {
                    continue;
                }
                pooled.insert(song.uri);
                m_pool.append({song, seed});
                added.append(song);
                ++kept;
            }
            qCDebug(lcFlow) << "radio of" << seed << "gave" << songs.size() << "songs, kept" << kept;
        } catch (const Cancelled &) {
            throw;
        } catch (const SpotifyError &error) {
            qCWarning(lcFlow) << "no radio for" << seed << ":" << error.message();
        }
    }
    co_await learnLiveliness(added, token);
    co_return !added.isEmpty();
}

QCoro::Task<> StationStore::learnLiveliness(QList<Song> songs, CancelToken token)
{
    QStringList ids;
    for (const Song &song : songs) {
        const QString id = song.isLocalFile() ? QString() : song.spotifyId();
        if (!id.isEmpty() && !m_liveliness.contains(id) && !ids.contains(id)) {
            ids.append(id);
        }
    }
    PlaybackCore *core = m_session->core();
    if (ids.isEmpty() || !core) {
        co_return;
    }
    try {
        const QString json = co_await core->audioFeaturesJson(ids);
        throwIfCancelled(token);
        const QJsonArray features = QJsonDocument::fromJson(json.toUtf8()).object().value(QStringLiteral("features")).toArray();
        for (const QJsonValue &value : features) {
            const QJsonObject item = value.toObject();
            m_liveliness.insert(item.value(QStringLiteral("id")).toString(),
                                float(liveliness(item.value(QStringLiteral("energy")).toDouble(),
                                                 item.value(QStringLiteral("danceability")).toDouble(),
                                                 item.value(QStringLiteral("tempo")).toDouble(),
                                                 item.value(QStringLiteral("acousticness")).toDouble())));
        }
        // spotify has no measure of the rest: they are not asked about again
        for (const QString &id : std::as_const(ids)) {
            if (!m_liveliness.contains(id)) {
                m_liveliness.insert(id, -1.0F);
            }
        }
        qCDebug(lcFlow) << "learnt how lively" << features.size() << "of" << ids.size() << "songs are";
        reorder();
        m_livelinessSave.start();
    } catch (const Cancelled &) {
        throw;
    } catch (const SpotifyError &error) {
        qCWarning(lcFlow) << "could not learn how lively songs are:" << error.message();
    }
}

QCoro::Task<> StationStore::runLearnSaved(CancelToken token)
{
    try {
        co_await learnLiveliness(m_library->savedSongList(), token);
    } catch (const Cancelled &) {
        co_return;
    }
    m_learning.finish(token);
}

void StationStore::dropOldRadios()
{
    const QStringList latest = m_seedOrder.mid(std::max<qsizetype>(0, m_seedOrder.size() - kRadiosKept));
    // not the radios the person asked for more of: those last the run
    m_pool.removeIf([&](const station::Candidate &candidate) {
        return !latest.contains(candidate.seed) && !m_wantedMore.contains(candidate.seed);
    });
}

QStringList StationStore::nextSeeds(int count)
{
    QStringList seeds;
    const auto take = [&](const QString &uri) {
        if (seeds.size() < count && !uri.isEmpty() && !m_usedSeeds.contains(uri) && !seeds.contains(uri)) {
            seeds.append(uri);
        }
    };

    // songs asked for more of and songs saved along the way say the most
    while (!m_savedSeeds.isEmpty() && seeds.size() < count) {
        take(m_savedSeeds.takeFirst());
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    QList<Song> saved = m_library->savedSongList();

    // too little saved to go by: one of spotify's mixes for the account, every other time
    if (saved.size() < kFewSaved && seeds.size() < count && m_usedSeeds.size() % 2 == 0) {
        QStringList mixes;
        for (const QVariant &section : m_browse->homeSections()) {
            for (const QVariant &value : section.toMap().value(QStringLiteral("items")).toList()) {
                const QVariantMap item = value.toMap();
                const QString uri = item.value(QStringLiteral("uri")).toString();
                if (item.value(QStringLiteral("kind")).toString() == QLatin1StringView("playlist")
                    && isPersonalMix(uri.section(u':', 2)) && !m_usedSeeds.contains(uri)) {
                    mixes.append(uri);
                }
            }
        }
        if (!mixes.isEmpty()) {
            take(mixes.at(m_random->bounded(int(mixes.size()))));
        }
    }

    // a saved song heard a lot of late, and any saved one. the history does
    // not tell what the flow played from what the person chose, saving does
    const QDateTime monthAgo = now.addDays(-30);
    QHash<QString, int> lately;
    for (const PlayRecord &record : m_history->records()) {
        if (record.startedAt >= monthAgo && m_library->isSaved(record.song.uri) && !m_taste.rejects(record.song, now)) {
            ++lately[record.song.uri];
        }
    }
    QStringList favourites = lately.keys();
    std::sort(favourites.begin(), favourites.end(),
              [&](const QString &a, const QString &b) { return lately.value(a) > lately.value(b); });
    favourites = favourites.mid(0, 40);
    favourites.removeIf([&](const QString &uri) { return m_usedSeeds.contains(uri); });
    // a seed as lively as the mood asks, where one is known to be: its
    // radio is mostly songs like it
    const auto suitsMood = [&](const QString &uri) {
        return suits(m_mood, rankOfId(uri.section(u':', 2)), kSeedMoodSlack);
    };
    if (m_mood != 0 && std::any_of(favourites.cbegin(), favourites.cend(), suitsMood)) {
        favourites.removeIf([&](const QString &uri) { return !suitsMood(uri); });
    }
    saved.removeIf([&](const Song &song) { return song.isLocalFile() || !song.isPlayable || m_taste.rejects(song, now); });
    for (int guard = 0; seeds.size() < count && guard < 8; ++guard) {
        const bool fromLately = !favourites.isEmpty() && (saved.isEmpty() || m_random->bounded(2) == 0);
        if (fromLately) {
            take(favourites.takeAt(m_random->bounded(int(favourites.size()))));
        } else if (!saved.isEmpty()) {
            QString uri;
            for (int draw = 0; draw < (m_mood == 0 ? 1 : 8); ++draw) {
                uri = saved.at(m_random->bounded(int(saved.size()))).uri;
                if (suitsMood(uri) && !m_usedSeeds.contains(uri)) {
                    break;
                }
            }
            take(uri);
        } else {
            break;
        }
    }
    return seeds;
}

std::optional<double> StationStore::rankOf(const Song &song) const
{
    return rankOfId(song.spotifyId());
}

std::optional<double> StationStore::rankOfId(const QString &id) const
{
    const auto found = m_liveliness.constFind(id);
    if (found == m_liveliness.cend() || *found < 0) {
        return std::nullopt;
    }
    // too few known to rank by: as lively as it is
    if (m_ordered.size() < kFewestToRank) {
        return double(*found);
    }
    const auto [below, through] = std::equal_range(m_ordered.cbegin(), m_ordered.cend(), *found);
    const double place = double(below - m_ordered.cbegin()) + double(through - below) / 2.0;
    return place / double(m_ordered.size());
}

void StationStore::reorder()
{
    m_ordered.clear();
    for (const float value : std::as_const(m_liveliness)) {
        if (value >= 0) {
            m_ordered.append(value);
        }
    }
    std::sort(m_ordered.begin(), m_ordered.end());
}

// --- following along ------------------------------------------------------------------

void StationStore::followPlayer()
{
    const bool active = isActive();
    if (active != m_wasActive) {
        m_wasActive = active;
        if (!active) {
            m_work.cancel();
            m_retry.stop();
            m_stall.stop();
            m_failures = 0;
        }
        emit activeChanged();
    }
    const std::optional<Song> current = m_player->hasSong() ? std::optional(m_player->currentSong()) : std::nullopt;
    if (!current || !current->isSameInstance(m_playing)) {
        if (m_playing.isValid()) {
            judge(m_playing, m_heardMs);
        }
        m_playing = current.value_or(Song());
        m_heardMs = 0;
    }
    topUpIfLow();
}

void StationStore::topUpIfLow()
{
    if (!isActive() || m_starting || m_work.isRunning() || m_player->upNextSongs().size() > kLowWater) {
        return;
    }
    m_retry.stop();
    m_stall.start();
    detach(runTopUp(m_work.renew()));
}

void StationStore::judge(const Song &song, qint64 heardMs)
{
    for (auto it = m_restingArtists.begin(); it != m_restingArtists.end();) {
        it = --it.value() <= 0 ? m_restingArtists.erase(it) : std::next(it);
    }
    // a song skipped says nothing: not wanting it now is not disliking it,
    // and that is what the buttons are for. one heard out is liked
    if (!m_queued.contains(song.uri) || m_taste.isDisliked(song.uri)) {
        return;
    }
    if (song.durationMs > 0 && heardMs >= song.durationMs * kHeardOutShare) {
        m_taste.noteFinished(song, QDateTime::currentDateTimeUtc());
        saveTaste();
    }
}

void StationStore::tellAgainst(const Song &song)
{
    // not this artist for a while, and less of the radio it came from
    m_restingArtists.insert(station::leadArtist(song), kRestingSongs);
    const QString seed = m_seedOf.value(song.uri);
    if (seed.isEmpty()) {
        return;
    }
    QList<qsizetype> rows;
    for (qsizetype row = 0; row < m_pool.size(); ++row) {
        if (m_pool.at(row).seed == seed) {
            rows.append(row);
        }
    }
    std::shuffle(rows.begin(), rows.end(), *m_random);
    rows = rows.mid(0, (rows.size() + 1) / 2);
    std::sort(rows.begin(), rows.end(), std::greater<>());
    for (const qsizetype row : std::as_const(rows)) {
        m_pool.removeAt(row);
    }
    qCDebug(lcFlow) << "told against" << song.name << "- dropped" << rows.size() << "more from its radio";
}

void StationStore::dislike(const Song &song)
{
    if (song.uri.isEmpty() || song.isLocalFile() || m_taste.isDisliked(song.uri)) {
        return;
    }
    m_taste.dislike(song, QDateTime::currentDateTimeUtc());
    saveTaste();
    ++m_tasteRevision;
    emit tasteChanged();
    m_pool.removeIf([&](const station::Candidate &candidate) { return candidate.song.uri == song.uri; });
    if (isActive() && m_queued.contains(song.uri)) {
        tellAgainst(song);
        if (m_player->hasSong() && m_player->currentSong().uri == song.uri && m_player->canSkipForward()) {
            m_player->skipForward();
        }
    }
}

void StationStore::notNow(const Song &song)
{
    if (song.uri.isEmpty() || song.isLocalFile()) {
        return;
    }
    m_taste.snooze(song, QDateTime::currentDateTimeUtc());
    saveTaste();
    ++m_tasteRevision;
    emit tasteChanged();
    m_pool.removeIf([&](const station::Candidate &candidate) { return candidate.song.uri == song.uri; });
    if (isActive() && m_player->hasSong() && m_player->currentSong().uri == song.uri && m_player->canSkipForward()) {
        m_player->skipForward();
    }
}

QString StationStore::banish(const Song &song)
{
    if (song.uri.isEmpty() || song.isLocalFile()) {
        return {};
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QString artist = station::leadArtist(song);
    const bool artistOut = savedByArtist().value(artist) < kLovedArtistSongs;
    if (artistOut) {
        m_taste.banish(song, now);
    } else {
        m_taste.dislike(song, now);
    }
    saveTaste();
    ++m_tasteRevision;
    emit tasteChanged();

    m_restingArtists.insert(artist, kRestingSongs);
    const QString seed = m_seedOf.value(song.uri);
    const auto unwanted = [&](const Song &other, const QString &from) {
        return (!seed.isEmpty() && from == seed) || station::leadArtist(other) == artist || m_taste.rejects(other, now);
    };
    m_pool.removeIf([&](const station::Candidate &candidate) { return unwanted(candidate.song, candidate.seed); });
    if (isActive()) {
        dropQueued([&](const Song &other) { return unwanted(other, m_seedOf.value(other.uri)); });
        if (m_player->hasSong() && m_player->currentSong().uri == song.uri && m_player->canSkipForward()) {
            m_player->skipForward();
        }
    }
    detach(runTellAgainstLike(song, m_gone));
    if (!artistOut) {
        return {};
    }
    return song.artistItems.isEmpty() ? song.artists : song.artistItems.constFirst().name;
}

QCoro::Task<> StationStore::runTellAgainstLike(Song song, CancelToken token)
{
    PlaybackCore *core = m_session->core();
    if (!core) {
        co_return;
    }
    try {
        const QString radio = co_await core->trackRadioJson(song.uri);
        throwIfCancelled(token);
        const QString list = QJsonDocument::fromJson(radio.toUtf8()).object().value(QStringLiteral("uri")).toString();
        if (list.isEmpty()) {
            co_return;
        }
        const QList<Song> alike = songsFromItems(co_await core->playlistJson(list));
        throwIfCancelled(token);

        // each artist once, however many of their songs are there, and none
        // the person has songs of: those they chose themselves
        const QHash<QString, int> loved = savedByArtist();
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QSet<QString> artists;
        for (const Song &other : alike) {
            const QString artist = station::leadArtist(other);
            if (!artist.isEmpty() && !loved.contains(artist) && !artists.contains(artist)) {
                artists.insert(artist);
                m_taste.noteLikeUnwanted(other, now);
            }
        }
        saveTaste();
        const auto unwanted = [&](const Song &other) { return artists.contains(station::leadArtist(other)); };
        m_pool.removeIf([&](const station::Candidate &candidate) { return unwanted(candidate.song); });
        dropQueued(unwanted);
        qCDebug(lcFlow) << "banished" << song.name << "- less of" << artists.size() << "artists like it";
    } catch (const Cancelled &) {
        co_return;
    } catch (const SpotifyError &error) {
        qCWarning(lcFlow) << "could not tell what is like" << song.name << ":" << error.message();
    }
}

void StationStore::dropQueued(const std::function<bool(const Song &)> &unwanted)
{
    const QList<Song> upcoming = isActive() ? m_player->upNextSongs() : QList<Song> {};
    if (std::none_of(upcoming.cbegin(), upcoming.cend(), unwanted)) {
        return;
    }
    QList<Song> kept = upcoming;
    kept.removeIf(unwanted);
    // something has to play until more is found
    if (kept.isEmpty()) {
        kept.append(upcoming.constFirst());
    }
    m_player->replaceUpcoming(QLatin1StringView(kContext), kept);
}

QHash<QString, int> StationStore::savedByArtist() const
{
    QHash<QString, int> counts;
    for (const Song &song : m_library->savedSongList()) {
        ++counts[station::leadArtist(song)];
    }
    return counts;
}

void StationStore::undislike(const Song &song)
{
    if (!m_taste.isDisliked(song.uri)) {
        return;
    }
    m_taste.undislike(song);
    saveTaste();
    ++m_tasteRevision;
    emit tasteChanged();
}

void StationStore::moreLike(const Song &song)
{
    if (song.uri.isEmpty() || song.isLocalFile() || !isActive() || m_starting) {
        return;
    }
    if (m_wantedMore.removeAll(song.uri) > 0) {
        // taken back: what is left of its radio is a radio like any other
        m_savedSeeds.removeAll(song.uri);
        ++m_tasteRevision;
        emit tasteChanged();
        return;
    }
    m_wantedMore.append(song.uri);
    m_restingArtists.remove(station::leadArtist(song));
    // its radio is the next one asked for, again if it was before: most of
    // it may have gone with the old radios since
    m_usedSeeds.remove(song.uri);
    m_savedSeeds.removeAll(song.uri);
    m_savedSeeds.prepend(song.uri);
    ++m_tasteRevision;
    emit tasteChanged();
    qCDebug(lcFlow) << "more like" << song.name << "wanted";
    chooseAgain();
}

void StationStore::noteSaved()
{
    // a new song saved while the flow played it: its radio is next
    for (auto it = m_seedOf.cbegin(); it != m_seedOf.cend(); ++it) {
        if (!it.value().isEmpty() && m_library->isSaved(it.key()) && !m_usedSeeds.contains(it.key())
            && !m_savedSeeds.contains(it.key())) {
            m_savedSeeds.append(it.key());
        }
    }
}

void StationStore::resetRun()
{
    m_pool.clear();
    m_seedOf.clear();
    m_queued.clear();
    m_usedSeeds.clear();
    m_seedOrder.clear();
    m_savedSeeds.clear();
    m_wantedMore.clear();
    m_restingArtists.clear();
}

// --- the person's taste, kept --------------------------------------------------------------

void StationStore::loadTaste()
{
    if (m_tastePath.isEmpty()) {
        return;
    }
    QFile file(m_tastePath);
    if (file.open(QIODevice::ReadOnly)) {
        m_taste = station::Taste::fromJson(QJsonDocument::fromJson(file.readAll()).object());
    }
}

void StationStore::saveTaste()
{
    if (m_tastePath.isEmpty()) {
        return;
    }
    QSaveFile file(m_tastePath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(m_taste.toJson(QDateTime::currentDateTimeUtc())).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

// --- how lively songs are, kept ----------------------------------------------------------

void StationStore::loadLiveliness()
{
    if (m_livelinessPath.isEmpty()) {
        return;
    }
    QFile file(m_livelinessPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = kept.constBegin(); it != kept.constEnd(); ++it) {
        m_liveliness.insert(it.key(), float(it.value().toDouble(-1)));
    }
    reorder();
}

void StationStore::saveLiveliness()
{
    if (m_livelinessPath.isEmpty()) {
        return;
    }
    QJsonObject kept;
    for (auto it = m_liveliness.cbegin(); it != m_liveliness.cend(); ++it) {
        kept.insert(it.key(), std::round(double(it.value()) * 1000.0) / 1000.0);
    }
    QSaveFile file(m_livelinessPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

} // namespace swiftify
