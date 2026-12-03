#pragma once

#include <string>
#include <utility>

#include <gst/gst.h>

/// Result of every pipeline operation. The module's SINGLE error channel:
/// `ok` is the judgment, `error` is the reason when false. No stderr side
/// effects, no sentinel error text - callers log from here.
struct PipelineOutcome
{
    bool ok{false};
    std::string error;

    static PipelineOutcome success() { return PipelineOutcome{true, ""}; }
    static PipelineOutcome failure(std::string reason) { return PipelineOutcome{false, std::move(reason)}; }
};

/// The resolution/format profile applied to the capsfilter.
struct VideoCaps
{
    std::string format{"I420"};
    gint width{640};
    gint height{480};
    gint fps_num{30};
    gint fps_denom{1};

    /// The ONE place that builds "video/x-raw" caps from these values
    /// (ProfileHost and any future pipeline both go through it; nothing else
    /// builds caps). Caller owns the result and must gst_caps_unref() it.
    GstCaps *toGstCaps() const
    {
        return gst_caps_new_simple("video/x-raw",
                                   "format", G_TYPE_STRING, format.c_str(),
                                   "width", G_TYPE_INT, width,
                                   "height", G_TYPE_INT, height,
                                   "framerate", GST_TYPE_FRACTION, fps_num, fps_denom,
                                   nullptr);
    }
};

/// A bus message reduced to a plain C++ value, so Application never touches
/// GstMessage, GstBus, or GError. Keeps the layering: GStreamer knowledge
/// stops at the video/server pipeline seam.
enum class PipelineEvent
{
    Error,
    Warning,
    EndOfStream
};
