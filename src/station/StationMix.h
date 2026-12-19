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
#include "stats/StatsTypes.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QStringList>

class QRandomGenerator;

namespace swiftify::station {

class Taste;

/// how much of a song was heard on this computer
struct Listening {
    int plays = 0;
    QDateTime lastPlayed;
};

/// a song spotify suggested, and the seed it came from
struct Candidate {
    Song song;
    /// the song or mix whose radio it is, to let a skip tell against the rest of it
    QString seed;
};

/// plays and the last of them, by song uri
QHash<QString, Listening> listeningByUri(const QList<PlayRecord> &records);

/// how much a saved song is wanted back: most for one not heard in a long
/// while, or heard only a few times; none for one heard in the last few
/// days. `position` is its place in the saved songs, the newest first, which
/// is all there is to go on for a song this computer never played
double familiarWeight(int position, int savedCount, const Listening *listening, const QDateTime &now);

/// `count` saved songs, drawn by familiarWeight and by how welcome `taste`
/// finds them, none of them in `skip`
QList<Song> pickFamiliar(const QList<Song> &saved, const QHash<QString, Listening> &listening, int count,
                         const QSet<QString> &skip, const QDateTime &now, QRandomGenerator &random,
                         const Taste *taste = nullptr);

/// takes `count` of the candidates, a seed at a time in turn so no one seed
/// fills a batch, and removes them from `pool`. the radios of `favoured`
/// seeds, what the person asked for more of, give `favouredShare` of them
/// first, as far as they have that many, and then take their turns with the rest
QList<Candidate> takeFresh(QList<Candidate> &pool, int count, QRandomGenerator &random,
                           const QStringList &favoured = {}, double favouredShare = 0);

/// the first artist of a song, what spacing goes by
QString leadArtist(const Song &song);

/// `fresh` and `familiar` as one run: familiar songs spread evenly through it,
/// and no artist again within `spacing` songs of itself where that can be
/// helped, `recentArtists` (the last first) being what played just before
QList<Song> arrange(const QList<Song> &fresh, const QList<Song> &familiar, const QStringList &recentArtists,
                    int spacing);

} // namespace swiftify::station
