#include "TcpVideoSource.hpp"
#include <gst/app/gstappsink.h>
#include <initializer_list>

namespace
{
GstPadProbeReturn timestampFrame(GstPad *, GstPadProbeInfo *info, gpointer data)
{
    auto *first = static_cast<gint64 *>(data);
    const gint64 now = g_get_monotonic_time();
    if (*first == 0)
        *first = now;
    GstBuffer *buffer = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(info));
    GST_PAD_PROBE_INFO_DATA(info) = buffer;
    GST_BUFFER_PTS(buffer) = static_cast<GstClockTime>(now - *first) * GST_USECOND;
    GST_BUFFER_DTS(buffer) = GST_CLOCK_TIME_NONE;
    return GST_PAD_PROBE_OK;
}
}

std::vector<SourceResolution> TcpVideoSource::resolutions()
{
    SourceResolution result{640, 360};
    GError *error = nullptr;
    GstElement *pipeline = gst_parse_launch(
        "tcpclientsrc host=127.0.0.1 port=5001 timeout=2 ! jpegparse ! appsink name=probe sync=false",
        &error);
    if (error)
        g_error_free(error);
    if (!pipeline)
        return {result};
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "probe");
    if (sink && gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE)
    {
        GstSample *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 2 * GST_SECOND);
        if (sample)
        {
            GstCaps *caps = gst_sample_get_caps(sample);
            const GstStructure *s = caps ? gst_caps_get_structure(caps, 0) : nullptr;
            int width = 0, height = 0;
            if (s && gst_structure_get_int(s, "width", &width) &&
                gst_structure_get_int(s, "height", &height) && width > 0 && height > 0)
                result = {width, height};
            gst_sample_unref(sample);
        }
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    if (sink) gst_object_unref(sink);
    gst_object_unref(pipeline);
    return {result};
}

GstElement *TcpVideoSource::createElement()
{
    GstElement *bin = gst_bin_new("tcp-video-source");
    GstElement *source = gst_element_factory_make("tcpclientsrc", nullptr);
    GstElement *parser = gst_element_factory_make("jpegparse", nullptr);
    GstElement *decoder = gst_element_factory_make("jpegdec", nullptr);
    GstElement *scale = gst_element_factory_make("videoscale", nullptr);
    GstElement *rate = gst_element_factory_make("videorate", nullptr);
    if (!bin || !source || !parser || !decoder || !scale || !rate)
    {
        for (GstElement *element : {bin, source, parser, decoder, scale, rate})
            if (element) gst_object_unref(element);
        return nullptr;
    }

    g_object_set(source, "host", "127.0.0.1", "port", 5001, "do-timestamp", TRUE, nullptr);
    gst_bin_add_many(GST_BIN(bin), source, parser, decoder, scale, rate, nullptr);
    if (!gst_element_link_many(source, parser, decoder, scale, rate, nullptr))
    {
        gst_object_unref(bin);
        return nullptr;
    }
    GstPad *decoded = gst_element_get_static_pad(decoder, "src");
    if (!decoded)
    {
        gst_object_unref(bin);
        return nullptr;
    }
    gst_pad_add_probe(decoded, GST_PAD_PROBE_TYPE_BUFFER, timestampFrame,
                      g_new0(gint64, 1), g_free);
    gst_object_unref(decoded);
    GstPad *pad = gst_element_get_static_pad(rate, "src");
    GstPad *ghost = pad ? gst_ghost_pad_new("src", pad) : nullptr;
    if (pad) gst_object_unref(pad);
    if (!ghost || !gst_element_add_pad(bin, ghost))
    {
        if (ghost) gst_object_unref(ghost);
        gst_object_unref(bin);
        return nullptr;
    }
    gst_element_no_more_pads(bin);
    return bin;
}
