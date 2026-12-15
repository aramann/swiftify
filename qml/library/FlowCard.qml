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
import QtQuick.Templates as T
import Swiftify

// the flow: one button for songs without end, new ones and loved ones mixed,
// and how lively they should be
Rectangle {
    id: root

    readonly property bool stacked: width < 520
    readonly property bool playing: Station.active && Player.playing
    readonly property real inset: stacked ? 20 : 26

    implicitHeight: content.implicitHeight + 2 * inset
    radius: 22
    color: Appearance.colors.surfaceContainerLow
    border.width: 0.75
    border.color: Qt.rgba(1, 1, 1, 0.09)

    function play() {
        if (Station.active) {
            Player.togglePlayback()
        } else if (!Station.starting) {
            Station.start()
        }
    }

    /// what a mood is called, -1 the calmest and 1 the liveliest
    function moodName(mood: real): string {
        if (mood <= -0.75)
            return qsTr("Very calm")
        if (mood < 0)
            return qsTr("Calmer")
        if (mood === 0)
            return qsTr("Any mood")
        if (mood < 0.75)
            return qsTr("Livelier")
        return qsTr("Full energy")
    }

    // a wave along the bottom, flowing while the flow plays
    WavyLine {
        anchors.left: parent.left
        anchors.leftMargin: root.inset
        anchors.right: parent.right
        anchors.rightMargin: root.inset
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 10
        height: 10
        color: Qt.alpha(Appearance.colors.tertiary, 0.4)
        phaseRate: root.playing ? 4 : 0
    }

    Grid {
        id: content
        x: root.inset
        y: root.inset
        width: root.width - 2 * root.inset
        columns: root.stacked ? 1 : 2
        columnSpacing: 28
        rowSpacing: 20

        // the flow itself: what it is and the button that plays it
        Row {
            id: head
            width: root.stacked ? content.width : Math.max(0, content.width - mood.width - content.columnSpacing)
            spacing: 20

            ShapeIcon {
                anchors.verticalCenter: parent.verticalCenter
                size: root.stacked ? 60 : 76
                iconSize: Math.round(size * 0.46)
                shape: root.playing ? "flower" : "cookie12"
                hoverShape: "sunny"
                hovered: cardHover.hovered
                symbol: "all_inclusive"
                color: Appearance.colors.tertiaryContainer
                iconColor: Appearance.colors.onTertiaryContainer
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, head.width - x)
                spacing: 6

                TitleText {
                    width: parent.width
                    text: qsTr("Flow")
                    elide: Text.ElideRight
                    font.pixelSize: Appearance.fontSize.headline
                    font.weight: Font.Bold
                    font.letterSpacing: -0.5
                }
                StyledText {
                    width: parent.width
                    text: qsTr("New finds and songs you love, mixed, without end")
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: Appearance.colors.onSurfaceVariant
                }

                Row {
                    topPadding: 6
                    spacing: 12

                    PlayButton {
                        anchors.verticalCenter: parent.verticalCenter
                        implicitWidth: 44
                        implicitHeight: 44
                        playing: root.playing
                        enabled: Session.connected && !Station.starting
                        onClicked: root.play()
                    }
                    LoadingSpinner {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: Station.starting
                        width: 22
                        height: 22
                    }
                    StyledText {
                        anchors.verticalCenter: parent.verticalCenter
                        text: !Session.connected ? qsTr("Connect playback in Settings to start the flow.")
                              : Station.starting ? qsTr("Finding songs…")
                              : Station.active ? (Player.playing ? qsTr("Pause") : qsTr("Resume"))
                              : qsTr("Play")
                        font.weight: Font.DemiBold
                        color: Session.connected ? Appearance.colors.onSurface : Appearance.colors.onSurfaceVariant

                        TapHandler {
                            enabled: Session.connected
                            onTapped: root.play()
                        }
                        HoverHandler {
                            enabled: Session.connected
                            cursorShape: Qt.PointingHandCursor
                        }
                    }
                }
            }
        }

        // how lively the songs should be
        Column {
            id: mood
            width: root.stacked ? content.width : Math.min(320, content.width * 0.42)
            spacing: 4

            Item {
                width: parent.width
                height: moodLabel.implicitHeight

                StyledText {
                    text: qsTr("Mood")
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: Appearance.fontSize.smaller
                    font.weight: Font.Bold
                    font.letterSpacing: 0.6
                    color: Appearance.colors.primary
                }
                StyledText {
                    id: moodLabel
                    anchors.right: parent.right
                    text: root.moodName(slider.pressed ? slider.value : Station.mood)
                    font.weight: Font.DemiBold
                    animateChange: true
                }
            }
            StyledSlider {
                id: slider
                width: parent.width
                from: -1
                to: 1
                stepSize: 0.25
                snapMode: T.Slider.SnapAlways
                value: Station.mood
                showStopIndicator: false
                // a new mood refills the queue: once, as the handle is let go
                onPressedChanged: {
                    if (!pressed)
                        Station.mood = value
                }
            }
            Item {
                width: parent.width
                height: calmEnd.implicitHeight

                StyledText {
                    id: calmEnd
                    text: qsTr("Calm")
                    font.pixelSize: Appearance.fontSize.smaller
                    color: Appearance.colors.outline
                }
                StyledText {
                    anchors.right: parent.right
                    text: qsTr("Energetic")
                    font.pixelSize: Appearance.fontSize.smaller
                    color: Appearance.colors.outline
                }
            }
        }
    }

    HoverHandler {
        id: cardHover
    }
}
