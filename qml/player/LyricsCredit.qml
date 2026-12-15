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

// who the lyrics are from, under them, with the pages of the people who
// synced them when the source asks for them to be credited.
Column {
    id: root

    property color color: Appearance.colors.outline

    spacing: 4

    StyledText {
        width: root.width - root.leftPadding
        text: qsTr("Lyrics provided by ") + Player.lyricsProvider
        wrapMode: Text.Wrap
        font.pixelSize: Appearance.fontSize.smaller
        color: root.color
    }

    Flow {
        width: root.width - root.leftPadding
        spacing: 10
        visible: Player.lyricsLinks.length > 0

        Repeater {
            model: Player.lyricsLinks

            StyledText {
                required property var modelData

                text: modelData.label
                font.pixelSize: Appearance.fontSize.smaller
                font.underline: true
                color: root.color

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: Qt.openUrlExternally(parent.modelData.url)
                }
            }
        }
    }
}
