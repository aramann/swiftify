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

#include <QString>
#include <QStringList>

namespace swiftify {

/// the language (an Accept-Language value) spotify is asked to give names of
/// artists, songs and albums in, for someone whose app language is
/// `appLanguage` (Settings::language: system, en, ru, de) and who reads the
/// `preferred` languages, most preferred first (QLocale::uiLanguages).
///
/// spotify takes only the first language it is given, and its english names
/// for artists who write in another script are latin transliterations
/// (Poshlaya Molly for Пошлая Молли). so the first language the person reads
/// other than english wins; names spotify has no translation for stay as
/// spotify keeps them. empty when english is all there is: spotify's own
QString namesLanguage(const QString &appLanguage, const QStringList &preferred);

} // namespace swiftify
