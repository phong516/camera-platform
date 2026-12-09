#include "server/Application.hpp"
#include "video/PipelineTypes.hpp"
#include "video/TcpVideoSource.hpp"
#include <glib-unix.h>
#include <algorithm>
#include <iostream>
#include <memory>

const std::vector<ProfileInfo> Application::kDefaultCatalog = {
    {.name = "hd",
     .width = 1920,
     .height = 1080,
     .fps = 30,
     .bitrateKbps = 4000,
     .url = proto::rtspUrlFor(proto::kRtspPort, "hd")},
    {.name = "sd",
     .width = 1280,
     .height = 720,
     .fps = 30,
     .bitrateKbps = 2000,
     .url = proto::rtspUrlFor(proto::kRtspPort, "sd")},
    {.name = "low",
     .width = 854,
     .height = 480,
     .fps = 30,
     .bitrateKbps = 800,
     .url = proto::rtspUrlFor(proto::kRtspPort, "low")},
    {.name = "thumb",
     .width = 640,
     .height = 360,
     .fps = 30,
     .bitrateKbps = 300,
     .url = proto::rtspUrlFor(proto::kRtspPort, "thumb")},
};

Application::Application() : m_host(kDefaultCatalog)
{
}

Application::~Application()
{
    stop();
    // Do not call gst_deinit() here: the member destructors below still unref
    // GstElements. GStreamer state is released at process exit.

    // GLib is independent of Gst: safe to release here. These are plain glib
    // objects, not GstObjects. Signal sources attached to m_context are NOT
    // freed by unref'ing the context: destroy them explicitly, then drop our
    // creation ref.
    for (GSource **source : {&m_sigintSource, &m_sigtermSource})
    {
        if (*source)
        {
            g_source_destroy(*source);
            g_source_unref(*source);
            *source = nullptr;
        }
    }
    if (m_context)
    {
        g_main_context_unref(m_context);
        m_context = nullptr;
    }
}

bool Application::initialize(int argc, char **argv)
{
    gst_init(&argc, &argv);
    // m_context must exist BEFORE installSignalHandlers(): the signal sources
    // are attached to it, and a null context silently means "no handler".
    m_context = g_main_context_new();
    m_mainLoop = g_main_loop_new(m_context, FALSE);
    std::unique_ptr<VideoSource> videoSource = std::make_unique<TcpVideoSource>();
    const auto resolutions = videoSource->resolutions();
    std::vector<ProfileInfo> catalog;
    for (std::size_t i = 0; i < resolutions.size(); ++i)
    {
        ProfileInfo profile = kDefaultCatalog[std::min(i, kDefaultCatalog.size() - 1)];
        if (i >= kDefaultCatalog.size())
        {
            profile.name = "profile-" + std::to_string(i + 1);
            profile.url = proto::rtspUrlFor(proto::kRtspPort, profile.name);
        }
        profile.width = resolutions[i].width;
        profile.height = resolutions[i].height;
        catalog.push_back(std::move(profile));
    }
    m_host.setProfiles(std::move(catalog));
    if (!installSignalHandlers())
    {
        std::cerr << "Signal handlers not installed: Ctrl+C will use the default (kill) action." << std::endl;
    }
    PipelineOutcome re{};
    re = m_host.setVideoSource(std::move(videoSource));
    if (!re.ok)
    {
        std::cerr << "Failed to set video source\n";
        std::cerr << re.error;
        return false;
    }
    re = m_host.setupPipeline();
    if (!re.ok)
    {
        std::cerr << "Failed to setup host pipeline source\n";
        std::cerr << re.error;
        return false;
    }
    m_rtsp = std::make_unique<RtspProfileServer>(m_host);
    if (!attachPipelineEvents())
    {
        std::cerr << "Failed to attach pipeline event\n";
        return false;
    }

    m_rtsp->setProfileEventCallback(
        [this](const std::string &name, RtspProfileServer::ProfileEvent event) { updateProfileEvent(name, event); });

    re = m_rtsp->attach(*m_context);
    if (!re.ok)
    {
        std::cerr << "Failed to attach rtsp event\n";
        std::cerr << re.error;
        return false;
    }
    return true;
}

void Application::run()
{
    // init() starts PLAYING with every valve open, waits for the commit, then
    // closes them: idle startup without the preroll stall (NOTES.md).
    PipelineOutcome re = m_host.init();
    if (!re.ok)
    {
        std::cerr << "Failed to initialize host pipeline\n";
        std::cerr << re.error;
        stop();
        return;
    }
    if (m_mainLoop)
    {
        g_main_loop_run(m_mainLoop);
    }
    stop();
}

void Application::stop()
{
    // Detach first: the RTSP server references borrowed appsinks and this
    // application's GMainContext, both of which die with the host.
    if (m_rtsp)
    {
        m_rtsp->detach();
    }
    m_host.stop();
    if (m_mainLoop)
    {
        g_main_loop_unref(m_mainLoop);
        m_mainLoop = nullptr;
    }
}

SystemStatus Application::systemStatus() const
{
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_systemStatus;
}

std::vector<ProfileInfo> Application::profiles() const
{
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_host.profiles();
}

bool Application::setProfileEnabled(const std::string &name, bool enabled)
{
    std::lock_guard<std::mutex> lock(m_stateMutex);
    if (!m_host.setProfileEnabled(name, enabled).ok)
    {
        return false;
    }
    return true;
}

bool Application::installSignalHandlers()
{
    if (!m_context)
    {
        return false;
    }
    // g_unix_signal_add() hardcodes the DEFAULT GMainContext, which nothing in
    // this app iterates: every source here lives on m_context. Worse, it
    // installs the sigaction for SIGINT immediately, so Ctrl+C stops killing
    // the process the moment it is called, while the callback that would stop
    // us properly never fires. Build the source by hand and attach it to our
    // own context instead.
    //
    // NOTE: g_source_remove(id) does NOT work for a non-default context (it
    // only looks in the default one). Hold the GSource* and destroy it.
    auto attachSignalSource = [this](int signum) -> GSource * {
        GSource *source = g_unix_signal_source_new(signum);
        if (!source)
        {
            return nullptr;
        }
        g_source_set_callback(source, &Application::onUnixSignal, this, nullptr);
        g_source_attach(source, m_context);
        return source; // creation ref stays ours; the attachment keeps it alive
    };
    m_sigintSource = attachSignalSource(SIGINT);
    m_sigtermSource = attachSignalSource(SIGTERM);
    return m_sigintSource != nullptr && m_sigtermSource != nullptr;
}

void Application::requestStop()
{
    if (m_mainLoop)
    {
        g_main_loop_quit(m_mainLoop);
    }
}

bool Application::attachPipelineEvents()
{
    // assume pipeline is setup
    if (!m_context)
    {
        return false;
    }
    // A branch error is profile data, not a process failure: ProfileHost routes
    // it here by element ancestry instead of through onPipelineEvent().
    m_host.setProfileErrorCallback([this](const std::string &profileName, const std::string &message) {
        onProfileError(profileName, message);
    });
    if (!m_host
             .attachBusWatch(m_context, [this](PipelineEvent event,
                                               const std::string &message) { onPipelineEvent(event, message); })
             .ok)
    {
        return false;
    }
    return true;
}

void Application::onPipelineEvent(PipelineEvent event, const std::string &message)
{
    switch (event)
    {
    case PipelineEvent::Error:
        std::cerr << "Pipeline error: " << message << std::endl;
        requestStop();
        break;
    case PipelineEvent::EndOfStream:
        std::cout << "End of stream\n";
        requestStop();
        break;
    case PipelineEvent::Warning:
        std::cout << "Pipeline warning: " << message << std::endl;
        break;
    default:
        break;
    }
}

void Application::onProfileError(const std::string &profileName, const std::string &message)
{
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_host.setProfileState(profileName, proto::kStateError, message);
    }
    std::cerr << "Profile " << profileName << " error: " << message << std::endl;
}

bool Application::updateProfileEvent(const std::string &name, RtspProfileServer::ProfileEvent event)
{
    std::lock_guard<std::mutex> lock(m_stateMutex);
    const auto stateOf = [this](const std::string &profileName) -> std::string {
        for (const ProfileInfo &profile : m_host.profiles())
        {
            if (profile.name == profileName)
            {
                return profile.state;
            }
        }
        return {};
    };
    switch (event)
    {
    case RtspProfileServer::ProfileEvent::MediaConfigured:
        // The valve must open before the media prepares: the branch appsink has
        // to produce a buffer or "prepared" never fires. A reconfigure of an
        // already live shared media must not demote it to ready, and a profile
        // in error keeps its state (section 3.5: recovery is a separate policy).
        if (const std::string state = stateOf(name);
            state == proto::kStateLive || state == proto::kStateError)
        {
            return true;
        }
        return m_host.setProfileEnabled(name, true).ok;
    case RtspProfileServer::ProfileEvent::MediaPrepared:
        return m_host.setProfileState(name, proto::kStateLive).ok;
    case RtspProfileServer::ProfileEvent::MediaUnprepared:
        // Section 3.5: teardown must not overwrite error or clear its reason.
        if (stateOf(name) == proto::kStateError)
        {
            return true;
        }
        return m_host.setProfileEnabled(name, false).ok;
    case RtspProfileServer::ProfileEvent::ViewerJoined:
        // Section 3.6: viewer counts are for display only. The valve follows
        // the RTSP media lifecycle, so one client can never stop another.
        return m_host.setProfileViewers(name, +1).ok;
    case RtspProfileServer::ProfileEvent::ViewerLeft:
        return m_host.setProfileViewers(name, -1).ok;
    }
    return false;
}

gboolean Application::onUnixSignal(gpointer userData)
{
    std::cout << "Ctrl + C\n";
    auto app = static_cast<Application *>(userData);
    app->requestStop();
    return G_SOURCE_CONTINUE;
}
