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

// keeps a column that follows something (the sung line) where a hand put it:
// while `flickable` is scrolled by wheel, trackpad or drag, and for a few
// seconds after it rests, it is `held`; then `released` says to follow again.
// resume() lets go at once, as a click on a line does.
Item {
    id: root

    property Flickable flickable
    /// how long it stays where it was put once it rests, in ms
    property int pause: 3500
    readonly property bool held: (flickable !== null && flickable.moving) || release.running

    signal released()

    function resume() {
        release.stop()
        root.released()
    }

    visible: false

    Timer {
        id: release
        interval: root.pause
        onTriggered: root.released()
    }
    Connections {
        target: root.flickable
        function onMovementStarted() { release.stop() }
        function onMovementEnded() { release.restart() }
    }
}
