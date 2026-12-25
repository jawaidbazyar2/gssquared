/*
 * 6522 Chip Emulation Test Harness
 */

#include "devices/mockingboard/W6522.hpp"
#include "util/InterruptController.hpp"
#include "devices/mockingboard/tests.hpp"

uint64_t debug_level = DEBUG_MOCKINGBOARD;


int main(int argc, char *argv[]) {
    InterruptController irq_controller;
    NClockII clock;
    N6522 chip("6522 #1 $80", &clock, &irq_controller);
    int test_num = 1;

    std::function<void()> cycle_handler = std::bind(&N6522::incr_cycle, &chip);
    clock.set_cycle_handler(cycle_handler);

    int recindex = 0;
    int mismatches = 0;

    reg_record_t *test_recs = recs[0];

    // take CLI argument to select test
    if (argc > 1) {
        test_num = atoi(argv[1]);
        // it's 1 .. N, not 0 .. N-1
        if (test_num >= 1 && test_num <= sizeof(recs) / sizeof(recs[0])) {
            test_recs = recs[test_num-1];
        }
    }
    printf("Running test %d\n", test_num);

    while (1) {
        uint64_t system_cycles = clock.get_vid_cycles();

        const bool due = system_cycles >= test_recs[recindex].cycle;
        if (due && test_recs[recindex].action == END) break;
        clock.phase0_low();
        if (due) {
            if (test_recs[recindex].action == WRITE) {
                chip.write(test_recs[recindex].reg, test_recs[recindex].value);
                //printf("write: Reg %02X <= %02X\n", recs[recindex].reg, recs[recindex].value);
            } else if (test_recs[recindex].action == READ) {
                uint8_t value = chip.read(test_recs[recindex].reg);
                //printf("read: Reg %02X => %02X\n", recs[recindex].reg, value);
            } else if (test_recs[recindex].action == READ_EXPECT) {
                uint8_t value = chip.read(test_recs[recindex].reg);
                if (value != test_recs[recindex].value) {
                    mismatches++;
                    printf("MISMATCH cycle=%llu reg=%02X expected=%02X actual=%02X\n",
                           system_cycles,
                           test_recs[recindex].reg,
                           test_recs[recindex].value,
                           value);
                } else {
                    printf("MATCH    cycle=%llu reg=%02X value=%02X\n",
                           system_cycles,
                           test_recs[recindex].reg,
                           value);
                }
            }
            recindex++;
        }

        printf("%8llu: ",system_cycles); chip.debug_one();
        clock.phase0_high(); // Tick the VIA after the register access.
        printf("after   : "); chip.debug_one();
        printf("\n");
    }
    if (mismatches) {
        printf("FAIL: %d read expectation mismatch(es)\n", mismatches);
        return 1;
    }
    printf("PASS: all read expectations matched\n");
    return 0;
}