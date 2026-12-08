#pragma once

// Qt -> QML bridge for the client.
//
// QML cannot see plain C++ classes, so this is a thin adapter that exposes only
// what the QML files bind to. It deliberately does NOT include server/Application:
// the client talks to the server over HTTP for control and RTSP for video, so it
// never links the server and never links GStreamer.
//
// refresh() polls the control API (GET /api/profiles); play() selects the
// profile the status bar projects; the RTSP player itself triggers server-side
// enable on media-configure and disable on unprepared. streaming() is derived
// from state == live.

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

class CameraBackend : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY profilesChanged)
    Q_PROPERTY(QString resolution READ resolution NOTIFY profilesChanged)
    Q_PROPERTY(int fps READ fps NOTIFY profilesChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY cameraChanged)

    Q_PROPERTY(double bitrateKbps READ bitrateKbps NOTIFY profilesChanged)
    Q_PROPERTY(double cpuPercent READ cpuPercent NOTIFY profilesChanged)

    Q_PROPERTY(QString lastError READ lastError NOTIFY errorOccurred)

  public:
    explicit CameraBackend(QObject *parent = nullptr);
    ~CameraBackend() override;

    QString statusText() const;
    QString resolution() const;
    int fps() const;
    bool streaming() const;

    double bitrateKbps() const;
    double cpuPercent() const;

    QString lastError() const;

    QVariantList profiles() const;

    /// Applies a JSON snapshot of the control API's /api/profiles response.
    /// Returns false and records lastError() when the payload is unusable.
    /// Serves as the single entry point for both HTTP polling and tests.
    bool applySnapshot(const QByteArray &json);

    /// Polls /api/profiles on a 5 s QTimer (and on play()/stop()); emits the
    /// signals whose values actually changed. Push-only - QML never polls.
    void refresh();

    Q_INVOKABLE void play(const QString &profileName = QString());
    Q_INVOKABLE void stop();

  signals:
    void cameraChanged();
    void profilesChanged();
    void errorOccurred();

  private:
    QVariantMap selectedProfileMap() const;

    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_activeReply;
    QTimer m_timer;
    QVariantList m_profiles;
    QString m_selectedProfile;
    QString m_lastError;
};
