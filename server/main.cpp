#include <iostream>

#include "ApiController.hpp"
#include "Application.hpp"
#include "Protocol.hpp"
#include "WebServer.hpp"

/// Headless entry point. The server never creates a QApplication, never opens a
/// window, and never links Qt - it must run under systemd on a board with no
/// display attached.
int main(int argc, char *argv[])
{
    Application app;
    if (!app.initialize(argc, argv))
    {
        std::cerr << "Failed to initialize server\n";
        return 1;
    }

    WebServer server;
    ApiController api(app);
    api.registerRoutes(server);
    if (!server.start(proto::kControlPort))
    {
        std::cerr << "Failed to start web server on port " << proto::kControlPort << '\n';
        return 1;
    }

    app.run();
    server.stop();
    return 0;
}
