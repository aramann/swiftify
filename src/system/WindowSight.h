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
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class QWindow;

namespace swiftify {

/// whether any of a window can be seen, for what moves in it: a window no one
/// can see need not turn, sweep or spring.
///
/// qt knows a window hidden or minimised, and macos tells it of one wholly
/// under other windows, but macos counts only an opaque window as covering
/// what is under it. many are not, though they look it: a browser's, a
/// terminal's, anything with rounded or see-through chrome. a window under
/// one of those stays "seen" for good, and everything moving in it draws on
/// at the display's rate, promotion held at 120 hz.
///
/// so while the app is in the background it also looks, every so often, for
/// a window of another app lying over the whole of it (macos only; the
/// window server lists other windows' bounds without any permission). as
/// chromium does for its own windows, one window must cover it all on its
/// own: a few windows together leave gaps at their rounded corners. a window
/// is taken for covered only once that has held for a second, and for seen
/// again as soon as it does not.
///
/// one window may yet show through another that looks covering (a terminal
/// with a see-through background), so being unseen makes what moves go
/// quiet rather than stand still: what tells the song (the sung line, the
/// seek bar) steps with the player's reports instead of gliding, and what
/// only decorates (shapes that turn, the visualizer, a marquee) rests.
/// SWIFTIFY_NO_COVER_CHECK=1 leaves it to what qt and macos know.
class WindowSight : public QObject {
    Q_OBJECT

public:
    /// the one for `window`, made on first use and gone with it
    static WindowSight *of(QWindow *window);

    bool isSeen() const { return m_seen; }

signals:
    void seenChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit WindowSight(QWindow *window);
    void evaluate();

    QPointer<QWindow> m_window;
    QTimer m_poll;
    /// since when another app's window has lay over the whole of this one
    QElapsedTimer m_coveredFor;
    bool m_seen = true;
    bool m_checking = true;
};

/// `WindowSight.seen` on any item, or on a window: whether any of the window
/// it is in can be seen (WindowSight). on anything else it goes by the item or
/// window holding it
class WindowSightAttached : public QObject {
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(bool seen READ isSeen NOTIFY seenChanged FINAL)

public:
    explicit WindowSightAttached(QObject *parent);

    bool isSeen() const;

signals:
    void seenChanged();

private:
    void follow(QWindow *window);

    QPointer<WindowSight> m_sight;
    QMetaObject::Connection m_connection;
};

class WindowSightType : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(WindowSight)
    QML_UNCREATABLE("WindowSight is only an attached property.")
    QML_ATTACHED(WindowSightAttached)

public:
    static WindowSightAttached *qmlAttachedProperties(QObject *object) { return new WindowSightAttached(object); }
};

} // namespace swiftify
