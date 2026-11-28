// SPDX-FileCopyrightText: 2026 Kloud <dgudim@gmail.com>
// SPDX-License-Identifier: LGPL-2.1-or-later
#include "customsensor.h"

#include <QChronoTimer>
#include <QHash>
#include <QStringView>
#include <KProcess>
#include <KSandbox>
#include <KIOTShared/kiotshared.h>
#include <algorithm>
using KIOTShared::PlatformHelper;
using namespace std::chrono_literals;
DEFINE_PLUGIN_LOGGER(customSensors,CustomSensors)

constexpr auto MinimumInterval = 1s;
constexpr auto MaximumInterval = std::chrono::years(100);
// timeout(1) exits with this when it stopped the command
constexpr int TimedOutExitCode = 124;

static const QHash<QString, std::chrono::seconds> units = {
    {QStringLiteral("s"), 1s},
    {QStringLiteral("sec"), 1s},
    {QStringLiteral("second"), 1s},
    {QStringLiteral("seconds"), 1s},
    {QStringLiteral("m"), 1min},
    {QStringLiteral("min"), 1min},
    {QStringLiteral("minute"), 1min},
    {QStringLiteral("minutes"), 1min},
    {QStringLiteral("h"), 1h},
    {QStringLiteral("hr"), 1h},
    {QStringLiteral("hour"), 1h},
    {QStringLiteral("hours"), 1h},
    {QStringLiteral("d"), std::chrono::days(1)},
    {QStringLiteral("day"), std::chrono::days(1)},
    {QStringLiteral("days"), std::chrono::days(1)},
};

// Qt's timers add the interval to the current time in nanoseconds, so a span close to what
// nanoseconds hold (about 292 years) overflows there; it counts as unparsable, as do inf and nan
static std::optional<std::chrono::nanoseconds> toNanoseconds(std::chrono::duration<double, std::nano> span)
{
    if (!(std::chrono::abs(span) <= MaximumInterval)) {
        return std::nullopt;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(span);
}

std::optional<std::chrono::nanoseconds> parseTimeSpan(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }

    bool parsedAsBareNumber = false;
    const double bareSeconds = trimmed.toDouble(&parsedAsBareNumber);
    if (parsedAsBareNumber) {
        return toNanoseconds(std::chrono::duration<double>(bareSeconds));
    }

    std::chrono::duration<double, std::nano> total{};
    for (const QString &token : trimmed.simplified().split(u' ', Qt::SkipEmptyParts)) {
        const auto unitStart = std::find_if(token.cbegin(), token.cend(), [](QChar c) {
            return !c.isDigit() && c != u'.';
        });
        const auto splitAt = unitStart - token.cbegin();
        if (splitAt == 0 || splitAt == token.size()) {
            return std::nullopt;
        }

        bool numberParsedSuccessfully = false;
        const double value = QStringView(token).first(splitAt).toDouble(&numberParsedSuccessfully);
        const auto unit = units.constFind(token.sliced(splitAt));
        if (!numberParsedSuccessfully || unit == units.constEnd()) {
            return std::nullopt;
        }
        total += value * unit.value();
    }

    return toNanoseconds(total);
}

CustomSensor::CustomSensor(const QString &id, const QString &name, const QString &command, std::chrono::nanoseconds interval, QObject *parent)
    : QObject(parent)
    , m_command(command)
{
    m_sensor = new Sensor(this);
    m_sensor->setId(id);
    m_sensor->setName(name);

    m_timer = new QChronoTimer(std::max<std::chrono::nanoseconds>(interval, MinimumInterval), this);
    connect(m_timer, &QChronoTimer::timeout, this, &CustomSensor::poll);
    m_timer->start();

    poll();
}

Sensor *CustomSensor::sensor() const
{
    return m_sensor;
}

void CustomSensor::poll()
{
    if (m_process) {
        return;
    }

    // timeout(1) stops the command's whole process group, also on the host from inside the Flatpak
    const auto commandTimeout = std::chrono::ceil<std::chrono::seconds>(std::max<std::chrono::nanoseconds>(m_timer->interval(), 5min));
    m_process = new KProcess(this);
    m_process->setOutputChannelMode(KProcess::OnlyStdoutChannel);
    m_process->setProgram(QStringLiteral("timeout"),
                          {QStringLiteral("--kill-after=10s"),
                           QString::number(commandTimeout.count()) + u's',
                           QStringLiteral("/bin/sh"),
                           QStringLiteral("-c"),
                           m_command});

    if (KSandbox::isFlatpak()) {
        KSandbox::ProcessContext ctx = KSandbox::makeHostContext(*m_process);
        m_process->setProgram(ctx.program);
        m_process->setArguments(ctx.arguments);
    }

    connect(m_process, &QProcess::finished, this, [this, commandTimeout](int exitCode, QProcess::ExitStatus exitStatus) {
        if (exitStatus == QProcess::NormalExit && exitCode == TimedOutExitCode) {
            qCWarning(customSensors) << "Command ran longer than" << commandTimeout << "and was stopped";
        } else if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            qCWarning(customSensors) << "Command failed with exit code" << exitCode;
        } else {
            const QString output = QString::fromUtf8(m_process->readAllStandardOutput()).trimmed();
            m_sensor->setState(output);
        }
        m_process->deleteLater();
        m_process = nullptr;
    });
    // finished() never comes for a command that can't be started
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        qCWarning(customSensors) << "Command failed to start:" << m_process->errorString();
        m_process->deleteLater();
        m_process = nullptr;
    });

    m_process->start();
}