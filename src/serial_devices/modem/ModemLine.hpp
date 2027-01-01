#pragma once

#include <cstdint>
#include <memory>
#include <string>

/*
 * One modem connection, over TCP or WebSocket. Used only by the worker thread
 * of ModemDevice, which also handles the telnet commands. Bytes pass through
 * here unchanged.
 */
class ModemLine {
    public:
        virtual ~ModemLine() = default;
        /* Bytes read; 0 if nothing has arrived; -1 if closed. */
        virtual int read(uint8_t *buf, int len) = 0;
        /* Returns false if the connection is lost. */
        virtual bool write(const uint8_t *buf, int len) = 0;
        /* Remote end, for the HUD. */
        virtual const std::string &peer() const = 0;
};

/* Inbound telnet callers. */
class ModemListener {
    public:
        virtual ~ModemListener() = default;
        /* Returns a new caller, or nullptr. */
        virtual std::unique_ptr<ModemLine> accept() = 0;
};

/*
 * Each build links one implementation:
 *   ModemLine_net.cpp: telnet over TCP (SDL_net). No WebSocket.
 *   ModemLine_web.cpp: telnet over WebSocket (browser). No TCP.
 * Dialing blocks the worker thread until it connects or fails; nullptr means
 * no carrier. modem_listen_tcp() returns nullptr if it can't listen.
 */
std::unique_ptr<ModemLine> modem_dial_tcp(const std::string &host, int port);
std::unique_ptr<ModemLine> modem_dial_websocket(const std::string &url);
std::unique_ptr<ModemListener> modem_listen_tcp(uint16_t port);
