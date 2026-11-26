// SPDX-FileCopyrightText: 2026 Thomas Kastenholz
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "taggednotifications.h"

#include <KConfig>
#include <KConfigGroup>
#include <QCoreApplication>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(taggedNotifications, "kiot.Plugins.Notifications.Tagged")

namespace
{
const QString s_path = QStringLiteral("/org/freedesktop/Notifications");
const QString s_interface = QStringLiteral("org.freedesktop.Notifications");
constexpr uint s_closedExpired = 1;
constexpr int s_urgencyCritical = 2;
}

TaggedNotifications::TaggedNotifications(const QDBusConnection &connection, const QString &service, QObject *parent)
    : QObject(parent)
    , m_connection(connection)
    , m_service(service)
{
    m_connection.connect(m_service, s_path, s_interface, QStringLiteral("NotificationClosed"), this, SLOT(onNotificationClosed(uint, uint)));
    m_connection.connect(m_service, s_path, s_interface, QStringLiteral("ActionInvoked"), this, SLOT(onActionInvoked(uint, QString)));

    // the caption and icon KNotification sends for the untagged ones
    KConfig notifyRc(QStringLiteral("knotifications6/%1.notifyrc").arg(QCoreApplication::applicationName()),
                     KConfig::NoGlobals,
                     QStandardPaths::GenericDataLocation);
    const KConfigGroup global(&notifyRc, QStringLiteral("Global"));
    m_appName = global.readEntry("Name", QCoreApplication::applicationName());
    m_iconName = global.readEntry("IconName", QString());
}

void TaggedNotifications::show(const QString &tag, const Message &message)
{
    Entry &entry = m_entries[tag];
    if (entry.pending) {
        entry.next = Request{false, message};
        return;
    }
    send(tag, entry, message);
}

void TaggedNotifications::clear(const QString &tag)
{
    auto it = m_entries.find(tag);
    if (it == m_entries.end()) {
        qCDebug(taggedNotifications) << "No notification with tag" << tag << "to clear";
        return;
    }
    if (it->pending) {
        it->next = Request{true, {}};
        return;
    }
    close(it->id);
    m_entries.erase(it);
}

void TaggedNotifications::send(const QString &tag, Entry &entry, const Message &message)
{
    uint replacesId = 0;
    if (entry.id != 0) {
        if (entry.expired) {
            // a replaced notification keeps its expired state and wouldn't show up again
            close(entry.id);
        } else {
            replacesId = entry.id;
        }
    }

    QStringList actions;
    QVariantMap hints;
    hints.insert(QStringLiteral("x-kde-appname"), QCoreApplication::applicationName());
    hints.insert(QStringLiteral("x-kde-eventId"), QStringLiteral("notification"));
    if (!QGuiApplication::desktopFileName().isEmpty()) {
        hints.insert(QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName());
    }
    if (message.urgency >= 0) {
        hints.insert(QStringLiteral("urgency"), QVariant::fromValue(uchar(message.urgency)));
    }
    if (message.url.isValid()) {
        actions = {QStringLiteral("default"), QStringLiteral("Open")};
        hints.insert(QStringLiteral("resident"), true);
    }
    const int timeout = message.urgency == s_urgencyCritical ? 0 : -1;

    entry.url = message.url;
    entry.pending = true;

    QDBusMessage call = QDBusMessage::createMethodCall(m_service, s_path, s_interface, QStringLiteral("Notify"));
    call << m_appName << replacesId << m_iconName << message.title << message.body << actions << hints << timeout;
    auto watcher = new QDBusPendingCallWatcher(m_connection.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, tag](QDBusPendingCallWatcher *watcher) {
        watcher->deleteLater();
        const QDBusPendingReply<uint> reply = *watcher;
        auto it = m_entries.find(tag);
        if (it == m_entries.end()) {
            return;
        }
        it->pending = false;
        if (reply.isError()) {
            qCWarning(taggedNotifications) << "Could not show the notification with tag" << tag << reply.error().message();
        } else {
            it->id = reply.value();
            it->expired = false;
        }

        if (const std::optional<Request> next = std::exchange(it->next, std::nullopt)) {
            if (next->clear) {
                close(it->id);
                m_entries.erase(it);
            } else {
                send(tag, *it, next->message);
            }
        } else if (it->id == 0) {
            m_entries.erase(it);
        }
    });
}

void TaggedNotifications::close(uint id)
{
    if (id == 0) {
        return;
    }
    m_connection.asyncCall(QDBusMessage::createMethodCall(m_service, s_path, s_interface, QStringLiteral("CloseNotification")) << id);
}

QHash<QString, TaggedNotifications::Entry>::iterator TaggedNotifications::findById(uint id)
{
    return std::find_if(m_entries.begin(), m_entries.end(), [id](const Entry &entry) {
        return entry.id == id;
    });
}

void TaggedNotifications::onNotificationClosed(uint id, uint reason)
{
    auto it = findById(id);
    if (it == m_entries.end()) {
        return;
    }
    if (reason == s_closedExpired) {
        // still in the history, where clear() can remove it
        it->expired = true;
    } else if (it->pending) {
        it->id = 0;
        it->expired = false;
    } else {
        m_entries.erase(it);
    }
}

void TaggedNotifications::onActionInvoked(uint id, const QString &actionKey)
{
    if (actionKey != QLatin1String("default")) {
        return;
    }
    auto it = findById(id);
    if (it != m_entries.end() && it->url.isValid()) {
        Q_EMIT openRequested(it->url);
    }
}
