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

// three dots in place of an instrumental break, as apple music keeps a long
// pause from reading as lyrics gone missing. while the break plays they fill
// one after another; one not being played sits quiet.
Row {
    id: root

    /// how far through the break the song is, 0 to 1; below 0 when it is not
    /// the one playing
    property real progress: -1
    property color color: Appearance.colors.onSurface
    property real dot: 10

    spacing: dot * 0.65
    height: dot * 2.2

    Repeater {
        model: 3

        Rectangle {
            required property int index
            readonly property real fill: root.progress < 0 ? 0 : Math.max(0, Math.min(1, root.progress * 3 - index))

            anchors.verticalCenter: parent.verticalCenter
            width: root.dot
            height: root.dot
            radius: root.dot / 2
            color: root.color
            opacity: 0.3 + 0.7 * fill
            scale: root.progress < 0 ? 0.85 : 0.85 + 0.25 * fill
        }
    }
}
