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

// where the song is as heard, for what moves within the sung line: its words
// lit one by one, a break's dots filling. the player knows (heardPositionMs,
// the core's own place, moved by the lyrics offset); while `running` the clock
// reads it every frame, so a sweep glides, and otherwise, or with nothing of
// the window seen (WindowSight), with each of the player's reports.
Item {
    id: clock

    property bool running: false
    /// in ms; the clock's own to set
    property real positionMs: 0

    function read() { positionMs = Player.heardPositionMs() }

    visible: false
    Component.onCompleted: read()

    FrameAnimation {
        running: clock.running && Player.playing && clock.WindowSight.seen
        onTriggered: clock.read()
    }
    Connections {
        target: Player
        function onLivePositionChanged() { clock.read() }
        function onPlayingChanged() { clock.read() }
    }
    Connections {
        target: Settings
        function onLyricsOffsetMsChanged() { clock.read() }
    }
}
