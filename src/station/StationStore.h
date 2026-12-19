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

#include "core/Async.h"
#include "station/StationMix.h"
#include "station/Taste.h"

#include <QHash>
#include <QRandomGenerator>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <optional>

class QQmlEngine;
class QJSEngine;

namespace swiftify {

class BrowseStore;
class ErrorCenter;
class LibraryStore;
class PlaybackController;
class PlayHistory;
class Settings;
class SpotifySession;

/// the flow: one queue that never ends, of whatever there is, no genre or
/// artist chosen. songs new to the person, from spotify's radio of songs
/// they love, with saved songs they have not heard in a while among them, a
/// third or so. only saved songs are made radios of: what the flow itself
/// came up with, heard out or not, would lead it further off with each radio.
/// a song skipped says nothing, one not wanted just now sits out a couple of
/// weeks, one heard out is liked, one banished takes what is like it along, a song saved along the way becomes a radio
/// of its own, one asked for more of a radio that leads the run, and the mood (calmer to livelier) keeps to how energetic
/// spotify measured each song to be.
///
/// it is a queue of the player's (PlaybackController::playContext), topped
/// up as it runs low, which playing anything else ends.
class StationStore : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Station)
    QML_SINGLETON

    /// whether what plays is the flow
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged FINAL)
    /// gathering the first songs
    Q_PROPERTY(bool starting READ isStarting NOTIFY startingChanged FINAL)
    /// -1 the calmest, 1 the liveliest, 0 anything
    Q_PROPERTY(double mood READ mood WRITE setMood NOTIFY moodChanged FINAL)
    /// changes whenever what is known of the person's taste does, for bindings on isDisliked
    Q_PROPERTY(int tasteRevision READ tasteRevision NOTIFY tasteChanged FINAL)

public:
    /// what the flow's queue is known by in the player
    static constexpr auto kContext = "swiftify:flow";

    StationStore(SpotifySession *session, Settings *settings, LibraryStore *library, BrowseStore *browse,
                 PlaybackController *player, PlayHistory *history, ErrorCenter *errors, QObject *parent = nullptr);
    ~StationStore() override;

    static StationStore *instance();
    static StationStore *create(QQmlEngine *, QJSEngine *);

    bool isActive() const;
    bool isStarting() const { return m_starting; }
    double mood() const { return m_mood; }
    void setMood(double mood);

    /// starts the flow afresh
    Q_INVOKABLE void start();

    int tasteRevision() const { return m_tasteRevision; }
    /// the person does not want `song` in the flow: it is left out from now
    /// on, its artist less often, and if it is playing in the flow the next song plays
    Q_INVOKABLE void dislike(const swiftify::Song &song);
    /// the person does not want to hear `song` now: it sits out a couple of
    /// weeks, its artist comes a little less often, and if it is playing in
    /// the flow the next song plays
    Q_INVOKABLE void notNow(const swiftify::Song &song);
    /// the person wants nothing like `song`: it is out, and so is its artist
    /// unless they saved several songs of theirs; the rest of the radio it
    /// came from goes, queued songs too, and the artists spotify puts next
    /// to it come less often. the name of the artist, when they are out too
    Q_INVOKABLE QString banish(const swiftify::Song &song);
    /// `song` may play in the flow again
    Q_INVOKABLE void undislike(const swiftify::Song &song);
    Q_INVOKABLE bool isDisliked(const QString &uri) const { return m_taste.isDisliked(uri); }
    /// the person wants more like `song` now: its radio is asked for next,
    /// gives a good half of the new songs while it lasts, and what was queued
    /// past the next song makes way for it. it holds for this run of the flow
    /// and says nothing of their taste beyond it; asked again, it is taken back
    Q_INVOKABLE void moreLike(const swiftify::Song &song);
    Q_INVOKABLE bool wantsMoreLike(const QString &uri) const { return m_wantedMore.contains(uri); }

    /// how lively a song sounds, 0 to 1, from how spotify measured it
    static double liveliness(double energy, double danceability, double tempo, double acousticness);
    /// whether a song suits `mood`, within `slack` of its mark. `rank` is how
    /// lively it is among the songs known here, 0 the calmest and 1 the
    /// liveliest: everyone's music is livelier or calmer than the next
    /// person's, and the calm end of it is what calm means to them
    static bool suits(double mood, std::optional<double> rank, double slack);

signals:
    void activeChanged();
    void startingChanged();
    void moodChanged();
    void tasteChanged();

private:
    QCoro::Task<> runStart(CancelToken token);
    QCoro::Task<> runTopUp(CancelToken token);
    /// the next `count` songs, fresh and familiar, as they are to play
    QCoro::Task<QList<Song>> nextSongs(int count, QStringList recentArtists, CancelToken token);
    /// asks spotify for more songs to choose from; false when there was nothing to ask about
    QCoro::Task<bool> growPool(CancelToken token);
    /// learns how lively the songs not yet known are
    QCoro::Task<> learnLiveliness(QList<Song> songs, CancelToken token);
    /// the radios to ask for next: songs saved along the way, then saved ones
    /// heard a lot of late, then any saved. spotify's mixes for the account
    /// only stand in for someone with hardly a song saved
    QStringList nextSeeds(int count);
    /// songs from all but the latest few radios leave the pool: what is left
    /// of a radio after its turns is what chance passed over, and the same
    /// few radios for hours make the flow all of a kind
    void dropOldRadios();
    /// what spotify puts next to `song`, turned down, is less welcome
    QCoro::Task<> runTellAgainstLike(Song song, CancelToken token);
    /// what is queued past the next song was chosen for what no longer
    /// holds: the new songs of it go back to choose from, and the queue fills again
    void chooseAgain();
    /// takes the queued songs `unwanted` picks out of what is to play
    void dropQueued(const std::function<bool(const Song &)> &unwanted);
    /// saved songs by each artist, by station::leadArtist
    QHash<QString, int> savedByArtist() const;
    /// where a song is among the songs known here, from the calmest to the
    /// liveliest (suits)
    std::optional<double> rankOf(const Song &song) const;
    std::optional<double> rankOfId(const QString &trackId) const;
    /// learns how lively all the saved songs are, once, for choosing among
    /// them and the seeds by mood
    QCoro::Task<> runLearnSaved(CancelToken token);
    /// sorts what is known again, for rankOf
    void reorder();

    void followPlayer();
    void topUpIfLow();
    /// a top-up added nothing: it is tried again soon, sooner than the next song
    void topUpFailed();
    /// the song that played was heard out or not, and what that says
    void judge(const Song &song, qint64 heardMs);
    /// less of the radio `song` came from, and not its artist for a while
    void tellAgainst(const Song &song);
    void noteSaved();
    void resetRun();
    void loadLiveliness();
    void saveLiveliness();
    void loadTaste();
    void saveTaste();

    SpotifySession *m_session;
    Settings *m_settings;
    LibraryStore *m_library;
    BrowseStore *m_browse;
    PlaybackController *m_player;
    PlayHistory *m_history;
    ErrorCenter *m_errors;

    double m_mood = 0;
    bool m_starting = false;
    bool m_wasActive = false;
    TaskSlot m_work;
    /// tries a top-up that failed again
    QTimer m_retry;
    /// gives up on a top-up that spotify never answers
    QTimer m_stall;
    /// top-ups in a row that added nothing
    int m_failures = 0;
    QRandomGenerator *m_random;

    /// suggestions not yet played, and the seed each came from
    QList<station::Candidate> m_pool;
    /// what each song the flow queued came from, empty for a saved song
    QHash<QString, QString> m_seedOf;
    QSet<QString> m_queued;
    QSet<QString> m_usedSeeds;
    /// the seeds in the order their radios were asked for
    QStringList m_seedOrder;
    /// songs saved while the flow played them, still to be made radios of
    QStringList m_savedSeeds;
    /// songs the person wants more like now (moreLike), seeds of radios all
    QStringList m_wantedMore;
    /// artists turned down, left out for a while: artist and songs to go
    QHash<QString, int> m_restingArtists;
    /// how lively each song is, by track id, as far as known
    QHash<QString, float> m_liveliness;
    /// every known liveliness, sorted
    QList<float> m_ordered;
    TaskSlot m_learning;
    /// withdraws every runTellAgainstLike as the flow goes
    CancelToken m_gone = std::make_shared<bool>(false);
    QString m_livelinessPath;
    QTimer m_livelinessSave;

    /// skips, finishes and songs not wanted, kept
    station::Taste m_taste;
    QString m_tastePath;
    int m_tasteRevision = 0;

    /// the song playing and how much of it was heard
    Song m_playing;
    qint64 m_heardMs = 0;
};

} // namespace swiftify
