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

// a lyric line timed by the word: with `sweeping` on, the words already sung
// are in `sung` and the rest in `unsung`, a soft edge sweeping across the
// word being sung, on whichever row it landed (sung_text.frag). at rest it is
// plain text in `restColor`. a read-only text edit rather than a text, for
// it can tell where each character was laid out.
TextEdit {
    id: root

    /// the line's timed words: {from, length, start, end}, from and length in
    /// the text's characters, start and end in ms
    property var syllables: []
    /// where the song is as heard, in ms
    property real positionMs: 0
    property bool sweeping: false
    property color restColor: Appearance.colors.onSurface
    property color sung: restColor
    property color unsung: restColor
    property real unsungAlpha: 0.4
    /// how wide the sweep's soft edge is
    property real feather: font.pixelSize * 0.5

    // the sweep is placed by where the words lie in the laid out text, so it
    // waits until the text holds them: as one is made its bindings are set
    // one at a time, and its words can come before its text does
    readonly property bool canSweep: syllables.length > 0
        && syllables[syllables.length - 1].from + syllables[syllables.length - 1].length <= length
    readonly property bool sweepShown: sweeping && canSweep
    readonly property var edge: sweepShown ? edgeAt(positionMs) : null

    color: sweepShown ? "white" : restColor
    font.family: Appearance.fontFamily
    textFormat: TextEdit.PlainText
    readOnly: true
    selectByMouse: false
    activeFocusOnPress: false
    cursorVisible: false

    /// where the sweep's edge is at `ms`, and how soft: in the last word
    /// begun, as far through it as the song is. it moves on without a step
    /// from one word to the next: a word ends where the next begins, and
    /// there the soft edge is no wider than the space between them, so the
    /// word sung is lit whole while the next, through any pause, waits unlit
    function edgeAt(ms: real): var {
        let index = -1
        for (let at = 0; at < root.syllables.length; ++at) {
            if (root.syllables[at].start > ms) {
                break
            }
            index = at
        }
        if (index < 0) {
            const first = root.positionToRectangle(0)
            return { x: first.x - root.feather, feather: root.feather, top: first.y, bottom: first.y + first.height }
        }
        const word = root.syllables[index]
        const sung = word.end > word.start ? Math.min(1, Math.max(0, (ms - word.start) / (word.end - word.start))) : 1
        const start = root.positionToRectangle(word.from)
        // on from where the last word left off, if that was on this row
        const after = index > 0 ? root.seam(index - 1) : null
        const begin = after && Math.abs(after.y - start.y) < 1 ? after : { x: start.x, feather: root.feather }
        const end = root.seam(index)
        // soft as set through the word, narrowing only near a tight seam
        const ramp = 4 * root.feather * Math.min(sung, 1 - sung)
        return {
            x: begin.x + sung * (end.x - begin.x),
            feather: Math.min(root.feather, begin.feather + sung * (end.feather - begin.feather) + ramp),
            top: start.y,
            bottom: start.y + start.height
        }
    }

    /// where the sweep stands as word `index` ends, and on which row: where
    /// the next word on the row begins, past the row's last word, or across
    /// the join of a word sung in parts
    function seam(index: int): var {
        const word = root.syllables[index]
        const start = root.positionToRectangle(word.from)
        const end = root.positionToRectangle(word.from + word.length)
        // a word that wraps onto the next row runs to the end of this one
        if (Math.abs(end.y - start.y) >= 1) {
            return { x: root.width - root.rightPadding + root.feather, feather: root.feather, y: start.y }
        }
        const next = index + 1 < root.syllables.length ? root.positionToRectangle(root.syllables[index + 1].from) : null
        if (next && Math.abs(next.y - end.y) < 1 && next.x >= end.x) {
            const gap = next.x - end.x
            // the parts of one word: the soft edge runs across the join
            if (gap < 0.5) {
                return { x: end.x + root.feather / 2, feather: root.feather, y: end.y }
            }
            return { x: next.x, feather: Math.min(root.feather, gap), y: end.y }
        }
        return { x: end.x + root.feather, feather: root.feather, y: end.y }
    }

    layer.enabled: sweepShown
    layer.smooth: true
    layer.textureSize: Qt.size(Math.ceil(width * (Settings.zoom > 0 ? Settings.zoom : 1) * (Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1)),
                               Math.ceil(height * (Settings.zoom > 0 ? Settings.zoom : 1) * (Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1)))
    layer.effect: ShaderEffect {
        property variant source
        property color sung: root.sung
        property color unsung: root.unsung
        property real unsungAlpha: root.unsungAlpha
        property real edgeX: root.edge ? root.edge.x : 0
        property real rowTop: root.edge ? root.edge.top : 0
        property real rowBottom: root.edge ? root.edge.bottom : 0
        property real feather: root.edge ? root.edge.feather : root.feather
        property size size: Qt.size(root.width, root.height)
        fragmentShader: "qrc:/shaders/sung_text.frag.qsb"
    }
}
