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
    property real dotSize: 9
    property real unsungAlpha: 0.4
    property real backingUnsungAlpha: 0.3

    /// a timed line with no words
    readonly property bool isBreak: Player.lyricsSynchronized && words.length === 0
    readonly property bool backingShown: backing.length > 0 && Player.lyricsSynchronized
    /// its height from its text, whether or not the text is shown at the moment
    readonly property real textHeight: (isBreak ? dots.height : main.implicitHeight)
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
        text: root.words.length > 0 ? root.words : "♪"
        wrapMode: Text.Wrap
        font.pixelSize: root.fontSize
        font.weight: Font.Bold
        restColor: root.color
        unsungAlpha: root.unsungAlpha
        syllables: root.syllables
        sweeping: root.sweeping
        positionMs: root.sweeping ? root.positionMs : 0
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
