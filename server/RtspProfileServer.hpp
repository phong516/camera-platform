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
#include "video/VideoPipeline.hpp"

class ProfileHost;

/// RTSP transport for the encoded buffers produced by ProfileHost.
///
/// One shared GstRTSPServer owns one shared media factory per profile. Mount
/// names come from ProfileHost::profiles(); encoded buffers come from the
/// matching borrowed appsink. The host must outlive this server. Detach before
/// destroying the host or the attached GMainContext.
///
/// The server also translates RTSP media lifecycle into profile state:
/// `prepared` -> live, `unprepared` -> ready. ProfileHost remains the state
/// owner; this class only publishes those transitions through its interface.
class RtspProfileServer
{
  public:
    using ViewerDeltaCallback = std::function<void(const std::string &, std::int32_t)>;

    explicit RtspProfileServer(ProfileHost &host, std::uint16_t port = proto::kRtspPort);
    ~RtspProfileServer();

    RtspProfileServer(const RtspProfileServer &) = delete;
    RtspProfileServer &operator=(const RtspProfileServer &) = delete;
    RtspProfileServer(RtspProfileServer &&) = delete;
    RtspProfileServer &operator=(RtspProfileServer &&) = delete;

    /// Register before attach. The callback receives a mount name and a signed
    /// viewer-count change (+1/-1); its target must outlive RTSP callbacks.
    void setViewerDeltaCallback(ViewerDeltaCallback callback);

    /// Adds mounts and attaches to context. A second attach fails; detach is
    /// safe to call more than once.
    PipelineOutcome attach(GMainContext &context);

    /// Removes the server from its context and releases all RTSP objects.
    void detach();

  private:
    struct Mount;

    ProfileHost &m_host;
    std::uint16_t m_port;
    ViewerDeltaCallback m_viewerDeltaCallback;
    GstRTSPServer *m_server{nullptr};
    std::vector<std::unique_ptr<Mount>> m_mounts;
    GSource *m_source{nullptr};

    /// Publishes an RTSP-media lifecycle state to the mount's profile via
    /// ProfileHost::setProfileState(). `prepared` callbacks pass
    /// proto::kStateLive; `unprepared` callbacks pass proto::kStateReady (or
    /// proto::kStateOff when the profile was disabled while live). Returns
    /// false when the profile is unknown or the host rejects the state.
    bool updateProfileState(const std::string &profileName, const std::string &state);

    static GstRTSPMediaFactory *createFactory(Mount *mount);
    static void onMediaConfigure(GstRTSPMediaFactory *factory, GstRTSPMedia *media, gpointer userData);
    static void onMediaPrepared(GstRTSPMedia *media, gpointer userData);
    static void onMediaUnprepared(GstRTSPMedia *media, gpointer userData);
    static GstFlowReturn onNewSample(GstAppSink *sink, gpointer userData);
    static void onClientConnected(GstRTSPServer *self, GstRTSPClient *object, gpointer user_data);
    static void onClosed(GstRTSPClient *self, gpointer user_data);
};
