/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * 65816 CPU performance harness.
 *
 * Payload is the snes-tests cputest suite with SNES PPU/display code
 * stripped (apps/cpuperftest/payload). One warmup, then N timed runs.
 * Prints each run's score and its delta from the mean MHz, then the
 * average and sample standard deviation (n-1) across timed runs.
 *
 *   ./build/cpuperftest [--runs N] [--warmup N] [--repeat N] [--rom PATH]
 */

#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "mmus/mmu.hpp"
#include "NClock.hpp"
#include "memoryspecs.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

uint64_t debug_level = 0;

namespace {

constexpr uint32_t kMemBytes = 16u * 1024u * 1024u;
constexpr uint32_t kLoromBankBytes = 0x8000;
constexpr uint8_t kOpMVP = 0x44;
constexpr uint8_t kOpMVN = 0x54;
constexpr uint8_t kPassMagic0 = 0xA5;
constexpr uint8_t kPassMagic1 = 0x5A;
constexpr uint64_t kInsnCap = 2'000'000'000ull;

#ifndef CPUPERFTEST_DEFAULT_ROM
#define CPUPERFTEST_DEFAULT_ROM ""
#endif

struct Options {
    int runs = 5;
    int warmup = 1;
    int repeat = 100;
    std::string rom_path = CPUPERFTEST_DEFAULT_ROM;
};

enum class Outcome { Pass, Fail, Cap };

struct RunScore {
    Outcome outcome = Outcome::Fail;
    uint32_t pc = 0;
    uint16_t test_num = 0;
    uint64_t cycles = 0;
    uint64_t insns = 0;
    double ns = 0;
};

static void usage(const char *argv0) {
    std::fprintf(stderr,
                 "usage: %s [--runs N] [--warmup N] [--repeat N] [--rom PATH]\n"
                 "  --runs    timed runs (default 5)\n"
                 "  --warmup  untimed warmup runs (default 1)\n"
                 "  --repeat  payload iterations per run (default 100)\n",
                 argv0);
}

static bool parse_args(int argc, char **argv, Options *opt) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        auto need = [&](const char *flag) -> const char * {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s requires a value\n", flag);
                return nullptr;
            }
            return argv[++i];
        };
        if (std::strcmp(a, "--runs") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->runs = std::atoi(v);
        } else if (std::strcmp(a, "--warmup") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->warmup = std::atoi(v);
        } else if (std::strcmp(a, "--repeat") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->repeat = std::atoi(v);
        } else if (std::strcmp(a, "--rom") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->rom_path = v;
        } else if (std::strcmp(a, "-h") == 0 || std::strcmp(a, "--help") == 0) {
            usage(argv[0]);
            return false;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", a);
            usage(argv[0]);
            return false;
        }
    }
    if (opt->runs < 1) {
        std::fprintf(stderr, "--runs must be >= 1\n");
        return false;
    }
    if (opt->warmup < 0) {
        std::fprintf(stderr, "--warmup must be >= 0\n");
        return false;
    }
    if (opt->repeat < 1) {
        std::fprintf(stderr, "--repeat must be >= 1\n");
        return false;
    }
    if (opt->rom_path.empty()) {
        std::fprintf(stderr, "no ROM path (pass --rom)\n");
        return false;
    }
    return true;
}

static std::vector<uint8_t> load_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "failed to open ROM %s\n", path.c_str());
        return {};
    }
    in.seekg(0, std::ios::end);
    const auto n = static_cast<size_t>(in.tellg());
    in.seekg(0);
    std::vector<uint8_t> buf(n);
    in.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(n));
    if (!in) {
        std::fprintf(stderr, "failed to read ROM %s\n", path.c_str());
        return {};
    }
    return buf;
}

static void install_lorom(uint8_t *memory, const std::vector<uint8_t> &rom) {
    const size_t banks = rom.size() / kLoromBankBytes;
    for (size_t bank = 0; bank < banks; bank++) {
        std::memcpy(memory + bank * 0x10000u + 0x8000u, rom.data() + bank * kLoromBankBytes,
                    kLoromBankBytes);
    }
}

static bool passed(const uint8_t *memory) {
    return memory[0] == kPassMagic0 && memory[1] == kPassMagic1;
}

static uint16_t read_test_num(const uint8_t *memory) {
    return static_cast<uint16_t>(memory[0x10] | (memory[0x11] << 8));
}

static const char *outcome_name(Outcome o) {
    switch (o) {
    case Outcome::Pass:
        return "ok";
    case Outcome::Fail:
        return "FAIL";
    case Outcome::Cap:
        return "CAP";
    }
    return "?";
}

static double mhz_of(const RunScore &s) {
    if (s.ns <= 0.0 || s.cycles == 0) {
        return 0.0;
    }
    return (static_cast<double>(s.cycles) / s.ns) * 1000.0;
}

static double ns_per_cyc(const RunScore &s) {
    if (s.cycles == 0) {
        return 0.0;
    }
    return s.ns / static_cast<double>(s.cycles);
}

static double mean_of(const std::vector<double> &xs) {
    double acc = 0;
    for (double x : xs) {
        acc += x;
    }
    return acc / static_cast<double>(xs.size());
}

static double sample_stddev(const std::vector<double> &xs, double mean) {
    if (xs.size() < 2) {
        return 0.0;
    }
    double acc = 0;
    for (double x : xs) {
        const double d = x - mean;
        acc += d * d;
    }
    return std::sqrt(acc / static_cast<double>(xs.size() - 1));
}

struct Harness {
    std::unique_ptr<uint8_t[]> memory;
    std::unique_ptr<MMU> mmu;
    std::unique_ptr<NClock> clock;
    std::unique_ptr<cpu_state> cpu;
    std::vector<uint8_t> rom;

    Harness() : memory(new uint8_t[kMemBytes]()) {
        const page_t pages = kMemBytes / GS2_PAGE_SIZE;
        mmu = std::make_unique<MMU>(pages, GS2_PAGE_SIZE);
        for (page_t page = 0; page < pages; page++) {
            mmu->map_page_both(page, memory.get() + page * GS2_PAGE_SIZE, "RAM");
        }
        clock = std::make_unique<NClock>();
        cpu = std::make_unique<cpu_state>(PROCESSOR_65816, 1);
        cpu->cpun = createCPU(PROCESSOR_65816, clock.get());
        if (!cpu->cpun) {
            std::fprintf(stderr, "createCPU(65816) failed\n");
            std::exit(1);
        }
        cpu->core = cpu->cpun.get();
        cpu->set_mmu(mmu.get());
        cpu->trace = false;
        cpu->set_processor(PROCESSOR_65816);
    }

    void reload() {
        uint8_t *mem = memory.get();
        // Tests write bank-0 RAM, WRAM, and LoROM. Skip a 16MB memset.
        for (int bank = 0; bank < 8; bank++) {
            std::memset(mem + static_cast<size_t>(bank) * 0x10000u, 0, 0x8000);
        }
        std::memset(mem + 0x7E0000u, 0, 0x20000);
        install_lorom(mem, rom);
        cpu->reset();
    }

    Outcome execute_until_halt(uint64_t *insns) {
        while (*insns < kInsnCap) {
            const uint32_t opc = cpu->full_pc & 0x00FFFFFFu;
            const uint8_t op = memory[opc];
            cpu->core->execute_next(cpu.get());
            (*insns)++;

            if (cpu->clock_stopped) {
                return passed(memory.get()) ? Outcome::Pass : Outcome::Fail;
            }
            const uint32_t pc = cpu->full_pc & 0x00FFFFFFu;
            if (pc == opc && op != kOpMVN && op != kOpMVP) {
                return passed(memory.get()) ? Outcome::Pass : Outcome::Fail;
            }
        }
        return Outcome::Cap;
    }

    RunScore run_once(int repeat) {
        RunScore s;
        uint64_t insns = 0;
        double ns = 0;
        uint64_t cycles = 0;
        for (int i = 0; i < repeat; i++) {
            reload();
            const uint64_t c0 = clock->get_cycles();
            const auto t0 = std::chrono::steady_clock::now();
            s.outcome = execute_until_halt(&insns);
            const auto t1 = std::chrono::steady_clock::now();
            ns += std::chrono::duration<double, std::nano>(t1 - t0).count();
            cycles += clock->get_cycles() - c0;
            if (s.outcome != Outcome::Pass) {
                break;
            }
        }
        s.ns = ns;
        s.cycles = cycles;
        s.insns = insns;
        s.pc = cpu->full_pc & 0x00FFFFFFu;
        s.test_num = read_test_num(memory.get());
        return s;
    }
};

static void print_run(const char *label, const RunScore &s, const double *mhz_mean) {
    const double ns_c = ns_per_cyc(s);
    const double mhz = mhz_of(s);
    std::printf("run %-7s  %-4s  %10.3f ms  %12llu cyc  %8.3f ns/cyc  %8.3f MHz", label,
                outcome_name(s.outcome), s.ns / 1.0e6, static_cast<unsigned long long>(s.cycles),
                ns_c, mhz);
    if (mhz_mean) {
        std::printf("  %+.3f", mhz - *mhz_mean);
    }
    if (s.outcome != Outcome::Pass) {
        std::printf("  pc=%06X test=%04X", s.pc, s.test_num);
    }
    std::printf("\n");
}

} // namespace

int main(int argc, char **argv) {
    Options opt;
    if (!parse_args(argc, argv, &opt)) {
        return 2;
    }

    Harness h;
    h.rom = load_file(opt.rom_path);
    if (h.rom.empty()) {
        return 1;
    }
    if (h.rom.size() % kLoromBankBytes != 0) {
        std::fprintf(stderr, "ROM size %zu is not a multiple of 32K\n", h.rom.size());
        return 1;
    }

    std::printf("65816 CPU performance  payload %s  (%zu bytes, %zu LoROM banks)\n",
                opt.rom_path.c_str(), h.rom.size(), h.rom.size() / kLoromBankBytes);
    std::printf("warmup %d, timed runs %d, repeat %d  (cpu->trace off, no SNES display)\n",
                opt.warmup, opt.runs, opt.repeat);
    std::printf("TraceRequested::trace_enabled = %d\n",
                TraceRequested::trace_enabled ? 1 : 0);

    for (int i = 0; i < opt.warmup; i++) {
        const RunScore s = h.run_once(opt.repeat);
        char label[16];
        std::snprintf(label, sizeof(label), "warmup");
        print_run(label, s, nullptr);
        if (s.outcome != Outcome::Pass) {
            std::fprintf(stderr, "warmup did not pass; aborting\n");
            return 1;
        }
    }

    std::vector<RunScore> scores;
    scores.reserve(static_cast<size_t>(opt.runs));
    for (int i = 0; i < opt.runs; i++) {
        const RunScore s = h.run_once(opt.repeat);
        scores.push_back(s);
        if (s.outcome != Outcome::Pass) {
            char label[16];
            std::snprintf(label, sizeof(label), "%d", i + 1);
            print_run(label, s, nullptr);
            std::fprintf(stderr, "run %d did not pass; aborting\n", i + 1);
            return 1;
        }
    }

    std::vector<double> ms, nsc, mhz;
    ms.reserve(scores.size());
    nsc.reserve(scores.size());
    mhz.reserve(scores.size());
    for (const RunScore &s : scores) {
        ms.push_back(s.ns / 1.0e6);
        nsc.push_back(ns_per_cyc(s));
        mhz.push_back(mhz_of(s));
    }
    const double mean_ms = mean_of(ms);
    const double mean_nsc = mean_of(nsc);
    const double mean_mhz = mean_of(mhz);
    const double sd_ms = sample_stddev(ms, mean_ms);
    const double sd_nsc = sample_stddev(nsc, mean_nsc);
    const double sd_mhz = sample_stddev(mhz, mean_mhz);

    std::printf("\n");
    std::printf("%-12s  %-4s  %10s    %12s  %8s        %8s   delta MHz\n", "run", "stat", "duration",
                "cycles", "ns/cyc", "MHz");
    for (size_t i = 0; i < scores.size(); i++) {
        char label[16];
        std::snprintf(label, sizeof(label), "%zu", i + 1);
        print_run(label, scores[i], &mean_mhz);
    }

    const uint64_t cycles0 = scores.front().cycles;
    bool cycles_match = true;
    for (const RunScore &s : scores) {
        if (s.cycles != cycles0) {
            cycles_match = false;
            break;
        }
    }
    std::printf("\n");
    std::printf("last test_num %04X  cycles %llu  %s\n", scores.front().test_num,
                static_cast<unsigned long long>(cycles0),
                cycles_match ? "identical across runs" : "WARNING: cycle counts differ");
    std::printf("average   %10.3f ms                  %8.3f ns/cyc  %8.3f MHz\n", mean_ms, mean_nsc,
                mean_mhz);
    std::printf("stddev    %10.3f ms                  %8.3f ns/cyc  %8.3f MHz\n", sd_ms, sd_nsc,
                sd_mhz);
    return 0;
}
