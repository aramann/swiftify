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

#include "station/Taste.h"

#include "station/StationMix.h"

#include <algorithm>
#include <cmath>

namespace swiftify::station {
namespace {

/// skips and finishes are half gone after this long
constexpr double kHalfLifeDays = 30;
/// what has faded below this is forgotten
constexpr double kForgotten = 0.05;
/// a song not wanted just now sits out this long
constexpr qint64 kSnoozeDays = 14;
/// a song said to be unwanted counts this much against its artist
constexpr double kDislikeWeight = 2;
/// a song not wanted just now counts this little against its artist: a
/// quarter of a song turned down, and a finish makes up for it
constexpr double kNotNowWeight = 0.5;
/// a finish makes up for this much of what counts against the artist
constexpr double kFinishMakesUp = 0.5;
/// however skipped, an artist keeps this much of a chance
constexpr double kLeastWelcome = 0.2;
/// an artist in the radio of a song turned down counts as skipped this many times
constexpr double kLikeUnwantedWeight = 2;

QString stamp(const QDateTime &time)
{
    return time.toUTC().toString(Qt::ISODate);
}

QDateTime parseStamp(const QJsonValue &value)
{
    return QDateTime::fromString(value.toString(), Qt::ISODate);
}

}

double Taste::Fading::now(const QDateTime &when) const
{
    if (!at.isValid()) {
        return amount;
    }
    const double days = std::max(0.0, double(at.secsTo(when)) / 86'400.0);
    return amount * std::exp2(-days / kHalfLifeDays);
}

void Taste::Fading::add(double more, const QDateTime &when)
{
    amount = now(when) + more;
    at = when;
}

void Taste::snooze(const Song &song, const QDateTime &now)
{
    m_snoozed.insert(song.uri, now.addDays(kSnoozeDays));
    m_artistSkips[leadArtist(song)].add(kNotNowWeight, now);
}

bool Taste::isSnoozed(const QString &uri, const QDateTime &now) const
{
    const auto found = m_snoozed.constFind(uri);
    return found != m_snoozed.cend() && *found > now;
}

void Taste::noteFinished(const Song &song, const QDateTime &now)
{
    m_artistFinishes[leadArtist(song)].add(1, now);
}

void Taste::dislike(const Song &song, const QDateTime &now)
{
    if (m_disliked.contains(song.uri)) {
        return;
    }
    m_disliked.insert(song.uri, now);
    m_artistSkips[leadArtist(song)].add(kDislikeWeight, now);
}

void Taste::banish(const Song &song, const QDateTime &now)
{
    dislike(song, now);
    if (const QString artist = leadArtist(song); !artist.isEmpty()) {
        m_banished.insert(artist, song.uri);
    }
}

void Taste::noteLikeUnwanted(const Song &song, const QDateTime &now)
{
    m_artistSkips[leadArtist(song)].add(kLikeUnwantedWeight, now);
}

void Taste::undislike(const Song &song)
{
    m_disliked.remove(song.uri);
    m_snoozed.remove(song.uri);
    m_banished.removeIf([&](const auto &entry) { return entry.value() == song.uri; });
}

bool Taste::rejects(const Song &song, const QDateTime &now) const
{
    return isDisliked(song.uri) || m_banished.contains(leadArtist(song)) || isSnoozed(song.uri, now);
}

double Taste::welcome(const Song &song, const QDateTime &now) const
{
    if (rejects(song, now)) {
        return 0;
    }
    const QString artist = leadArtist(song);
    const auto skipped = m_artistSkips.constFind(artist);
    const auto finished = m_artistFinishes.constFind(artist);
    const double against = (skipped == m_artistSkips.cend() ? 0 : skipped->now(now))
        - kFinishMakesUp * (finished == m_artistFinishes.cend() ? 0 : finished->now(now));
    return std::max(kLeastWelcome, 1.0 / (1.0 + std::max(0.0, against) / 2.0));
}

QJsonObject Taste::toJson(const QDateTime &now) const
{
    const auto fadings = [&](const QHash<QString, Fading> &all) {
        QJsonObject out;
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            const double amount = it->now(now);
            if (amount >= kForgotten) {
                out.insert(it.key(), QJsonObject {{QStringLiteral("n"), std::round(amount * 1000.0) / 1000.0},
                                                  {QStringLiteral("at"), stamp(now)}});
            }
        }
        return out;
    };
    QJsonObject disliked;
    for (auto it = m_disliked.cbegin(); it != m_disliked.cend(); ++it) {
        disliked.insert(it.key(), stamp(it.value()));
    }
    QJsonObject snoozed;
    for (auto it = m_snoozed.cbegin(); it != m_snoozed.cend(); ++it) {
        if (it.value() > now) {
            snoozed.insert(it.key(), stamp(it.value()));
        }
    }
    QJsonObject banished;
    for (auto it = m_banished.cbegin(); it != m_banished.cend(); ++it) {
        banished.insert(it.key(), it.value());
    }
    return {
        {QStringLiteral("snoozed"), snoozed},
        {QStringLiteral("artistSkips"), fadings(m_artistSkips)},
        {QStringLiteral("artistFinishes"), fadings(m_artistFinishes)},
        {QStringLiteral("disliked"), disliked},
        {QStringLiteral("banished"), banished},
    };
}

Taste Taste::fromJson(const QJsonObject &json)
{
    const auto fadings = [&](const QString &key) {
        QHash<QString, Fading> all;
        const QJsonObject in = json.value(key).toObject();
        for (auto it = in.constBegin(); it != in.constEnd(); ++it) {
            const QJsonObject entry = it.value().toObject();
            all.insert(it.key(), {entry.value(QStringLiteral("n")).toDouble(), parseStamp(entry.value(QStringLiteral("at")))});
        }
        return all;
    };
    Taste taste;
    taste.m_artistSkips = fadings(QStringLiteral("artistSkips"));
    taste.m_artistFinishes = fadings(QStringLiteral("artistFinishes"));
    // skips once counted against songs too; they say nothing now, and are left behind
    const QJsonObject snoozed = json.value(QStringLiteral("snoozed")).toObject();
    for (auto it = snoozed.constBegin(); it != snoozed.constEnd(); ++it) {
        taste.m_snoozed.insert(it.key(), parseStamp(it.value()));
    }
    const QJsonObject disliked = json.value(QStringLiteral("disliked")).toObject();
    for (auto it = disliked.constBegin(); it != disliked.constEnd(); ++it) {
        taste.m_disliked.insert(it.key(), parseStamp(it.value()));
    }
    const QJsonObject banished = json.value(QStringLiteral("banished")).toObject();
    for (auto it = banished.constBegin(); it != banished.constEnd(); ++it) {
        taste.m_banished.insert(it.key(), it.value().toString());
    }
    return taste;
}

} // namespace swiftify::station
