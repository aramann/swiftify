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

// one of spotify's own shelves (Browse): its playlists, albums, artists and
// categories, opened as the rest of the app opens them.
Shelf {
    id: root

    /// the shelf, `{uri, title, items}`
    required property var section
    /// its place on the page, which picks the heading's symbol and shape
    property int position: 0

    readonly property list<string> symbols: ["auto_awesome", "queue_music", "radio", "album", "person", "explore",
                                             "favorite", "graphic_eq"]
    readonly property list<string> shapes: ["flower", "bun", "clover8", "sunny", "cookie12", "gem", "heart", "puffy"]

    title: section.title.length > 0 ? section.title : qsTr("Picked for You")
    symbol: symbols[position % symbols.length]
    iconShape: shapes[position % shapes.length]
    model: section.items
    delegate: MediaCard {
        required property var modelData
        readonly property bool artist: modelData.kind === "artist"
        artworkUrl: modelData.artworkUrl
        fallbackKey: modelData.uri
        title: modelData.name
        subtitle: artist ? qsTr("Artist") : modelData.subtitle
        circular: artist
        titleLines: artist ? 1 : 2
        placeholderSymbol: artist ? "person" : (modelData.kind === "album" ? "album" : "queue_music")
        badgeSymbol: "chevron_right"
        onClicked: Browse.open(modelData)
    }
}
