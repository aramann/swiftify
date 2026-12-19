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

#include "spotify/SpotifyTypes.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QString>

namespace swiftify::station {

/// what the flow has learnt of the person's taste, kept between sessions:
/// songs heard to the end, songs not wanted just now, and songs and artists
/// they said they do not want. a skip says nothing, and not wanting a song
/// at the moment says only a little against its artist. finishes fade, half gone in a month; a
/// song not wanted now comes back in a couple of weeks; what is said to be
/// unwanted stays so until it is wanted again.
class Taste {
public:
    /// the person does not want to hear the song now: it sits out a while,
    /// and its artist comes a little less often
    void snooze(const Song &song, const QDateTime &now);
    /// a song heard to the end, its artist a little more welcome
    void noteFinished(const Song &song, const QDateTime &now);
    /// the person does not want the song in the flow; counts against its artist as two skips
    void dislike(const Song &song, const QDateTime &now);
    /// nor anything else by its artist
    void banish(const Song &song, const QDateTime &now);
    /// `song` is like one turned down (they share a radio): its artist comes less often
    void noteLikeUnwanted(const Song &song, const QDateTime &now);
    /// the song is wanted again, and its artist when it was this song that had them left out
    void undislike(const Song &song);

    bool isDisliked(const QString &uri) const { return m_disliked.contains(uri); }
    /// whether the song is sitting out, not wanted just now
    bool isSnoozed(const QString &uri, const QDateTime &now) const;
    /// a song left out of the flow: it or its artist unwanted, or it not wanted just now
    bool rejects(const Song &song, const QDateTime &now) const;
    /// how welcome a song is, 0 to 1: lower for an artist turned down more
    /// than heard out, or like ones turned down, though never quite gone
    double welcome(const Song &song, const QDateTime &now) const;

    QJsonObject toJson(const QDateTime &now) const;
    static Taste fromJson(const QJsonObject &json);

private:
    /// an amount that fades with time
    struct Fading {
        double amount = 0;
        QDateTime at;
        double now(const QDateTime &when) const;
        void add(double more, const QDateTime &when);
    };

    /// songs not wanted just now, and until when
    QHash<QString, QDateTime> m_snoozed;
    /// what counts against each artist: songs of theirs turned down, and
    /// their being like songs turned down
    QHash<QString, Fading> m_artistSkips;
    QHash<QString, Fading> m_artistFinishes;
    QHash<QString, QDateTime> m_disliked;
    /// artists left out, and the uri of the song that had them so
    QHash<QString, QString> m_banished;
};

} // namespace swiftify::station
