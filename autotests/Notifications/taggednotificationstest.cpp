// SPDX-FileCopyrightText: 2026 Thomas Kastenholz
// SPDX-License-Identifier: LGPL-2.1-or-later

// TaggedNotifications against a fake notification server, reached over a peer-to-peer D-Bus
// connection, so the test needs neither a session bus nor a running notification server.

#include <QDBusConnection>
#include <QDBusServer>
#include <QSignalSpy>
#include <QTest>

#include "taggednotifications.h"

class FakeNotificationServer : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    struct Call {
        uint replacesId;
        QString summary;
        QStringList actions;
        QVariantMap hints;
        int timeout;
        uint id;
    };
    QList<Call> notifies;
    QList<uint> closes;

public Q_SLOTS:
    uint Notify(const QString &, uint replacesId, const QString &, const QString &summary, const QString &,
                const QStringList &actions, const QVariantMap &hints, int timeout)
    {
        const uint id = replacesId ? replacesId : ++m_lastId;
        notifies.append({replacesId, summary, actions, hints, timeout, id});
        return id;
    }
    void CloseNotification(uint id)
    {
        closes.append(id);
    }

Q_SIGNALS:
    void NotificationClosed(uint id, uint reason);
    void ActionInvoked(uint id, const QString &actionKey);

private:
    uint m_lastId = 0;
};

class TaggedNotificationsTest : public QObject
{
    Q_OBJECT

    QDBusServer *m_server = nullptr;
    FakeNotificationServer *m_fake = nullptr;
    TaggedNotifications *m_tagged = nullptr;

    static TaggedNotifications::Message message(const QString &title, int urgency = -1, const QUrl &url = {})
    {
        return {title, QStringLiteral("body"), urgency, url};
    }

private Q_SLOTS:
    void init()
    {
        m_server = new QDBusServer(this);
        QVERIFY(m_server->isConnected());
        m_fake = new FakeNotificationServer;
        bool registered = false;
        connect(m_server, &QDBusServer::newConnection, this, [this, &registered](const QDBusConnection &connection) {
            registered = QDBusConnection(connection).registerObject(QStringLiteral("/org/freedesktop/Notifications"), m_fake,
                                                                    QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
        });
        const QDBusConnection client = QDBusConnection::connectToPeer(m_server->address(), QStringLiteral("client-%1").arg(quintptr(this)));
        QVERIFY(client.isConnected());
        QTRY_VERIFY(registered);
        m_tagged = new TaggedNotifications(client, QString());
    }

    void cleanup()
    {
        delete m_tagged;
        QDBusConnection::disconnectFromPeer(QStringLiteral("client-%1").arg(quintptr(this)));
        delete m_fake;
        delete m_server;
    }

    void testReplacesWhileShown()
    {
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 10 min")));
        QTRY_COMPARE(m_fake->notifies.size(), 1);
        QCOMPARE(m_fake->notifies[0].replacesId, 0u);

        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 20 min")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);
        QCOMPARE(m_fake->notifies[1].replacesId, m_fake->notifies[0].id);
        QVERIFY(m_fake->closes.isEmpty());
    }

    void testShowsAgainAfterExpiry()
    {
        // a replaced notification keeps its expired state: the old one is closed and a new one shown
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 10 min")));
        QTRY_COMPARE(m_fake->notifies.size(), 1);
        const uint first = m_fake->notifies[0].id;
        Q_EMIT m_fake->NotificationClosed(first, 1);
        QTest::qWait(100);

        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 20 min")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);
        QCOMPARE(m_fake->notifies[1].replacesId, 0u);
        QCOMPARE(m_fake->closes, QList<uint>{first});
    }

    void testDismissedIsForgotten()
    {
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open")));
        QTRY_COMPARE(m_fake->notifies.size(), 1);
        Q_EMIT m_fake->NotificationClosed(m_fake->notifies[0].id, 2);
        QTest::qWait(100);

        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open again")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);
        QCOMPARE(m_fake->notifies[1].replacesId, 0u);
        QVERIFY(m_fake->closes.isEmpty());

        m_tagged->clear(QStringLiteral("door"));
        QTRY_COMPARE(m_fake->closes, QList<uint>{m_fake->notifies[1].id});
    }

    void testClear()
    {
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open")));
        m_tagged->show(QStringLiteral("window"), message(QStringLiteral("open")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);

        m_tagged->clear(QStringLiteral("door"));
        QTRY_COMPARE(m_fake->closes, QList<uint>{m_fake->notifies[0].id});

        // gone with the clear; an unknown tag is ignored
        m_tagged->clear(QStringLiteral("door"));
        m_tagged->clear(QStringLiteral("garage"));
        QTest::qWait(50);
        QCOMPARE(m_fake->closes.size(), 1);
    }

    void testClearWhilePending()
    {
        // the clear waits for the id the server is about to assign
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open")));
        m_tagged->clear(QStringLiteral("door"));
        QTRY_COMPARE(m_fake->closes.size(), 1);
        QCOMPARE(m_fake->notifies.size(), 1);
        QCOMPARE(m_fake->closes[0], m_fake->notifies[0].id);
    }

    void testShowWhilePending()
    {
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 10 min")));
        m_tagged->show(QStringLiteral("door"), message(QStringLiteral("open 20 min")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);
        QCOMPARE(m_fake->notifies[1].replacesId, m_fake->notifies[0].id);
        QCOMPARE(m_fake->notifies[1].summary, QStringLiteral("open 20 min"));
    }

    void testHintsAndAction()
    {
        const QUrl url(QStringLiteral("https://example.org/dashboard"));
        QSignalSpy open(m_tagged, &TaggedNotifications::openRequested);
        m_tagged->show(QStringLiteral("alarm"), message(QStringLiteral("alarm"), 2, url));
        m_tagged->show(QStringLiteral("info"), message(QStringLiteral("info")));
        QTRY_COMPARE(m_fake->notifies.size(), 2);

        const auto &alarm = m_fake->notifies[0];
        QCOMPARE(alarm.actions, (QStringList{QStringLiteral("default"), QStringLiteral("Open")}));
        QCOMPARE(alarm.hints.value(QStringLiteral("urgency")).toInt(), 2);
        QCOMPARE(alarm.hints.value(QStringLiteral("resident")).toBool(), true);
        QCOMPARE(alarm.hints.value(QStringLiteral("x-kde-eventId")).toString(), QStringLiteral("notification"));
        QCOMPARE(alarm.timeout, 0);

        const auto &info = m_fake->notifies[1];
        QVERIFY(info.actions.isEmpty());
        QVERIFY(!info.hints.contains(QStringLiteral("urgency")));
        QCOMPARE(info.timeout, -1);

        Q_EMIT m_fake->ActionInvoked(info.id, QStringLiteral("default"));
        Q_EMIT m_fake->ActionInvoked(alarm.id, QStringLiteral("default"));
        QTRY_COMPARE(open.size(), 1);
        QCOMPARE(open.first().at(0).toUrl(), url);
    }
};

QTEST_GUILESS_MAIN(TaggedNotificationsTest)
#include "taggednotificationstest.moc"
