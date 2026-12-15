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
import QtQuick.Effects
import Swiftify

// the immersive lyrics (FullscreenLyrics): large bold lines, the sung one
// bright and glowing in the cover's first colour, kept in the middle, the
// column fading out at its edges. clicking a synchronised line flashes it and
// seeks there.
Item {
    id: root

    property MaterialScheme scheme: PlayerStyle.darkScheme
    /// with nothing of the window seen the column still follows the song, but
    /// lands on each line at once rather than drawing its springs and fades
    readonly property bool still: !WindowSight.seen
    readonly property color glow: Qt.rgba(PlayerStyle.primary.r, PlayerStyle.primary.g, PlayerStyle.primary.b, 0.5)

    Column {
        anchors.centerIn: parent
        Reveal.shown: Player.loadingLyrics
        spacing: 14

        LoadingSpinner {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 36
            height: 36
            color: root.scheme.primary
            trackColor: Qt.rgba(1, 1, 1, 0.12)
        }
        StyledText {
            text: qsTr("Loading lyrics…")
            color: Qt.rgba(1, 1, 1, 0.7)
        }
    }

    EmptyState {
        anchors.centerIn: parent
        Reveal.shown: !Player.loadingLyrics && !Player.hasLyrics
        scheme: root.scheme
        symbol: "lyrics"
        title: qsTr("Lyrics Unavailable")
        description: Player.lyricsMessage.length > 0 ? qsTranslate("Errors", Player.lyricsMessage) : UiState.catchphrase
    }

    LyricsClock {
        id: clock
        running: Player.lyricsWordSynchronized && Player.activeLyricIndex >= 0 && root.visible
    }

    ListView {
        id: list
        objectName: "immersiveLyricsList"
        anchors.fill: parent
        Reveal.shown: !Player.loadingLyrics && Player.hasLyrics
        model: Player.lyrics
        spacing: 26
        topMargin: 30
        bottomMargin: 30
        leftMargin: 8
        rightMargin: 8
        // dragged past either end, it stretches and springs back
        cacheBuffer: 1200
        // the fade hides lines scrolled past the edge, the clip keeps them
        // from taking clicks meant for the top bar
        clip: true

        OverscrollStretch { target: list }
        // a step moves every line at once; each then springs from where it
        // was to its new place, the ones nearest the sung line first, so the
        // column arrives as a wave rather than a block
        signal stepped(real delta)


        layer.enabled: true
        layer.textureSize: Qt.size(Math.ceil(width * (Settings.zoom > 0 ? Settings.zoom : 1) * (Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1)),
                                   Math.ceil(height * (Settings.zoom > 0 ? Settings.zoom : 1) * (Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1)))
        layer.smooth: true
        layer.effect: ShaderEffect {
            property variant source
            property real edge: 0.08
            fragmentShader: "qrc:/shaders/edge_fade.frag.qsb"
        }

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
            if (index < 0 || list.held) {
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
        Component.onCompleted: Qt.callLater(list.follow, false)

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
            readonly property bool sweeping: active && Player.lyricsSynchronized
            property bool highlighted: false

            Binding {
                target: clock
                property: "breakShown"
                value: true
                when: line.active && line.isBreak
            }
            property real glowStrength: active ? 1 : 0

            Behavior on glowStrength {
                enabled: !root.still
                NumberAnimation { duration: Appearance.duration(320); easing.type: Easing.InOutQuad }
            }

            width: list.width - list.leftMargin - list.rightMargin
            // from the text itself, so the pill keeps its size while the text fades
            height: (line.isBreak ? dots.height : label.implicitHeight)
                    + (backingText.visible ? body.spacing + backingText.implicitHeight : 0) + 16 + 28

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

            // the sung line swells a touch, on a spring, or with reduced
            // motion on the plain ease out the column scrolls with
            property real springing: active ? 1 : 0.96
            property real eased: active ? 1 : 0.96
            scale: Appearance.reduceMotion ? eased : springing
            transformOrigin: Item.Left

            Behavior on springing {
                enabled: !root.still && !Appearance.reduceMotion
                Bounce {}
            }
            Behavior on eased {
                enabled: !root.still && Appearance.reduceMotion && !Appearance.performanceMode
                NumberAnimation { duration: 420; easing.type: Easing.OutCubic }
            }


            // the sung line sits on a scalloped pill
            WavyPill {
                objectName: "lyricHighlight"
                anchors.fill: parent
                cornerRadius: 32
                color: Qt.rgba(1, 1, 1, line.active && Player.lyricsSynchronized ? 0.07 : 0)

                Behavior on color {
                    enabled: !root.still
                    ColorAnimation { duration: Appearance.duration(320); easing.type: Easing.InOutQuad }
                }
            }

            Rectangle {
                anchors.fill: parent
                radius: 20
                color: Qt.rgba(1, 1, 1, line.highlighted ? 0.13 : 0)

                Behavior on color {
                    ColorAnimation { duration: Appearance.duration(180); easing.type: Easing.OutQuad }
                }
            }

            Column {
                id: body
                x: 24
                y: 8 + 14
                width: parent.width - 48
                spacing: 6
                opacity: line.active ? 1 : 0.28

                Behavior on opacity {
                    enabled: !root.still
                    NumberAnimation { duration: Appearance.duration(320); easing.type: Easing.InOutQuad }
                }

                BreakDots {
                    id: dots
                    visible: line.isBreak
                    dot: 13
                    color: "white"
                    progress: line.active && line.endTimeMs > line.startTimeMs
                              ? Math.max(0, Math.min(1, (clock.positionMs - line.startTimeMs) / (line.endTimeMs - line.startTimeMs)))
                              : -1
                }

                SungText {
                    id: label
                    objectName: "lyricText"
                    visible: !line.isBreak
                    width: parent.width
                    text: line.words.length > 0 ? line.words : "♪"
                    wrapMode: Text.Wrap
                    font.pixelSize: 30
                    font.weight: Font.Bold
                    restColor: "white"
                    unsungAlpha: 0.45
                    syllables: line.syllables
                    sweeping: line.sweeping
                    positionMs: line.sweeping ? clock.positionMs : 0
                }

                // the backing vocals, smaller, under the line
                SungText {
                    id: backingText
                    visible: line.backing.length > 0 && Player.lyricsSynchronized
                    width: parent.width
                    text: line.backing
                    wrapMode: Text.Wrap
                    font.pixelSize: 21
                    font.weight: Font.DemiBold
                    restColor: "white"
                    unsungAlpha: 0.35
                    syllables: line.backingSyllables
                    sweeping: line.sweeping
                    positionMs: line.sweeping ? clock.positionMs : 0
                }

                layer.enabled: line.glowStrength > 0.01
                layer.effect: MultiEffect {
                    shadowEnabled: true
                    shadowColor: root.glow
                    shadowOpacity: line.glowStrength
                    shadowBlur: 1
                    blurMax: 24
                    shadowHorizontalOffset: 0
                    shadowVerticalOffset: 0
                }
            }

            Timer {
                id: flash
                interval: 80
                onTriggered: line.highlighted = false
            }

            MouseArea {
                anchors.fill: parent
                enabled: Player.lyricsSynchronized
                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: {
                    line.highlighted = true
                    flash.restart()
                    Player.seekToLyricLine(line.index)
                    list.resume()
                }
            }
        }

        footer: LyricsCredit {
            width: list.width - list.leftMargin - list.rightMargin
            leftPadding: 18
            topPadding: 46
            color: Qt.rgba(1, 1, 1, 0.4)
        }
    }
}
