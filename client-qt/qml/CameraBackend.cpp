#include "CameraBackend.hpp"
#include "common/Protocol.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

CameraBackend::CameraBackend(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &CameraBackend::refresh);
    refresh();
    m_timer.start();
}

CameraBackend::~CameraBackend()
{
    if (m_activeReply)
    {
        m_activeReply->abort();
    }
}

QVariantMap CameraBackend::selectedProfileMap() const
{
    if (m_selectedProfile.isEmpty())
    {
        return {};
    }
    for (const auto &item : m_profiles)
    {
        const QVariantMap profile = item.toMap();
        if (profile.value(QStringLiteral("name")).toString() == m_selectedProfile)
        {
            return profile;
        }
    }
    return {};
}

QString CameraBackend::statusText() const
{
    const QVariantMap profile = selectedProfileMap();
    return profile.isEmpty() ? QString::fromLatin1(proto::kStateOff)
                             : profile.value(QStringLiteral("state")).toString();
}

QString CameraBackend::resolution() const
{
    const QVariantMap profile = selectedProfileMap();
    if (profile.isEmpty())
    {
        return QStringLiteral("0x0");
    }
    return profile.value(QStringLiteral("width")).toString() + QLatin1Char('x') +
           profile.value(QStringLiteral("height")).toString();
}

int CameraBackend::fps() const
{
    return selectedProfileMap().value(QStringLiteral("fps")).toInt();
}

bool CameraBackend::streaming() const
{
    // The server publishes live only while RTSP media is prepared.
    return selectedProfileMap().value(QStringLiteral("state")).toString() == QString::fromLatin1(proto::kStateLive);
}

double CameraBackend::bitrateKbps() const
{
    return selectedProfileMap().value(QStringLiteral("bitrateKbps")).toDouble();
}

double CameraBackend::cpuPercent() const
{
    return selectedProfileMap().value(QStringLiteral("cpuPercent")).toDouble();
}

QString CameraBackend::lastError() const
{
    return m_lastError;
}

bool CameraBackend::applySnapshot(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (doc.isNull() || !doc.isObject())
    {
        m_lastError = QStringLiteral("Failed to parse json");
        emit errorOccurred();
        return false;
    }

    const QJsonObject root = doc.object();
    if (!root.contains(QStringLiteral("profiles")))
    {
        m_lastError = QStringLiteral("Json does not have key profiles");
        emit errorOccurred();
        return false;
    }

    const QJsonValue profilesValue = root.value(QStringLiteral("profiles"));
    if (!profilesValue.isArray())
    {
        m_lastError = QStringLiteral("Json profiles is not a list");
        emit errorOccurred();
        return false;
    }

    const bool wasStreaming = streaming();
    const bool hadError = !m_lastError.isEmpty();
    m_lastError.clear();

    const QVariantList newProfiles = profilesValue.toArray().toVariantList();
    if (newProfiles != m_profiles)
    {
        m_profiles = newProfiles;
        emit profilesChanged();
    }
    if (wasStreaming != streaming())
    {
        emit cameraChanged();
    }
    if (hadError)
    {
        emit errorOccurred();
    }
    return true;
}

void CameraBackend::play(const QString &profileName)
{
    if (profileName.isEmpty())
    {
        m_lastError = QStringLiteral("No profile name provided");
        emit errorOccurred();
        return;
    }

    bool found = false;
    for (const auto &item : m_profiles)
    {
        if (item.toMap().value(QStringLiteral("name")).toString() == profileName)
        {
            found = true;
            break;
        }
    }
    if (!found)
    {
        m_lastError = QStringLiteral("No profile found");
        emit errorOccurred();
        return;
    }

    const bool wasStreaming = streaming();
    const bool selectionChanged = m_selectedProfile != profileName;
    const bool hadError = !m_lastError.isEmpty();
    m_selectedProfile = profileName;
    m_lastError.clear();
    if (hadError)
    {
        emit errorOccurred();
    }
    // statusText/resolution/fps/... project the selected profile, so QML must
    // re-read them even though the catalog itself did not change.
    if (selectionChanged)
    {
        emit profilesChanged();
    }
    if (wasStreaming != streaming())
    {
        emit cameraChanged();
    }
    // The MediaPlayer starts the RTSP session; the server enables the profile
    // on PLAY. Poll immediately and once more shortly after, so the status bar
    // leaves "off" soon instead of waiting for the next 5 s timer tick.
    refresh();
    QTimer::singleShot(1000, this, &CameraBackend::refresh);
}

void CameraBackend::stop()
{
    const bool wasStreaming = streaming();
    const bool hadSelection = !m_selectedProfile.isEmpty();
    m_selectedProfile.clear();
    if (hadSelection)
    {
        emit profilesChanged();
    }
    if (wasStreaming)
    {
        emit cameraChanged();
    }
    // Stopping the MediaPlayer sends RTSP TEARDOWN; the server closes the valve.
    refresh();
}

void CameraBackend::refresh()
{
    if (m_activeReply)
    {
        QNetworkReply *previous = m_activeReply;
        m_activeReply = nullptr;
        previous->abort();
    }

    const QUrl url(QStringLiteral("http://localhost:") + QString::number(proto::kControlPort) +
                   QString::fromLatin1(proto::kApiProfiles));
    QNetworkRequest request(url);
    request.setTransferTimeout(4000);

    QNetworkReply *reply = m_network.get(request);
    m_activeReply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply != m_activeReply)
        {
            reply->deleteLater();
            return;
        }
        m_activeReply = nullptr;

        if (reply->error() != QNetworkReply::NoError)
        {
            m_lastError = reply->errorString();
            emit errorOccurred();
        }
        else
        {
            applySnapshot(reply->readAll());
        }
        reply->deleteLater();
    });
}

QVariantList CameraBackend::profiles() const
{
    return m_profiles;
}
