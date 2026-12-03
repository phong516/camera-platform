#pragma once

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/rtsp-server/rtsp-server.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "common/Protocol.hpp"
#include "gst/rtsp-server/rtsp-server-object.h"
#include "video/PipelineTypes.hpp"

class ProfileHost;

/// RTSP transport for the encoded buffers produced by ProfileHost.
///
/// One shared GstRTSPServer owns one shared media factory per profile. Mount
/// names come from ProfileHost::profiles(); encoded buffers come from the
/// matching borrowed appsink. The host must outlive this server. Detach before
/// destroying the host or the attached GMainContext.
///
/// The server publishes RTSP events through setProfileEventCallback(): media
/// configured/prepared/unprepared and viewer joined/left. ProfileHost remains
/// the state owner; Application applies them (configured -> ready, prepared ->
/// live, unprepared -> off). Viewer events carry no state change: counts are
/// published for display and the valve stays with the media lifecycle.
///
/// Callbacks run on GStreamer's RTSP threads, never on a lock this class owns,
/// so a callback may block on the host without stalling the media pipeline.
class RtspProfileServer
{
  public:
    enum class ProfileEvent
    {
        MediaConfigured,
        MediaPrepared,
        MediaUnprepared,
        ViewerJoined,
        ViewerLeft
    };

    using ProfileEventCallback = std::function<void(const std::string &, ProfileEvent)>;

    explicit RtspProfileServer(ProfileHost &host, std::uint16_t port = proto::kRtspPort);
    ~RtspProfileServer();

    RtspProfileServer(const RtspProfileServer &) = delete;
    RtspProfileServer &operator=(const RtspProfileServer &) = delete;
    RtspProfileServer(RtspProfileServer &&) = delete;
    RtspProfileServer &operator=(RtspProfileServer &&) = delete;

    /// Replaces the callback. Safe to call while the server is running: the
    /// in-flight callback keeps the previous target, later events see the new
    /// one. The target must outlive any event it may receive.
    void setProfileEventCallback(ProfileEventCallback callback);

    /// Adds mounts and attaches to context. A second attach fails; detach is
    /// safe to call more than once.
    PipelineOutcome attach(GMainContext &context);

    /// Removes the server from its context and releases all RTSP objects.
    void detach();

  private:
    struct Mount;
    struct ClientState;

    ProfileHost &m_host;
    std::uint16_t m_port;
    std::mutex m_callbackMutex; // guards m_profileEventCallback against setProfileEventCallback()
    ProfileEventCallback m_profileEventCallback;
    GstRTSPServer *m_server{nullptr};
    std::vector<std::unique_ptr<Mount>> m_mounts;
    GSource *m_source{nullptr};

    /// Invokes the registered callback, if any, without holding a lock on
    /// mount or client state. Must be called with no lock held.
    void publish(const std::string &profileName, ProfileEvent event);

    /// Resolves the mount for a play/teardown request. Uses the request's
    /// factory when present and otherwise its URI path, so both the live server
    /// and synthetic test contexts resolve the same way.
    Mount *mountForContext(const GstRTSPContext *context) const;

    static GstRTSPMediaFactory *createFactory(Mount *mount);
    static void onMediaConfigure(GstRTSPMediaFactory *factory, GstRTSPMedia *media, gpointer userData);
    static void onMediaPrepared(GstRTSPMedia *media, gpointer userData);
    static void onMediaUnprepared(GstRTSPMedia *media, gpointer userData);
    static GstFlowReturn onNewSample(GstAppSink *sink, gpointer userData);
    static void onClientConnected(GstRTSPServer *self, GstRTSPClient *client, gpointer userData);
    static void onPlayRequest(GstRTSPClient *client, GstRTSPContext *context, gpointer userData);
    static void onTeardownRequest(GstRTSPClient *client, GstRTSPContext *context, gpointer userData);
    static void onClosed(GstRTSPClient *client, gpointer userData);
};
