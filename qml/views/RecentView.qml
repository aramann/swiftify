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

pragma ComponentBehavior: Bound
import QtQuick
import Swiftify

// Recently Played: every song played on this computer, the latest first, a
// row a play, with when it was played. from the history kept here
// (Stats.played), whichever source the stats page reads
SongListPage {
    id: root

    /// the time the rows count back from, moved on as the page stays open
    property date now: new Date()

    /// "Just now", "12 min ago", "14:05", "Yesterday, 14:05", "Mon, 14:05",
    /// "12 Dec, 14:05"
    function playedWhen(when: date): string {
        if (isNaN(when.getTime())) {
            return ""
        }
        const seconds = (root.now.getTime() - when.getTime()) / 1000
        if (seconds < 60) {
            return qsTr("Just now")
        }
        if (seconds < 3600) {
            return qsTr("%1 min ago").arg(Math.floor(seconds / 60))
        }
        const time = when.toLocaleTimeString(Format.locale, Locale.ShortFormat)
        const today = new Date(root.now.getFullYear(), root.now.getMonth(), root.now.getDate())
        const days = Math.ceil((today.getTime() - when.getTime()) / 86400000)
        if (days <= 0) {
            return time
        }
        if (days === 1) {
            return qsTr("Yesterday, %1").arg(time)
        }
        if (days < 7) {
            return Format.locale.dayName(when.getDay(), Locale.ShortFormat) + ", " + time
        }
        return when.toLocaleDateString(Format.locale, "d MMM") + ", " + time
    }

    songs: Stats.played
    showsEmpty: Stats.played.count === 0
    emptySymbol: "history"
    emptyTitle: qsTr("Nothing Played Yet")
    emptyDescription: Stats.tracking ? qsTr("A song shows up here once you have listened to it for 30 seconds.")
                                     : qsTr("Keeping a listening history is turned off in Settings.")
    trailingTextFor: index => root.playedWhen(Stats.playedAt(index))

    Timer {
        interval: 30000
        repeat: true
        running: root.visible
        triggeredOnStart: true
        onTriggered: root.now = new Date()
    }

    hero: CollectionHero {
        kind: "HISTORY"
        title: qsTr("Recently Played")
        facts: Stats.played.count > 0 ? Format.songCount(Stats.played.count) : ""

        artwork: Rectangle {
            anchors.fill: parent
            radius: Appearance.sizes.artworkRadius
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: Appearance.colors.secondaryContainer
                }
                GradientStop {
                    position: 1
                    color: Appearance.colors.tertiaryContainer
                }
            }

            MaterialSymbol {
                anchors.centerIn: parent
                text: "history"
                iconSize: 96
                fill: 1
                color: Appearance.colors.onSecondaryContainer
            }
        }

        actions: [
            TextButton {
                iconOnly: parent ? parent.compactActions : false
                compactSize: parent ? parent.actionSize : 48
                implicitHeight: iconOnly ? compactSize : 48
                wavy: true
                symbol: "play_arrow"
                burst: "play"
                text: qsTr("Play")
                enabled: Stats.played.count > 0
                onClicked: Player.playFromModel(Stats.played, 0)
            }
        ]
    }
}
