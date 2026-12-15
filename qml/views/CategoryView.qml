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

// one of spotify's categories (Library.Page.Category): its shelves of
// playlists and albums, under its name in its colour.
Flickable {
    id: root

    topMargin: Appearance.sizes.topBarHeight

    readonly property real margin: Appearance.sizes.pageMargin
    readonly property string uri: Library.categoryUri
    readonly property bool shown: Browse.pageUri === uri
    readonly property string title: shown && Browse.pageTitle.length > 0 ? Browse.pageTitle : Library.categoryTitle
    readonly property color tint: Library.categoryColor.length > 0 ? Library.categoryColor : Appearance.colors.primary

    contentHeight: column.implicitHeight + 24 + Appearance.sizes.playerBarClearance
    ScrollBar.vertical: StyledScrollBar { topPadding: 3 + Appearance.sizes.topBarHeight }

    OverscrollStretch { target: root }

    function reaches(top: real, height: real, slack: real): bool {
        return top + height > root.contentY - slack && top < root.contentY + root.height + slack
    }

    Component.onCompleted: {
        // a flickable starts at 0, under the top bar
        contentY = -topMargin
        Browse.loadPage(uri)
    }
    onUriChanged: Browse.loadPage(uri)

    // the category's colour, fading down behind its name
    Rectangle {
        y: -root.topMargin
        width: root.width
        height: 320
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.alpha(root.tint, 0.55) }
            GradientStop { position: 1; color: "transparent" }
        }
    }

    Column {
        id: column
        y: 24
        width: root.width
        spacing: 0

        TitleText {
            x: root.margin
            width: root.width - 2 * root.margin
            bottomPadding: 22
            text: root.title
            font.pixelSize: 44
            font.weight: Font.Bold
            elide: Text.ElideRight
        }

        Item {
            width: root.width
            height: 280
            Reveal.shown: Browse.loadingPage && (!root.shown || Browse.pageSections.length === 0)

            LoadingSpinner { anchors.centerIn: parent }
        }

        Item {
            width: root.width
            height: 320
            Reveal.shown: root.shown && !Browse.loadingPage && Browse.pageProblem.length > 0

            EmptyState {
                anchors.centerIn: parent
                symbol: "cloud_off"
                title: qsTr("Couldn't Open This Category")
                description: Browse.pageProblem
            }
        }

        Repeater {
            model: root.shown ? Browse.pageSections : []

            BrowseShelf {
                required property var modelData
                required property int index
                width: root.width
                topPadding: index === 0 ? 0 : 28
                section: modelData
                position: index
                onScreen: root.reaches(column.y + y, height, 0)
                nearScreen: root.reaches(column.y + y, height, root.height / 2)
            }
        }
    }
}
