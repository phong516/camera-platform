#pragma once

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "model/Profile.hpp"
#include "video/PipelineTypes.hpp"
#include "video/VideoSource.hpp"
#include "ProfileBin.hpp"


/// Shared capture pipeline containing one tee branch per encoding profile.
///
/// ProfileHost owns the source, tee, and ProfileBin instances. Callers control
/// profiles by name and receive profile metadata or a borrowed appsink for the
/// RTSP adapter; they do not manage branch elements directly. The host keeps
/// the pipeline PLAYING and changes profile activity through valve.drop; it
/// never changes the GStreamer state of an individual branch. It also owns the
/// reported ProfileInfo state: the control plane drives off/ready through
/// setProfileEnabled(), and the RTSP adapter drives ready/live through
/// setProfileState() as media is prepared and unprepared.
class ProfileHost
{
public:
    explicit ProfileHost(std::vector<ProfileInfo> profiles);
    ~ProfileHost();

    ProfileHost(const ProfileHost &) = delete;
    ProfileHost &operator=(const ProfileHost &) = delete;
    ProfileHost(ProfileHost &&) = delete;
    ProfileHost &operator=(ProfileHost &&) = delete;

    PipelineOutcome setVideoSource(std::unique_ptr<VideoSource> source);
    PipelineOutcome setProfiles(std::vector<ProfileInfo> profiles);
    PipelineOutcome setupPipeline();

    /// Moves the pipeline to PLAYING and then closes every profile valve, so
    /// startup is lazy: no viewer means no encoder running, while the mounts
    /// stay available. Waits for the PLAYING commit first (a valve dropped
    /// during preroll starves the branch sink and freezes the pipeline).
    PipelineOutcome init();
    PipelineOutcome stop();

    PipelineOutcome setProfileEnabled(const std::string &name, bool enabled);
    bool profileEnabled(const std::string &name) const;

    /// Updates one profile's reported state without touching its valve. This is
    /// the state-owner seam used by the RTSP adapter: media prepared -> live.
    /// Off/ready go through setProfileEnabled(); a profile already in error is
    /// left alone so teardown cannot erase the reason. Returns failure for an
    /// unknown profile or a state outside proto::kState*; a successful update
    /// replaces lastError (empty for non-error states).
    PipelineOutcome setProfileState(const std::string &name,
                                    const std::string &state,
                                    const std::string &lastError = {});

    /// Applies a signed change (+1/-1) to the owned profile's viewer count;
    /// the count must not become negative. Fails for an unknown name.
    /// The caller must synchronize this with other accesses to profile state.
    PipelineOutcome setProfileViewers(const std::string &name, std::int32_t viewerDelta);

    /// Invoked on the GMainContext passed to attachBusWatch(), i.e. the
    /// caller's main thread.
    using PipelineEventCallback = std::function<void(PipelineEvent event, const std::string &message)>;

    /// PUSH events: installs a bus watch on `context` and reports every
    /// ERROR/WARNING/EOS through `callback` on that context. An ERROR whose
    /// source element sits inside a profile branch is routed to the
    /// profile-error callback instead (see setProfileErrorCallback), so one
    /// failing encoder does not look fatal. Requires a set-up pipeline; replaces
    /// any previous watch + callback. The watch follows the bus through
    /// stop()/play(), and is detached by the destructor's cleanup() before the
    /// pipeline element goes away - no event can fire mid-teardown.
    PipelineOutcome attachBusWatch(GMainContext *context, PipelineEventCallback callback);
    void detachBusWatch();

    /// Reports a bus ERROR that could be traced to one branch, as
    /// (profileName, message). Attributed errors are not fatal: they are left
    /// to the caller to record (ProfileHost itself does not touch the state, so
    /// the caller can serialize the write with its other profile access). With
    /// no callback installed, an attributed error is reported as
    /// PipelineEvent::Error instead. Errors posted from outside every branch
    /// always stay PipelineEvent::Error.
    using ProfileErrorCallback = std::function<void(const std::string &profileName, const std::string &message)>;
    void setProfileErrorCallback(ProfileErrorCallback callback);

    /// Returns profile configuration as values, independent of branch lifetime.
    std::vector<ProfileInfo> profiles() const;

    /// Returns a borrowed appsink after setup, or nullptr if setup has not
    /// completed or the profile name is unknown. Valid only while this host
    /// remains alive.
    GstAppSink *appSinkForProfile(const std::string &name) const;

private:
    std::unique_ptr<VideoSource> m_videoSource {nullptr};
    std::vector<std::unique_ptr<ProfileBin>> m_profileBins;

    GstElement *m_pipeline{nullptr};
    GstElement *m_source{nullptr};
    GstElement *m_videoConvert{nullptr};
    GstElement *m_sourceCaps{nullptr};
    GstElement *m_tee{nullptr};

    void cleanup();
    bool m_isLinked {false};

    // Bus watch: plain-C++ events pushed to the caller's context, so
    // Application never touches GstMessage/GstBus.
    PipelineEventCallback m_appCallback{nullptr};
    ProfileErrorCallback m_profileErrorCallback{nullptr};
    GSource *m_busSource{nullptr};

    using MessageParse = std::function<void(GstMessage *, GError **, gchar **)>;

    static gboolean onBusMessageStatic(GstBus *bus, GstMessage *message, gpointer userData);
    void handleBusMessage(GstMessage *msg);
    static std::string parseMessage(GstMessage *msg, MessageParse parser);

    /// Returns the profile whose branch contains `object`, walking the parent
    /// chain up to the pipeline. Empty when the object is outside every branch
    /// (source, tee, pipeline itself), which means the error is not per-profile.
    std::string profileNameForElement(GstObject *object) const;
};
