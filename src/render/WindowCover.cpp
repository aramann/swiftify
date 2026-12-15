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

#include "render/WindowCover.h"

#include <QEvent>

namespace swiftify {

WindowCover::WindowCover(QObject *parent)
    : QObject(parent)
{
}

void WindowCover::setWindow(QWindow *window)
{
    if (m_window == window) {
        return;
    }
    if (m_window) {
        m_window->removeEventFilter(this);
        disconnect(m_window, nullptr, this, nullptr);
    }
    m_window = window;
    if (m_window) {
        // macos tells a window it is no longer exposed once it is wholly hidden
        m_window->installEventFilter(this);
        connect(m_window, &QWindow::visibilityChanged, this, &WindowCover::refresh);
    }
    emit windowChanged();
    refresh();
}

bool WindowCover::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::Expose) {
        refresh();
    }
    return false;
}

void WindowCover::refresh()
{
    const bool covered = m_window && m_window->isVisible() && !m_window->isExposed();
    if (covered != m_covered) {
        m_covered = covered;
        emit coveredChanged();
    }
}

} // namespace swiftify
