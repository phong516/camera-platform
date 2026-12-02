#include "TestVideoSource.hpp"

GstElement *TestVideoSource::createElement()
{
    GstElement *source = gst_element_factory_make("videotestsrc", "test-source");
    if (source)
    {
        // A live source paces itself on the clock; a non-live one runs flat out
        // when nothing downstream syncs to the clock (sync=false branch sinks).
        g_object_set(source, "is-live", TRUE, "do-timestamp", TRUE, NULL);
    }
    return source;
}