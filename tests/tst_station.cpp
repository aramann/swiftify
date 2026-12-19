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
#include "station/StationStore.h"
#include "station/Taste.h"

#include <QRandomGenerator>
#include <QTest>

using namespace swiftify;
using namespace swiftify::station;

namespace {

Song makeSong(const QString &name, const QString &artist)
{
    Song song;
    song.name = name;
    song.artists = artist;
    song.uri = QStringLiteral("spotify:track:") + name.leftJustified(22, u'x');
    song.durationMs = 200'000;
    return song;
}

QStringList artistsOf(const QList<Song> &songs)
{
    QStringList artists;
    for (const Song &song : songs) {
        artists.append(song.artists);
    }
    return artists;
}

} // namespace

/// how the flow chooses and orders its songs
class StationTest : public QObject {
    Q_OBJECT

private slots:
    void aSavedSongHeardLatelyRests()
    {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const Listening yesterday {3, now.addDays(-1)};
        QCOMPARE(familiarWeight(0, 10, &yesterday, now), 0.0);
    }

    void theSongsLongUnheardOrHeardLittleAreWantedMost()
    {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const Listening lastWeek {2, now.addDays(-7)};
        const Listening halfAYearAgo {2, now.addDays(-180)};
        const Listening oftenLastWeek {40, now.addDays(-7)};
        QVERIFY(familiarWeight(0, 10, &halfAYearAgo, now) > familiarWeight(0, 10, &lastWeek, now));
        QVERIFY(familiarWeight(0, 10, &lastWeek, now) > familiarWeight(0, 10, &oftenLastWeek, now));
        // never played here: the longer ago it was saved, the more forgotten
        QVERIFY(familiarWeight(9, 10, nullptr, now) > familiarWeight(0, 10, nullptr, now));
    }

    void familiarSongsAreDrawnOnceAnArtistAndNeverTwice()
    {
        QList<Song> saved;
        for (int index = 0; index < 30; ++index) {
            saved.append(makeSong(QStringLiteral("s%1").arg(index), QStringLiteral("artist%1").arg(index % 10)));
        }
        const QSet<QString> skip {saved[0].uri, saved[1].uri};
        QRandomGenerator random(7);

        const QList<Song> picked = pickFamiliar(saved, {}, 8, skip, QDateTime::currentDateTimeUtc(), random);

        QCOMPARE(picked.size(), 8);
        const QStringList artists = artistsOf(picked);
        QCOMPARE(QSet<QString>(artists.cbegin(), artists.cend()).size(), 8);
        for (const Song &song : picked) {
            QVERIFY(!skip.contains(song.uri));
        }
    }

    void noOneRadioFillsABatch()
    {
        QList<Candidate> pool;
        for (int seed = 0; seed < 3; ++seed) {
            for (int index = 0; index < 10; ++index) {
                pool.append({makeSong(QStringLiteral("r%1n%2").arg(seed).arg(index), QStringLiteral("a")),
                             QStringLiteral("seed%1").arg(seed)});
            }
        }
        QRandomGenerator random(3);

        const QList<Candidate> taken = takeFresh(pool, 6, random);

        QCOMPARE(taken.size(), 6);
        QCOMPARE(pool.size(), 24);
        QHash<QString, int> bySeed;
        for (const Candidate &candidate : taken) {
            ++bySeed[candidate.seed];
        }
        QCOMPARE(bySeed.size(), 3);
        for (const int count : std::as_const(bySeed)) {
            QCOMPARE(count, 2);
        }
    }

    void aRadioAskedForMoreOfGivesHalfTheBatchAndThenItsTurns()
    {
        QList<Candidate> pool;
        for (int seed = 0; seed < 4; ++seed) {
            for (int index = 0; index < 10; ++index) {
                pool.append({makeSong(QStringLiteral("r%1n%2").arg(seed).arg(index), QStringLiteral("a")),
                             QStringLiteral("seed%1").arg(seed)});
            }
        }
        QRandomGenerator random(3);

        const QList<Candidate> taken = takeFresh(pool, 8, random, {QStringLiteral("seed2")}, 0.5);

        QCOMPARE(taken.size(), 8);
        QCOMPARE(pool.size(), 32);
        QHash<QString, int> bySeed;
        for (const Candidate &candidate : taken) {
            ++bySeed[candidate.seed];
        }
        // four of its own, and one of the four the radios share in turn
        QCOMPARE(bySeed.value(QStringLiteral("seed2")), 5);
        QCOMPARE(bySeed.size(), 4);
    }

    void aRadioAskedForMoreOfWithLittleLeftGivesWhatItHas()
    {
        QList<Candidate> pool {{makeSong(QStringLiteral("liked"), QStringLiteral("a")), QStringLiteral("wanted")}};
        for (int index = 0; index < 10; ++index) {
            pool.append({makeSong(QStringLiteral("n%1").arg(index), QStringLiteral("a")), QStringLiteral("other")});
        }
        QRandomGenerator random(3);

        const QList<Candidate> taken = takeFresh(pool, 6, random, {QStringLiteral("wanted"), QStringLiteral("gone")}, 0.5);

        QCOMPARE(taken.size(), 6);
        QCOMPARE(taken.constFirst().seed, QStringLiteral("wanted"));
        QCOMPARE(std::count_if(taken.cbegin(), taken.cend(), [](const Candidate &c) { return c.seed == QLatin1StringView("wanted"); }), 1);
    }

    void familiarSongsAreSpreadThroughTheRun()
    {
        QList<Song> fresh;
        for (int index = 0; index < 8; ++index) {
            fresh.append(makeSong(QStringLiteral("f%1").arg(index), QStringLiteral("new%1").arg(index)));
        }
        const QList<Song> familiar {makeSong(QStringLiteral("o1"), QStringLiteral("old1")),
                                    makeSong(QStringLiteral("o2"), QStringLiteral("old2"))};

        const QList<Song> run = arrange(fresh, familiar, {}, 4);

        QCOMPARE(run.size(), 10);
        QList<int> places;
        for (int index = 0; index < run.size(); ++index) {
            if (run[index].artists.startsWith(QLatin1StringView("old"))) {
                places.append(index);
            }
        }
        QCOMPARE(places.size(), 2);
        // not both at one end
        QVERIFY(places[0] < 5);
        QVERIFY(places[1] >= 5);
    }

    void anArtistDoesNotComeBackTooSoon()
    {
        const QList<Song> fresh {makeSong(QStringLiteral("a1"), QStringLiteral("A")),
                                 makeSong(QStringLiteral("a2"), QStringLiteral("A")),
                                 makeSong(QStringLiteral("b1"), QStringLiteral("B")),
                                 makeSong(QStringLiteral("c1"), QStringLiteral("C")),
                                 makeSong(QStringLiteral("d1"), QStringLiteral("D"))};

        // C just played
        const QList<Song> run = arrange(fresh, {}, {QStringLiteral("c")}, 2);

        const QStringList artists = artistsOf(run);
        QCOMPARE(artists.size(), 5);
        QVERIFY(artists[0] != QLatin1StringView("C"));
        for (int index = 1; index < artists.size(); ++index) {
            QVERIFY2(artists[index] != artists[index - 1], qPrintable(artists.join(u',')));
        }
    }

    void anyMoodTakesAnything()
    {
        QVERIFY(StationStore::suits(0, std::nullopt, 0.1));
        QVERIFY(StationStore::suits(0, 0.99, 0.1));
    }

    void aMoodTakesSongsNearItsEnd()
    {
        // the calm end of the person's music, and its lively end
        QVERIFY(StationStore::suits(-1, 0.1, 0.18));
        QVERIFY(!StationStore::suits(-1, 0.6, 0.18));
        QVERIFY(StationStore::suits(1, 0.9, 0.18));
        QVERIFY(!StationStore::suits(1, 0.3, 0.18));
        // a song nobody measured suits no mood but any
        QVERIFY(!StationStore::suits(0.5, std::nullopt, 1));
    }

    void livelinessFollowsEnergy()
    {
        QVERIFY(StationStore::liveliness(0.9, 0.6, 128, 0.1) > StationStore::liveliness(0.3, 0.6, 128, 0.1));
        QVERIFY(StationStore::liveliness(0.5, 0.5, 90, 0.9) < StationStore::liveliness(0.5, 0.5, 90, 0.1));
        QCOMPARE(StationStore::liveliness(5, 5, 500, -3), 1.0);
    }

    void aSongNotWantedNowSitsOutAWhileAndItsArtistComesALittleLessOften()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-15T12:00:00Z"), Qt::ISODate);
        const Song song = makeSong(QStringLiteral("later"), QStringLiteral("A"));
        station::Taste taste;
        taste.snooze(song, now);
        QVERIFY(taste.rejects(song, now.addDays(13)));
        QVERIFY(!taste.rejects(song, now.addDays(15)));
        QVERIFY(!taste.isDisliked(song.uri));
        // its artist a little less welcome, far less so than for a song turned down
        const Song another = makeSong(QStringLiteral("another"), QStringLiteral("A"));
        const double welcome = taste.welcome(another, now);
        QVERIFY(welcome < 1.0);
        QVERIFY(welcome >= 0.75);
        station::Taste down;
        down.dislike(song, now);
        QVERIFY(down.welcome(another, now) < welcome);
        // and a song of theirs heard out makes up for it
        taste.noteFinished(another, now);
        QCOMPARE(taste.welcome(another, now), 1.0);
    }

    void anArtistTurnedDownALotComesLessOftenButNeverNever()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-15T12:00:00Z"), Qt::ISODate);
        station::Taste taste;
        for (int index = 0; index < 20; ++index) {
            taste.dislike(makeSong(QStringLiteral("s%1").arg(index), QStringLiteral("Down")), now);
        }
        const Song another = makeSong(QStringLiteral("another"), QStringLiteral("Down"));
        QVERIFY(!taste.rejects(another, now));
        QCOMPARE(taste.welcome(another, now), 0.2);
        QCOMPARE(taste.welcome(makeSong(QStringLiteral("other"), QStringLiteral("Other")), now), 1.0);

        // heard out, the artist is forgiven some of it
        station::Taste mixed;
        mixed.dislike(makeSong(QStringLiteral("m1"), QStringLiteral("Mixed")), now);
        const double before = mixed.welcome(makeSong(QStringLiteral("m3"), QStringLiteral("Mixed")), now);
        mixed.noteFinished(makeSong(QStringLiteral("m4"), QStringLiteral("Mixed")), now);
        QVERIFY(mixed.welcome(makeSong(QStringLiteral("m3"), QStringLiteral("Mixed")), now) > before);
    }

    void aSongTurnedDownStaysOutUntilAllowedAgain()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-15T12:00:00Z"), Qt::ISODate);
        const Song song = makeSong(QStringLiteral("down"), QStringLiteral("A"));
        station::Taste taste;
        taste.dislike(song, now);
        QVERIFY(taste.rejects(song, now.addYears(2)));
        QCOMPARE(taste.welcome(song, now), 0.0);
        taste.undislike(song);
        QVERIFY(!taste.rejects(song, now));
    }

    void anArtistBanishedStaysOutUntilTheSongIsAllowedAgain()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-15T12:00:00Z"), Qt::ISODate);
        const Song song = makeSong(QStringLiteral("out"), QStringLiteral("A"));
        const Song another = makeSong(QStringLiteral("another"), QStringLiteral("A"));
        station::Taste taste;
        taste.banish(song, now);
        QVERIFY(taste.rejects(another, now.addYears(2)));
        QVERIFY(!taste.rejects(makeSong(QStringLiteral("other"), QStringLiteral("B")), now));
        taste.undislike(song);
        QVERIFY(!taste.rejects(another, now));
    }

    void tasteIsKeptAsItWas()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-15T12:00:00Z"), Qt::ISODate);
        const Song later = makeSong(QStringLiteral("later"), QStringLiteral("A"));
        const Song down = makeSong(QStringLiteral("down"), QStringLiteral("B"));
        const Song out = makeSong(QStringLiteral("out"), QStringLiteral("C"));
        station::Taste taste;
        taste.snooze(later, now);
        taste.dislike(down, now);
        taste.banish(out, now);

        const station::Taste kept = station::Taste::fromJson(taste.toJson(now.addDays(3)));
        const QDateTime then = now.addDays(10);
        QVERIFY(kept.isSnoozed(later.uri, then));
        QVERIFY(!kept.isSnoozed(later.uri, now.addDays(15)));
        QVERIFY(kept.isDisliked(down.uri));
        QVERIFY(kept.rejects(makeSong(QStringLiteral("c2"), QStringLiteral("C")), then));
        QVERIFY(qAbs(kept.welcome(makeSong(QStringLiteral("b2"), QStringLiteral("B")), then)
                     - taste.welcome(makeSong(QStringLiteral("b2"), QStringLiteral("B")), then)) < 0.01);
    }

    void savedSongsSkippedOrTurnedDownAreDrawnLessOrNot()
    {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QList<Song> saved;
        for (int index = 0; index < 4; ++index) {
            saved.append(makeSong(QStringLiteral("s%1").arg(index), QStringLiteral("artist%1").arg(index)));
        }
        station::Taste taste;
        taste.dislike(saved.at(0), now);
        QRandomGenerator random(7);
        for (int round = 0; round < 50; ++round) {
            const QList<Song> picked = station::pickFamiliar(saved, {}, 4, {}, now, random, &taste);
            QCOMPARE(picked.size(), 3);
            QVERIFY(!picked.contains(saved.at(0)));
        }
    }
};

QTEST_GUILESS_MAIN(StationTest)
#include "tst_station.moc"
