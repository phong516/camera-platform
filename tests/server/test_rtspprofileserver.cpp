#include <gst/gst.h>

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
        std::int32_t callbackDelta = 0;
        server.setViewerDeltaCallback([&](const std::string &name, std::int32_t delta) {
            ++callbackCount;
            callbackName = name;
            callbackDelta = delta;
        });

        GstRTSPClient *client = gst_rtsp_client_new();
        g_signal_emit_by_name(server.m_server, "client-connected", client);
        CHECK_EQ(callbackCount, 1);
        CHECK(callbackName == "test");
        CHECK_EQ(callbackDelta, +1);

        g_signal_emit_by_name(client, "closed");
        CHECK_EQ(callbackCount, 2);
        CHECK(callbackName == "test");
        CHECK_EQ(callbackDelta, -1);
        g_object_unref(client);

        const PipelineOutcome attached = server.attach(*context);
        CHECK(attached.ok);
        CHECK(host.profiles()[0].state == proto::kStateReady);

        const PipelineOutcome attachedAgain = server.attach(*context);
        CHECK(!attachedAgain.ok);

        server.detach();
        server.detach();
        CHECK(host.profiles()[0].state == proto::kStateReady);
    }
    g_main_context_unref(context);

    TEST_RETURN();
}
