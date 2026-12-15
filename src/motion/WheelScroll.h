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
#pragma once

#include <QElapsedTimer>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>

class QQuickItem;
class QQuickWindow;
class QWheelEvent;

namespace swiftify {

/// a mouse's wheel scrolls as it does elsewhere on the desktop: each notch
/// the same distance, as many lines as the system (or a tool like linear
/// scrolling) asks for, eased over a few frames, and a fast spin adds up
/// rather than losing notches.
///
/// qt quick's flickables take a wheel as a series of flings: each notch is
/// read as a speed from the time since the one before, so notches at an even
/// pace scroll by uneven amounts, a fast spin hits the speed cap and flings
/// restart one another, and how many lines a notch is worth is dropped (on
/// macos every notch reaches qt as the same 120). browsers and appkit instead
/// move by the lines asked times a line's height and ease toward where all
/// notches so far add up to; so does kirigami's WheelHandler.
///
/// installed on the application, this takes a mouse wheel's event as it
/// reaches a flickable (after anything inside it, a fader or a zoom, has had
/// its turn) that can move that way, and hands the flickable the distance as
/// a trackpad would, a scroll in pixels over the frames that follow. the
/// flickable then moves, reports moving and settles at its bounds as it does
/// under fingers. a flickable at its end in that direction lets the event on
/// to the one around it.
class WheelScroll : public QObject {
    Q_OBJECT

public:
    explicit WheelScroll(QObject *parent = nullptr);

    /// on macos, the length of a line a notch asks for in pixels, as in its
    /// browsers
    static constexpr qreal kLinePixels = 40.0;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool take(QQuickItem *flickable, QWheelEvent *wheel);
    void frame();
    void stop();
    void send(Qt::ScrollPhase phase, const QPoint &pixelDelta);

    QPointer<QQuickItem> m_target;
    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_frames;
    /// what is still to scroll, in the wheel's sense: positive moves the
    /// content down and right, as a pixel delta does
    QPointF m_pending;
    /// what has been eased but not yet sent, a pixel delta being whole pixels
    QPointF m_remainder;
    QPointF m_position;
    QPointF m_globalPosition;
    Qt::KeyboardModifiers m_modifiers;
    QElapsedTimer m_clock;
    qint64 m_lastFrame = 0;
    quint64 m_baseTimestamp = 0;
    quint64 m_lastTimestamp = 0;
    /// the flickable's own synchronousDrag, given back as the scroll ends
    bool m_synchronousDrag = false;
};

} // namespace swiftify
