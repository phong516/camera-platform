#pragma once

#include "VideoSource.hpp"

// Receives the raw MJPEG stream served on localhost:5001.
class TcpVideoSource : public VideoSource
{
public:
    GstElement *createElement() override;
    std::vector<SourceResolution> resolutions() override;
};
