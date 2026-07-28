#pragma once

#include <WebServer.h>

#include "ControlState.h"

class NetworkControl {
public:
    explicit NetworkControl(ControlState &controlState);

    void begin();
    void loop();
    bool connected() const;
    String address() const;

private:
    bool connectToConfiguredNetwork();
    void startServer();
    void configureRoutes();
    void handleGetState();
    void handlePatchState();
    void handleOptions();
    void handleNotFound();
    void sendState();
    void sendJsonError(int status, const char *message);
    void addCorsHeaders();

    ControlState &controlState_;
    WebServer server_;
    bool serverStarted_ = false;
    uint32_t lastReconnectAttempt_ = 0;
};

