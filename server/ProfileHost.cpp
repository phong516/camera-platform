#include "ProfileHost.hpp"
#include "Protocol.hpp"
#include "video/PipelineTypes.hpp"
#include "glib.h"
#include "gst/app/gstappsink.h"
#include "gst/gstbus.h"
#include "gst/gstelement.h"
#include "gst/gstmessage.h"
#include "gst/gstobject.h"
#include <algorithm>

ProfileHost::ProfileHost(std::vector<ProfileInfo> profiles)
{
    setProfiles(std::move(profiles));
}

ProfileHost::~ProfileHost()
{
    detachBusWatch();
    cleanup();
}

PipelineOutcome ProfileHost::setVideoSource(std::unique_ptr<VideoSource> source)
{
    m_videoSource.reset(source.release());
    return PipelineOutcome::success();
}

PipelineOutcome ProfileHost::setProfiles(std::vector<ProfileInfo> profiles)
{
    if (m_pipeline)
        return PipelineOutcome::failure("Pipeline already set up");
    m_profileBins.clear();
    for (const auto &profile : profiles)
        m_profileBins.push_back(std::make_unique<ProfileBin>(profile));
    return PipelineOutcome::success();
}

PipelineOutcome ProfileHost::setupPipeline()
{
    if (!m_videoSource)
    {
        return PipelineOutcome::failure("Video source not set");
    }
    if (m_pipeline)
    {
        return PipelineOutcome::failure("Pipeline already set up");
    }

    m_pipeline = gst_pipeline_new("pipeline");
    m_source = m_videoSource->createElement();
    m_videoConvert = gst_element_factory_make("videoconvert", "video-convert");
    m_sourceCaps = gst_element_factory_make("capsfilter", "source-caps");
    m_tee = gst_element_factory_make("tee", "tee");

    if (!m_pipeline || !m_source || !m_videoConvert || !m_sourceCaps || !m_tee)
    {
        cleanup();
        return PipelineOutcome::failure("Failed to create GStreamer elements");
    }

    // Capture at the largest catalog resolution so every branch downscales
    // instead of upscaling its smaller profile.
    gint maxWidth = 0;
    gint maxHeight = 0;
    gint maxFps = 0;
    for (const auto &profileBin : m_profileBins)
    {
        const ProfileInfo &profile = profileBin->profile();
        maxWidth = std::max(maxWidth, static_cast<gint>(profile.width));
        maxHeight = std::max(maxHeight, static_cast<gint>(profile.height));
        maxFps = std::max(maxFps, static_cast<gint>(profile.fps));
    }
    VideoCaps sourceCaps{};
    if (maxWidth > 0 && maxHeight > 0 && maxFps > 0)
    {
        sourceCaps.width = maxWidth;
        sourceCaps.height = maxHeight;
        sourceCaps.fps_num = maxFps;
    }
    GstCaps *caps = sourceCaps.toGstCaps();
    g_object_set(m_sourceCaps, "caps", caps, NULL);
    gst_caps_unref(caps);

    gst_bin_add_many(GST_BIN(m_pipeline), m_source, m_videoConvert, m_sourceCaps, m_tee, NULL);
    if (!gst_element_link_many(m_source, m_videoConvert, m_sourceCaps, m_tee, NULL))
    {
        // The bin owns the elements once added. Clear the borrowed pointers so
        // cleanup() releases only the pipeline and does not unref them twice.
        m_source = nullptr;
        m_videoConvert = nullptr;
        m_sourceCaps = nullptr;
        m_tee = nullptr;
        cleanup();
        return PipelineOutcome::failure("Failed to link GStreamer elements");
    }

    m_isLinked = true;

    for (auto &profileBin : m_profileBins)
    {
        GstElement *bin = profileBin->createElement();
        if (!bin)
        {
            cleanup();
            return PipelineOutcome::failure("Failed to create profile bin element");
        }
        gst_bin_add(GST_BIN(m_pipeline), bin);
        GstPad *teePad = gst_element_request_pad_simple(m_tee, "src_%u");
        GstPad *binPad = gst_element_get_static_pad(bin, "sink");

        if (!teePad || !binPad || gst_pad_link(teePad, binPad) != GST_PAD_LINK_OK)
        {
            if (binPad)
            {
                gst_object_unref(binPad);
            }
            if (teePad)
            {
                gst_object_unref(teePad);
            }
            cleanup();
            return PipelineOutcome::failure("Failed to link tee pad to profile bin sink pad");
        }
        gst_object_unref(binPad);
        gst_object_unref(teePad);
    }

    return PipelineOutcome::success();
}

PipelineOutcome ProfileHost::init()
{
    if (!m_isLinked)
    {
        return PipelineOutcome::failure("Pipeline not setup");
    }
    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
    {
        return PipelineOutcome::failure("Failed to set pipeline to PLAYING");
    }
    // NOTES.md: never drop a valve before PLAYING commits - a closed valve
    // during preroll starves the branch sink and freezes the pipeline. Start
    // with every valve open, wait for the commit, and only then go idle.
    const GstStateChangeReturn reached =
        gst_element_get_state(m_pipeline, nullptr, nullptr, GST_SECOND);
    if (reached != GST_STATE_CHANGE_SUCCESS)
    {
        return PipelineOutcome::failure("Pipeline did not reach PLAYING");
    }
    // Idle startup: no viewer means no encoding. Mid-run drops are safe once the
    // pipeline is PLAYING; Application opens a profile again on media-configure.
    for (const auto &profileBin : m_profileBins)
    {
        if (!setProfileEnabled(profileBin->profile().name, false).ok)
        {
            return PipelineOutcome::failure("Failed to disable profile " + profileBin->profile().name);
        }
    }
    return PipelineOutcome::success();
}

PipelineOutcome ProfileHost::stop()
{
    if (!m_isLinked)
    {
        return PipelineOutcome::failure("Pipeline not setup");
    }
    if (gst_element_set_state(m_pipeline, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE)
    {
        return PipelineOutcome::failure("Failed to set pipeline to PAUSED");
    }
    return PipelineOutcome::success();
}

PipelineOutcome ProfileHost::setProfileEnabled(const std::string &name, bool enabled)
{
    auto it =
        std::find_if(m_profileBins.begin(), m_profileBins.end(),
                     [&](const std::unique_ptr<ProfileBin> &profileBin) { return profileBin->profile().name == name; });
    if (it == m_profileBins.end())
    {
        return PipelineOutcome::failure("Profile not found");
    }
    it->get()->setDrop(!enabled);
    if (enabled)
    {
        it->get()->setState(proto::kStateReady);
    }
    else
    {
        it->get()->setState(proto::kStateOff);
    }
    return PipelineOutcome::success();
}

bool ProfileHost::profileEnabled(const std::string &name) const
{
    auto it =
        std::find_if(m_profileBins.begin(), m_profileBins.end(),
                     [&](const std::unique_ptr<ProfileBin> &profileBin) { return profileBin->profile().name == name; });
    if (it != m_profileBins.end())
    {
        return !it->get()->isDropped();
    }
    return false;
}
PipelineOutcome ProfileHost::setProfileState(const std::string &name, const std::string &state,
                                             const std::string &lastError)
{
    if (state != proto::kStateError && state != proto::kStateReady && state != proto::kStateOff &&
        state != proto::kStateLive)
    {
        return PipelineOutcome::failure("Set invalid state");
    }
    auto it =
        std::find_if(m_profileBins.begin(), m_profileBins.end(),
                     [&](const std::unique_ptr<ProfileBin> &profileBin) { return profileBin->profile().name == name; });
    if (it == m_profileBins.end())
    {
        return PipelineOutcome::failure("Profile not found");
    }
    it->get()->setState(state, lastError);
    return PipelineOutcome::success();
}
PipelineOutcome ProfileHost::setProfileViewers(const std::string &name, std::int32_t viewerDelta)
{
    auto it =
        std::find_if(m_profileBins.begin(), m_profileBins.end(),
                     [&](const std::unique_ptr<ProfileBin> &profileBin) { return profileBin->profile().name == name; });
    if (it == m_profileBins.end())
    {
        return PipelineOutcome::failure("Profile not found");
    }
    if (!it->get()->adjustViewers(viewerDelta))
    {
        return PipelineOutcome::failure("Reach limit of viewers");
    }
    return PipelineOutcome::success();
}
PipelineOutcome ProfileHost::attachBusWatch(GMainContext *context, PipelineEventCallback callback)
{
    if (!context || !callback)
    {
        return PipelineOutcome::failure("Invalid context or callback");
    }
    if (!m_isLinked)
    {
        return PipelineOutcome::failure("Pipeline is not setup");
    }
    detachBusWatch();
    GstBus *bus = gst_element_get_bus(m_pipeline);
    if (!bus)
    {
        return PipelineOutcome::failure("Failed to get bus from pipeline");
    }
    m_busSource = gst_bus_create_watch(bus);
    if (!m_busSource)
    {
        gst_object_unref(bus);
        return PipelineOutcome::failure("Failed to create bus watch");
    }
    m_appCallback = callback;
    // A bus watch GSource dispatches through GstBusFunc (bus, message, data),
    // not through a plain GSourceFunc; the cast is what gst_bus_add_watch()
    // does internally. The message is popped and owned by the source.
    g_source_set_callback(m_busSource, reinterpret_cast<GSourceFunc>(&ProfileHost::onBusMessageStatic), this,
                          NULL);
    g_source_attach(m_busSource, context);
    gst_object_unref(bus);
    return PipelineOutcome::success();
}

void ProfileHost::detachBusWatch()
{
    if (m_busSource)
    {
        g_source_destroy(m_busSource);
        g_source_unref(m_busSource);
        m_busSource = nullptr;
    }
}
void ProfileHost::setProfileErrorCallback(ProfileErrorCallback callback)
{
    m_profileErrorCallback = std::move(callback);
}

std::vector<ProfileInfo> ProfileHost::profiles() const
{
    std::vector<ProfileInfo> profileInfos{};
    for (const auto &profileInfo : m_profileBins)
    {
        profileInfos.push_back(profileInfo->profile());
    }
    return profileInfos;
}
GstAppSink *ProfileHost::appSinkForProfile(const std::string &name) const
{
    GstAppSink *appSink{nullptr};
    auto it =
        std::find_if(m_profileBins.begin(), m_profileBins.end(),
                     [&](const std::unique_ptr<ProfileBin> &profileBin) { return profileBin->profile().name == name; });
    if (it != m_profileBins.end())
    {
        appSink = GST_APP_SINK(it->get()->appSink());
    }
    return appSink;
}

void ProfileHost::cleanup()
{
    if (m_isLinked)
    {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        gst_clear_object(&m_pipeline);
        m_source = nullptr;
        m_videoConvert = nullptr;
        m_sourceCaps = nullptr;
        m_tee = nullptr;
    }
    else
    {
        gst_clear_object(&m_pipeline);
        gst_clear_object(&m_source);
        gst_clear_object(&m_videoConvert);
        gst_clear_object(&m_sourceCaps);
        gst_clear_object(&m_tee);
    }
    m_isLinked = false;
}
gboolean ProfileHost::onBusMessageStatic(GstBus *bus, GstMessage *message, gpointer userData)
{
    (void)bus;
    auto self = static_cast<ProfileHost *>(userData);
    if (!self->m_busSource)
    {
        return G_SOURCE_CONTINUE;
    }
    // The watch source popped this message and owns it: do not pop again and do
    // not unref it here.
    if (message)
    {
        self->handleBusMessage(message);
    }
    return G_SOURCE_CONTINUE;
}
void ProfileHost::handleBusMessage(GstMessage *msg)
{
    if (!msg)
    {
        return;
    }
    switch (GST_MESSAGE_TYPE(msg))
    {
    case GST_MESSAGE_ERROR: {
        const std::string message = parseMessage(msg, &gst_message_parse_error);
        if (m_profileErrorCallback)
        {
            const std::string profile = profileNameForElement(GST_MESSAGE_SRC(msg));
            if (!profile.empty())
            {
                // One broken encoder must not stop the other profiles: report
                // it to the profile owner instead of the fatal callback.
                m_profileErrorCallback(profile, message);
                break;
            }
        }
        if (m_appCallback)
        {
            m_appCallback(PipelineEvent::Error, message);
        }
        break;
    }
    case GST_MESSAGE_WARNING: {
        if (m_appCallback)
        {
            m_appCallback(PipelineEvent::Warning, parseMessage(msg, &gst_message_parse_warning));
        }
        break;
    }
    case GST_MESSAGE_EOS: {
        if (m_appCallback)
        {
            m_appCallback(PipelineEvent::EndOfStream, "End of Stream");
        }
        break;
    }
    default:
        break;
    }
}
std::string ProfileHost::parseMessage(GstMessage *msg, MessageParse parser)
{
    GError *error{nullptr};
    gchar *debug{nullptr};
    parser(msg, &error, &debug);
    std::string message = error ? error->message : "unknown";
    if (debug)
    {
        message += ": ";
        message += debug;
    }
    g_clear_error(&error);
    g_free(debug);
    return message;
}

std::string ProfileHost::profileNameForElement(GstObject *object) const
{
    // Bus error sources are usually the failing element itself (x264enc,
    // appsink), so walk up to the branch bin that owns it. A source outside
    // every branch (source, videoconvert, tee, pipeline) names no profile.
    for (GstObject *current = object ? GST_OBJECT(gst_object_ref(object)) : nullptr; current != nullptr;)
    {
        for (const auto &profileBin : m_profileBins)
        {
            if (profileBin->element() == GST_ELEMENT(current))
            {
                const std::string name = profileBin->profile().name;
                gst_object_unref(current);
                return name;
            }
        }
        GstObject *parent = gst_object_get_parent(current);
        gst_object_unref(current);
        current = parent;
    }
    return {};
}
