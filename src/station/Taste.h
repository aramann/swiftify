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
#include <QList>
#include <QString>

namespace swiftify::station {

/// what the flow has learnt of the person's taste, kept between sessions:
/// songs skipped early, songs heard to the end, and songs they said they do
/// not want. skips and finishes fade, half gone in a month, so a bad day
/// does not count forever; a song said to be unwanted stays so until it is
/// wanted again.
class Taste {
public:
    /// a skipped song, and its artist a little
    void noteSkip(const Song &song, const QDateTime &now);
    /// a song heard to the end, its artist a little more welcome; a new one
    /// is kept to make a radio of (finishedLately)
    void noteFinished(const Song &song, bool isNew, const QDateTime &now);
    /// the person does not want the song in the flow; counts against its artist as two skips
    void dislike(const Song &song, const QDateTime &now);
    /// the song is wanted again
    void undislike(const Song &song);

    bool isDisliked(const QString &uri) const { return m_disliked.contains(uri); }
    /// skips of the song as they stand now, faded
    double skips(const QString &uri, const QDateTime &now) const;
    /// a song left out of the flow: unwanted, or skipped again and again
    bool rejects(const Song &song, const QDateTime &now) const;
    /// how welcome a song is, 0 to 1: lower for one skipped, and for an
    /// artist skipped more than heard out, though never quite gone
    double welcome(const Song &song, const QDateTime &now) const;
    /// new songs heard to the end lately, the latest first, for radios of their own
    QStringList finishedLately(const QDateTime &now) const;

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

    QHash<QString, Fading> m_songSkips;
    QHash<QString, Fading> m_artistSkips;
    QHash<QString, Fading> m_artistFinishes;
    QHash<QString, QDateTime> m_disliked;
    /// new songs heard out, uri and when
    QList<QPair<QString, QDateTime>> m_finished;
};

} // namespace swiftify::station
