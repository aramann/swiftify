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

// what a lyric line shows: its words, swept as they are sung when they are
// timed one by one, and any backing vocals smaller under them; or, for an
// instrumental break, dots that fill as it plays. the lyrics panel and the
// immersive player each set its size and colour.
Column {
    id: root

    // the line, as the lyrics model gives it
    property string words
    /// a japanese line's words in latin letters
    property string romaji
    property var syllables: []
    property string backing
    property var backingSyllables: []
    property int startTimeMs
    property int endTimeMs
    /// the line being sung, swept up to `positionMs`
    property bool sweeping: false
    property real positionMs: 0

    property color color: Appearance.colors.onSurface
    property real fontSize: 22
    property real backingFontSize: 16
    property real romajiFontSize: 13
    property real dotSize: 9
    property real unsungAlpha: 0.4
    property real backingUnsungAlpha: 0.3

    /// a timed line with no words
    readonly property bool isBreak: Player.lyricsSynchronized && words.length === 0
    readonly property bool backingShown: backing.length > 0 && Player.lyricsSynchronized
    /// the same as the words when none of them could be read: nothing to add
    readonly property bool romanised: romaji.length > 0 && romaji !== words
    /// latin letters in the words' place, or smaller under them
    readonly property bool romajiInPlace: romanised && Settings.lyricsRomajiMode === "full"
    readonly property bool romajiShown: romanised && Settings.lyricsRomajiMode === "partial"
    /// its height from its text, whether or not the text is shown at the moment
    readonly property real textHeight: (isBreak ? dots.height : main.implicitHeight)
                                       + (romajiShown ? spacing + romajiText.implicitHeight : 0)
                                       + (backingShown ? spacing + backingText.implicitHeight : 0)

    BreakDots {
        id: dots
        visible: root.isBreak
        dot: root.dotSize
        color: root.color
        progress: root.sweeping && root.endTimeMs > root.startTimeMs
                  ? Math.max(0, Math.min(1, (root.positionMs - root.startTimeMs) / (root.endTimeMs - root.startTimeMs)))
                  : -1
    }

    SungText {
        id: main
        objectName: "lyricText"
        visible: !root.isBreak
        width: root.width
        text: root.romajiInPlace ? root.romaji : root.words.length > 0 ? root.words : "♪"
        wrapMode: Text.Wrap
        font.pixelSize: root.fontSize
        font.weight: Font.Bold
        restColor: root.color
        unsungAlpha: root.unsungAlpha
        // the words are timed by where they lie in the line as written
        syllables: root.romajiInPlace ? [] : root.syllables
        sweeping: root.sweeping
        positionMs: root.sweeping ? root.positionMs : 0
    }

    StyledText {
        id: romajiText
        objectName: "lyricRomaji"
        visible: root.romajiShown
        width: root.width
        text: root.romaji
        wrapMode: Text.Wrap
        font.pixelSize: root.romajiFontSize
        color: root.color
        opacity: 0.72
    }

    SungText {
        id: backingText
        visible: root.backingShown
        width: root.width
        text: root.backing
        wrapMode: Text.Wrap
        font.pixelSize: root.backingFontSize
        font.weight: Font.DemiBold
        restColor: root.color
        unsungAlpha: root.backingUnsungAlpha
        syllables: root.backingSyllables
        sweeping: root.sweeping
        positionMs: root.sweeping ? root.positionMs : 0
    }
}
