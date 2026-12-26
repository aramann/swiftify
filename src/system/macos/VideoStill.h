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

#include <QImage>
#include <QString>

namespace swiftify {

/// a still from a video file at `ms`, no larger than `maxSize` either way; null
/// if it can't be read. AVFoundation's own generator, that works on any thread:
/// a QMediaPlayer there gives no frames off the main one
QImage videoStill(const QString &path, qint64 ms, int maxSize);

} // namespace swiftify
