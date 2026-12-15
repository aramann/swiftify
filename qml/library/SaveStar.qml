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

// the star that saves a song to the person's favourite songs, or takes it out:
// hearts burst and a sunny pops up behind it as it is saved
IconButton {
    id: root

    required property song song
    readonly property bool saved: Library.savedRevision >= 0 && Library.isSaved(song.uri)

    // a file of the person's own cannot be saved to spotify
    visible: !song.isLocalFile
    symbol: "star"
    toggled: saved
    size: 28
    iconSize: 18
    iconColor: saved ? scheme.primary : scheme.onSurfaceVariant
    tooltip: saved ? qsTr("Remove from Favourite Songs") : qsTr("Add to Favourite Songs")

    // whether a song is saved is known only for what was looked at: a star
    // finds out for its own song
    onSongChanged: Library.learnWhetherSaved(song)
    Component.onCompleted: Library.learnWhetherSaved(song)

    onClicked: {
        if (!saved) {
            UiState.burst(root, "hearts")
            if (!Appearance.performanceMode) {
                pop.restart()
            }
        }
        Library.toggleSaved(song)
    }

    MaterialShape {
        id: sunny
        anchors.centerIn: parent
        width: root.size + 12
        height: width
        z: -2
        opacity: 0
        shape: "sunny"
        color: root.scheme.primaryContainer
    }
    ParallelAnimation {
        id: pop
        NumberAnimation { target: sunny; property: "scale"; from: 0.3; to: 1.15; duration: 420; easing.type: Easing.OutBack; easing.overshoot: 2 }
        NumberAnimation { target: sunny; property: "spinAngle"; from: -40; to: 40; duration: 520; easing.type: Easing.OutCubic }
        SequentialAnimation {
            NumberAnimation { target: sunny; property: "opacity"; from: 0; to: 1; duration: 90 }
            PauseAnimation { duration: 200 }
            NumberAnimation { target: sunny; property: "opacity"; to: 0; duration: 260; easing.type: Easing.InCubic }
        }
    }
}
