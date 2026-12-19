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

#include "station/StationMix.h"

#include "station/Taste.h"

#include <QRandomGenerator>

#include <algorithm>
#include <cmath>

namespace swiftify::station {
namespace {

/// a saved song heard this recently is left to rest
constexpr double kRestDays = 3;
/// longer than this unheard counts as no longer
constexpr double kLongestAbsenceDays = 180;
/// what a saved song never played here is taken to have rested, at the
/// newest and the oldest end of the saved songs
constexpr double kUnplayedNewestDays = 14;
constexpr double kUnplayedOldestDays = 180;

}

QHash<QString, Listening> listeningByUri(const QList<PlayRecord> &records)
{
    QHash<QString, Listening> listening;
    for (const PlayRecord &record : records) {
        Listening &entry = listening[record.song.uri];
        ++entry.plays;
        if (!entry.lastPlayed.isValid() || record.startedAt > entry.lastPlayed) {
            entry.lastPlayed = record.startedAt;
        }
    }
    return listening;
}

double familiarWeight(int position, int savedCount, const Listening *listening, const QDateTime &now)
{
    double restedDays = 0;
    int plays = 0;
    if (listening && listening->lastPlayed.isValid()) {
        restedDays = double(listening->lastPlayed.secsTo(now)) / 86'400.0;
        plays = listening->plays;
        if (restedDays < kRestDays) {
            return 0;
        }
    } else {
        const double age = savedCount > 1 ? double(position) / double(savedCount - 1) : 0;
        restedDays = kUnplayedNewestDays + age * (kUnplayedOldestDays - kUnplayedNewestDays);
    }
    const double rested = std::min(restedDays, kLongestAbsenceDays) / 30.0;
    // a song played a lot is still wanted, less: it is not the one forgotten
    return (0.5 + rested) / (1.0 + plays / 4.0);
}

QList<Song> pickFamiliar(const QList<Song> &saved, const QHash<QString, Listening> &listening, int count,
                         const QSet<QString> &skip, const QDateTime &now, QRandomGenerator &random,
                         const Taste *taste)
{
    // weighted sampling without replacement (Efraimidis and Spirakis): each
    // song draws u^(1/w), and the largest are taken
    struct Drawn {
        double key;
        int index;
    };
    QList<Drawn> drawn;
    drawn.reserve(saved.size());
    for (int index = 0; index < saved.size(); ++index) {
        const Song &song = saved.at(index);
        if (!song.isPlayable || song.isLocalFile() || skip.contains(song.uri)) {
            continue;
        }
        const auto found = listening.constFind(song.uri);
        const double weight = familiarWeight(index, int(saved.size()), found == listening.cend() ? nullptr : &*found, now)
            * (taste ? taste->welcome(song, now) : 1.0);
        if (weight <= 0) {
            continue;
        }
        const double u = std::max(random.generateDouble(), 1e-12);
        drawn.append({std::pow(u, 1.0 / weight), index});
    }
    std::sort(drawn.begin(), drawn.end(), [](const Drawn &a, const Drawn &b) { return a.key > b.key; });

    QList<Song> picked;
    QSet<QString> artists;
    for (const Drawn &entry : std::as_const(drawn)) {
        if (picked.size() >= count) {
            break;
        }
        const Song &song = saved.at(entry.index);
        // one song an artist in a handful, or one artist's saved songs fill it
        if (artists.contains(leadArtist(song))) {
            continue;
        }
        artists.insert(leadArtist(song));
        picked.append(song);
    }
    return picked;
}

namespace {

/// takes candidates of `seeds` out of `pool` into `taken`, one of each seed
/// in turn, until there are `count` taken or the seeds have no more
void takeInTurn(QList<Candidate> &pool, QStringList seeds, qsizetype count, QRandomGenerator &random,
                QList<Candidate> &taken)
{
    std::shuffle(seeds.begin(), seeds.end(), random);
    while (taken.size() < count && !pool.isEmpty()) {
        bool tookAny = false;
        for (const QString &seed : std::as_const(seeds)) {
            if (taken.size() >= count) {
                break;
            }
            QList<qsizetype> rows;
            for (qsizetype row = 0; row < pool.size(); ++row) {
                if (pool.at(row).seed == seed) {
                    rows.append(row);
                }
            }
            if (rows.isEmpty()) {
                continue;
            }
            const qsizetype row = rows.at(random.bounded(int(rows.size())));
            taken.append(pool.takeAt(row));
            tookAny = true;
        }
        if (!tookAny) {
            break;
        }
    }
}

}

QList<Candidate> takeFresh(QList<Candidate> &pool, int count, QRandomGenerator &random, const QStringList &favoured,
                           double favouredShare)
{
    QStringList seeds;
    QStringList favouredSeeds;
    for (const Candidate &candidate : std::as_const(pool)) {
        if (!seeds.contains(candidate.seed)) {
            seeds.append(candidate.seed);
            if (favoured.contains(candidate.seed)) {
                favouredSeeds.append(candidate.seed);
            }
        }
    }

    QList<Candidate> taken;
    if (!favouredSeeds.isEmpty() && favouredShare > 0) {
        takeInTurn(pool, favouredSeeds, std::min<qsizetype>(count, qsizetype(std::ceil(count * favouredShare))), random,
                   taken);
    }
    takeInTurn(pool, seeds, count, random, taken);
    return taken;
}

QString leadArtist(const Song &song)
{
    if (!song.artistItems.isEmpty()) {
        const Artist &artist = song.artistItems.constFirst();
        return artist.uri.isEmpty() ? artist.name.toCaseFolded() : artist.uri;
    }
    return song.artists.section(u',', 0, 0).trimmed().toCaseFolded();
}

QList<Song> arrange(const QList<Song> &fresh, const QList<Song> &familiar, const QStringList &recentArtists,
                    int spacing)
{
    // familiar songs at even steps through the run, fresh ones around them
    const qsizetype total = fresh.size() + familiar.size();
    QList<Song> planned;
    planned.reserve(total);
    qsizetype nextFresh = 0;
    qsizetype nextFamiliar = 0;
    for (qsizetype slot = 0; slot < total; ++slot) {
        const bool familiarDue = nextFamiliar < familiar.size()
            && (nextFresh >= fresh.size()
                || double(slot + 1) >= (double(nextFamiliar) + 0.5) * double(total) / double(familiar.size()));
        planned.append(familiarDue ? familiar.at(nextFamiliar++) : fresh.at(nextFresh++));
    }

    // then each place goes to the first song still planned whose artist was
    // not heard within `spacing`, or to the first one when every one was
    QStringList heard = recentArtists.mid(0, spacing);
    QList<Song> arranged;
    arranged.reserve(total);
    while (!planned.isEmpty()) {
        qsizetype chosen = 0;
        for (qsizetype row = 0; row < planned.size(); ++row) {
            if (!heard.contains(leadArtist(planned.at(row)))) {
                chosen = row;
                break;
            }
        }
        const Song song = planned.takeAt(chosen);
        heard.prepend(leadArtist(song));
        if (heard.size() > spacing) {
            heard.removeLast();
        }
        arranged.append(song);
    }
    return arranged;
}

} // namespace swiftify::station
