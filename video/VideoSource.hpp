#pragma once

#include <gst/gst.h>
#include <vector>

struct SourceResolution
{
    int width;
    int height;
};

class VideoSource
{
public:
    virtual ~VideoSource() = default;
    virtual GstElement *createElement() = 0;
    virtual std::vector<SourceResolution> resolutions() = 0;
};
