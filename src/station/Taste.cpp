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

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace swiftify::station {
namespace {

/// skips and finishes are half gone after this long
constexpr double kHalfLifeDays = 30;
/// what has faded below this is forgotten
constexpr double kForgotten = 0.05;
/// a song skipped this much, as it stands, is left out: twice in a short
/// while, or three times over a couple of months
constexpr double kRejectedAtSkips = 1.8;
/// a song said to be unwanted counts against its artist as this many skips
constexpr double kDislikeWeight = 2;
/// a finish makes up for this much of a skip of the artist
constexpr double kFinishMakesUp = 0.5;
/// however skipped, an artist keeps this much of a chance
constexpr double kLeastWelcome = 0.2;
/// new songs heard out are made radios of for this long, and this many at most
constexpr qint64 kFinishedKeptDays = 60;
constexpr qsizetype kFinishedKept = 100;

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

void Taste::noteSkip(const Song &song, const QDateTime &now)
{
    m_songSkips[song.uri].add(1, now);
    m_artistSkips[leadArtist(song)].add(1, now);
}

void Taste::noteFinished(const Song &song, bool isNew, const QDateTime &now)
{
    m_artistFinishes[leadArtist(song)].add(1, now);
    if (isNew) {
        m_finished.removeIf([&](const auto &entry) { return entry.first == song.uri; });
        m_finished.prepend({song.uri, now});
        m_finished = m_finished.mid(0, kFinishedKept);
    }
}

void Taste::dislike(const Song &song, const QDateTime &now)
{
    if (m_disliked.contains(song.uri)) {
        return;
    }
    m_disliked.insert(song.uri, now);
    m_artistSkips[leadArtist(song)].add(kDislikeWeight, now);
    m_finished.removeIf([&](const auto &entry) { return entry.first == song.uri; });
}

void Taste::undislike(const Song &song)
{
    m_disliked.remove(song.uri);
    m_songSkips.remove(song.uri);
}

double Taste::skips(const QString &uri, const QDateTime &now) const
{
    const auto found = m_songSkips.constFind(uri);
    return found == m_songSkips.cend() ? 0 : found->now(now);
}

bool Taste::rejects(const Song &song, const QDateTime &now) const
{
    return isDisliked(song.uri) || skips(song.uri, now) >= kRejectedAtSkips;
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
    const double ofArtist = std::max(kLeastWelcome, 1.0 / (1.0 + std::max(0.0, against) / 2.0));
    return ofArtist / (1.0 + skips(song.uri, now));
}

QStringList Taste::finishedLately(const QDateTime &now) const
{
    QStringList uris;
    for (const auto &[uri, at] : m_finished) {
        if (at.daysTo(now) <= kFinishedKeptDays) {
            uris.append(uri);
        }
    }
    return uris;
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
    QJsonArray finished;
    for (const QString &uri : finishedLately(now)) {
        const auto entry = std::find_if(m_finished.cbegin(), m_finished.cend(), [&](const auto &e) { return e.first == uri; });
        finished.append(QJsonObject {{QStringLiteral("uri"), uri}, {QStringLiteral("at"), stamp(entry->second)}});
    }
    return {
        {QStringLiteral("songSkips"), fadings(m_songSkips)},
        {QStringLiteral("artistSkips"), fadings(m_artistSkips)},
        {QStringLiteral("artistFinishes"), fadings(m_artistFinishes)},
        {QStringLiteral("disliked"), disliked},
        {QStringLiteral("finished"), finished},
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
    taste.m_songSkips = fadings(QStringLiteral("songSkips"));
    taste.m_artistSkips = fadings(QStringLiteral("artistSkips"));
    taste.m_artistFinishes = fadings(QStringLiteral("artistFinishes"));
    const QJsonObject disliked = json.value(QStringLiteral("disliked")).toObject();
    for (auto it = disliked.constBegin(); it != disliked.constEnd(); ++it) {
        taste.m_disliked.insert(it.key(), parseStamp(it.value()));
    }
    for (const QJsonValue &value : json.value(QStringLiteral("finished")).toArray()) {
        const QJsonObject entry = value.toObject();
        taste.m_finished.append({entry.value(QStringLiteral("uri")).toString(), parseStamp(entry.value(QStringLiteral("at")))});
    }
    return taste;
}

} // namespace swiftify::station
