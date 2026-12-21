#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "computer.hpp"
#include "cpu.hpp"
#include "videosystem.hpp"
#include "mmus/mmu_ii.hpp"
#include "debug.hpp"

#include "mmus/iigs_aux_linear.hpp"

#include "devices/adb/keygloo_state.hpp"
#include "devices/adb/ADB_Micro.hpp"

namespace keygloo_mouse_sync {

// Set to 1 while diagnosing EM mouse sync (also enable with debug_level |= DEBUG_MOUSE).
#ifndef KEYGLOO_MOUSE_SYNC_TRACE
#define KEYGLOO_MOUSE_SYNC_TRACE 0
#endif

// Set to 1 to select the closed-loop injection sync path: instead of patching EM
// coordinate globals ($047C etc.), the guest's live EM position is read back each
// frame as feedback and a single bounded ADB relative-motion step is injected until
// it converges on the host-derived target. Flag off keeps the original KEGS-style
// MMU-write (dead-reckoning) path.
#ifndef KEYGLOO_MOUSE_SYNC_INJECTION_ONLY
#define KEYGLOO_MOUSE_SYNC_INJECTION_ONLY 1
#endif

inline bool sync_trace_enabled() {
    return KEYGLOO_MOUSE_SYNC_TRACE || DEBUG(DEBUG_MOUSE);
}

// Closed-loop injection path is active when the flag is set; otherwise the KEGS
// MMU-write path (em_memory_patch_enabled) is used.
inline bool closed_loop_enabled() {
    return KEYGLOO_MOUSE_SYNC_INJECTION_ONLY != 0;
}

inline bool em_memory_patch_enabled() {
    return !KEYGLOO_MOUSE_SYNC_INJECTION_ONLY;
}

static constexpr uint32_t TOOL_LOCATOR_LO = 0x103C8;
static constexpr int QD_TOOL = 4;
static constexpr int EM_TOOL = 6;
static constexpr uint32_t QD_MASTER_SCB = 0x08;
static constexpr uint32_t EM_MOUSE_X_LO = 0x047C;
static constexpr uint32_t EM_MOUSE_X_HI = 0x057C;
static constexpr uint32_t EM_MOUSE_Y_LO = 0x04FC;
static constexpr uint32_t EM_MOUSE_Y_HI = 0x05FC;
static constexpr uint32_t EM_MOUSE_X_LO_BANK = 0x10190;
static constexpr uint32_t EM_MOUSE_X_HI_BANK = 0x10192;
static constexpr uint32_t EM_MOUSE_Y_LO_BANK = 0x10191;
static constexpr uint32_t EM_MOUSE_Y_HI_BANK = 0x10193;
static constexpr uint16_t SHR_SCB_LINE0_CPU = 0x9D00;
static constexpr int MOTION_CHUNK_MAX = 63;

inline int clamp_int(int value, int lo, int hi) {
    return std::max(lo, std::min(value, hi));
}

inline uint8_t read_megaii_linear(MMU_II *megaii, uint32_t addr) {
    return megaii->get_memory_base()[addr & 0x1FFFF];
}

inline uint8_t read_shr_scb_line0(computer_t *computer) {
    if (!computer || !computer->mmu) {
        return 0x80; // treat as 640 so we do not half-scale
    }
    // CPU $E1/9D00. With C029 SHR/linearize the Mega II aux window is
    // interleaved ($2000/$6000); raw 0x19D00 is a pixel byte, not the SCB
    // (#170). Same mapping as VideoScannerIIgs / generate_shr.
    uint16_t phys = SHR_SCB_LINE0_CPU;
    if (computer->cpu && computer->cpu->mmu && computer->cpu->mmu->is_aux_linear()) {
        phys = iigs_aux_linear_to_phys(SHR_SCB_LINE0_CPU);
    }
    return read_megaii_linear(computer->mmu, 0x10000u | phys);
}

// $E1/03C8 points to the system tool work areas table in fast RAM.
// Each four-byte entry starts with the tool's bank-zero direct page.
// Read physical RAM without touching guest I/O or changing CPU timing.
inline uint16_t tool_direct_page(computer_t *computer, unsigned tool) {
    if (!computer || !computer->mmu || !computer->cpu || !computer->cpu->mmu) return 0;
    const auto *locator = computer->mmu->get_memory_base() + TOOL_LOCATOR_LO;
    const uint32_t table = locator[0] | (locator[1] << 8) | (locator[2] << 16);
    MMU *fpi = computer->cpu->mmu;
    const uint32_t entry = table + tool * 4;
    const auto *ram = fpi->get_memory_base();
    if (!ram || table < 0x20000 || entry + 4 > fpi->get_memory_size()) return 0;
    return ram[entry] | (ram[entry + 1] << 8);
}

inline bool desktop_320_mode(computer_t *computer) {
    // QuickDraw's logical cursor width survives per-line mode changes (#269).
    const uint16_t dp = tool_direct_page(computer, QD_TOOL);
    if (dp >= 0x0200 && dp + QD_MASTER_SCB < 0xc000) {
        return (computer->cpu->mmu->get_memory_base()[dp + QD_MASTER_SCB] & 0x80) == 0;
    }

    // Without QuickDraw, recognize only standard full-screen ClampMouse
    // rectangles. A temporary restriction must not rescale the desktop.
    if (computer && computer->mmu) {
        const auto *bounds = computer->mmu->get_memory_base() + 0x102b8; // $E1/02B8
        const auto word = [bounds](int i) { return bounds[i] | (bounds[i + 1] << 8); };
        if (word(0) == 0 && word(2) == 0 && word(6) == 199) {
            if (word(4) == 319) return true;
            if (word(4) == 639) return false;
        }
    }
    return (read_shr_scb_line0(computer) & 0x80) == 0;
}

inline void read_em_mouse_pos(MMU_II *mmu, int &x, int &y, bool rom03) {
    // ROM 03 / GS/OS 6.0.1: Event Manager keeps the live cursor in the
    // $E1/0190-0193 bank globals; the $E0 text-page screen holes ($047C/...)
    // stay 0. Reading the holes stuck closed-loop feedback at (0,0).
    // ROM 01: the holes are the working copy — bank globals are not the
    // right feedback source there.
    const uint32_t x_lo_addr = rom03 ? EM_MOUSE_X_LO_BANK : EM_MOUSE_X_LO;
    const uint32_t x_hi_addr = rom03 ? EM_MOUSE_X_HI_BANK : EM_MOUSE_X_HI;
    const uint32_t y_lo_addr = rom03 ? EM_MOUSE_Y_LO_BANK : EM_MOUSE_Y_LO;
    const uint32_t y_hi_addr = rom03 ? EM_MOUSE_Y_HI_BANK : EM_MOUSE_Y_HI;
    uint8_t x_lo = read_megaii_linear(mmu, x_lo_addr);
    uint8_t x_hi = read_megaii_linear(mmu, x_hi_addr);
    uint8_t y_lo = read_megaii_linear(mmu, y_lo_addr);
    uint8_t y_hi = read_megaii_linear(mmu, y_hi_addr);
    x = x_lo | (x_hi << 8);
    y = y_lo | (y_hi << 8);
}

inline bool em_mouse_pos_from_bank_globals(computer_t *computer) {
    return computer && computer->platform &&
        computer->platform->id == PLATFORM_APPLE_IIGS_ROM3;
}

inline void write_em_axis(keygloo_state_t *kb_state, uint32_t lo, uint32_t hi,
        uint32_t bank_lo, uint32_t bank_hi, int value) {
    if (!em_memory_patch_enabled()) {
        return;
    }
    if (!kb_state || !kb_state->mmu || !kb_state->computer || !kb_state->computer->cpu ||
        !kb_state->computer->cpu->mmu) {
        return;
    }

    uint8_t byte_lo = static_cast<uint8_t>(value & 0xFF);
    uint8_t byte_hi = static_cast<uint8_t>((value >> 8) & 0xFF);
    MMU_II *megaii = kb_state->mmu;
    megaii->get_memory_base()[lo & 0x1FFFF] = byte_lo;
    megaii->get_memory_base()[hi & 0x1FFFF] = byte_hi;

    MMU *fpi = kb_state->computer->cpu->mmu;
    fpi->write(lo, byte_lo);
    fpi->write(hi, byte_hi);
    fpi->write(bank_lo, byte_lo);
    fpi->write(bank_hi, byte_hi);
}

inline const SDL_FRect &guest_content_rect(video_system_t *vs) {
    if (vs && vs->content.w > 0.0f && vs->content.h > 0.0f) {
        return vs->content;
    }
    return vs->target;
}

inline bool render_point_in_guest_content(video_system_t *vs, float rx, float ry) {
    const SDL_FRect &content = guest_content_rect(vs);
    if (content.w <= 0.0f || content.h <= 0.0f) {
        return false;
    }
    return rx >= content.x && rx < (content.x + content.w) &&
        ry >= content.y && ry < (content.y + content.h);
}

inline void host_to_a2(computer_t *computer, float render_x, float render_y, int &ax, int &ay) {
    video_system_t *vs = computer->video_system;
    const SDL_FRect &content = guest_content_rect(vs);

    float norm_x = 0.0f;
    float norm_y = 0.0f;
    if (content.w > 0.0f) {
        norm_x = (render_x - content.x) / content.w;
    }
    if (content.h > 0.0f) {
        norm_y = (render_y - content.y) / content.h;
    }

    int px = (int)std::lround(norm_x * 639.0f);
    int py = (int)std::lround(norm_y * 399.0f);
    px = clamp_int(px, 0, 639);
    py = clamp_int(py, 0, 399);
    ay = py >> 1;
    ax = px;
    if (desktop_320_mode(computer)) {
        ax = ax >> 1;
    }
}

// Inverse of host_to_a2: Event Manager / SHR pixel → window coordinates.
// Lands on the center of the rounding bin so a following host_to_a2 round-trips.
inline bool a2_to_window(computer_t *computer, int ax, int ay, float &wx, float &wy) {
    if (!computer || !computer->video_system) {
        return false;
    }
    video_system_t *vs = computer->video_system;
    const SDL_FRect &content = guest_content_rect(vs);
    if (content.w <= 0.0f || content.h <= 0.0f) {
        return false;
    }

    const float px = desktop_320_mode(computer)
        ? static_cast<float>(ax) * 2.0f + 0.5f
        : static_cast<float>(ax);
    const float py = static_cast<float>(ay) * 2.0f + 0.5f;
    const float norm_x = std::clamp(px / 639.0f, 0.0f, 1.0f);
    const float norm_y = std::clamp(py / 399.0f, 0.0f, 1.0f);
    const float rx = content.x + norm_x * content.w;
    const float ry = content.y + norm_y * content.h;
    wx = rx;
    wy = ry;
    if (vs->renderer) {
        SDL_RenderCoordinatesToWindow(vs->renderer, rx, ry, &wx, &wy);
    }
    return true;
}

inline void window_to_render_coords(video_system_t *vs, float wx, float wy, float &rx, float &ry) {
    rx = wx;
    ry = wy;
    if (vs && vs->renderer) {
        SDL_RenderCoordinatesFromWindow(vs->renderer, wx, wy, &rx, &ry);
    }
}

inline std::vector<MotionChunk> split_motion_delta(int dx, int dy) {
    std::vector<MotionChunk> chunks;
    while (dx != 0 || dy != 0) {
        int chunk_dx = dx;
        int chunk_dy = dy;
        if (chunk_dx > MOTION_CHUNK_MAX) {
            chunk_dx = MOTION_CHUNK_MAX;
        } else if (chunk_dx < -MOTION_CHUNK_MAX) {
            chunk_dx = -MOTION_CHUNK_MAX;
        }
        if (chunk_dy > MOTION_CHUNK_MAX) {
            chunk_dy = MOTION_CHUNK_MAX;
        } else if (chunk_dy < -MOTION_CHUNK_MAX) {
            chunk_dy = -MOTION_CHUNK_MAX;
        }
        chunks.push_back({chunk_dx, chunk_dy});
        dx -= chunk_dx;
        dy -= chunk_dy;
    }
    return chunks;
}

// TODO: this is accessing via mmu->read(), which will probably work here, however, there
// is potential for side effects if we're not careful, so should modify this to have
// direct access to SHR status. OR, maybe we can look into the IIgs for quickdraw active also?
inline bool shr_active(keygloo_state_t *kb_state) {
    if (!kb_state || !kb_state->mmu) {
        return false;
    }
    // C029 NEWVIDEO bit 7: Super Hi-Res display. Mega II hosts both the
    // display and MMU_IIgs handlers for this register.
    return (kb_state->mmu->read(0xC029) & 0x80) != 0;
}

inline bool compute_em_active(keygloo_state_t *kb_state) {
    if (!kb_state->mmu || !kb_state->computer || !kb_state->computer->cpu ||
        !kb_state->computer->cpu->mmu) {
        return false;
    }

    bool active = tool_direct_page(kb_state->computer, EM_TOOL) != 0;

    // GNO/ME starts Event Manager without the SHR desktop. Targeting —
    // including hiding the host cursor for the guest pointer — is only
    // meaningful while Super Hi-Res is on.
    if (active && !shr_active(kb_state)) {
        active = false;
    }

    if (kb_state->computer->video_system &&
        kb_state->computer->video_system->mouse_captured) {
        active = false;
    }

    return active;
}

} // namespace keygloo_mouse_sync

inline KeyGloo::~KeyGloo() = default;

inline void KeyGloo::set_host_context(keygloo_state_t *ctx) {
    host_ctx = ctx;
}

inline void KeyGloo::detect_and_update_em_active() {
    if (!host_ctx) {
        return;
    }

    bool prev = em_active;
    bool new_active = keygloo_mouse_sync::compute_em_active(host_ctx);
        if (new_active != prev) {
        printf("KeyGloo: Event Manager %s\n", new_active ? "active" : "inactive");
        if (new_active) {
            if (keygloo_mouse_sync::closed_loop_enabled()) {
                // Closed-loop stepper reads live EM position each frame; just
                // clear any stale stepper state on activation.
                pending_target = false;
                step_outstanding = false;
                stale_frames = 0;
                printf("KeyGloo: EM sync closed-loop injection (no MMU coordinate patches)\n");
            } else {
                seed_reported_from_em();
            }
        } else {
            reported_valid = false;
            motion_queue.clear();
            pending_target = false;
            step_outstanding = false;
            stale_frames = 0;
            em_forwarded_buttons = 0;
            restore_em_host_cursor();
        }
    }
    em_active = new_active;
}

inline void KeyGloo::seed_reported_from_em() {
    if (!host_ctx) {
        return;
    }
    keygloo_mouse_sync::read_em_mouse_pos(
        host_ctx->mmu, reported_x, reported_y,
        keygloo_mouse_sync::em_mouse_pos_from_bank_globals(host_ctx->computer));
    reported_valid = true;
    motion_queue.clear();
    if (keygloo_mouse_sync::sync_trace_enabled()) {
        printf("KeyGloo sync: seed reported (%d,%d)\n", reported_x, reported_y);
    }
}


inline void KeyGloo::step_em_closed_loop() {
    if (!keygloo_mouse_sync::closed_loop_enabled()) {
        return;
    }
    if (!host_ctx || !em_active || !pending_target || !adb_mouse) {
        return;
    }

    static constexpr int DEADBAND = 1;
    static constexpr int STALE_LIMIT = 4;

    int ex = 0;
    int ey = 0;
    keygloo_mouse_sync::read_em_mouse_pos(
        host_ctx->mmu, ex, ey,
        keygloo_mouse_sync::em_mouse_pos_from_bank_globals(host_ctx->computer));

    // Converged: within the deadband of the target, stop stepping.
    if (std::abs(target_x - ex) <= DEADBAND && std::abs(target_y - ey) <= DEADBAND) {
        pending_target = false;
        step_outstanding = false;
        stale_frames = 0;
        return;
    }

    // The previous injected event has not been fully read by the guest yet.
    if (mouse_data_full) {
        return;
    }

    // Wait for the guest EM to actually post the previous step before injecting
    // again, otherwise we would over-inject against a stale position (overshoot).
    if (step_outstanding && ex == em_snapshot_x && ey == em_snapshot_y) {
        stale_frames++;
        if (stale_frames < STALE_LIMIT) {
            return;
        }
        // Gave up waiting: assume the step was dropped/no-op and re-inject.
    }

    int dx = keygloo_mouse_sync::clamp_int(target_x - ex,
        -keygloo_mouse_sync::MOTION_CHUNK_MAX, keygloo_mouse_sync::MOTION_CHUNK_MAX);
    int dy = keygloo_mouse_sync::clamp_int(target_y - ey,
        -keygloo_mouse_sync::MOTION_CHUNK_MAX, keygloo_mouse_sync::MOTION_CHUNK_MAX);
    if (dx == 0 && dy == 0) {
        pending_target = false;
        step_outstanding = false;
        stale_frames = 0;
        return;
    }

    em_snapshot_x = ex;
    em_snapshot_y = ey;
    stale_frames = 0;
    step_outstanding = true;

    if (!adb_mouse->inject_relative_motion(dx, dy)) {
        step_outstanding = false;
        return;
    }
    deliver_mouse_reg0();

    if (keygloo_mouse_sync::sync_trace_enabled()) {
        printf("KeyGloo sync: closed-loop step EM (%d,%d) target (%d,%d) inject (%d,%d)\n",
            ex, ey, target_x, target_y, dx, dy);
    }
}

inline void KeyGloo::deliver_mouse_reg0() {
    ADB_Register reg;
    adb_host->talk(0x03, 0b11, 0, reg);
    mouse_data[0] = reg.data[1];
    mouse_data[1] = reg.data[0];
    mouse_data_full = true;
    mouse_x_available = MOUSE_X;
    update_interrupt_status();
}

inline void KeyGloo::drain_motion_queue() {
    if (mouse_data_full || motion_queue.empty() || !adb_mouse) {
        return;
    }

    MotionChunk chunk = motion_queue.front();
    motion_queue.erase(motion_queue.begin());

    if (!adb_mouse->inject_relative_motion(chunk.dx, chunk.dy)) {
        return;
    }
    pending_dx = chunk.dx;
    pending_dy = chunk.dy;
    deliver_mouse_reg0();
    if (keygloo_mouse_sync::sync_trace_enabled()) {
        printf("KeyGloo sync: inject chunk (%d,%d) queue_remain=%zu mouse_data=(%02X,%02X)\n",
            chunk.dx, chunk.dy, motion_queue.size(), mouse_data[0], mouse_data[1]);
    }
}

inline void KeyGloo::restore_em_host_cursor() {
    if (em_host_cursor_hidden) {
        SDL_ShowCursor();
        em_host_cursor_hidden = false;
    }
}

inline void KeyGloo::update_em_host_cursor(float wx, float wy) {
    if (!host_ctx) {
        restore_em_host_cursor();
        return;
    }

    video_system_t *vs = host_ctx->computer->video_system;
    if (vs->osd_control_panel_open) {
        restore_em_host_cursor();
        return;
    }

    if (!em_active) {
        restore_em_host_cursor();
        return;
    }

    // SDL_HideCursor is process-wide, and SDL_GetMouseState reports position
    // relative to whichever window has mouse focus. A pointer over the
    // debugger (or any other window) must not be treated as guest content.
    if (SDL_GetMouseFocus() != vs->window) {
        restore_em_host_cursor();
        return;
    }

    float rx = wx;
    float ry = wy;
    keygloo_mouse_sync::window_to_render_coords(vs, wx, wy, rx, ry);
    const bool inside = keygloo_mouse_sync::render_point_in_guest_content(vs, rx, ry);

    if (inside && !em_host_cursor_hidden) {
        SDL_HideCursor();
        em_host_cursor_hidden = true;
    } else if (!inside && em_host_cursor_hidden) {
        SDL_ShowCursor();
        em_host_cursor_hidden = false;
    }
}

inline bool KeyGloo::em_mouse_button_should_deliver(const SDL_Event &event) {
    if (!host_ctx || !host_ctx->computer || !host_ctx->computer->video_system) {
        return true;
    }

    video_system_t *vs = host_ctx->computer->video_system;
    float rx = event.button.x;
    float ry = event.button.y;
    keygloo_mouse_sync::window_to_render_coords(vs, event.button.x, event.button.y, rx, ry);
    const bool inside = keygloo_mouse_sync::render_point_in_guest_content(vs, rx, ry);
    const uint8_t bit = static_cast<uint8_t>(1u << event.button.button);

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (!inside) {
            return false;
        }
        em_forwarded_buttons |= bit;
        return true;
    }

    // Button-up: still deliver if the matching press was accepted inside the
    // content area, so a drag that leaves the guest cannot stick the button.
    if (!inside && (em_forwarded_buttons & bit) == 0) {
        return false;
    }
    em_forwarded_buttons &= static_cast<uint8_t>(~bit);
    return true;
}

inline void KeyGloo::handle_em_mouse_motion(float wx, float wy) {
    if (!host_ctx) {
        return;
    }

    update_em_host_cursor(wx, wy);

    video_system_t *vs = host_ctx->computer->video_system;

    float rx = wx;
    float ry = wy;
    keygloo_mouse_sync::window_to_render_coords(vs, wx, wy, rx, ry);

    if (!keygloo_mouse_sync::render_point_in_guest_content(vs, rx, ry)) {
        if (keygloo_mouse_sync::sync_trace_enabled()) {
            const SDL_FRect &content = keygloo_mouse_sync::guest_content_rect(vs);
            printf("KeyGloo sync: SDL window (%.0f,%.0f) render (%.0f,%.0f) outside content "
                "(%.0f,%.0f %.0fx%.0f)\n",
                wx, wy, rx, ry, content.x, content.y, content.w, content.h);
        }
        return;
    }

    keygloo_mouse_sync::host_to_a2(host_ctx->computer, rx, ry, target_x, target_y);

    if (keygloo_mouse_sync::closed_loop_enabled()) {
        // Closed-loop mode only records the target here; the per-frame stepper
        // (step_em_closed_loop) reads the guest's live EM position and injects.
        pending_target = true;
        if (keygloo_mouse_sync::sync_trace_enabled()) {
            printf("KeyGloo sync: closed-loop target (%d,%d) from SDL (%.0f,%.0f) line0=%02X desktop=%s\n",
                target_x, target_y, wx, wy,
                keygloo_mouse_sync::read_shr_scb_line0(host_ctx->computer),
                keygloo_mouse_sync::desktop_320_mode(host_ctx->computer) ? "320" : "640");
        }
        return;
    }

    if (mouse_data_full) {
        if (keygloo_mouse_sync::sync_trace_enabled()) {
            printf("KeyGloo sync: SDL window (%.0f,%.0f) render (%.0f,%.0f) "
                "target (%d,%d) pending guest read\n",
                wx, wy, rx, ry, target_x, target_y);
        }
        return;
    }

    if (!reported_valid) {
        seed_reported_from_em();
    }

    int total_dx = target_x - reported_x;
    int total_dy = target_y - reported_y;
    if (total_dx == 0 && total_dy == 0) {
        motion_queue.clear();
        return;
    }

    motion_queue = keygloo_mouse_sync::split_motion_delta(total_dx, total_dy);

    if (keygloo_mouse_sync::sync_trace_enabled()) {
        const SDL_FRect &content = keygloo_mouse_sync::guest_content_rect(vs);
        printf("KeyGloo sync: SDL window (%.0f,%.0f) render (%.0f,%.0f) content (%.0f,%.0f %.0fx%.0f) "
            "A2 target (%d,%d) reported (%d,%d) delta (%d,%d) chunks=%zu:",
            wx, wy, rx, ry, content.x, content.y, content.w, content.h,
            target_x, target_y, reported_x, reported_y, total_dx, total_dy, motion_queue.size());
        for (size_t i = 0; i < motion_queue.size(); i++) {
            printf(" (%d,%d)", motion_queue[i].dx, motion_queue[i].dy);
        }
        printf("\n");
    }

    drain_motion_queue();
}

inline uint8_t KeyGloo::read_mouse_data() {
    const bool closed_loop = keygloo_mouse_sync::closed_loop_enabled();

    if (mouse_x_available == MOUSE_Y) {
        mouse_data_full = false;
        mouse_x_available = MOUSE_X;
        update_interrupt_status();

        return mouse_data[0];
    }

    mouse_x_available = MOUSE_Y;
    update_interrupt_status();
    return mouse_data[1];
}
