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
import QtQuick.Controls.Basic
import Swiftify

// the lyrics column (LyricsPanel): the current line full size and bright, the
// rest smaller and faded, kept in the middle as the song moves. a line seeks
// when clicked, if the lyrics are synchronised.
Item {
    id: root

    /// under the immersive player: the lines change, nothing scrolls
    property bool suspended: false
    /// with the window out of sight the column still follows the song, but
    /// lands on each line at once rather than redrawing the window for its springs
    property bool still: false
    property MaterialScheme scheme: Appearance.colors

    Column {
        anchors.centerIn: parent
        Reveal.shown: Player.loadingLyrics
        spacing: 12
        LoadingSpinner { anchors.horizontalCenter: parent.horizontalCenter }
        StyledText {
            text: qsTr("Loading lyrics…")
            color: root.scheme.onSurfaceVariant
        }
    }

    EmptyState {
        anchors.centerIn: parent
        width: parent.width - 32
        Reveal.shown: !Player.loadingLyrics && !Player.hasLyrics
        symbol: "lyrics"
        title: qsTr("Lyrics Unavailable")
        description: Player.lyricsMessage.length > 0 ? qsTranslate("Errors", Player.lyricsMessage) : qsTr("i guess bro")
    }

    LyricsClock {
        id: clock
        running: Player.lyricsWordSynchronized && Player.activeLyricIndex >= 0 && root.visible && !root.suspended && !root.still
    }

    ListView {
        id: list
        anchors.fill: parent
        Reveal.shown: !Player.loadingLyrics && Player.hasLyrics
        model: Player.lyrics
        spacing: 22
        topMargin: 18
        bottomMargin: 18
        leftMargin: 24
        rightMargin: 24
        clip: true
        // dragged past either end, it stretches and springs back
        cacheBuffer: 2000
        // a step moves every line at once; each then springs from where it
        // was to its new place, the ones nearest the sung line first, so the
        // column arrives as a wave rather than a block
        signal stepped(real delta)

        ScrollBar.vertical: StyledScrollBar {}
        OverscrollStretch { target: list }

        // scrolled by hand (wheel, trackpad, drag), the column stays where it
        // was put and goes back to the sung line a few seconds after it rests
        property bool held: false
        onMovementStarted: {
            list.held = true
            release.stop()
        }
        onMovementEnded: release.restart()
        Timer {
            id: release
            interval: 3500
            onTriggered: {
                list.held = false
                list.follow(true)
            }
        }
        function resume() {
            release.stop()
            list.held = false
            list.follow(true)
        }

        function follow(animated: bool) {
            const index = Player.activeLyricIndex
            if (index < 0 || root.suspended || list.held) {
                return
            }
            const item = list.itemAtIndex(index)
            if (!item) {
                scroll.stop()
                list.positionViewAtIndex(index, ListView.Center)
                return
            }
            const target = Math.max(list.originY - list.topMargin,
                                    Math.min(item.y + item.height / 2 - list.height / 2,
                                             list.contentHeight + list.originY - list.height + list.bottomMargin))
            const delta = target - list.contentY
            scroll.stop()
            // with reduced motion the column scrolls there on a plain ease
            // out, every line together, rather than as a wave
            if (animated && !root.still && Appearance.reduceMotion && !Appearance.performanceMode) {
                scroll.to = target
                scroll.start()
                return
            }
            list.contentY = target
            if (animated && !root.still && !Appearance.reduceMotion) {
                list.stepped(delta)
            }
        }

        NumberAnimation {
            id: scroll
            target: list
            property: "contentY"
            duration: 420
            easing.type: Easing.OutCubic
        }

        Connections {
            target: Player
            function onActiveLyricIndexChanged() { list.follow(true) }
        }
        Connections {
            target: root
            function onSuspendedChanged() { if (!root.suspended) list.follow(false) }
        }

        delegate: Item {
            id: line

            required property int index
            required property string words
            required property int startTimeMs
            required property int endTimeMs
            required property var syllables
            required property string backing
            required property var backingSyllables
            readonly property bool active: !Player.lyricsSynchronized || Player.activeLyricIndex === index
            /// an instrumental break: a timed line with no words
            readonly property bool isBreak: Player.lyricsSynchronized && words.length === 0
            readonly property bool sweeping: active && Player.lyricsSynchronized && !root.suspended

            Binding {
                target: clock
                property: "breakShown"
                value: true
                when: line.active && line.isBreak && !root.suspended && !root.still
            }

            width: list.width - list.leftMargin - list.rightMargin
            height: body.implicitHeight

            property real lag: 0
            transform: Translate { y: line.lag }

            Connections {
                target: list
                function onStepped(delta: real) {
                    line.lag += delta
                    settle.restart()
                }
            }
            SequentialAnimation {
                id: settle
                // a gentle ripple: a short stagger and a small overshoot
                PauseAnimation { duration: Math.min(Math.abs(line.index - Player.activeLyricIndex), 8) * 16 }
                NumberAnimation { target: line; property: "lag"; to: 0; duration: 560; easing.type: Easing.OutBack; easing.overshoot: 0.6 }
            }


            Column {
                id: body
                width: parent.width
                transformOrigin: Item.TopLeft
                spacing: 4
                // the sung line grows on a spring, or with reduced motion on
                // the plain ease out the column scrolls with
                property real springing: line.active ? 1 : 19 / 22
                property real eased: line.active ? 1 : 19 / 22
                scale: Appearance.reduceMotion ? eased : springing
                opacity: line.active ? 1 : 0.34

                Behavior on springing {
                    enabled: !root.suspended && !root.still && !Appearance.reduceMotion
                    Bounce {}
                }
                Behavior on eased {
                    enabled: !root.suspended && !root.still && Appearance.reduceMotion && !Appearance.performanceMode
                    NumberAnimation { duration: 420; easing.type: Easing.OutCubic }
                }
                Behavior on opacity {
                    enabled: !root.suspended && !root.still
                    NumberAnimation { duration: Appearance.duration(280); easing.type: Easing.InOutQuad }
                }

                BreakDots {
                    visible: line.isBreak
                    dot: 9
                    color: root.scheme.onSurface
                    progress: line.active && line.endTimeMs > line.startTimeMs
                              ? Math.max(0, Math.min(1, (clock.positionMs - line.startTimeMs) / (line.endTimeMs - line.startTimeMs)))
                              : -1
                }

                SungText {
                    visible: !line.isBreak
                    width: parent.width
                    text: line.words.length > 0 ? line.words : "♪"
                    wrapMode: Text.Wrap
                    font.pixelSize: 22
                    font.weight: Font.Bold
                    restColor: root.scheme.onSurface
                    syllables: line.syllables
                    sweeping: line.sweeping
                    positionMs: line.sweeping ? clock.positionMs : 0
                }

                // the backing vocals, smaller, under the line
                SungText {
                    visible: line.backing.length > 0 && Player.lyricsSynchronized
                    width: parent.width
                    text: line.backing
                    wrapMode: Text.Wrap
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    restColor: root.scheme.onSurface
                    unsungAlpha: 0.3
                    syllables: line.backingSyllables
                    sweeping: line.sweeping
                    positionMs: line.sweeping ? clock.positionMs : 0
                }
            }

            MouseArea {
                anchors.fill: parent
                enabled: Player.lyricsSynchronized
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: {
                    Player.seekToLyricLine(line.index)
                    list.resume()
                }
            }
        }

        footer: LyricsCredit {
            width: list.width - list.leftMargin - list.rightMargin
            topPadding: 18
            color: root.scheme.outline
        }
    }
}
