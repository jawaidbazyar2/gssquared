#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>
#include "AsmFile.hpp"
#include "tests.hpp"

#include "mmus/mmu_iigs.hpp"
#include "mmus/mmu_iie2.hpp"
#include "mmus/iigs_memory.hpp"

uint64_t debug_level = 0;

/*

Given input test data, perform one of several functions:

1. Emit 65816 assembly code to perform the tests;
2. execute the tests using the IIgs MMU module.

*/

void displayTest(const MMUTest::Test& test) {
    int testnum = test.number;
    printf("Running: %d - %s\n", testnum, test.description.c_str());
    
    for (const auto& op : test.operations) {
        std::visit([](auto&& operation) {
            using T = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<T, MMUTest::WriteOp>) {
                // Handle write
                printf("  Write to %02X/%04X: ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                for (auto byte : operation.data) printf("%02X ", byte);
                printf("\n");
            }
            else if constexpr (std::is_same_v<T, MMUTest::ReadOp>) {
                // Handle read
                printf("  Read from %02X/%04X: ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                //for (auto byte : operation.expected) printf("%02X ", byte);
                printf("\n");
            }
            else if constexpr (std::is_same_v<T, MMUTest::CopyOp>) {
                // Handle copy
                printf("  Copy from %02X/%04X to %02X/%04X\n",
                       MMUTest::GetBank(operation.source),
                       MMUTest::GetAddress(operation.source),
                       MMUTest::GetBank(operation.destination),
                       MMUTest::GetAddress(operation.destination));
            }
            else if constexpr (std::is_same_v<T, MMUTest::AssertOp>) {
                // Handle assert
                printf("  Assert %02X/%04X == ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                for (auto byte : operation.expected) printf("%02X ", byte);
                printf("\n");
            }
        }, op);
    }
}

void EmitTestAssembly(const MMUTest::Test& test, AsmFile *a) {
    int testnum = test.number;

    a->w("; Running: %d - %s\n", test.number, test.description.c_str());

    a->w("test%d", testnum);
    a->w("        ldx #01");
    int subtestnum = 1;

    for (const auto& op : test.operations) {
        std::visit([a,testnum,&subtestnum](auto&& operation) {
            using T = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<T, MMUTest::WriteOp>) {
                // Handle write
                a->w(";  Write to %02X/%04X: ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location) );
                int bytecount = 0;
                for (auto byte : operation.data) {
                    a->w("        lda #$%02X ", byte);
                    a->w("        sta >$%02X%04X", MMUTest::GetBank(operation.location), MMUTest::GetAddress(operation.location)+bytecount);
                    bytecount++;
                }
            }
            else if constexpr (std::is_same_v<T, MMUTest::ReadOp>) {
                // Handle read
                a->w(";  Read from %02X/%04X\n",
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                a->w("        lda >$%02X%04X", MMUTest::GetBank(operation.location), MMUTest::GetAddress(operation.location));
            }
            else if constexpr (std::is_same_v<T, MMUTest::CopyOp>) {
                // Handle copy
                a->w(";  Copy from %02X/%04X to %02X/%04X\n",
                       MMUTest::GetBank(operation.source),
                       MMUTest::GetAddress(operation.source),
                       MMUTest::GetBank(operation.destination),
                       MMUTest::GetAddress(operation.destination));
                a->w("        lda >$%02X%04X",
                      MMUTest::GetBank(operation.source),
                      MMUTest::GetAddress(operation.source));
                a->w("        sta >$%02X%04X",
                      MMUTest::GetBank(operation.destination),
                      MMUTest::GetAddress(operation.destination));
            }
            else if constexpr (std::is_same_v<T, MMUTest::AssertOp>) {
                // Handle assert
                a->w(";  Assert %02X/%04X", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                //a->w("        ldx #01");
                int bytecount = 0;
                for (auto byte : operation.expected) {
                    a->w("        lda >$%02X%04X", MMUTest::GetBank(operation.location), MMUTest::GetAddress(operation.location)+bytecount);
                    a->w("        cmp #$%02X ", byte);
                    a->w("        beq test%da%db%dok", testnum, subtestnum, bytecount);
                    a->w("        lda #$%02X",testnum);
                    a->w("        jsr recordfail");
                    a->w("test%da%db%dok", testnum, subtestnum, bytecount);
                    bytecount++;
                }
                a->w("test%da%dgood    inx", testnum, subtestnum);
                subtestnum++;
            }
        }, op);
    }
}

void EmitAssemblyPreamble(AsmFile *a) {
    std::vector<std::string> testnames = {
        "        org $0800",
        "        php",   // IRQs off: IOLC-inhibit tests make $FFFE read RAM, not ROM
        "        sei",
        "        ldy #00",
        "        lda #00",
        };
    for (const auto& testname : testnames) {
        a->w(testname.c_str());
    }
}

void EmitAssemblyPostamble(AsmFile *a) {
    std::vector<std::string> testnames = {
    "testpassed   lda #00",
    "testfailed   cpy #00",
    "        beq exittest",
    "        jsr displayfail",
    "exittest     plp",
    "        rts",

    "recordfail",
    "        sta failtable,Y",  // test number
    "        iny",
    "        txa",
    "        sta failtable,Y",  // subtest number
    "        iny",
    "        rts",
    "displayfail",
    "        tyx",
    "        ldy #00",
    "dfloop",
    "        lda failtable,Y",
    "        jsr $FDDA",
    "        iny",
    "        lda failtable,Y",
    "        jsr $FDDA",
    "        iny",
    "        lda #$A0",
    "        jsr $FDED",
    "        dex",
    "        dex",
    "        bne dfloop",
    "        lda #$8D",
    "        jsr $FDED",
    "        rts",
    "failtable ds 256",
    };
    for (const auto& testname : testnames) {
        a->w(testname.c_str());
    }
}

static bool range_contains(const ReadRange &r, uint32_t address) {
    uint32_t off = address - r.base;
    return r.len != 0 && off < r.len;
}

static const uint8_t *range_byte(const ReadRange &r, uint32_t address) {
    if (!range_contains(r, address)) return nullptr;
    return r.ptr + (address - r.base);
}

int liveTest(const MMUTest::Test& test, MMU_IIgs *mmu_iigs) {
    int testnum = test.number;
    int failures = 0;
    ReadRange icache0;
    ReadRange icache1;
    uint32_t cache_epoch = 0;
    uint8_t cache_mru = 1;
    printf("Running: %d - %s\n", testnum, test.description.c_str());
    
    for (const auto& op : test.operations) {
        std::visit([mmu_iigs, &failures, &icache0, &icache1, &cache_epoch, &cache_mru](auto&& operation) {
            using T = std::decay_t<decltype(operation)>;
            if constexpr (std::is_same_v<T, MMUTest::WriteOp>) {
                // Handle write
                printf("  Write to %02X/%04X: ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                uint32_t address = operation.location;
                for (auto byte : operation.data) {
                    printf("%02X ", byte);
                    mmu_iigs->write(address, byte);
                    address++;
                }
                printf("\n");
            }
            else if constexpr (std::is_same_v<T, MMUTest::ReadOp>) {
                // Handle read
                printf("  Read from %02X/%04X: ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                
                uint32_t address = operation.location;
                uint8_t value = mmu_iigs->read(address);
                printf("%02X ", value);
                printf("\n");
            }
            else if constexpr (std::is_same_v<T, MMUTest::CopyOp>) {
                // Handle copy
                printf("  Copy from %02X/%04X to %02X/%04X\n",
                       MMUTest::GetBank(operation.source),
                       MMUTest::GetAddress(operation.source),
                       MMUTest::GetBank(operation.destination),
                       MMUTest::GetAddress(operation.destination));
                uint32_t source_address = operation.source;
                uint32_t destination_address = operation.destination;
                uint8_t value = mmu_iigs->read(source_address);
                mmu_iigs->write(destination_address, value);
                printf("%06X -> %02X -> %06X\n", source_address, value, destination_address);
            }
            else if constexpr (std::is_same_v<T, MMUTest::AssertOp>) {
                // Handle assert
                printf("  Assert %02X/%04X == ", 
                       MMUTest::GetBank(operation.location),
                       MMUTest::GetAddress(operation.location));
                uint32_t address = operation.location;
                for (auto byte : operation.expected) {
                    //printf("%02X ", byte);
                    uint8_t val = mmu_iigs->read(address);
                    if (val != byte) {
                        failures++;
                        printf("    failed: (expected %06X = %02X, got %02X)\n", 
                            address,
                            byte,
                            val);
                    } else {
                        printf("     good: %06X = %02X\n", address, val);
                    }
                    // Verify 2-slot get_read_range cache agrees with read() and epoch invalidates stale entries.
                    const uint32_t epoch = mmu_iigs->get_read_map_epoch();
                    const uint8_t *cached = nullptr;
                    if (epoch == cache_epoch) {
                        cached = range_byte(icache0, address);
                        if (cached == nullptr) cached = range_byte(icache1, address);
                    }
                    if (cached != nullptr && *cached != val) {
                        failures++;
                        printf("    failed: (stale fetch cache at %06X: cached %02X, read %02X, epoch %u)\n",
                            address, *cached, val, epoch);
                    }
                    ReadRange rr = mmu_iigs->get_read_range(address);
                    if (rr.len != 0) {
                        if ((rr.base & 0xFFu) != 0 || (rr.len & 0xFFu) != 0 || rr.ptr == nullptr) {
                            failures++;
                            printf("    failed: (get_read_range misaligned at %06X: base %06X len %u ptr %p)\n",
                                address, rr.base, rr.len, (const void *)rr.ptr);
                        } else if (!range_contains(rr, address)) {
                            failures++;
                            printf("    failed: (get_read_range does not contain %06X: base %06X len %u)\n",
                                address, rr.base, rr.len);
                        } else if (rr.ptr[address - rr.base] != val) {
                            failures++;
                            printf("    failed: (get_read_range mismatch at %06X: range %02X, read %02X)\n",
                                address, rr.ptr[address - rr.base], val);
                        } else {
                            const uint8_t first = mmu_iigs->read(rr.base);
                            const uint32_t last_addr = rr.base + rr.len - 1;
                            const uint8_t last = mmu_iigs->read(last_addr);
                            if (rr.ptr[0] != first || rr.ptr[rr.len - 1] != last) {
                                failures++;
                                printf("    failed: (get_read_range endpoint mismatch at %06X: [%06X]=%02X/%02X [%06X]=%02X/%02X)\n",
                                    address, rr.base, rr.ptr[0], first, last_addr, rr.ptr[rr.len - 1], last);
                            }
                        }
                        if (epoch != cache_epoch) {
                            icache0.len = 0;
                            icache1.len = 0;
                            cache_mru = 1;
                            cache_epoch = epoch;
                        }
                        if (cache_mru == 0) {
                            icache1 = rr;
                            cache_mru = 1;
                        } else {
                            icache0 = rr;
                            cache_mru = 0;
                        }
                    } else if (epoch == cache_epoch &&
                               (range_contains(icache0, address) || range_contains(icache1, address))) {
                        failures++;
                        printf("    failed: (stale fetch cache not invalidated at %06X, epoch %u)\n",
                            address, epoch);
                    }
                    address++;
                }
            }
        }, op);
    }
    printf("  %s: %d - %s\n", failures ? "FAIL" : "PASS", testnum, test.description.c_str());
    return failures;
}

static FILE *open_rom_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) return f;
    // When launched from build/, assets live one level up.
    char alt[512];
    snprintf(alt, sizeof(alt), "../%s", path);
    return fopen(alt, "rb");
}

int run_shadow_predicate();
int run_aux_predicate();

// Effective speed is internal to the FPI, so test it alongside the live MMU tests.
static int testMotorDetect(MMU_IIgs &fpi) {
    NClockIIgs clock;
    fpi.set_clock(&clock);
    fpi.reset();
    int failures = 0;
    auto check = [&](bool ok, const char *what) {
        if (!ok) {
            fprintf(stderr, "Motor detect failed: %s\n", what);
            ++failures;
        }
    };

    fpi.megaii->set_floating_bus(0x5A);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned on = 0xC0C9 + 16 * i;
        const unsigned speed = SPEED_CPU | (1 << i);
        fpi.write(0xC036, speed);
        check(fpi.read(on) == 0x5A, "empty slot preserves floating bus");
        check(clock.get_slow_mode(), "motor on read");
        check(fpi.read(0xC036) == speed, "speed register readback");
        fpi.write(0xE10000 + on - 1, 0);
        check(!clock.get_slow_mode(), "motor off write via E1");
        fpi.write(0x010000 + on, 0);
        check(clock.get_slow_mode(), "motor on write via bank 01");
        fpi.read(0xE00000 + on - 1);
        check(!clock.get_slow_mode(), "motor off read via E0");
    }

    fpi.write(0xC036, 0x84);
    fpi.read(0xC0D9);
    check(!clock.get_slow_mode(), "masked slot 5");
    fpi.read(0xC0E9);
    fpi.write(0xC036, 0x86);
    fpi.read(0xC0E8);
    check(clock.get_slow_mode(), "slot 5 still active after slot 6 off");
    fpi.write(0xC036, 0x84);
    check(!clock.get_slow_mode(), "mask active slot");
    fpi.write(0xC036, 0x04);
    fpi.read(0xC0D8);
    check(clock.get_slow_mode(), "manual slow speed");
    fpi.write(0xC036, 0x84);
    fpi.write(0xC035, SHADOW_INH_IOLC);
    fpi.write(0xC0E9, 0);
    check(!clock.get_slow_mode(), "RAM under I/O");
    fpi.read(0xE0C0E9);
    check(clock.get_slow_mode(), "E0 I/O remains enabled");
    fpi.reset();
    fpi.write(0xC036, 0x84);
    check(!clock.get_slow_mode(), "reset clears motor state");
    fpi.set_clock(nullptr);
    return failures;
}

void printUsage(const char *progname) {
    printf("Usage: %s [-a] [-l] [-3] [-p] [testnum]\n", progname);
    printf("       %s --shadow\n", progname);
    printf("       %s --aux\n", progname);
    printf("  -a  Emit assembly output (test.asm)\n");
    printf("  -l  Run live test against MMU module (ROM01 128K by default)\n");
    printf("  -3  With -l: use ROM03 256K image (enables is_rom03 / text page 2 shadow)\n");
    printf("  -p  Print the tests\n");
    printf("  --shadow  Compare embedded shadow predicates and time them\n");
    printf("  --aux     Compare embedded calc_aux predicates and time them\n");
    printf("\nIf no flags are specified, all operations are performed.\n");
}

int main(int argc, char *argv[]) 
{
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--shadow") == 0) {
            return run_shadow_predicate();
        }
        if (std::strcmp(argv[i], "--aux") == 0) {
            return run_aux_predicate();
        }
    }

    bool emit_assembly = false;
    bool live_test = false;
    bool print_tests = false;
    bool use_rom03 = false;
    bool any_flag_set = false;
    int testNumber = -1;
    int tests_run = 0;
    int tests_failed = 0;
    int assertion_failures = 0;
    std::vector<int> failed_tests;

    int opt;
    while ((opt = getopt(argc, argv, "al3ph")) != -1) {
        switch (opt) {
            case 'a':
                emit_assembly = true;
                any_flag_set = true;
                break;
            case 'l':
                live_test = true;
                any_flag_set = true;
                break;
            case '3':
                use_rom03 = true;
                any_flag_set = true;
                break;
            case 'p':
                print_tests = true;
                any_flag_set = true;
                break;
            case 'h':
                printUsage(argv[0]);
                return 0;
            default:
                printUsage(argv[0]);
                return 1;
        }
    }

    // Parse optional non-option argument as test number
    if (optind < argc) {
        testNumber = atoi(argv[optind]);
    }

    if (!any_flag_set) {
        printUsage(argv[0]);
        return 1;
    }

    printf("Starting IIgs MMU test...\n\n");

    // Print the tests
    if (print_tests) {
        for (const auto& test : MMUTest::ALL_TESTS) {
            displayTest(test);
            printf("\n");
        }
    }

    // Generate .asm file to run the tests on hardware/emulator
    if (emit_assembly) {
        AsmFile *a = new AsmFile("test.asm");
        EmitAssemblyPreamble(a);
        for (const auto& test : MMUTest::ALL_TESTS) {
            EmitTestAssembly(test, a);
        }
        EmitAssemblyPostamble(a);
        delete a;
        printf("Assembly output written to test.asm\n");
    }

    // Run the tests against our iigs mmu module
    if (live_test) {
        const char *rom_path = use_rom03
            ? "assets/roms/apple2gs_rom3/main.rom"
            : "assets/roms/apple2gs/main.rom";
        const size_t rom_size = use_rom03 ? (256 * 1024) : (128 * 1024);

        FILE *rom_file = open_rom_file(rom_path);
        if (!rom_file) {
            fprintf(stderr, "Failed to open ROM: %s (also tried ../%s)\n", rom_path, rom_path);
            return 1;
        }
        std::vector<uint8_t> rom(rom_size);
        if (fread(rom.data(), 1, rom_size, rom_file) != rom_size) {
            fprintf(stderr, "Failed to read %zu bytes from %s\n", rom_size, rom_path);
            fclose(rom_file);
            return 1;
        }
        fclose(rom_file);

        const size_t rom_bank_ff_offset = rom_size - 65536;
        const size_t fast_ram = iigs_memory::fast_ram_bytes(rom_size);
        printf("Live MMU: %s (%zu bytes), is_rom03 expected=%d, fast_ram=%zu (banks $00–$%02X)\n\n",
               rom_path, rom_size, use_rom03 ? 1 : 0, fast_ram,
               iigs_memory::last_ram_bank(fast_ram));

        MMU_IIe2 *mmu_iie = new MMU_IIe2(256, 128*1024, rom.data() + rom_bank_ff_offset + 0xC000, false);
        MMU_IIgs *mmu_iigs = new MMU_IIgs(256, (int)fast_ram, (uint32_t)rom_size, rom.data(), mmu_iie);
        mmu_iigs->init_map();
        for (const auto& test : MMUTest::ALL_TESTS) {
            if (testNumber != -1 && test.number != testNumber) continue;
            if (test.requires_rom03 && !use_rom03) {
                printf("Skipping: %d - %s (requires ROM03 / -3)\n\n", test.number, test.description.c_str());
                continue;
            }
            if (test.requires_rom01 && use_rom03) {
                printf("Skipping: %d - %s (ROM01 only)\n\n", test.number, test.description.c_str());
                continue;
            }
            if (!test.requires_rom03 && use_rom03 && test.number == 204) {
                printf("Skipping: %d - %s (ROM01-only negative case)\n\n", test.number, test.description.c_str());
                continue;
            }
            int failures = liveTest(test, mmu_iigs);
            tests_run++;
            if (failures) {
                tests_failed++;
                assertion_failures += failures;
                failed_tests.push_back(test.number);
            }
        }
        if (testNumber == -1) {
            const int failures = testMotorDetect(*mmu_iigs);
            printf("  %s: motor - FPI motor detection\n", failures ? "FAIL" : "PASS");
            ++tests_run;
            if (failures) {
                ++tests_failed;
                assertion_failures += failures;
            }
        }
        delete mmu_iigs;
        delete mmu_iie;

        printf("\n===== %s: %d tests run, %d failed, %d assertion failures =====\n",
               tests_failed ? "FAILURES" : "ALL PASS",
               tests_run, tests_failed, assertion_failures);
        if (tests_failed) {
            printf("Failed tests:");
            for (int n : failed_tests) printf(" %d", n);
            printf("\n");
        }
    }

    return tests_failed ? 1 : 0;
}
