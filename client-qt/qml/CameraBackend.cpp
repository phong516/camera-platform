#include "CameraBackend.hpp"
#include "Protocol.hpp"
#include <QNetworkReply>
#include <qcontainerfwd.h>
#include <qjsondocument.h>
#include <qlogging.h>
#include <qnetworkrequest.h>
#include <qurl.h>

CameraBackend::CameraBackend(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &CameraBackend::refresh);
    refresh();
    m_timer.start();
}

CameraBackend::~CameraBackend()
{
}
QString CameraBackend::statusText() const
{
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            return profile["state"].toString();
        }
    }
    return proto::kStateOff;
}
QString CameraBackend::resolution() const
{
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            return profile["width"].toString() + QString::fromLatin1("x") + profile["height"].toString();
        }
    }
    return QStringLiteral("0x0");
}
int CameraBackend::fps() const
{
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            return profile["fps"].toInt();
        }
    }
    return 0;
}
bool CameraBackend::streaming() const
{
    if (m_selectedProfile.isEmpty())
    {
        return false;
    }
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            // The server publishes live only while RTSP media is prepared.
            return profile["state"].toString() == QString::fromLatin1(proto::kStateLive);
        }
    }
    return false;
}

double CameraBackend::bitrateKbps() const
{
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            return profile["bitrateKbps"].toDouble();
        }
    }
    return 0.0;
}
double CameraBackend::cpuPercent() const
{
    for (const auto &item : m_profiles)
    {
        const QVariantMap &profile = item.toMap();
        if (profile["name"].toString() == m_selectedProfile)
        {
            return profile["cpuPercent"].toDouble();
        }
    }
    return 0.0;
}
QString CameraBackend::lastError() const
{
    return m_lastError;
}

bool CameraBackend::applySnapshot(const QByteArray &json)
{
    QJsonDocument doc = QJsonDocument::fromJson(json);
    if (doc.isNull() || !doc.isObject())
    {
        m_lastError = "Failed to parse json";
        emit errorOccurred();
        return false;
    }
    if (!doc.toVariant().toMap().contains("profiles"))
    {
        m_lastError = "Json does not have key profiles";
        emit errorOccurred();
        return false;
    }

    const bool wasStreaming = streaming();

    if (doc.toVariant().toMap()["profiles"].typeId() != QMetaType::QVariantList)
    {
        m_lastError = "Json profiles is not a list";
        emit errorOccurred();
        return false;
    }

    QVariantList newProfiles = doc.toVariant().toMap()["profiles"].toList();
    if (newProfiles != m_profiles)
    {
        m_profiles = newProfiles;
        emit profilesChanged();
    }
    if (wasStreaming != streaming())
    {
        emit cameraChanged();
    }
    return true;
}
void CameraBackend::play(const QString &profileName)
{
    if (profileName.isEmpty())
    {
        m_lastError = "No profile name provided";
        emit errorOccurred();
        return;
    }

    bool found = false;
    for (const auto &item : m_profiles)
    {
        if (item.toMap()["name"].toString() == profileName)
        {
            found = true;
            break;
        }
    }
    if (!found)
    {
        m_lastError = "No profile found";
        emit errorOccurred();
        return;
    }

    const bool wasStreaming = streaming();
    const bool selectionChanged = m_selectedProfile != profileName;
    m_selectedProfile = profileName;
    m_lastError.clear();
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

    const QUrl url(QStringLiteral("http://localhost:") + QString::number(proto::kControlPort) +
                   QString::fromLatin1(proto::kApiProfiles));
    QNetworkReply *reply = m_network.get(QNetworkRequest(url));

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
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
