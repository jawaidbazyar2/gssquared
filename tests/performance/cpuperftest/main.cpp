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
 * stripped (tests/performance/cpuperftest/payload). One warmup, then N timed runs.
 * Prints each run's score and its delta from the mean MHz, then the
 * average and sample standard deviation (n-1) across timed runs, and
 * appends a summary line to the persistent log file.
 *
 *   ./build/cpuperftest [options] <description>
 *   ./build/cpuperftest [--runs N] [--warmup N] [--repeat N] [--rom PATH] [--log PATH] -m <description>
 */

#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "mmus/mmu.hpp"
#include "NClock.hpp"
#include "memoryspecs.hpp"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

uint64_t debug_level = 0;

extern std::unique_ptr<BaseCPU> create65816_traced(NClock *clock);
extern std::unique_ptr<BaseCPU> create65816_untraced(NClock *clock);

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

constexpr const char *kDefaultLogPath = "/Users/bazyar/Documents/cpuperftest.log";

struct Options {
    int runs = 5;
    int warmup = 1;
    int repeat = 100;
    int batch = 128;
    std::string rom_path = CPUPERFTEST_DEFAULT_ROM;
    std::string log_path = kDefaultLogPath;
    std::string description;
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

static std::string sanitize_description(const std::string &raw) {
    std::string s;
    s.reserve(raw.size());
    for (unsigned char ch : raw) {
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            s.push_back(' ');
        } else {
            s.push_back(static_cast<char>(ch));
        }
    }
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        start++;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        end--;
    }
    return s.substr(start, end - start);
}

static void usage(const char *argv0) {
    std::fprintf(stderr,
                 "usage: %s [options] <description>\n"
                 "       %s [options] -m <description>\n"
                 "  -m, --desc TEXT   short description of what is being tested (required)\n"
                 "  --runs N          timed runs (default 5)\n"
                 "  --warmup N        untimed warmup runs (default 1)\n"
                 "  --repeat N        payload iterations per run (default 100)\n"
                 "  --batch N         instructions per execute_batch call (default 64; 1 uses execute_next)\n"
                 "  --rom PATH        path to test ROM\n"
                 "  --log PATH        persistent log file (default %s)\n",
                 argv0, argv0, kDefaultLogPath);
}

static bool parse_args(int argc, char **argv, Options *opt) {
    bool has_desc = false;
    bool positional_only = false;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        auto need = [&](const char *flag) -> const char * {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s requires a value\n", flag);
                return nullptr;
            }
            return argv[++i];
        };
        if (!positional_only && std::strcmp(a, "--") == 0) {
            positional_only = true;
            continue;
        }
        if (!positional_only && std::strcmp(a, "--runs") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->runs = std::atoi(v);
        } else if (!positional_only && std::strcmp(a, "--warmup") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->warmup = std::atoi(v);
        } else if (!positional_only && std::strcmp(a, "--repeat") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->repeat = std::atoi(v);
        } else if (!positional_only && std::strcmp(a, "--batch") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->batch = std::atoi(v);
        } else if (!positional_only && std::strcmp(a, "--rom") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->rom_path = v;
        } else if (!positional_only && std::strcmp(a, "--log") == 0) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            opt->log_path = v;
        } else if (!positional_only &&
                   (std::strcmp(a, "-m") == 0 || std::strcmp(a, "--desc") == 0 ||
                    std::strcmp(a, "--description") == 0)) {
            const char *v = need(a);
            if (!v) {
                return false;
            }
            if (has_desc) {
                std::fprintf(stderr, "description specified more than once\n");
                usage(argv[0]);
                return false;
            }
            opt->description = sanitize_description(v);
            has_desc = true;
        } else if (!positional_only && (std::strcmp(a, "-h") == 0 || std::strcmp(a, "--help") == 0)) {
            usage(argv[0]);
            return false;
        } else if (!positional_only && a[0] == '-') {
            std::fprintf(stderr, "unknown argument: %s\n", a);
            usage(argv[0]);
            return false;
        } else {
            if (has_desc) {
                std::fprintf(stderr, "unexpected extra argument: %s (quote multi-word descriptions)\n", a);
                usage(argv[0]);
                return false;
            }
            opt->description = sanitize_description(a);
            has_desc = true;
        }
    }
    if (!has_desc || opt->description.empty()) {
        std::fprintf(stderr, "a non-empty short description is required\n");
        usage(argv[0]);
        return false;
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
    if (opt->batch < 1) {
        std::fprintf(stderr, "--batch must be >= 1\n");
        return false;
    }
    if (opt->rom_path.empty()) {
        std::fprintf(stderr, "no ROM path (pass --rom)\n");
        return false;
    }
    if (opt->log_path.empty()) {
        std::fprintf(stderr, "--log path must not be empty\n");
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
        if (!mmu->publish_flat_ram(memory.get())) {
            std::fprintf(stderr, "Unable to publish the 16 MiB CPU performance map.\n");
            std::exit(1);
        }
        clock = std::make_unique<NClock>();
        cpu = std::make_unique<cpu_state>(PROCESSOR_65816, 1);
        select_trace_variant(true);
    }

    void select_trace_variant(bool trace_enabled) {
        cpu->cpun = trace_enabled ? create65816_traced(clock.get()) : create65816_untraced(clock.get());
        if (!cpu->cpun) {
            std::fprintf(stderr, "create65816(%s) failed\n", trace_enabled ? "traced" : "untraced");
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

    Outcome execute_until_halt(uint64_t *insns, int batch_size) {
        if (batch_size <= 1) {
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

        while (*insns < kInsnCap) {
            const uint32_t opc = cpu->full_pc & 0x00FFFFFFu;
            const int executed = cpu->core->execute_batch(cpu.get(), batch_size);
            *insns += static_cast<uint64_t>(executed);

            if (cpu->clock_stopped) {
                return passed(memory.get()) ? Outcome::Pass : Outcome::Fail;
            }
            const uint32_t pc = cpu->full_pc & 0x00FFFFFFu;
            if (pc == opc) {
                const uint8_t op = memory[pc];
                if (op != kOpMVN && op != kOpMVP) {
                    cpu->core->execute_next(cpu.get());
                    (*insns)++;
                    if (cpu->clock_stopped) {
                        return passed(memory.get()) ? Outcome::Pass : Outcome::Fail;
                    }
                    if ((cpu->full_pc & 0x00FFFFFFu) == pc) {
                        return passed(memory.get()) ? Outcome::Pass : Outcome::Fail;
                    }
                }
            }
        }
        return Outcome::Cap;
    }

    RunScore run_once(int repeat, int batch_size) {
        RunScore s;
        uint64_t insns = 0;
        double ns = 0;
        uint64_t cycles = 0;
        for (int i = 0; i < repeat; i++) {
            reload();
            const uint64_t c0 = clock->get_cycles();
            const auto t0 = std::chrono::steady_clock::now();
            s.outcome = execute_until_halt(&insns, batch_size);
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

static std::string format_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &now);
#else
    localtime_r(&now, &tm_buf);
#endif
    char buf[32];
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf) == 0) {
        return "0000-00-00 00:00:00";
    }
    return buf;
}

struct SuiteResult {
    bool ok = false;
    bool trace_enabled = false;
    bool cycles_match = false;
    uint64_t cycles = 0;
    uint16_t test_num = 0;
    double mean_ms = 0;
    double sd_ms = 0;
    double mean_nsc = 0;
    double sd_nsc = 0;
    double mean_mhz = 0;
    double sd_mhz = 0;
};

static bool append_log(const Options &opt, const SuiteResult &res) {
    std::ofstream out(opt.log_path, std::ios::app | std::ios::ate);
    if (!out) {
        std::fprintf(stderr, "failed to open log file %s\n", opt.log_path.c_str());
        return false;
    }

    if (out.tellp() == std::streampos(0)) {
        out << "# timestamp         |    MHz (mean +/- sd) | ns/cyc (mean +/- sd) |       ms (mean +/- sd)  | w/r/rep/b/tr/map            |       cycles | description\n";
    }

    char cfg[48];
    std::snprintf(cfg, sizeof(cfg), "%d/%d/%d/b=%d/t=%d/map=fast", opt.warmup, opt.runs, opt.repeat,
                  opt.batch, res.trace_enabled ? 1 : 0);

    char line[512];
    std::snprintf(line, sizeof(line),
                  "%s | %8.3f +/- %7.3f | %8.3f +/- %7.3f | %10.3f +/- %8.3f | %-26s | %12llu | ",
                  format_timestamp().c_str(), res.mean_mhz, res.sd_mhz, res.mean_nsc, res.sd_nsc,
                  res.mean_ms, res.sd_ms, cfg, static_cast<unsigned long long>(res.cycles));

    out << line << opt.description;
    if (!res.cycles_match) {
        out << " [CYCLES MISMATCH]";
    }
    out << '\n';
    out.flush();
    if (!out) {
        std::fprintf(stderr, "failed to write to log file %s\n", opt.log_path.c_str());
        return false;
    }
    return true;
}

static SuiteResult run_suite(Harness &h, const Options &opt, bool trace_enabled) {
    SuiteResult res;
    res.trace_enabled = trace_enabled;
    h.select_trace_variant(trace_enabled);

    const char *variant_name = trace_enabled ? "TraceEnabled (t=1)" : "TraceDisabled (t=0)";
    std::printf("\n=== %s ===\n", variant_name);

    for (int i = 0; i < opt.warmup; i++) {
        const RunScore s = h.run_once(opt.repeat, opt.batch);
        print_run("warmup", s, nullptr);
        if (s.outcome != Outcome::Pass) {
            std::fprintf(stderr, "%s warmup did not pass; aborting\n", variant_name);
            return res;
        }
    }

    std::vector<RunScore> scores;
    scores.reserve(static_cast<size_t>(opt.runs));
    for (int i = 0; i < opt.runs; i++) {
        const RunScore s = h.run_once(opt.repeat, opt.batch);
        scores.push_back(s);
        if (s.outcome != Outcome::Pass) {
            char label[16];
            std::snprintf(label, sizeof(label), "%d", i + 1);
            print_run(label, s, nullptr);
            std::fprintf(stderr, "%s run %d did not pass; aborting\n", variant_name, i + 1);
            return res;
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
    res.mean_ms = mean_of(ms);
    res.mean_nsc = mean_of(nsc);
    res.mean_mhz = mean_of(mhz);
    res.sd_ms = sample_stddev(ms, res.mean_ms);
    res.sd_nsc = sample_stddev(nsc, res.mean_nsc);
    res.sd_mhz = sample_stddev(mhz, res.mean_mhz);

    std::printf("\n");
    std::printf("%-12s  %-4s  %10s    %12s  %8s        %8s   delta MHz\n", "run", "stat", "duration",
                "cycles", "ns/cyc", "MHz");
    for (size_t i = 0; i < scores.size(); i++) {
        char label[16];
        std::snprintf(label, sizeof(label), "%zu", i + 1);
        print_run(label, scores[i], &res.mean_mhz);
    }

    const uint64_t cycles0 = scores.front().cycles;
    bool cycles_match = true;
    for (const RunScore &s : scores) {
        if (s.cycles != cycles0) {
            cycles_match = false;
            break;
        }
    }
    res.cycles = cycles0;
    res.cycles_match = cycles_match;
    res.test_num = scores.front().test_num;
    res.ok = true;

    std::printf("\n");
    std::printf("last test_num %04X  cycles %llu  %s\n", res.test_num,
                static_cast<unsigned long long>(res.cycles),
                res.cycles_match ? "identical across runs" : "WARNING: cycle counts differ");
    std::printf("average   %10.3f ms                  %8.3f ns/cyc  %8.3f MHz\n", res.mean_ms,
                res.mean_nsc, res.mean_mhz);
    std::printf("stddev    %10.3f ms                  %8.3f ns/cyc  %8.3f MHz\n", res.sd_ms,
                res.sd_nsc, res.sd_mhz);
    return res;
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
    std::printf("description: %s\n", opt.description.c_str());
    std::printf("warmup %d, timed runs %d, repeat %d, batch %d  (cpu->trace off, no SNES display)\n",
                opt.warmup, opt.runs, opt.repeat, opt.batch);
    std::printf("variants: TraceEnabled (t=1) & TraceDisabled (t=0), FastMemoryMap\n");

    const SuiteResult traced = run_suite(h, opt, true);
    if (!traced.ok) {
        return 1;
    }
    const SuiteResult untraced = run_suite(h, opt, false);
    if (!untraced.ok) {
        return 1;
    }

    const double delta_mhz = untraced.mean_mhz - traced.mean_mhz;
    const double pct = traced.mean_mhz > 0.0 ? (delta_mhz / traced.mean_mhz) * 100.0 : 0.0;
    const bool parity = (traced.cycles == untraced.cycles) && (traced.test_num == untraced.test_num);

    std::printf("\n=== Summary (TraceEnabled vs TraceDisabled) ===\n");
    std::printf("TraceEnabled  (t=1): %8.3f +/- %6.3f MHz  (%7.3f ns/cyc, %8.3f ms)\n",
                traced.mean_mhz, traced.sd_mhz, traced.mean_nsc, traced.mean_ms);
    std::printf("TraceDisabled (t=0): %8.3f +/- %6.3f MHz  (%7.3f ns/cyc, %8.3f ms)\n",
                untraced.mean_mhz, untraced.sd_mhz, untraced.mean_nsc, untraced.mean_ms);
    std::printf("TraceDisabled delta: %+8.3f MHz (%+.2f%%)  cycles %s\n",
                delta_mhz, pct, parity ? "match" : "WARNING: MISMATCH");

    if (!append_log(opt, traced) || !append_log(opt, untraced)) {
        return 1;
    }
    std::printf("logged both variants to %s\n", opt.log_path.c_str());
    return 0;
}
