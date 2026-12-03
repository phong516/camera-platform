#include <map>
#include <string>
#include <vector>

#include "common/Protocol.hpp"
#include "model/Profile.hpp"
#include "model/SystemStatus.hpp"
#include "tests/TestSupport.hpp"
#include "web/ApiController.hpp"

/// ApiController test: the section 6 read-only control plane in
/// common/Protocol.hpp, served by ApiController over the CameraControl seam.
///
/// Profile lifecycle is viewer-driven: the server owns the valve from the RTSP
/// media lifecycle, so the HTTP surface is read-only. The legacy POST on/off
/// routes were removed; this test guards that they stay gone and that no
/// request can reach CameraControl::setProfileEnabled().
///
/// Two layers are tested:
///   1. the GET handlers directly, with hand-built HttpRequests;
///   2. registerRoutes() through WebServer::dispatch(): exact route keys,
///      404 for unknown/retired paths, 405 for a known path with a wrong method.
///
/// A red CHECK means the implementation does not match this contract yet:
/// fix ApiController.cpp, not these expectations.

namespace
{
/// Fake adapter on the CameraControl seam - the same seam Application
/// implements and the tests sit on. Mirrors Application's catalog: one
/// profile is deliberately state==error to prove "errors are data".
class FakeControl : public CameraControl
{
public:
    SystemStatus systemStatus() const override
    {
        SystemStatus status;
        status.network = NetworkState::Wireless;
        status.ipAddress = "192.168.1.20";
        return status;
    }

    std::vector<ProfileInfo> profiles() const override
    {
        ProfileInfo hd;
        hd.name = "hd";
        hd.width = 1920;
        hd.height = 1080;
        hd.fps = 30;
        hd.bitrateKbps = 4000;
        hd.url = proto::rtspUrlFor(proto::kRtspPort, "hd");
        hd.state = proto::kStateOff;

        ProfileInfo low;
        low.name = "low";
        low.width = 854;
        low.height = 480;
        low.fps = 30;
        low.bitrateKbps = 800;
        low.url = proto::rtspUrlFor(proto::kRtspPort, "low");
        low.state = proto::kStateError;
        low.lastError = "simulated branch failure";

        return {hd, low};
    }

    /// The read-only API must never call this. Counting makes a stray on/off
    /// route visible even when the requested action is a no-op.
    bool setProfileEnabled(const std::string &, bool) override
    {
        ++m_setCalls;
        return false;
    }

    int setCalls() const
    {
        return m_setCalls;
    }

private:
    int m_setCalls{0};
};

/// Empty catalog: GET /api/profiles must still be valid JSON.
class EmptyControl : public CameraControl
{
public:
    SystemStatus systemStatus() const override
    {
        return SystemStatus{};
    }

    std::vector<ProfileInfo> profiles() const override
    {
        return {};
    }

    bool setProfileEnabled(const std::string &, bool) override
    {
        return false;
    }
};

HttpRequest request(const std::string &method, const std::string &path)
{
    HttpRequest built;
    built.method = method;
    built.path = path;
    return built;
}
} // namespace

int main()
{
    FakeControl control;
    ApiController api(control);

    // --- liveness -----------------------------------------------------------
    const HttpResponse health = api.getHealth(request("GET", proto::kApiHealth));
    CHECK_EQ(health.status, 200);
    CHECK_EQ(health.contentType, std::string("application/json"));
    CHECK_EQ(health.body, std::string("{\"ok\":true}"));

    // --- /api/status: exactly the SystemStatus JSON, nothing concatenated ---
    const HttpResponse status = api.getStatus(request("GET", proto::kApiStatus));
    CHECK_EQ(status.status, 200);
    CHECK_EQ(status.body, toJson(control.systemStatus()));
    CHECK(status.body.find("\"network\":\"wireless\"") != std::string::npos);
    CHECK(status.body.find("sourceName") == std::string::npos); // no camera-state fields
    CHECK(status.body.find("}{") == std::string::npos);         // no concatenated objects

    // --- /api/profiles: catalog shape, order, and errors as data ------------
    const std::vector<ProfileInfo> catalog = control.profiles();
    const std::string expectedProfiles =
        std::string("{\"profiles\":[") + toJson(catalog[0]) + "," + toJson(catalog[1]) + "]}";

    const HttpResponse profiles = api.getProfiles(request("GET", proto::kApiProfiles));
    CHECK_EQ(profiles.status, 200);
    CHECK_EQ(profiles.body, expectedProfiles);
    CHECK(profiles.body.find("\"name\":\"hd\"") != std::string::npos);
    CHECK(profiles.body.find("\"name\":\"low\"") != std::string::npos);
    CHECK(profiles.body.find("\"state\":\"error\"") != std::string::npos);
    CHECK(profiles.body.find("\"lastError\":\"simulated branch failure\"") != std::string::npos);

    // --- /api/profiles/{name}: known -> 200, unknown -> 404 -----------------
    const HttpResponse hd = api.getProfile(request("GET", "/api/profiles/hd"));
    CHECK_EQ(hd.status, 200);
    CHECK_EQ(hd.body, toJson(catalog[0]));
    CHECK(hd.body.find("\"state\":\"off\"") != std::string::npos);
    CHECK(hd.body.find("\"url\":\"rtsp://127.0.0.1:8554/hd\"") != std::string::npos);

    const HttpResponse ghost = api.getProfile(request("GET", "/api/profiles/ghost"));
    CHECK_EQ(ghost.status, 404);
    CHECK(ghost.body.find("\"error\"") != std::string::npos);

    // Malformed shapes are not handler inputs in a real request: the router
    // only calls getProfile() for an exact registered key. They are tested
    // through dispatch() below.

    // --- registerRoutes() wires only the read-only section 6 keys -----------
    // Same server instance, no socket: dispatch() is the observable interface
    // of "what got registered".
    WebServer server;
    api.registerRoutes(server);

    const HttpResponse routedHealth = server.dispatch(request("GET", proto::kApiHealth));
    CHECK_EQ(routedHealth.status, 200);
    CHECK_EQ(routedHealth.body, health.body);

    CHECK_EQ(server.dispatch(request("GET", proto::kApiStatus)).body, status.body);
    CHECK_EQ(server.dispatch(request("GET", proto::kApiProfiles)).body, profiles.body);
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/hd")).body, hd.body);
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/low")).status, 200);

    // Unknown names were never registered: the router answers 404.
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/ghost")).status, 404);

    // Exact route keys only: trailing slash, extra segment, and a prefix
    // somewhere else are unknown paths, so the router answers 404 without
    // calling a handler (matches what a browser sees).
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/")).status, 404);
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/hd/")).status, 404);
    CHECK_EQ(server.dispatch(request("GET", "/api/profiles/hd/extra")).status, 404);
    CHECK_EQ(server.dispatch(request("GET", "/x/api/profiles/hd")).status, 404);

    // Registered path, wrong method: the router answers 405, not the handler.
    CHECK_EQ(server.dispatch(request("POST", proto::kApiHealth)).status, 405);
    CHECK_EQ(server.dispatch(request("POST", proto::kApiStatus)).status, 405);
    CHECK_EQ(server.dispatch(request("POST", proto::kApiProfiles)).status, 405);

    // on/off are retired: no action path is registered, so both methods see an
    // unknown path -> 404, for known and unknown profile names alike.
    for (const char *name : {"hd", "low", "ghost"})
    {
        CHECK_EQ(server.dispatch(request("GET", proto::profileActionPath(name, proto::kActionOn))).status,
                 404);
        CHECK_EQ(server.dispatch(request("GET", proto::profileActionPath(name, proto::kActionOff))).status,
                 404);
        CHECK_EQ(server.dispatch(request("POST", proto::profileActionPath(name, proto::kActionOn))).status,
                 404);
        CHECK_EQ(server.dispatch(request("POST", proto::profileActionPath(name, proto::kActionOff))).status,
                 404);
    }

    // The strongest guard: nothing above reached the control seam.
    CHECK_EQ(control.setCalls(), 0);

    // --- empty catalog still produces valid JSON -----------------------------
    EmptyControl empty;
    ApiController emptyApi(empty);
    const HttpResponse emptyProfiles = emptyApi.getProfiles(request("GET", proto::kApiProfiles));
    CHECK_EQ(emptyProfiles.status, 200);
    CHECK_EQ(emptyProfiles.body, std::string("{\"profiles\":[]}"));

    WebServer emptyServer;
    emptyApi.registerRoutes(emptyServer);
    CHECK_EQ(emptyServer.dispatch(request("GET", proto::kApiProfiles)).body,
             std::string("{\"profiles\":[]}"));
    CHECK_EQ(emptyServer.dispatch(request("GET", "/api/profiles/hd")).status, 404);

    TEST_RETURN();
}
