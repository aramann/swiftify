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

#include "system/WindowSight.h"

#include <QEvent>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWindow>

#ifdef Q_OS_MACOS
#include "system/macos/MacWindow.h"
#endif

Q_LOGGING_CATEGORY(lcSight, "swiftify.sight")

namespace swiftify {

namespace {

/// how long another app's window must lie over this one before it is taken
/// for covered: windows pass over one another as they are moved and switched
constexpr int kSettleMs = 1000;
/// how often the background window looks again while nothing covers it
constexpr int kIdlePollMs = 1000;
/// and while something does, to see it gone within a moment
constexpr int kCoveredPollMs = 250;

/// the window of another app lying over the whole of `window`, by its app's
/// name; empty if none does or it cannot be told here
QString coveringApp(QWindow *window)
{
#ifdef Q_OS_MACOS
    return macos::appCoveringWindow(window);
#else
    Q_UNUSED(window)
    return {};
#endif
}

} // namespace

WindowSight::WindowSight(QWindow *window)
    : QObject(window)
    , m_window(window)
    , m_checking(qEnvironmentVariableIntValue("SWIFTIFY_NO_COVER_CHECK") == 0)
{
    m_poll.setTimerType(Qt::CoarseTimer);
    connect(&m_poll, &QTimer::timeout, this, &WindowSight::evaluate);
    // what qt knows: shown, hidden, minimised, and (Expose) wholly under
    // opaque windows or on another space
    window->installEventFilter(this);
    connect(window, &QWindow::visibilityChanged, this, &WindowSight::evaluate);
    connect(window, &QWindow::screenChanged, this, &WindowSight::evaluate);
    // brought to the front it is seen at once; sent to the back it may be
    // covered from then on
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &WindowSight::evaluate);
    evaluate();
}

WindowSight *WindowSight::of(QWindow *window)
{
    if (!window) {
        return nullptr;
    }
    if (auto *sight = window->findChild<WindowSight *>(Qt::FindDirectChildrenOnly)) {
        return sight;
    }
    return new WindowSight(window);
}

bool WindowSight::isSeen(QWindow *window)
{
    const WindowSight *sight = of(window);
    return !sight || sight->isSeen();
}

bool WindowSight::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::Expose) {
        // after the window has taken it: isExposed is set by then
        QMetaObject::invokeMethod(this, &WindowSight::evaluate, Qt::QueuedConnection);
    }
    return false;
}

void WindowSight::evaluate()
{
    if (!m_window) {
        return;
    }
    // a window that never went to the platform (drawn through
    // QQuickRenderControl into another, or not shown yet) says nothing of
    // whether what is in it is seen: it is not held back
    const bool platform = m_window->handle() != nullptr;
    const bool shown = !platform
        || (m_window->isVisible() && m_window->isExposed() && m_window->visibility() != QWindow::Minimized);
    // the app in front has its window in front (or the user looking at it);
    // only one in the background can have another app's over it
    const bool looking = m_checking && platform && shown && QGuiApplication::applicationState() != Qt::ApplicationActive;
    const QString over = looking ? coveringApp(m_window) : QString();
    if (over.isEmpty()) {
        m_coveredFor.invalidate();
    } else if (!m_coveredFor.isValid()) {
        m_coveredFor.start();
    }
    const bool covered = m_coveredFor.isValid() && m_coveredFor.elapsed() >= kSettleMs;

    if (!looking) {
        m_poll.stop();
    } else {
        const int interval = over.isEmpty() ? kIdlePollMs : kCoveredPollMs;
        if (!m_poll.isActive() || m_poll.interval() != interval) {
            m_poll.start(interval);
        }
    }

    const bool seen = shown && !covered;
    if (seen != m_seen) {
        m_seen = seen;
        qCDebug(lcSight) << m_window << (seen ? "seen" : "unseen")
                         << (covered ? qPrintable(QStringLiteral("under ") + over) : "");
        emit seenChanged();
    }
}

WindowSightAttached::WindowSightAttached(QObject *parent)
    : QObject(parent)
{
    // written on something neither an item nor a window (a Binding, a
    // Connections), it goes by the item or window that holds it
    QObject *holder = parent;
    while (holder && !qobject_cast<QQuickItem *>(holder) && !holder->isWindowType()) {
        holder = holder->parent();
    }
    if (auto *item = qobject_cast<QQuickItem *>(holder)) {
        connect(item, &QQuickItem::windowChanged, this, [this](QQuickWindow *window) { follow(window); });
        follow(item->window());
    } else {
        follow(qobject_cast<QWindow *>(holder));
    }
}

bool WindowSightAttached::isSeen() const
{
    return !m_sight || m_sight->isSeen();
}

void WindowSightAttached::follow(QWindow *window)
{
    WindowSight *sight = WindowSight::of(window);
    if (sight == m_sight) {
        return;
    }
    const bool was = isSeen();
    disconnect(m_connection);
    m_sight = sight;
    if (m_sight) {
        m_connection = connect(m_sight, &WindowSight::seenChanged, this, &WindowSightAttached::seenChanged);
    }
    if (isSeen() != was) {
        emit seenChanged();
    }
}

} // namespace swiftify
