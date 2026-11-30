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
    return proto::kStateError;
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
    return proto::kStateError;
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
    return m_streaming;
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

    QVariantList newProfiles = doc.toVariant().toMap()["profiles"].toList();
    if (newProfiles != m_profiles)
    {
        m_profiles = newProfiles;
        emit profilesChanged();
    }
    return true;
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
