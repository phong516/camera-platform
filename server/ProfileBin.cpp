#include "ProfileBin.hpp"
#include "Protocol.hpp"
#include "glib-object.h"
#include "gst/gstobject.h"
#include <limits>

ProfileBin::ProfileBin(ProfileInfo profile): m_profile(profile)
{
}

ProfileBin::~ProfileBin()
{
    if (m_bin)
    {
        gst_object_unref(m_bin);
        m_valve = nullptr;
        m_appSink = nullptr;
    }
    if (m_valve)
    {
        gst_object_unref(m_valve);
    }
    if (m_appSink)
    {
        gst_object_unref(m_appSink);
    }
}

GstElement *ProfileBin::createElement()
{
    const std::string name = "profile-" + m_profile.name;
    m_bin = gst_bin_new(name.c_str());
    m_valve = gst_element_factory_make("valve", "valve");
    m_appSink = gst_element_factory_make("appsink", "app-sink");

    GstElement *queue = gst_element_factory_make("queue", "queue");
    GstElement *scale = gst_element_factory_make("videoscale", "scale");
    GstElement *capsFilter = gst_element_factory_make("capsfilter", "caps-filter");
    GstElement *enc = gst_element_factory_make("x264enc", "enc");

    if (!m_bin || !m_valve || !m_appSink || !queue || !scale || !capsFilter || !enc)
    {
        gst_clear_object(&queue);
        gst_clear_object(&scale);
        gst_clear_object(&capsFilter);
        gst_clear_object(&enc);
        gst_clear_object(&m_bin);
        gst_clear_object(&m_valve);
        gst_clear_object(&m_appSink);
        return nullptr;
    }

    GstCaps *caps = gst_caps_new_simple("video/x-raw",
                                        "format", G_TYPE_STRING, "I420",
                                        "width", G_TYPE_INT, m_profile.width,
                                        "height", G_TYPE_INT, m_profile.height,
                                        "framerate", GST_TYPE_FRACTION, m_profile.fps, 1,
                                        nullptr);
    g_object_set(capsFilter, "caps", caps, NULL);
    gst_caps_unref(caps);

    gst_util_set_object_arg(G_OBJECT(enc), "speed-preset", "ultrafast");
    gst_util_set_object_arg(G_OBJECT(enc), "tune", "zerolatency");
    g_object_set(enc, "key-int-max", m_profile.fps, "bitrate", m_profile.bitrateKbps, NULL);

    g_object_set(m_appSink, "emit-signals", TRUE, "sync", FALSE, NULL);

    setDrop(false);

    gst_bin_add_many(GST_BIN(m_bin), queue, m_valve, scale, capsFilter, enc, m_appSink, NULL);
    if (!gst_element_link_many(queue, m_valve, scale, capsFilter, enc, m_appSink, NULL))
    {
        g_clear_object(&m_bin);
        m_valve = nullptr;
        m_appSink = nullptr;
        return nullptr;
    }

    GstPad *sinkPad = gst_element_get_static_pad(queue, "sink");
    GstPad *ghostPad = gst_ghost_pad_new("sink", sinkPad);
    gst_element_add_pad(m_bin, ghostPad);
    gst_object_unref(sinkPad);
    gst_element_no_more_pads(m_bin);

    gst_object_ref_sink(m_bin);
    return m_bin;
}

GstElement *ProfileBin::element() const
{
    return m_bin;
}

GstElement *ProfileBin::appSink() const
{
    return m_appSink;
}

void ProfileBin::setDrop(bool drop)
{
    if (m_valve)
    {
        g_object_set(m_valve, "drop", drop, NULL);
    }
}

bool ProfileBin::isDropped() const
{
    gboolean drop = false;
    if (m_valve)
    {
        g_object_get(m_valve, "drop", &drop, NULL);
    }
    return drop;
}
const ProfileInfo &ProfileBin::profile() const
{ 
    return m_profile; 
}

bool ProfileBin::setState(const std::string &state,
                          const std::string &lastError)
{
    if (state != proto::kStateOff && state != proto::kStateReady && state != proto::kStateLive && state != proto::kStateError)
    {
        return false;
    }
    m_profile.state = state;
    m_profile.lastError = lastError;
    return true;
}
bool ProfileBin::adjustViewers(std::int32_t viewerDelta)
{
    if (viewerDelta < 0 && m_profile.viewers < static_cast<std::uint32_t>(-viewerDelta))
    {
        return false;
    }
    if ( viewerDelta > 0 && std::numeric_limits<std::uint32_t>::max() - static_cast<std::uint32_t>(viewerDelta) <= m_profile.viewers)
    {
        return false;
    }
    m_profile.viewers += viewerDelta;
    return true;
}
