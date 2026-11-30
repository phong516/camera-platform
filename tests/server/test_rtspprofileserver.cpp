#include <gst/gst.h>
#include <gst/rtsp-server/rtsp-context.h>
#include <gst/rtsp-server/rtsp-session.h>

#include <memory>
#include <vector>

#include "common/Protocol.hpp"
#include "server/ProfileHost.hpp"
#define private public
#include "server/RtspProfileServer.hpp"
#undef private
#include "tests/TestSupport.hpp"
#include "video/TestVideoSource.hpp"

int main()
{
    gst_init(nullptr, nullptr);

    ProfileInfo profile;
    profile.name = "test";
    profile.width = 640;
    profile.height = 360;
    profile.fps = 30;
    profile.bitrateKbps = 500;

    ProfileHost host(std::vector<ProfileInfo>{profile});
    CHECK(host.setVideoSource(std::make_unique<TestVideoSource>()).ok);
    const PipelineOutcome setup = host.setupPipeline();
    CHECK(setup.ok);
    if (!setup.ok)
    {
        TEST_RETURN();
    }
    CHECK(host.appSinkForProfile("test") != nullptr);

    // Attach/detach only manages the RTSP server source. With no media
    // prepared, the profile stays ready; only a real prepared/unprepared
    // lifecycle may move it to live and back.
    CHECK(host.setProfileEnabled("test", true).ok);
    CHECK(host.profiles()[0].state == proto::kStateReady);

    GMainContext *context = g_main_context_new();
    {
        RtspProfileServer server(host, 0);

        int callbackCount = 0;
        std::string callbackName;
        RtspProfileServer::ProfileEvent callbackEvent{};
        server.setProfileEventCallback([&](const std::string &name, RtspProfileServer::ProfileEvent event) {
            ++callbackCount;
            callbackName = name;
            callbackEvent = event;
            return true;
        });

        GstRTSPClient *client = gst_rtsp_client_new();
        g_signal_emit_by_name(server.m_server, "client-connected", client);

        gchar sessionId[] = "test-session";
        GstRTSPSession *session = gst_rtsp_session_new(sessionId);
        gchar hostname[] = "127.0.0.1";
        gchar path[] = "/test";
        GstRTSPUrl url{};
        url.host = hostname;
        url.port = 8554;
        url.abspath = path;
        GstRTSPContext context{};
        context.client = client;
        context.uri = &url;
        context.session = session;

        g_signal_emit_by_name(client, "play-request", &context);
        CHECK_EQ(callbackCount, 1);
        CHECK(callbackName == "test");
        CHECK(callbackEvent == RtspProfileServer::ProfileEvent::ViewerJoined);

        g_signal_emit_by_name(client, "teardown-request", &context);
        CHECK_EQ(callbackCount, 2);
        CHECK(callbackName == "test");
        CHECK(callbackEvent == RtspProfileServer::ProfileEvent::ViewerLeft);

        g_signal_emit_by_name(client, "closed");
        CHECK_EQ(callbackCount, 2);

        g_clear_object(&session);
        g_object_unref(client);

        const PipelineOutcome attached = server.attach(*context);
        CHECK(attached.ok);
        CHECK(host.profiles()[0].state == proto::kStateReady);

        const PipelineOutcome attachedAgain = server.attach(*context);
        CHECK(!attachedAgain.ok);

        CHECK(host.setProfileEnabled("test", false).ok);
        CHECK(!host.profileEnabled("test"));

        GstRTSPMountPoints *mounts = gst_rtsp_server_get_mount_points(server.m_server);
        GstRTSPMediaFactory *factory = gst_rtsp_mount_points_match(mounts, "/test", nullptr);
        CHECK(factory != nullptr);

        gchar hostname[] = "127.0.0.1";
        gchar path[] = "/test";
        GstRTSPUrl url{};
        url.host = hostname;
        url.port = 8554;
        url.abspath = path;
        if (factory)
        {
            GstRTSPMedia *media = gst_rtsp_media_factory_construct(factory, &url);
            CHECK(media != nullptr);
            if (media)
            {
                gst_rtsp_media_unlock(media);
                CHECK(host.profileEnabled("test"));
                CHECK(host.profiles()[0].state == proto::kStateReady);

                GstRTSPMedia *sharedMedia = gst_rtsp_media_factory_construct(factory, &url);
                CHECK(sharedMedia == media);

                g_signal_emit_by_name(media, "prepared");
                CHECK(host.profileEnabled("test"));
                CHECK(host.profiles()[0].state == proto::kStateLive);

                if (sharedMedia)
                {
                    gst_rtsp_media_unlock(sharedMedia);
                    g_object_unref(sharedMedia);
                }
                CHECK(host.profileEnabled("test"));
                CHECK(host.profiles()[0].state == proto::kStateLive);

                CHECK(host.setProfileEnabled("test", true).ok);
                CHECK(host.setProfileState("test", proto::kStateLive).ok);
                g_signal_emit_by_name(media, "unprepared");
                CHECK(!host.profileEnabled("test"));
                CHECK(host.profiles()[0].state == proto::kStateOff);
                g_object_unref(media);
            }
        }
        if (factory)
        {
            g_object_unref(factory);
        }
        g_object_unref(mounts);

        CHECK(host.setProfileEnabled("test", true).ok);
        server.detach();
        server.detach();
        CHECK(host.profiles()[0].state == proto::kStateReady);
    }
    g_main_context_unref(context);

    TEST_RETURN();
}
