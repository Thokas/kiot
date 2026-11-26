// SPDX-FileCopyrightText: 2026 Thomas Kastenholz
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QDBusConnection>
#include <QHash>
#include <QObject>
#include <QUrl>

#include <optional>

/*
 * Notifications that Home Assistant can replace and withdraw by a tag, like the companion app's
 * "tag" and "clear_notification". They go to org.freedesktop.Notifications directly: closing or
 * replacing one needs the id the server assigned, which KNotification keeps to itself.
 */
class TaggedNotifications : public QObject
{
    Q_OBJECT

public:
    struct Message {
        QString title;
        QString body;
        int urgency = -1; // the spec's 0 (low), 1 (normal) or 2 (critical); -1 sends none
        QUrl url; // offered as the "Open" action
    };

    explicit TaggedNotifications(const QDBusConnection &connection,
                                 const QString &service = QStringLiteral("org.freedesktop.Notifications"),
                                 QObject *parent = nullptr);

    void show(const QString &tag, const Message &message);
    void clear(const QString &tag);

Q_SIGNALS:
    void openRequested(const QUrl &url);

private Q_SLOTS:
    void onNotificationClosed(uint id, uint reason);
    void onActionInvoked(uint id, const QString &actionKey);

private:
    struct Request {
        bool clear = false;
        Message message;
    };
    struct Entry {
        uint id = 0;
        bool expired = false;
        bool pending = false;
        QUrl url;
        std::optional<Request> next;
    };

    void send(const QString &tag, Entry &entry, const Message &message);
    void close(uint id);
    QHash<QString, Entry>::iterator findById(uint id);

    QDBusConnection m_connection;
    QString m_service;
    QString m_appName;
    QString m_iconName;
    QHash<QString, Entry> m_entries;
};
