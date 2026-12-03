#include "RtspProfileServer.hpp"
#include "Profile.hpp"
#include "ProfileHost.hpp"
#include "video/PipelineTypes.hpp"
#include "glib-object.h"
#include "glib.h"
#include "gst/app/gstappsink.h"
#include "gst/app/gstappsrc.h"
#include "gst/gstbin.h"
#include "gst/gstbuffer.h"
#include "gst/gstclock.h"
#include "gst/gstelement.h"
#include "gst/gstobject.h"
#include "gst/gstpad.h"
#include "gst/gstsample.h"
#include "gst/rtsp-server/rtsp-server-object.h"
#include <memory>
#include <mutex>
#include <utility>

struct RtspProfileServer::Mount
{
    RtspProfileServer *owner;
    std::mutex mutex{};
    std::string name{};
    GstAppSink *appSink{nullptr};
    GstAppSrc *appSrc{nullptr};
    GstRTSPMediaFactory *factory{nullptr};
};

/// Per-connection state, owned by the GstRTSPClient via GObject qdata. It
/// remembers which mount this client joined so teardown/closed can release the
/// count exactly once even though both signals may fire for the same client.
struct RtspProfileServer::ClientState
{
    Mount *mount{nullptr};
    bool joined{false};
    std::mutex mutex;
};

namespace
{
constexpr const char *kClientStateKey = "camera-platform-client-state";
}

RtspProfileServer::RtspProfileServer(ProfileHost &host, std::uint16_t port) : m_host(host), m_port(port)
{
    m_server = gst_rtsp_server_new();
    g_object_ref_sink(m_server);

    gst_rtsp_server_set_service(m_server, std::to_string(m_port).c_str());
    GstRTSPMountPoints *mounts = gst_rtsp_server_get_mount_points(m_server);

    g_signal_connect(m_server, "client-connected", G_CALLBACK(onClientConnected), (gpointer)this);

    const gchar *launch = "( appsrc name=profile_src is-live=true format=time do-timestamp=true ! h264parse ! "
                          "rtph264pay name=pay0 pt=96 config-interval=1 )";
    for (auto &profile : m_host.profiles())
    {
        auto mount = std::make_unique<Mount>();
        mount->owner = this;
        mount->name = profile.name;

        mount->factory = gst_rtsp_media_factory_new();
        gst_rtsp_media_factory_set_launch(mount->factory, launch);
        gst_rtsp_media_factory_set_shared(mount->factory, TRUE);

        g_signal_connect(mount->factory, "media-configure", G_CALLBACK(onMediaConfigure), (gpointer)mount.get());

        mount->appSink = m_host.appSinkForProfile(profile.name);
        if (mount->appSink)
        {
            g_signal_connect(mount->appSink, "new-sample", G_CALLBACK(onNewSample), (gpointer)mount.get());
        }

        gst_rtsp_mount_points_add_factory(mounts, ("/" + profile.name).c_str(), mount->factory);
        m_mounts.push_back(std::move(mount));
    }
    g_object_unref(mounts);
}
RtspProfileServer::~RtspProfileServer()
{
    detach();
    g_object_unref(m_server);
}
void RtspProfileServer::setProfileEventCallback(ProfileEventCallback callback)
{
    std::lock_guard<std::mutex> lock(m_callbackMutex);
    m_profileEventCallback = std::move(callback);
}
void RtspProfileServer::publish(const std::string &profileName, ProfileEvent event)
{
    ProfileEventCallback callback;
    {
        std::lock_guard<std::mutex> lock(m_callbackMutex);
        callback = m_profileEventCallback;
    }
    if (callback)
    {
        callback(profileName, event);
    }
}

PipelineOutcome RtspProfileServer::attach(GMainContext &context)
{
    if (!m_server)
    {
        return PipelineOutcome::failure("No server available");
    }
    if (m_source)
    {
        return PipelineOutcome::failure("Server already attached");
    }
    GError *error{nullptr};
    m_source = gst_rtsp_server_create_source(m_server, NULL, &error);
    if (m_source == nullptr)
    {
        return PipelineOutcome::failure("Failed to attach rtsp server: " + std::string(error->message));
    }
    g_source_attach(m_source, &context);
    return PipelineOutcome::success();
}
void RtspProfileServer::detach()
{
    if (!m_source)
    {
        return;
    }
    g_source_destroy(m_source);
    g_source_unref(m_source);
    m_source = nullptr;
}
RtspProfileServer::Mount *RtspProfileServer::mountForContext(const GstRTSPContext *context) const
{
    if (!context)
    {
        return nullptr;
    }
    if (context->factory)
    {
        for (const auto &mount : m_mounts)
        {
            if (mount->factory == context->factory)
            {
                return mount.get();
            }
        }
    }
    if (!context->uri || !context->uri->abspath)
    {
        return nullptr;
    }
    const std::string path = context->uri->abspath;
    for (const auto &mount : m_mounts)
    {
        const std::string mountPath = "/" + mount->name;
        if (path == mountPath ||
            (path.size() > mountPath.size() && path.compare(0, mountPath.size(), mountPath) == 0 &&
             path[mountPath.size()] == '/'))
        {
            return mount.get();
        }
    }
    return nullptr;
}
void RtspProfileServer::onMediaConfigure(GstRTSPMediaFactory *factory, GstRTSPMedia *media, gpointer userData)
{
    (void)factory;
    Mount *mount = static_cast<Mount *>(userData);
    {
        std::lock_guard<std::mutex> lock(mount->mutex);
        GstElement *bin = gst_rtsp_media_get_element(media);
        g_clear_object(&mount->appSrc);
        mount->appSrc = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(bin), "profile_src"));
        gst_object_unref(bin);

        g_signal_connect(media, "prepared", G_CALLBACK(onMediaPrepared), userData);
        g_signal_connect(media, "unprepared", G_CALLBACK(onMediaUnprepared), userData);
    }
    mount->owner->publish(mount->name, ProfileEvent::MediaConfigured);
}
void RtspProfileServer::onMediaPrepared(GstRTSPMedia *media, gpointer userData)
{
    (void)media;
    Mount *mount = static_cast<Mount *>(userData);
    g_print("[server] Profile %s started serving\n", mount->name.c_str());
    mount->owner->publish(mount->name, ProfileEvent::MediaPrepared);
}
void RtspProfileServer::onMediaUnprepared(GstRTSPMedia *media, gpointer userData)
{
    (void)media;
    Mount *mount = static_cast<Mount *>(userData);
    {
        std::lock_guard<std::mutex> lock(mount->mutex);
        g_clear_object(&mount->appSrc);
    }
    g_print("[server] Profile %s stopped serving\n", mount->name.c_str());
    mount->owner->publish(mount->name, ProfileEvent::MediaUnprepared);
}
GstFlowReturn RtspProfileServer::onNewSample(GstAppSink *sink, gpointer userData)
{
    Mount *mount = static_cast<Mount *>(userData);
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (sample == NULL)
    {
        return GST_FLOW_ERROR;
    }
    // Take a reference so teardown can clear the mount's pointer while the
    // buffer is pushed; pushing blocks while the consumer catches up, so it
    // must happen without any lock this class takes in a teardown callback.
    GstAppSrc *appSrc = nullptr;
    {
        std::lock_guard<std::mutex> lock(mount->mutex);
        if (mount->appSrc != nullptr)
        {
            appSrc = GST_APP_SRC(gst_object_ref(mount->appSrc));
        }
    }
    if (appSrc == nullptr)
    {
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    }
    GstBuffer *buffer = gst_buffer_copy(gst_sample_get_buffer(sample));
    GST_BUFFER_PTS(buffer) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DTS(buffer) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DURATION(buffer) = GST_CLOCK_TIME_NONE;
    gst_app_src_set_caps(appSrc, gst_sample_get_caps(sample));
    gst_app_src_push_buffer(appSrc, buffer);
    gst_object_unref(appSrc);
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}
void RtspProfileServer::onClientConnected(GstRTSPServer *self, GstRTSPClient *object, gpointer user_data)
{
    (void)self;
    auto *server = static_cast<RtspProfileServer *>(user_data);
    if (!server || !object)
    {
        return;
    }
    // client-connected fires once per connection, but guard so the three client
    // signals can never be connected twice and callbacks cannot count twice.
    if (g_object_get_data(G_OBJECT(object), kClientStateKey) != nullptr)
    {
        return;
    }
    auto *state = new ClientState();
    g_object_set_data_full(G_OBJECT(object), kClientStateKey, state,
                           [](gpointer data) { delete static_cast<ClientState *>(data); });
    g_signal_connect(object, "play-request", G_CALLBACK(onPlayRequest), server);
    g_signal_connect(object, "teardown-request", G_CALLBACK(onTeardownRequest), server);
    g_signal_connect(object, "closed", G_CALLBACK(onClosed), server);
}
void RtspProfileServer::onPlayRequest(GstRTSPClient *client, GstRTSPContext *context, gpointer user_data)
{
    auto *server = static_cast<RtspProfileServer *>(user_data);
    if (!server || !client)
    {
        return;
    }
    auto *state = static_cast<ClientState *>(g_object_get_data(G_OBJECT(client), kClientStateKey));
    Mount *mount = server->mountForContext(context);
    if (!state || !mount)
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->joined)
        {
            // A second PLAY on the same connection (e.g. resume) is not a new viewer.
            return;
        }
        state->mount = mount;
        state->joined = true;
    }
    g_print("[server] client joined profile %s\n", mount->name.c_str());
    server->publish(mount->name, ProfileEvent::ViewerJoined);
}
void RtspProfileServer::onTeardownRequest(GstRTSPClient *client, GstRTSPContext *context, gpointer user_data)
{
    auto *server = static_cast<RtspProfileServer *>(user_data);
    if (!server || !client)
    {
        return;
    }
    auto *state = static_cast<ClientState *>(g_object_get_data(G_OBJECT(client), kClientStateKey));
    if (!state)
    {
        return;
    }
    Mount *mount = nullptr;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        mount = state->mount ? state->mount : server->mountForContext(context);
        if (!state->joined || !mount)
        {
            return;
        }
        // Release before publishing so a following closed signal cannot repeat it.
        state->joined = false;
        state->mount = nullptr;
    }
    g_print("[server] client left profile %s (teardown)\n", mount->name.c_str());
    server->publish(mount->name, ProfileEvent::ViewerLeft);
}
void RtspProfileServer::onClosed(GstRTSPClient *client, gpointer user_data)
{
    auto *server = static_cast<RtspProfileServer *>(user_data);
    if (!server || !client)
    {
        return;
    }
    auto *state = static_cast<ClientState *>(g_object_get_data(G_OBJECT(client), kClientStateKey));
    if (!state)
    {
        return;
    }
    Mount *mount = nullptr;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->joined || !state->mount)
        {
            // Already released by teardown-request: do not count this client twice.
            return;
        }
        mount = state->mount;
        state->joined = false;
        state->mount = nullptr;
    }
    g_print("[server] client left profile %s (closed)\n", mount->name.c_str());
    server->publish(mount->name, ProfileEvent::ViewerLeft);
}
