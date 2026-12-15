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
#include "motion/WheelScroll.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMetaEnum>
#include <QPointingDevice>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStyleHints>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace swiftify {

namespace {

Q_LOGGING_CATEGORY(lcWheel, "swiftify.wheel", QtInfoMsg)

// how quickly a notch's distance is covered: what is left falls by e every
// this long, so a notch is nearly done in three times it, about as long as
// a browser's smooth wheel scroll takes
constexpr qreal kEaseMs = 45.0;
// what is left to scroll, in pixels, below which it is done
constexpr qreal kRest = 0.5;
#ifdef Q_OS_MACOS
// qt's cocoa plugin makes a notch's lines into a pixel delta at this many
// pixels a line. the lines are fractions of one when macos slows a gentle
// turn, and many at once when it gathers a fast spin's notches into one event
constexpr qreal kCocoaLinePixels = 20.0;
#else
// elsewhere a notch is only an angle, 120 to the notch, and the desktop says
// how many lines that is; a line is as long as kirigami's WheelHandler makes it
constexpr qreal kDesktopLinePixels = 20.0;
#endif

/// how far a notch asks to scroll, in the sense of a pixel delta
QPointF distanceOf(const QWheelEvent *wheel)
{
#ifdef Q_OS_MACOS
    return QPointF(wheel->pixelDelta()) / kCocoaLinePixels * WheelScroll::kLinePixels;
#else
    return QPointF(wheel->angleDelta()) / 120.0 * qreal(qGuiApp->styleHints()->wheelScrollLines()) * kDesktopLinePixels;
#endif
}

/// a value of Flickable.flickableDirection, read by name from qt quick itself
int flickDirection(const QQuickItem *flickable, const char *name)
{
    const QMetaObject *meta = flickable->metaObject();
    const QMetaEnum directions = meta->property(meta->indexOfProperty("flickableDirection")).enumerator();
    return directions.keyToValue(name);
}

/// whether `flickable` moves along an axis at all, as qt quick's own
/// QQuickFlickable::xflick() and yflick() decide it
bool flicks(const QQuickItem *flickable, Qt::Orientation axis)
{
    const int direction = flickable->property("flickableDirection").toInt();
    const bool vertical = axis == Qt::Vertical;
    const qreal content = flickable->property(vertical ? "contentHeight" : "contentWidth").toReal()
        + flickable->property(vertical ? "topMargin" : "leftMargin").toReal()
        + flickable->property(vertical ? "bottomMargin" : "rightMargin").toReal();
    const qreal size = vertical ? flickable->height() : flickable->width();
    if ((direction & flickDirection(flickable, "AutoFlickIfNeeded")) && content > size) {
        return true;
    }
    if (direction == flickDirection(flickable, "AutoFlickDirection")) {
        return std::floor(std::abs(content - size)) > 0;
    }
    return direction & flickDirection(flickable, vertical ? "VerticalFlick" : "HorizontalFlick");
}

/// how far `wanted` (a pixel delta) can move `flickable` along one axis
/// before it reaches an end
qreal roomAlong(const QQuickItem *flickable, Qt::Orientation axis, qreal wanted)
{
    if (wanted == 0 || !flicks(flickable, axis)) {
        return 0;
    }
    const bool vertical = axis == Qt::Vertical;
    const qreal at = flickable->property(vertical ? "contentY" : "contentX").toReal();
    const qreal origin = flickable->property(vertical ? "originY" : "originX").toReal();
    const qreal start = origin - flickable->property(vertical ? "topMargin" : "leftMargin").toReal();
    const qreal end = std::max(start, origin + flickable->property(vertical ? "contentHeight" : "contentWidth").toReal()
                                          + flickable->property(vertical ? "bottomMargin" : "rightMargin").toReal()
                                          - (vertical ? flickable->height() : flickable->width()));
    // a positive delta moves the content down, toward its start
    const qreal to = std::clamp(at - wanted, start, end);
    return at - to;
}

} // namespace

WheelScroll::WheelScroll(QObject *parent)
    : QObject(parent)
{
}

bool WheelScroll::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Wheel: {
        auto *wheel = static_cast<QWheelEvent *>(event);
        // a trackpad, or a mouse with a surface for one, scrolls in pixels
        // with phases of its own, which flickables follow as they are; so do
        // the scrolls sent from here
        const bool notched = wheel->source() == Qt::MouseEventNotSynthesized && wheel->phase() == Qt::NoScrollPhase
            && wheel->pointingDevice() && wheel->pointingDevice()->type() != QInputDevice::DeviceType::TouchPad;
        if (!notched) {
            if (watched->isWindowType()) {
                stop();
            }
            return false;
        }
        auto *item = qobject_cast<QQuickItem *>(watched);
        if (!item || !item->inherits("QQuickFlickable")) {
            return false;
        }
        return take(item, wheel);
    }
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
        if (watched->isWindowType()) {
            stop();
        }
        return false;
    default:
        return false;
    }
}

bool WheelScroll::take(QQuickItem *flickable, QWheelEvent *wheel)
{
    if (!flickable->property("interactive").toBool() || !flickable->window()) {
        return false;
    }
    const QPointF wanted = distanceOf(wheel);
    // only what this flickable can still move; at its end it lets the notch
    // on to the one around it, as qt quick does
    const QPointF ahead = flickable == m_target ? m_pending : QPointF();
    const QPointF room(roomAlong(flickable, Qt::Horizontal, ahead.x() + wanted.x()) - ahead.x(),
                       roomAlong(flickable, Qt::Vertical, ahead.y() + wanted.y()) - ahead.y());
    const bool moves = (wanted.x() != 0 && std::abs(room.x()) >= kRest) || (wanted.y() != 0 && std::abs(room.y()) >= kRest);
    qCDebug(lcWheel) << flickable << wheel->pixelDelta() << wheel->angleDelta() << "wants" << wanted << "room" << room;
    if (!moves) {
        return false;
    }
    if (flickable != m_target) {
        stop();
        m_target = flickable;
        m_window = flickable->window();
        m_pending = {};
        m_remainder = {};
        m_position = wheel->position();
        m_globalPosition = wheel->globalPosition();
        m_modifiers = wheel->modifiers();
        m_baseTimestamp = wheel->timestamp();
        m_lastTimestamp = 0;
        m_clock.start();
        m_lastFrame = 0;
        // a flickable leaves out the first move of a drag, as the threshold
        // a finger crosses before it drags; a wheel has none, and every
        // pixel of it counts
        m_synchronousDrag = flickable->property("synchronousDrag").toBool();
        flickable->setProperty("synchronousDrag", true);
        send(Qt::ScrollBegin, {});
        m_frames = connect(m_window, &QQuickWindow::afterAnimating, this, &WheelScroll::frame);
    }
    m_pending += room;
    m_window->update();
    wheel->accept();
    return true;
}

void WheelScroll::frame()
{
    if (!m_target || !m_window) {
        stop();
        return;
    }
    const qint64 now = m_clock.elapsed();
    const qint64 elapsed = now - m_lastFrame;
    if (elapsed > 0) {
        m_lastFrame = now;
        // the content may have changed under the scroll (a list measuring
        // the rows it now shows): no further than its ends
        m_pending = QPointF(roomAlong(m_target, Qt::Horizontal, m_pending.x()),
                            roomAlong(m_target, Qt::Vertical, m_pending.y()));
        const qreal left = std::hypot(m_pending.x(), m_pending.y());
        const QPointF step = left < kRest ? m_pending : m_pending * (1.0 - std::exp(-qreal(elapsed) / kEaseMs));
        m_pending -= step;
        m_remainder += step;
        const QPoint whole(qRound(m_remainder.x()), qRound(m_remainder.y()));
        m_remainder -= QPointF(whole);
        if (!whole.isNull()) {
            send(Qt::ScrollUpdate, whole);
        }
    }
    if (std::hypot(m_pending.x(), m_pending.y()) < 0.01 && std::hypot(m_remainder.x(), m_remainder.y()) < kRest) {
        stop();
        return;
    }
    m_window->update();
}

void WheelScroll::stop()
{
    disconnect(m_frames);
    m_frames = {};
    if (m_target) {
        send(Qt::ScrollEnd, {});
        m_target->setProperty("synchronousDrag", m_synchronousDrag);
    }
    m_target = nullptr;
    m_window = nullptr;
    m_pending = {};
    m_remainder = {};
}

void WheelScroll::send(Qt::ScrollPhase phase, const QPoint &pixelDelta)
{
    if (!m_target) {
        return;
    }
    // flickables measure time between events by their timestamps, and drop a
    // step that comes at the same moment as the one before
    m_lastTimestamp = std::max(m_lastTimestamp + 1, m_baseTimestamp + quint64(m_clock.elapsed()));
    // no angle: only flickables, which go by pixels, take it
    QWheelEvent event(m_position, m_globalPosition, pixelDelta, QPoint(), Qt::NoButton, m_modifiers, phase, false,
                      Qt::MouseEventSynthesizedBySystem);
    event.setTimestamp(m_lastTimestamp);
    QCoreApplication::sendEvent(m_target, &event);
}

} // namespace swiftify
