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

#include "core/Async.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

namespace swiftify {

class LibraryStore;
class Settings;
class SpotifySession;

/// spotify's own home shelves, its categories and their pages, as its apps
/// show them, read through the playback session (PlaybackCore::homeJson and
/// the like).
///
/// a shelf is `{uri, title, items}`, an item `{kind, uri, name, subtitle,
/// artworkUrl, color}` with kind playlist, album, artist or category, and a
/// category `{uri, title, color, artworkUrl}`. what was read is kept a while,
/// so going back and forth doesn't ask spotify again; nothing is said when
/// spotify can't be asked (no playback login yet), the shelves just stay away.
class BrowseStore : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Browse)
    QML_SINGLETON

    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged FINAL)
    Q_PROPERTY(QString greeting READ greeting NOTIFY homeChanged FINAL)
    Q_PROPERTY(QVariantList homeSections READ homeSections NOTIFY homeChanged FINAL)
    /// the category page last asked for (loadPage) and what it shows
    Q_PROPERTY(QString pageUri READ pageUri NOTIFY pageChanged FINAL)
    Q_PROPERTY(QString pageTitle READ pageTitle NOTIFY pageChanged FINAL)
    Q_PROPERTY(QVariantList pageSections READ pageSections NOTIFY pageChanged FINAL)
    Q_PROPERTY(bool loadingCategories READ isLoadingCategories NOTIFY loadingChanged FINAL)
    Q_PROPERTY(bool loadingHome READ isLoadingHome NOTIFY loadingChanged FINAL)
    Q_PROPERTY(bool loadingPage READ isLoadingPage NOTIFY loadingChanged FINAL)
    /// why the page couldn't be read, empty if it was
    Q_PROPERTY(QString pageProblem READ pageProblem NOTIFY pageChanged FINAL)

public:
    BrowseStore(SpotifySession *session, Settings *settings, LibraryStore *library, QObject *parent = nullptr);
    ~BrowseStore() override;

    static BrowseStore *instance();
    static BrowseStore *create(QQmlEngine *, QJSEngine *);

    QVariantList categories() const { return m_categories; }
    QString greeting() const { return m_greeting; }
    QVariantList homeSections() const { return m_homeSections; }
    QString pageUri() const { return m_pageUri; }
    QString pageTitle() const { return m_pageTitle; }
    QVariantList pageSections() const { return m_pageSections; }
    bool isLoadingCategories() const { return m_categoryLoad.isRunning(); }
    bool isLoadingHome() const { return m_homeLoad.isRunning(); }
    bool isLoadingPage() const { return m_pageLoad.isRunning(); }
    QString pageProblem() const { return m_pageProblem; }

    /// read again unless what was read last is recent enough
    Q_INVOKABLE void loadCategories();
    Q_INVOKABLE void loadHome();
    Q_INVOKABLE void loadPage(const QString &uri);
    /// opens a shelf's item: its playlist, album, artist or category
    Q_INVOKABLE void open(const QVariantMap &item);

    /// the Accept-Language spotify's titles come in: the app's language
    QString locale() const;

signals:
    void categoriesChanged();
    void homeChanged();
    void pageChanged();
    void loadingChanged();

private:
    struct Kept {
        QString title;
        QVariantList sections;
        QDateTime readAt;
    };

    QCoro::Task<> runCategories(CancelToken token);
    QCoro::Task<> runHome(CancelToken token);
    QCoro::Task<> runPage(QString uri, CancelToken token);
    /// whether the session can be asked: logged in for playback
    bool canAsk() const;
    /// forgets what was read in another language
    void dropStale();

    SpotifySession *m_session;
    Settings *m_settings;
    LibraryStore *m_library;
    QVariantList m_categories;
    QDateTime m_categoriesReadAt;
    QString m_greeting;
    QVariantList m_homeSections;
    QDateTime m_homeReadAt;
    QString m_pageUri;
    QString m_pageTitle;
    QVariantList m_pageSections;
    QString m_pageProblem;
    QHash<QString, Kept> m_pages;
    /// the locale what is kept was read in
    QString m_readIn;
    /// a load asked for before the session could be asked, to run once it can
    bool m_wantsHome = false;
    bool m_wantsCategories = false;
    TaskSlot m_categoryLoad;
    TaskSlot m_homeLoad;
    TaskSlot m_pageLoad;
};

} // namespace swiftify
