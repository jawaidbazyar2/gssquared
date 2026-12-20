/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   Host FST guest interface (WDM $FF) adapted from Kelvin Sherlock / GSPlus (GPL 2.0).
 */

#include "devices/hostfst/hostfst.hpp"

#include "computer.hpp"
#include "cpu.hpp"
#include "paths.hpp"
#include "util/SystemSettings.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#ifdef GS2_P8_HOST_TEST
#include "p8/p8host.hpp"
#endif

std::string hostfst_resolved_dir() {
    const auto &configured = SystemSettings::instance().host_fst_dir();
    if (!configured.empty()) return configured;
    std::string dir;
    Paths::calc_docs(dir, "GS2HostFiles");
    return dir;
}

bool hostfst_prepare_dir() {
    namespace fs = std::filesystem;
    const auto path = hostfst_resolved_dir();
    std::error_code ec;
    if (SystemSettings::instance().host_fst_dir().empty()) {
        fs::create_directories(path, ec);
        if (ec || fs::is_symlink(path, ec) || ec) return false;
    }
    return fs::is_directory(path, ec);
}

// Test launches can override the initial selection. A successful user
// change takes precedence for the rest of the session.
static bool use_p8_launch_mode = true;

HostAccess hostfst_access(HostOS os) {
    if (os == HostOS::ProDOS8 && use_p8_launch_mode) {
        if (const char *env = std::getenv("GS2_P8_HOST_TEST")) {
            const std::string_view value(env);
            if (value == "1") return HostAccess::ReadOnly;
            if (value == "rw") return HostAccess::ReadWrite;
            return HostAccess::Off;
        }
    }
    return SystemSettings::instance().host_access(os);
}

#if defined(__EMSCRIPTEN__)
std::string hostfst_apply_dir(const std::string &) { return "Host Folder unavailable"; }
std::string hostfst_apply_access(HostOS, HostAccess) { return "Host Folder unavailable"; }

void init_hostfst(computer_t * /*computer*/, SlotType_t /*slot*/) {
    fprintf(stderr, "Host FST: not available on this platform\n");
}

#else

#include "devices/hostfst/hostfst_engine.hpp"
#include "devices/hostfst/defc_shim.h"
#include "devices/hostfst/host_common.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstring>

namespace {

constexpr int kRequestRingDepth = 8;
constexpr int kReplyRingDepth = 8;

enum class HostFstMsg : uint8_t {
    None = 0,
    RunCall,
    Remount,
    Shutdown,
};

struct HostFstRequest {
    HostFstMsg msg = HostFstMsg::None;
};

struct HostFstReply {
    HostFstMsg msg = HostFstMsg::None;
};

template <typename T, int Depth>
class SpscRing {
    static_assert((Depth & (Depth - 1)) == 0, "Depth must be power of two");
    T slots_[Depth]{};
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> tail_{0};

public:
    bool send(const T &item) {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        const uint32_t next = (h + 1) & (Depth - 1);
        if (next == tail_.load(std::memory_order_acquire)) {
            return false;
        }
        slots_[h] = item;
        head_.store(next, std::memory_order_release);
        return true;
    }

    bool get(T *out) {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) {
            return false;
        }
        *out = slots_[t];
        tail_.store((t + 1) & (Depth - 1), std::memory_order_release);
        return true;
    }
};

struct hostfst_state_t {
    computer_t *computer = nullptr;
    SDL_Thread *worker = nullptr;
    SDL_Semaphore *wake = nullptr;
    SDL_Semaphore *done = nullptr;
    SpscRing<HostFstRequest, kRequestRingDepth> requests;
    SpscRing<HostFstReply, kReplyRingDepth> replies;
    std::atomic<bool> running{false};
};

hostfst_state_t *g_hostfst = nullptr;

void configure_gsos() {
    const auto mode = hostfst_access(HostOS::GSOS);
    g_cfg_host_read_only = mode != HostAccess::ReadWrite;
    g_cfg_host_enabled = mode != HostAccess::Off && hostfst_prepare_dir();
    hostfst_set_host_path(g_cfg_host_enabled ? hostfst_resolved_dir().c_str() : "");
    if (mode != HostAccess::Off && !g_cfg_host_enabled)
        fprintf(stderr, "Host Folder unavailable: %s\n", hostfst_resolved_dir().c_str());
}

int hostfst_worker_main(void *userdata) {
    auto *st = static_cast<hostfst_state_t *>(userdata);
    while (st->running.load(std::memory_order_acquire)) {
        SDL_WaitSemaphore(st->wake);
        HostFstRequest req;
        while (st->requests.get(&req)) {
            if (req.msg == HostFstMsg::Shutdown) {
                HostFstReply reply{HostFstMsg::Shutdown};
                st->replies.send(reply);
                SDL_SignalSemaphore(st->done);
                return 0;
            }
            if (req.msg == HostFstMsg::RunCall) {
                host_fst();
                HostFstReply reply{HostFstMsg::RunCall};
                st->replies.send(reply);
                SDL_SignalSemaphore(st->done);
            }
            if (req.msg == HostFstMsg::Remount) {
                host_fst_remount();
                HostFstReply reply{HostFstMsg::Remount};
                st->replies.send(reply);
                SDL_SignalSemaphore(st->done);
            }
        }
    }
    return 0;
}

bool hostfst_submit(hostfst_state_t *st, HostFstMsg msg) {
    HostFstRequest req{msg};
    if (!st->requests.send(req)) {
        fprintf(stderr, "Host FST: request ring full\n");
        return false;
    }
    SDL_SignalSemaphore(st->wake);
    SDL_WaitSemaphore(st->done);
    HostFstReply reply;
    while (st->replies.get(&reply)) {
        /* drain */
    }
    return true;
}

void hostfst_wdm(cpu_state *cpu, void *context) {
    auto *st = static_cast<hostfst_state_t *>(context);
    if (st == nullptr || cpu == nullptr) {
        return;
    }

    hostfst_bind_cpu(cpu);
    hostfst_sync_engine_from_cpu(cpu);

    if (!hostfst_submit(st, HostFstMsg::RunCall)) {
        return;
    }

    hostfst_sync_cpu_from_engine(cpu);
}

}  // namespace

// WDM calls wait for the worker, so its file list is stable between
// guest operations on the main thread. Never remount for a mode change
// that can preserve the existing references.
std::string hostfst_apply_access(HostOS os, HostAccess mode) {
    const auto old = hostfst_access(os);
    if (old == mode) return {};
    if (os == HostOS::GSOS) {
        if (mode == HostAccess::Off && host_fst_busy(false))
            return "Close open GS/OS Host files first";
        if (mode == HostAccess::ReadOnly && host_fst_busy(true))
            return "Close writable GS/OS Host files first";
    }
    if (old == HostAccess::Off && !hostfst_prepare_dir())
        return "Host Folder unavailable";
#ifdef GS2_P8_HOST_TEST
    if (os == HostOS::ProDOS8) {
        auto error = p8_change_host(hostfst_resolved_dir(), mode, false);
        if (!error.empty()) return error;
    }
#endif
    if (os == HostOS::ProDOS8) use_p8_launch_mode = false;
    SystemSettings::instance().set_host_access(os,mode);
    if (os == HostOS::GSOS && g_hostfst) {
        if (old == HostAccess::Off || mode == HostAccess::Off) {
            configure_gsos();
            hostfst_submit(g_hostfst, HostFstMsg::Remount);
        } else {
            g_cfg_host_read_only = mode == HostAccess::ReadOnly;
        }
    }
    return {};
}

std::string hostfst_apply_dir(const std::string &path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto dir = fs::canonical(path,ec);
    if (ec || !fs::is_directory(dir,ec)) return "Host Folder unavailable";
    if (fs::equivalent(dir,hostfst_resolved_dir(),ec)) return {};
    if (host_fst_busy(false)) return "Close open GS/OS Host files first";
#ifdef GS2_P8_HOST_TEST
    auto error = p8_change_host(dir.string(),hostfst_access(HostOS::ProDOS8),true);
    if (!error.empty()) return error;
#endif
    SystemSettings::instance().set_host_fst_dir(dir.string());
    if (g_hostfst) {
        configure_gsos();
        if (g_cfg_host_enabled) hostfst_submit(g_hostfst, HostFstMsg::Remount);
    }
    return {};
}

void init_hostfst(computer_t *computer, SlotType_t /*slot*/) {
    auto *st = new hostfst_state_t();
    st->computer = computer;
    st->wake = SDL_CreateSemaphore(0);
    st->done = SDL_CreateSemaphore(0);
    st->running.store(true, std::memory_order_release);
    st->worker = SDL_CreateThread(hostfst_worker_main, "hostfst", st);
    if (st->worker == nullptr) {
        fprintf(stderr, "Host FST: failed to create worker thread: %s\n", SDL_GetError());
        SDL_DestroySemaphore(st->wake);
        SDL_DestroySemaphore(st->done);
        delete st;
        return;
    }

    g_hostfst = st;
    configure_gsos();

    computer->cpu->set_wdm_handler(0xFF, {hostfst_wdm, st});

    computer->register_shutdown_handler([st]() {
        st->running.store(false, std::memory_order_release);
        HostFstRequest req{HostFstMsg::Shutdown};
        st->requests.send(req);
        SDL_SignalSemaphore(st->wake);
        SDL_WaitThread(st->worker, nullptr);
        host_fst_close_all();
        host_shutdown();
        SDL_DestroySemaphore(st->wake);
        SDL_DestroySemaphore(st->done);
        if (g_hostfst == st) {
            g_hostfst = nullptr;
        }
        delete st;
        return true;
    });

    fprintf(stderr, "Host FST: registered WDM $FF handler\n");
}

#endif
