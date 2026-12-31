#include "debugger/TraceFormatter.hpp"
#include <SDL3/SDL.h>

#include "cpu.hpp"
#include "gs2.hpp"
//#include "cpu.hpp"
#include "cpus/cpu_implementations.cpp"
#include "mmus/mmu.hpp"

gs2_app_t gs2_app_values;

uint8_t memory[65536];

uint64_t debug_level = 0;

/**
 * ------------------------------------------------------------------------------------
 * Fake old-style MMU functions. They are only sort-of MMU. They are a a mix of MMU and CPU functions (that alter the program counter)
 */
/* 
uint8_t read_memory(cpu_state *cpu, uint16_t address) {
    return memory[address];
};
void write_memory(cpu_state *cpu, uint16_t address, uint8_t value) {
    memory[address] = value;
}; */

/**
 * ------------------------------------------------------------------------------------
 * Main
 */

int main(int argc, char **argv) {
    bool trace_on = false;
    processor_type cputype = PROCESSOR_6502;
    int testsuite = 0; // 0 = 6502 test, 1 = 65c02 test, 2 = decimal test
    
    const char *rom_override = nullptr;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_override = argv[++i];
        } else if (strcmp(argv[i], "trace") == 0) {
            trace_on = true;
        } else if (strcmp(argv[i], "6502") == 0) {
            cputype = PROCESSOR_6502;
        } else if (strcmp(argv[i], "65c02") == 0) {
            cputype = PROCESSOR_65C02;
        } else if (strcmp(argv[i], "65816") == 0) {
            cputype = PROCESSOR_65816;
        } else if (strcmp(argv[i], "testdecimal") == 0) {
            testsuite = 2;
        } else if (strcmp(argv[i], "test6502") == 0) {
            testsuite = 0;
        } else if (strcmp(argv[i], "test65c02") == 0) {
            testsuite = 1;
        } else {
            printf("usage: cputest [--rom FILE] [trace] [6502|65c02] [test6502|test65c02|testdecimal]\n");
            return 2;
        }
    }

    printf("   Test Suite: ");
    switch (testsuite) {
        case 0:
            printf(" 6502\n");
            break;
        case 1:
            printf(" 65c02\n");
            break;
        case 2:
            printf(" decimal\n");
            break;
        default:
            printf(" Invalid test suite\n");
            exit(1);
    }
    printf("   CPU Type: ");
    switch (cputype) {
        case PROCESSOR_6502:
            printf(" 6502\n");
            break;
        case PROCESSOR_65C02:
            printf(" 65c02\n");
            break;
        case PROCESSOR_65816:
            printf(" 65816\n");
            break;
        default:
            printf("Invalid CPU type\n");
            exit(1);
    }

    printf("   Starting CPU test...\n");


    gs2_app_values.pref_path = "./";
    gs2_app_values.console_mode = false;

// create MMU, map all pages to our "ram"
    MMU *mmu = new MMU(256, GS2_PAGE_SIZE);
    for (int i = 0; i < 256; i++) {
        mmu->map_page_both(i, &memory[i*256], "TEST RAM");
    }


    const char *files[] = {
        CPU_TEST_DIR "/6502_functional_test.bin",
        CPU_TEST_DIR "/65C02_extended_opcodes_test.bin",
        CPU_TEST_DIR "/6502_decimal_test.bin",
    };
    const uint16_t load_address = testsuite == 2 ? 0x0400 : 0;
    const char *file = rom_override ? rom_override : files[testsuite];
    size_t rom_size = 0;
    auto *rom_data = static_cast<uint8_t *>(SDL_LoadFile(file, &rom_size));
    if (!rom_data || !rom_size || rom_size > sizeof(memory) - load_address) {
        fprintf(stderr, "Cannot load %s into test RAM (%zu bytes)\n", file, rom_size);
        SDL_free(rom_data);
        return 1;
    }
    printf("   ROM size: %zu\n", rom_size);
    for (size_t i = 0; i < rom_size; i++) {
        mmu->write(load_address + i, rom_data[i]);
    }
    SDL_free(rom_data);

    NClock *clock = new NClock();
    std::unique_ptr<BaseCPU> cpux = createCPU(cputype, clock);
    if (!cpux) {
        printf("XXX Failed to create CPU\n");
        return 1;
    }

    cpu_state *cpu = new cpu_state(cputype);
    //cpu->set_processor(PROCESSOR_6502);
    cpu->trace = trace_on;
    cpu->set_mmu(mmu);

    //cpu->reset(); // TODO: this causes a crash here. We must be failing to initialize something correctly..
    cpu->pc = 0x0400; // these tests start at 0x0400

    uint64_t start_time = SDL_GetTicksNS();
    
    while (1) {
        uint16_t opc = cpu->pc;
        (cpux->execute_next)(cpu);

        if (trace_on) {
            const auto &trace = *cpu->trace_buffer;
            const TraceFormatter formatter(trace.cpu_type, trace.decode_opts.show_opbytes, &trace.labels);
            line_buffer row;
            const char *trace_entry = formatter.format_row(cpu->trace_entry, RowKind::Completed, row);
            printf("%s\n", trace_entry);
        }

        if (cpu->pc == opc) {
            break;
        }
    }
    uint64_t end_time = SDL_GetTicksNS();

    uint64_t duration = end_time - start_time;
    printf("   Test took %12llu ns\n", duration);
    printf("   Average 'cycle' time: %f ns\n", (double)duration / (double) clock->get_cycles());
    printf("   Effective MHz: %f\n", 1'000'000'000 / ((double)duration / (double) clock->get_cycles()) / 1000000);

    // The decimal test reaches DONE on both outcomes. ERROR is at $000B.
    const uint16_t success_pc[] = {0x3469, 0x23BC, 0x044B};
    const bool passed = cpu->pc == success_pc[testsuite] &&
                        (testsuite != 2 || memory[0x0B] == 0);
    if (passed) {
        printf("+++ Test passed!\n");
    } else {
        printf("--- Test failed at PC = 0x%04X!\n", cpu->pc);
    }
    printf("--------------------------------\n");
    
    return passed ? 0 : 1;
}
