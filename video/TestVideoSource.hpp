#pragma once

#include "VideoSource.hpp"

class TestVideoSource : public VideoSource
{
public:
    TestVideoSource() = default;
    ~TestVideoSource() override = default;

    GstElement *createElement() override;
    std::vector<SourceResolution> resolutions() override
    {
        return {{1920, 1080}, {1280, 720}, {854, 480}, {640, 360}};
    }

private:
    GstElement *m_source{nullptr};

    TestVideoSource(const TestVideoSource &) = delete;
    TestVideoSource &operator=(const TestVideoSource &) = delete;

    TestVideoSource(TestVideoSource &&) = delete;
    TestVideoSource &operator=(TestVideoSource &&) = delete;
};
