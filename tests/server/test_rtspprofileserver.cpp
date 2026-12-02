#include <gst/gst.h>
#include <gst/rtsp-server/rtsp-context.h>
#include <gst/rtsp-server/rtsp-session.h>

#include <memory>
#include <string>
#include <vector>

#include "common/Protocol.hpp"
#include "server/ProfileHost.hpp"
#define private public
#include "server/RtspProfileServer.hpp"
#undef private
#include "tests/TestSupport.hpp"
#include "video/TestVideoSource.hpp"

namespace
{

struct ViewerEvent
{
    std::string name;
    RtspProfileServer::ProfileEvent event;
};

bool isEvent(const ViewerEvent &event, const char *name, RtspProfileServer::ProfileEvent expected)
{
    return event.name == name && event.event == expected;
}

GstRTSPClient *newConnectedClient(RtspProfileServer &server)
{
    GstRTSPClient *client = gst_rtsp_client_new();
    g_signal_emit_by_name(server.m_server, "client-connected", client);
    return client;
}

} // namespace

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

    // Attach/detach only manages the RTSP server source. Start from ready to
    // prove attach does not by itself change the profile state; the viewer
    // sections below start from off so PLAY/TEARDOWN valve control is visible.
    CHECK(host.setProfileEnabled("test", true).ok);
    CHECK(host.profiles()[0].state == proto::kStateReady);

    GMainContext *mainContext = g_main_context_new();
    {
        RtspProfileServer server(host, 0);

        // The server only publishes events; the event -> state mapping belongs to
        // Application and is covered by test_application. What this test pins is
        // which event the server emits, and how many times, for each RTSP signal.
        std::vector<ViewerEvent> events;
        server.setProfileEventCallback([&events](const std::string &name, RtspProfileServer::ProfileEvent event) {
            events.push_back({name, event});
        });

        // The viewer sections start from a disabled profile through the host
        // directly, so nothing but the events can move the profile state.
        CHECK(host.setProfileEnabled("test", false).ok);
        CHECK(!host.profileEnabled("test"));
        CHECK(host.profiles()[0].state == proto::kStateOff);

        gchar sessionId[] = "test-session";
        GstRTSPSession *session = gst_rtsp_session_new(sessionId);
        gchar hostname[] = "127.0.0.1";
        gchar path[] = "/test";
        GstRTSPUrl url{};
        url.host = hostname;
        url.port = 8554;
        url.abspath = path;

        // --- A: one viewer, duplicate emissions --------------------------------
        GstRTSPClient *viewerA = newConnectedClient(server);
        g_signal_emit_by_name(server.m_server, "client-connected", viewerA); // must not re-connect signals
        GstRTSPContext contextA{};
        contextA.client = viewerA;
        contextA.uri = &url;
        contextA.session = session;

        g_signal_emit_by_name(viewerA, "play-request", &contextA);
        g_signal_emit_by_name(viewerA, "play-request", &contextA); // resume, not a second viewer
        CHECK_EQ(events.size(), 1u);
        CHECK(isEvent(events[0], "test", RtspProfileServer::ProfileEvent::ViewerJoined));

        g_signal_emit_by_name(viewerA, "teardown-request", &contextA);
        g_signal_emit_by_name(viewerA, "teardown-request", &contextA);
        CHECK_EQ(events.size(), 2u);
        CHECK(isEvent(events[1], "test", RtspProfileServer::ProfileEvent::ViewerLeft));

        g_signal_emit_by_name(viewerA, "closed"); // already released by teardown
        CHECK_EQ(events.size(), 2u);
        g_object_unref(viewerA);

        // --- B: abrupt close without teardown ----------------------------------
        GstRTSPClient *viewerB = newConnectedClient(server);
        GstRTSPContext contextB{};
        contextB.client = viewerB;
        contextB.uri = &url;
        contextB.session = session;

        g_signal_emit_by_name(viewerB, "play-request", &contextB);
        CHECK_EQ(events.size(), 3u);
        CHECK(isEvent(events[2], "test", RtspProfileServer::ProfileEvent::ViewerJoined));

        g_signal_emit_by_name(viewerB, "closed");
        CHECK_EQ(events.size(), 4u);
        CHECK(isEvent(events[3], "test", RtspProfileServer::ProfileEvent::ViewerLeft));

        g_signal_emit_by_name(viewerB, "closed"); // duplicate close must not decrement again
        CHECK_EQ(events.size(), 4u);
        g_object_unref(viewerB);

        // --- C: two concurrent viewers, each counted independently -------------
        GstRTSPClient *viewerC = newConnectedClient(server);
        GstRTSPClient *viewerD = newConnectedClient(server);
        GstRTSPContext contextC{};
        contextC.client = viewerC;
        contextC.uri = &url;
        contextC.session = session;
        GstRTSPContext contextD{};
        contextD.client = viewerD;
        contextD.uri = &url;
        contextD.session = session;

        g_signal_emit_by_name(viewerC, "play-request", &contextC);
        g_signal_emit_by_name(viewerD, "play-request", &contextD);
        CHECK_EQ(events.size(), 6u);
        CHECK(isEvent(events[4], "test", RtspProfileServer::ProfileEvent::ViewerJoined));
        CHECK(isEvent(events[5], "test", RtspProfileServer::ProfileEvent::ViewerJoined));

        g_signal_emit_by_name(viewerC, "teardown-request", &contextC);
        CHECK_EQ(events.size(), 7u);
        CHECK(isEvent(events[6], "test", RtspProfileServer::ProfileEvent::ViewerLeft));

        g_signal_emit_by_name(viewerD, "closed");
        CHECK_EQ(events.size(), 8u);
        CHECK(isEvent(events[7], "test", RtspProfileServer::ProfileEvent::ViewerLeft));
        g_object_unref(viewerC);
        g_object_unref(viewerD);

        // --- D: unknown mount is not a viewer ----------------------------------
        GstRTSPClient *viewerE = newConnectedClient(server);
        gchar unknownPath[] = "/missing";
        GstRTSPUrl unknownUrl{};
        unknownUrl.host = hostname;
        unknownUrl.port = 8554;
        unknownUrl.abspath = unknownPath;
        GstRTSPContext contextE{};
        contextE.client = viewerE;
        contextE.uri = &unknownUrl;
        contextE.session = session;

        g_signal_emit_by_name(viewerE, "play-request", &contextE);
        CHECK_EQ(events.size(), 8u); // an unknown mount is not a viewer
        g_signal_emit_by_name(viewerE, "closed");
        CHECK_EQ(events.size(), 8u);
        g_object_unref(viewerE);

        // --- E: factory lookup path (no URI in the context) --------------------
        GstRTSPMountPoints *mountPoints = gst_rtsp_server_get_mount_points(server.m_server);
        GstRTSPMediaFactory *testFactory = gst_rtsp_mount_points_match(mountPoints, "/test", nullptr);
        CHECK(testFactory != nullptr);
        if (testFactory)
        {
            GstRTSPClient *viewerF = newConnectedClient(server);
            GstRTSPContext contextF{};
            contextF.client = viewerF;
            contextF.factory = testFactory;
            contextF.session = session;

            g_signal_emit_by_name(viewerF, "play-request", &contextF);
            CHECK_EQ(events.size(), 9u);
            CHECK(isEvent(events[8], "test", RtspProfileServer::ProfileEvent::ViewerJoined));

            g_signal_emit_by_name(viewerF, "closed");
            CHECK_EQ(events.size(), 10u);
            CHECK(isEvent(events[9], "test", RtspProfileServer::ProfileEvent::ViewerLeft));
            g_object_unref(viewerF);
            g_object_unref(testFactory);
        }
        g_object_unref(mountPoints);

        // --- F: a callback can be replaced while the server is running ----------
        int replacedCalls = 0;
        server.setProfileEventCallback([&](const std::string &, RtspProfileServer::ProfileEvent) {
            ++replacedCalls;
        });

        GstRTSPClient *viewerG = newConnectedClient(server);
        GstRTSPContext contextG{};
        contextG.client = viewerG;
        contextG.uri = &url;
        contextG.session = session;

        g_signal_emit_by_name(viewerG, "play-request", &contextG);
        CHECK_EQ(replacedCalls, 1);
        CHECK_EQ(events.size(), 10u); // the replaced callback no longer sees events
        g_signal_emit_by_name(viewerG, "teardown-request", &contextG);
        CHECK_EQ(replacedCalls, 2);
        g_signal_emit_by_name(viewerG, "closed"); // already released by teardown
        CHECK_EQ(replacedCalls, 2);
        g_object_unref(viewerG);

        // Restore the recording callback before exercising the media lifecycle.
        server.setProfileEventCallback([&events](const std::string &name, RtspProfileServer::ProfileEvent event) {
            events.push_back({name, event});
        });

        // --- G: each client signal is connected exactly once -------------------
        GstRTSPClient *viewerH = newConnectedClient(server);
        g_signal_emit_by_name(server.m_server, "client-connected", viewerH);
        const GType clientType = G_OBJECT_TYPE(viewerH);
        const guint playSignal = g_signal_lookup("play-request", clientType);
        const guint teardownSignal = g_signal_lookup("teardown-request", clientType);
        const guint closedSignal = g_signal_lookup("closed", clientType);
        CHECK(playSignal != 0);
        CHECK(teardownSignal != 0);
        CHECK(closedSignal != 0);
        const auto match = static_cast<GSignalMatchType>(G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA);
        CHECK_EQ(g_signal_handlers_disconnect_matched(viewerH, match, playSignal, 0, nullptr, nullptr, &server), 1u);
        CHECK_EQ(g_signal_handlers_disconnect_matched(viewerH, match, teardownSignal, 0, nullptr, nullptr, &server),
                 1u);
        CHECK_EQ(g_signal_handlers_disconnect_matched(viewerH, match, closedSignal, 0, nullptr, nullptr, &server), 1u);
        g_object_unref(viewerH);

        g_clear_object(&session);

        const PipelineOutcome attached = server.attach(*mainContext);
        CHECK(attached.ok);
        CHECK(host.profiles()[0].state == proto::kStateOff); // attach is not a viewer

        const PipelineOutcome attachedAgain = server.attach(*mainContext);
        CHECK(!attachedAgain.ok);

        CHECK(host.setProfileEnabled("test", false).ok);
        CHECK(!host.profileEnabled("test"));

        GstRTSPMountPoints *mediaMountPoints = gst_rtsp_server_get_mount_points(server.m_server);
        GstRTSPMediaFactory *mediaFactory = gst_rtsp_mount_points_match(mediaMountPoints, "/test", nullptr);
        CHECK(mediaFactory != nullptr);
        if (mediaFactory)
        {
            GstRTSPMedia *media = gst_rtsp_media_factory_construct(mediaFactory, &url);
            CHECK(media != nullptr);
            if (media)
            {
                gst_rtsp_media_unlock(media);
                CHECK_EQ(events.size(), 11u);
                CHECK(isEvent(events[10], "test", RtspProfileServer::ProfileEvent::MediaConfigured));

                GstRTSPMedia *sharedMedia = gst_rtsp_media_factory_construct(mediaFactory, &url);
                CHECK(sharedMedia == media);
                CHECK_EQ(events.size(), 11u); // a second viewer reuses the shared media

                g_signal_emit_by_name(media, "prepared");
                CHECK_EQ(events.size(), 12u);
                CHECK(isEvent(events[11], "test", RtspProfileServer::ProfileEvent::MediaPrepared));

                if (sharedMedia)
                {
                    gst_rtsp_media_unlock(sharedMedia);
                    g_object_unref(sharedMedia);
                }
                CHECK_EQ(events.size(), 12u); // one viewer leaving does not unprepare

                g_signal_emit_by_name(media, "unprepared");
                CHECK_EQ(events.size(), 13u);
                CHECK(isEvent(events[12], "test", RtspProfileServer::ProfileEvent::MediaUnprepared));
                g_object_unref(media);
            }
            g_object_unref(mediaFactory);
        }
        g_object_unref(mediaMountPoints);

        // Media lifecycle events never invent viewers; only PLAY does.
        CHECK_EQ(host.profiles()[0].viewers, 0u);

        CHECK(host.setProfileEnabled("test", true).ok);
        server.detach();
        server.detach();
        CHECK(host.profiles()[0].state == proto::kStateReady);
    }
    g_main_context_unref(mainContext);

    TEST_RETURN();
}
