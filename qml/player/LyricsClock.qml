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

// where the song is as heard, for lyrics timed by the word. the player
// reports its place four times a second; while `running`, the clock carries
// it on with every frame in between, so a word's sweep moves smoothly. at
// rest, or with nothing of the window seen (WindowSight), it just follows the
// reports. the offset from settings moves it for an output that plays late.
Item {
    id: clock

    property bool running: false
    /// a line's instrumental break is being played, and its dots fill
    property bool breakShown: false
    property real positionMs: 0

    property real anchorMs: 0
    property double anchorAt: 0

    visible: false

    function sync() {
        anchorMs = Player.livePositionMs
        anchorAt = Date.now()
        tick()
    }
    function tick() {
        const ms = frames.running ? anchorMs + (Date.now() - anchorAt) : Player.livePositionMs
        positionMs = Math.max(0, ms + Settings.lyricsOffsetMs)
    }

    Component.onCompleted: sync()
    Connections {
        target: Player
        function onLivePositionChanged() { clock.sync() }
        function onPlayingChanged() { clock.sync() }
    }
    Connections {
        target: Settings
        function onLyricsOffsetMsChanged() { clock.tick() }
    }

    FrameAnimation {
        id: frames
        running: (clock.running || clock.breakShown) && Player.playing && clock.WindowSight.seen
        onRunningChanged: clock.sync()
        onTriggered: clock.tick()
    }
}
