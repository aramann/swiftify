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

#include "library/BrowseStore.h"

#include "app/Settings.h"
#include "core/PlaybackCore.h"
#include "library/LibraryStore.h"
#include "spotify/SpotifyError.h"
#include "spotify/SpotifySession.h"
#include "spotify/SpotifyTypes.h"

#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QTimeZone>

namespace swiftify {

namespace {

Q_LOGGING_CATEGORY(lcBrowse, "swiftify.browse")

BrowseStore *s_instance = nullptr;

/// spotify changes its categories seldom
constexpr qint64 kCategoriesKeptSeconds = 6 * 60 * 60;
/// the web player keeps its home this long too: it follows the time of day
/// and what was just played
constexpr qint64 kHomeKeptSeconds = 5 * 60;
constexpr qint64 kPageKeptSeconds = 30 * 60;

bool fresh(const QDateTime &readAt, qint64 keptSeconds)
{
    return readAt.isValid() && readAt.secsTo(QDateTime::currentDateTimeUtc()) < keptSeconds;
}

QJsonObject parsed(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

/// the id in a `spotify:kind:id` uri
QString idOf(const QString &uri)
{
    return uri.section(QLatin1Char(':'), 2);
}

} // namespace

BrowseStore::BrowseStore(SpotifySession *session, Settings *settings, LibraryStore *library, QObject *parent)
    : QObject(parent)
    , m_session(session)
    , m_settings(settings)
    , m_library(library)
{
    if (!s_instance) {
        s_instance = this;
    }
    // what was wanted before playback logged in is read once it has
    connect(m_session, &SpotifySession::connectedChanged, this, [this] {
        if (!canAsk()) {
            return;
        }
        if (std::exchange(m_wantsHome, false)) {
            loadHome();
        }
        if (std::exchange(m_wantsCategories, false)) {
            loadCategories();
        }
    });
    // titles come in the app's language: whatever is shown is read again
    connect(m_settings, &Settings::languageChanged, this, [this] {
        dropStale();
        if (!m_homeSections.isEmpty()) {
            loadHome();
        }
        if (!m_categories.isEmpty()) {
            loadCategories();
        }
        if (!m_pageUri.isEmpty()) {
            loadPage(m_pageUri);
        }
    });
}

BrowseStore::~BrowseStore()
{
    m_categoryLoad.cancel();
    m_homeLoad.cancel();
    m_pageLoad.cancel();
    if (s_instance == this) {
        s_instance = nullptr;
    }
}

BrowseStore *BrowseStore::instance()
{
    return s_instance;
}

BrowseStore *BrowseStore::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

QString BrowseStore::locale() const
{
    const QString language = m_settings->language();
    if (language.isEmpty() || language == QLatin1String("system")) {
        return QLocale::system().bcp47Name();
    }
    return language;
}

bool BrowseStore::canAsk() const
{
    return m_session->isConnected() && m_session->core();
}

void BrowseStore::dropStale()
{
    const QString now = locale();
    if (m_readIn == now) {
        return;
    }
    m_readIn = now;
    m_categoriesReadAt = {};
    m_homeReadAt = {};
    m_pages.clear();
}

void BrowseStore::loadCategories()
{
    dropStale();
    if (fresh(m_categoriesReadAt, kCategoriesKeptSeconds) || m_categoryLoad.isRunning()) {
        return;
    }
    if (!canAsk()) {
        m_wantsCategories = true;
        return;
    }
    detach(runCategories(m_categoryLoad.renew()));
    emit loadingChanged();
}

QCoro::Task<> BrowseStore::runCategories(CancelToken token)
{
    try {
        const QString json = co_await m_session->core()->browseCategoriesJson(locale());
        throwIfCancelled(token);
        m_categories = parsed(json).value(QLatin1String("categories")).toArray().toVariantList();
        m_categoriesReadAt = QDateTime::currentDateTimeUtc();
        emit categoriesChanged();
    } catch (const Cancelled &) {
        co_return;
    } catch (const SpotifyError &error) {
        qCWarning(lcBrowse) << "Spotify's categories couldn't be read:" << error.message();
    }
    m_categoryLoad.finish(token);
    emit loadingChanged();
}

void BrowseStore::loadHome()
{
    dropStale();
    if (fresh(m_homeReadAt, kHomeKeptSeconds) || m_homeLoad.isRunning()) {
        return;
    }
    if (!canAsk()) {
        m_wantsHome = true;
        return;
    }
    detach(runHome(m_homeLoad.renew()));
    emit loadingChanged();
}

QCoro::Task<> BrowseStore::runHome(CancelToken token)
{
    try {
        const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
        const QJsonObject home = parsed(co_await m_session->core()->homeJson(locale(), zone));
        throwIfCancelled(token);
        m_greeting = home.value(QLatin1String("greeting")).toString();
        m_homeSections = home.value(QLatin1String("sections")).toArray().toVariantList();
        m_homeReadAt = QDateTime::currentDateTimeUtc();
        emit homeChanged();
    } catch (const Cancelled &) {
        co_return;
    } catch (const SpotifyError &error) {
        qCWarning(lcBrowse) << "Spotify's home couldn't be read:" << error.message();
    }
    m_homeLoad.finish(token);
    emit loadingChanged();
}

void BrowseStore::loadPage(const QString &uri)
{
    dropStale();
    if (uri.isEmpty()) {
        return;
    }
    const bool other = uri != m_pageUri;
    if (other || !m_pageProblem.isEmpty()) {
        m_pageUri = uri;
        m_pageProblem.clear();
        // what was read of it before shows at once, and is read again
        // underneath once it is old
        const Kept kept = m_pages.value(uri);
        m_pageTitle = kept.title;
        m_pageSections = kept.sections;
        emit pageChanged();
    }
    if (fresh(m_pages.value(uri).readAt, kPageKeptSeconds) || (!other && m_pageLoad.isRunning())) {
        return;
    }
    if (!canAsk()) {
        m_pageProblem = tr("Connect playback in Settings to browse Spotify.");
        emit pageChanged();
        return;
    }
    detach(runPage(uri, m_pageLoad.renew()));
    emit loadingChanged();
}

QCoro::Task<> BrowseStore::runPage(QString uri, CancelToken token)
{
    try {
        const QJsonObject page = parsed(co_await m_session->core()->browsePageJson(uri, locale()));
        throwIfCancelled(token);
        Kept kept {page.value(QLatin1String("title")).toString(),
                   page.value(QLatin1String("sections")).toArray().toVariantList(), QDateTime::currentDateTimeUtc()};
        m_pages.insert(uri, kept);
        if (uri == m_pageUri) {
            m_pageTitle = kept.title;
            m_pageSections = kept.sections;
            emit pageChanged();
        }
    } catch (const Cancelled &) {
        co_return;
    } catch (const SpotifyError &error) {
        if (uri == m_pageUri) {
            m_pageProblem = error.message();
            emit pageChanged();
        }
    }
    m_pageLoad.finish(token);
    emit loadingChanged();
}

void BrowseStore::open(const QVariantMap &item)
{
    const QString kind = item.value(QStringLiteral("kind")).toString();
    const QString uri = item.value(QStringLiteral("uri")).toString();
    const QString name = item.value(QStringLiteral("name")).toString();
    const QUrl artworkUrl(item.value(QStringLiteral("artworkUrl")).toString());
    if (kind == QLatin1String("playlist")) {
        Playlist playlist;
        playlist.id = idOf(uri);
        playlist.uri = uri;
        playlist.name = name;
        playlist.description = item.value(QStringLiteral("subtitle")).toString();
        playlist.artworkUrl = artworkUrl;
        m_library->selectPlaylist(playlist);
    } else if (kind == QLatin1String("album")) {
        Album album;
        album.id = idOf(uri);
        album.uri = uri;
        album.name = name;
        album.artists = item.value(QStringLiteral("subtitle")).toString();
        album.artworkUrl = artworkUrl;
        m_library->selectAlbum(album);
    } else if (kind == QLatin1String("artist")) {
        Artist artist;
        artist.id = idOf(uri);
        artist.uri = uri;
        artist.name = name;
        artist.artworkUrl = artworkUrl;
        m_library->selectArtist(artist);
    } else if (kind == QLatin1String("category")) {
        m_library->showCategory(uri, name, item.value(QStringLiteral("color")).toString());
    }
}

} // namespace swiftify
