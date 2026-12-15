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

#include "spotify/NamesLanguage.h"

namespace swiftify {

namespace {

bool isEnglish(const QString &language)
{
    return language == QLatin1String("en") || language.startsWith(QLatin1String("en-"));
}

} // namespace

QString namesLanguage(const QString &appLanguage, const QStringList &preferred)
{
    if (!appLanguage.isEmpty() && appLanguage != QLatin1String("system") && !isEnglish(appLanguage)) {
        return appLanguage;
    }
    for (const QString &language : preferred) {
        if (!language.isEmpty() && !isEnglish(language)) {
            return language;
        }
    }
    return {};
}

} // namespace swiftify
