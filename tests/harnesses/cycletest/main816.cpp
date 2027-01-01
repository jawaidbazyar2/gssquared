// Single-instruction timing vectors. --measure emits the opcode, expected
// cycles, observed cycles and description for machine-readable output.
#include <algorithm>

#include "debugger/TraceFormatter.hpp"
#include <SDL3/SDL.h>

#include "clock.hpp"
#include "gs2.hpp"
//#include "cpu.hpp"
#include "cpus/cpu_implementations.cpp"
#include "mmus/mmu.hpp"
#include "NClock.hpp"
#include "util/printf_helper.hpp"

gs2_app_t gs2_app_inues;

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


constexpr int M1 = 0x20;
constexpr int M0 = 0;
constexpr int X1 = 0x10;
constexpr int X0 = 0;

constexpr int m8x8 = M1 | X1;
constexpr int m8x16 = M1 | X0;
constexpr int m16x8 = M0 | X1;
constexpr int m16x16 = M0 | X0;

struct instr {
    uint8_t op[3];
};

struct test_record {
    std::string description;

    instr operation = {0, 0, 0};

    uint64_t expected_cycles;

    uint16_t a_in = 0;
    uint16_t x_in = 0;
    uint16_t y_in = 0;
    uint16_t p_in = m8x8; // for 816 tests default to 8-bit regs
    uint16_t dp_in = 0;
};

test_record test_records[] = {

    // ADC

    {
        "ADC # 8", 
        {0x69, 0},
        2,
        0, 0, 0, m8x8
    },

    {
        "ADC # 16", 
        {0x69, 0, 0},
        3,
        0, 0, 0, m16x8
    },

    {
        "ADC ZP", 
        {0x65, 0},
        3
    },
    {
        "ADC ZP,X", 
        {0x75, 0},
        4
    },
    {
        "ADC ABS", 
        {0x6D, 0, 0},
        4
    },
    {
        "ADC ABS,X", 
        {0x7D, 0, 0},
        4
    },
    {
        "ADC ABS,X w/Crossing", 
        {0x7D, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "ADC ABS,Y", 
        {0x79, 0, 0},
        4
    },
        {
        "ADC ABS,Y w/Crossing", 
        {0x79, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },   
    {
        "ADC (IND,X)", 
        {0x61, 0},
        6
    },
    {
        "ADC (IND),Y", 
        {0x71, 0},
        5
    },

    // AND

    {
        "AND #IMM 8", 
        {0x29, 0},
        2
    },
    {
        "AND #IMM 16", 
        {0x29, 0, 0},
        3,
        0, 0, 0, m16x8
    },
    
    {
        "AND ZP", 
        {0x25, 0},
        3
    },
    {
        "AND ZP,X", 
        {0x35, 0},
        4
    },
    {
        "AND ABS", 
        {0x2D, 0, 0},
        4
    },
    {
        "AND ABS,X", 
        {0x3D, 0, 0},
        4
    },
    {
        "AND ABS,X w/Crossing", 
        {0x3D, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "AND ABS,Y", 
        {0x39, 0, 0},
        4
    },
    {
        "AND ABS,Y w/Crossing", 
        {0x39, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "AND (IND,X)", 
        {0x21, 0},
        6
    },
    {
        "AND (IND),Y", 
        {0x31, 0},
        5
    },
    {
        "AND (IND),Y w/Crossing", 
        {0x31, 0x02},
        6,
        0xFF,
        0xFF,
        0xFF
    },

    // ASL

    {
        "ASL A", 
        {0x0A},
        2
    },
    {
        "ASL ZP", 
        {0x06, 0},
        5
    },
    {
        "ASL ZP,X", 
        {0x16, 0},
        6
    },
    {
        "ASL ABS", 
        {0x0E, 0, 0},
        6
    },
    {
        "ASL ABS,X", 
        {0x1E, 0, 0},
        7
    },

    // BCC
    {
        "BCC No Branch", 
        {0x90, 0x70},  // BCC $1072 (but won't branch)
        2,
        0, 0, 0, 0x01  // Set carry flag (C=1)
    },
    {
        "BCC Branch Same Page", 
        {0x90, 0x70},  // BCC $1072
        3,
        0, 0, 0, 0x00  // Clear carry flag (C=0)
    },
    {
        "BCC Branch Different Page", 
        {0x90, 0xF0},  // BCC $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x00  // Clear carry flag (C=0)
    },

    // BCS
    {
        "BCS No Branch", 
        {0xB0, 0x70},  // BCS $1072 (but won't branch)
        2,
        0, 0, 0, 0x00  // Clear carry flag (C=0)
    },
    {
        "BCS Branch Same Page", 
        {0xB0, 0x70},  // BCS $1072
        3,
        0, 0, 0, 0x01  // Set carry flag (C=1)
    },
    {
        "BCS Branch Different Page", 
        {0xB0, 0xF0},  // BCS $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x01  // Set carry flag (C=1)
    },

    // BEQ
    {
        "BEQ No Branch", 
        {0xF0, 0x70},  // BEQ $1072 (but won't branch)
        2,
        0, 0, 0, 0x00  // Set zero flag (Z=1)
    },
    {
        "BEQ Branch Same Page", 
        {0xF0, 0x70},  // BEQ $1072
        3,
        0, 0, 0, 0x02  // Clear zero flag (Z=0)
    },
    {
        "BEQ Branch Different Page", 
        {0xF0, 0xF0},  // BEQ $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x02  // Clear zero flag (Z=0)
    },


    // BIT
    {
        "BIT ZP", 
        {0x24, 0},
        3
    },
    {
        "BIT ABS", 
        {0x2C, 0, 0},
        4
    },


    {
        "BIT # 8", 
        {0x89, 0},
        2,
        0, 0, 0, m8x8
    },

    {
        "BIT # 16", 
        {0x89, 0, 0},
        3,
        0, 0, 0, m16x8
    },

    // BMI
    {
        "BMI No Branch", 
        {0x30, 0x70},  // BMI $1072 (but won't branch)
        2,
        0, 0, 0, 0x00  // Clear negative flag (N=0)
    },
    {
        "BMI Branch Same Page", 
        {0x30, 0x70},  // BMI $1072
        3,
        0, 0, 0, 0x80  // Set negative flag (N=1)
    },
    {
        "BMI Branch Different Page", 
        {0x30, 0xF0},  // BMI $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x80  // Set negative flag (N=1)
    },

    // BNE

    {
        "BNE No Branch", 
        {0xD0, 0x70},  // BNE $1072 (but won't branch)
        2,
        0, 0, 0, 0x02  // Set zero flag (Z=1)
    },
    {
        "BNE Branch Same Page", 
        {0xD0, 0x70},  // BNE $1072
        3,
        0, 0, 0, 0x00  // Clear zero flag (Z=0)
    },
    {
        "BNE Branch Different Page", 
        {0xD0, 0xF0},  // BNE $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x00  // Clear zero flag (Z=0)
    },

    // BPL
    {
        "BPL No Branch", 
        {0x10, 0x70},  // BPL $1072 (but won't branch)
        2,
        0, 0, 0, 0x80  // Set negative flag (N=1)
    },
    {
        "BPL Branch Same Page", 
        {0x10, 0x70},  // BPL $1072
        3,
        0, 0, 0, 0x00  // Clear negative flag (N=0)
    },
    {
        "BPL Branch Different Page", 
        {0x10, 0xF0},  // BPL $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x00  // Clear negative flag (N=0)
    },
    {
        "BRA",
        {0x80, 0x70},
        3,
        0, 0, 0, 0x00
    },
    // BRK - native mode = 8 cycles
    {
        "BRK", 
        {0x00},
        8
    },

    // BVC
    {
        "BVC No Branch", 
        {0x50, 0x70},  // BVC $1072 (but won't branch)
        2,
        0, 0, 0, 0x40  // Set overflow flag (V=1)
    },
    {
        "BVC Branch Same Page", 
        {0x50, 0x70},  // BVC $1072
        3,
        0, 0, 0, 0x00  // Clear overflow flag (V=0)
    },
    {
        "BVC Branch Different Page", 
        {0x50, 0xF0},  // BVC $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x00  // Clear overflow flag (V=0)
    },

    // BVS
    {
        "BVS No Branch", 
        {0x70, 0x70},  // BVS $1072 (but won't branch)
        2,
        0, 0, 0, 0x00  // Clear overflow flag (V=0)
    },
    {
        "BVS Branch Same Page", 
        {0x70, 0x70},  // BVS $1072
        3,
        0, 0, 0, 0x40  // Set overflow flag (V=1)
    },
    {
        "BVS Branch Different Page", 
        {0x70, 0xF0},  // BVS $0FF2 (backwards)
        3, // native: no page-cross penalty (E=0)
        0, 0, 0, 0x40  // Set overflow flag (V=1)
    },

    // CLC
    {
        "CLC", 
        {0x18},
        2,
        0, 0, 0x01, 0  // Set carry flag (C=1) to test clearing
    },

    // CLD
    {
        "CLD", 
        {0xD8},
        2,
        0, 0, 0, 0x08  // Set decimal flag (D=1) to test clearing
    },

    // CLI
    {
        "CLI", 
        {0x58},
        2,
        0, 0, 0, 0x04  // Set interrupt disable flag (I=1) to test clearing
    },

    // CLV
    {
        "CLV", 
        {0xB8},
        2,
        0, 0, 0, 0x40  // Set overflow flag (V=1) to test clearing
    },

    // CMP

    {
        "CMP # 8", 
        {0xC9, 0x42},  // CMP #$42
        2,
        0x50, 0, 0, m8x8  // A=0x50 to test comparison with 0x42
    },
    {
        "CMP # 16", 
        {0xC9, 0x42, 0},  // CMP #$42
        3,
        0x50, 0, 0, m16x8  // A=0x50 to test comparison with 0x42
    },

    {
        "CMP ZP", 
        {0xC5, 0x42},  // CMP $42
        3,
        0x50, 0, 0, m8x8  // A=0x50 to test comparison with value at $42
    },
    {
        "CMP ZP,X", 
        {0xD5, 0x40},  // CMP $40,X
        4,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test comparison with value at $42
    },
    {
        "CMP ABS", 
        {0xCD, 0x42, 0x00},  // CMP $0042
        4,
        0x50, 0, 0, m8x8  // A=0x50 to test comparison with value at $0042
    },
    {
        "CMP ABS,X No Page Cross", 
        {0xDD, 0x40, 0x00},  // CMP $0040,X
        4,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test comparison with value at $0042
    },
    {
        "CMP ABS,X Page Cross", 
        {0xDD, 0xFF, 0x00},  // CMP $00FF,X
        5,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test comparison with value at $0101
    },
    {
        "CMP ABS,Y No Page Cross", 
        {0xD9, 0x40, 0x00},  // CMP $0040,Y
        4,
        0x50, 0, 0x02, m8x8  // A=0x50, Y=0x02 to test comparison with value at $0042
    },
    {
        "CMP ABS,Y Page Cross", 
        {0xD9, 0xFF, 0x00},  // CMP $00FF,Y
        5,
        0x50, 0, 0x02, m8x8  // A=0x50, Y=0x02 to test comparison with value at $0101
    },
    {
        "CMP (IND,X)", 
        {0xC1, 0x40},  // CMP ($40,X)
        6,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test comparison with value at ($42)
    },
    {
        "CMP (IND),Y No Page Cross", 
        {0xD1, 0x00},  // CMP ($00),Y
        5,
        0x50, 0, 0xFF, m8x8  
    },
    {
        "CMP (IND),Y Page Cross", 
        {0xD1, 0x02},  // CMP ($02),Y
        6,
        0x50, 0, 0xFF, m8x8  
    },

    // CPX tests
    {
        "CPX # 8", 
        {0xE0, 0x42},  // CPX #$42
        2,
        0, 0x50, 0, m8x8  // X=0x50 to test comparison with immediate value 0x42
    },
    {
        "CPX # 16", 
        {0xE0, 0x42, 0},  // CPX #$42
        3,
        0, 0x50, 0, m8x16  // X=0x50 to test comparison with immediate value 0x42
    },

    {
        "CPX ZP", 
        {0xE4, 0x42},  // CPX $42
        3,
        0, 0x50, 0, m8x8  // X=0x50 to test comparison with value at $42
    },
    {
        "CPX ABS", 
        {0xEC, 0x42, 0x00},  // CPX $0042
        4,
        0, 0x50, 0, m8x8  // X=0x50 to test comparison with value at $0042
    },

    // CPY tests
    {
        "CPY #", 
        {0xC0, 0x42},  // CPY #$42
        2,
        0, 0, 0x50, m8x8  // Y=0x50 to test comparison with immediate value 0x42
    },
    {
        "CPY ZP", 
        {0xC4, 0x42},  // CPY $42
        3,
        0, 0, 0x50, m8x8  // Y=0x50 to test comparison with value at $42
    },
    {
        "CPY ABS", 
        {0xCC, 0x42, 0x00},  // CPY $0042
        4,
        0, 0, 0x50, m8x8  // Y=0x50 to test comparison with value at $0042
    },

    // DEC tests
    {
        "DEC ZP", 
        {0xC6, 0x42},  // DEC $42
        5
    },
    {
        "DEC ZP,X", 
        {0xD6, 0x42},  // DEC $42,X
        6
    },
    {
        "DEC ABS", 
        {0xCE, 0x42, 0x00},  // DEC $0042
        6
    },
    {
        "DEC ABS,X", 
        {0xDE, 0x42, 0x00},  // DEC $0042,X
        7
    },

    // DEX test
    {
        "DEX", 
        {0xCA},  // DEX
        2
    },

    // DEY test
    {
        "DEY", 
        {0x88},  // DEY
        2
    },

    // EOR tests
    {
        "EOR #IMM", 
        {0x49, 0},
        2
    },
    {
        "EOR ZP", 
        {0x45, 0},
        3
    },
    {
        "EOR ZP,X", 
        {0x55, 0},
        4
    },
    {
        "EOR ABS", 
        {0x4D, 0, 0},
        4
    },
    {
        "EOR ABS,X", 
        {0x5D, 0, 0},
        4
    },
    {
        "EOR ABS,X w/Crossing", 
        {0x5D, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "EOR ABS,Y", 
        {0x59, 0, 0},
        4
    },
    {
        "EOR ABS,Y w/Crossing", 
        {0x59, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "EOR (IND,X)", 
        {0x41, 0},
        6
    },
    {
        "EOR (IND),Y", 
        {0x51, 0},
        5
    },
    {
        "EOR (IND),Y w/Crossing", 
        {0x51, 0x02},
        6,
        0xFF,
        0xFF,
        0xFF
    },

    // INC
    {
        "INC ZP", 
        {0xE6, 0},
        5
    },
    {
        "INC ZP,X", 
        {0xF6, 0},
        6
    },
    {
        "INC ABS", 
        {0xEE, 0, 0},
        6
    },
    {
        "INC ABS,X", 
        {0xFE, 0, 0},
        7
    },

    // INX
    {
        "INX", 
        {0xE8},
        2
    },

    // INY
    {
        "INY", 
        {0xC8},
        2
    },

    // JMP
    {
        "JMP ABS", 
        {0x4C, 0, 0},
        3
    },
    {
        "JMP Indirect", 
        {0x6C, 0, 0},
        5
    },
    {
        "JMP (ABS,X)", 
        {0x7C, 0, 0},
        6
    },

    // JSR
    {
        "JSR ABS", 
        {0x20, 0, 0},
        6
    },

    // LDA
    {
        "LDA #IMM", 
        {0xA9, 0},
        2
    },
    {
        "LDA ZP", 
        {0xA5, 0},
        3
    },
    {
        "LDA ZP,X", 
        {0xB5, 0},
        4
    },
    {
        "LDA ABS", 
        {0xAD, 0, 0},
        4
    },
    {
        "LDA ABS,X", 
        {0xBD, 0, 0},
        4
    },
    {
        "LDA ABS,X w/Crossing", 
        {0xBD, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "LDA ABS,Y", 
        {0xB9, 0, 0},
        4
    },
    {
        "LDA ABS,Y w/Crossing", 
        {0xB9, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "LDA (IND,X)", 
        {0xA1, 0},
        6
    },
    {
        "LDA (IND),Y", 
        {0xB1, 0},
        5
    },
    {
        "LDA (IND),Y w/Crossing", 
        {0xB1, 0x02},
        6,
        0xFF,
        0xFF,
        0xFF
    },

    // LDX
    {
        "LDX #IMM", 
        {0xA2, 0},
        2
    },
    {
        "LDX ZP", 
        {0xA6, 0},
        3
    },
    {
        "LDX ZP,Y", 
        {0xB6, 0},
        4
    },
    {
        "LDX ABS", 
        {0xAE, 0, 0},
        4
    },
    {
        "LDX ABS,Y", 
        {0xBE, 0, 0},
        4
    },
    {
        "LDX ABS,Y w/Crossing", 
        {0xBE, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },

    // LDY
    {
        "LDY #IMM", 
        {0xA0, 0},
        2
    },
    {
        "LDY ZP", 
        {0xA4, 0},
        3
    },
    {
        "LDY ZP,X", 
        {0xB4, 0},
        4
    },
    {
        "LDY ABS", 
        {0xAC, 0, 0},
        4
    },
    {
        "LDY ABS,X", 
        {0xBC, 0, 0},
        4
    },
    {
        "LDY ABS,X w/Crossing", 
        {0xBC, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },

    // LSR
    {
        "LSR A", 
        {0x4A},  // LSR A
        2,
        0x80, 0, 0, m8x8  // A=0x80 to test shifting right (should become 0x40)
    },
    {
        "LSR ZP", 
        {0x46, 0x42},  // LSR $42
        5,
        0, 0, 0, m8x8  // Value at $42 will be 0x80 to test shifting right
    },
    {
        "LSR ZP,X", 
        {0x56, 0x40},  // LSR $40,X
        6,
        0, 0x02, 0, m8x8  // X=0x02, value at $42 will be 0x80 to test shifting right
    },
    {
        "LSR ABS", 
        {0x4E, 0x42, 0x00},  // LSR $0042
        6,
        0, 0, 0, m8x8  // Value at $0042 will be 0x80 to test shifting right
    },
    {
        "LSR ABS,X", 
        {0x5E, 0x40, 0x00},  // LSR $0040,X
        7,
        0, 0x02, 0, m8x8  // X=0x02, value at $0042 will be 0x80 to test shifting right
    },

    // NOP
    {
        "NOP", 
        {0xEA},  // NOP
        2
    },

    // ORA

    {
        "ORA #IMM", 
        {0x09, 0},
        2
    },
    {
        "ORA ZP", 
        {0x05, 0},
        3
    },
    {
        "ORA ZP,X", 
        {0x15, 0},
        4
    },
    {
        "ORA ABS", 
        {0x0D, 0, 0},
        4
    },
    {
        "ORA ABS,X", 
        {0x1D, 0, 0},
        4
    },
    {
        "ORA ABS,X w/Crossing", 
        {0x1D, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "ORA ABS,Y", 
        {0x19, 0, 0},
        4
    },
    {
        "ORA ABS,Y w/Crossing", 
        {0x19, 0xFF, 0},
        5,
        0xFF,
        0xFF,
        0xFF
    },
    {
        "ORA (IND,X)", 
        {0x01, 0},
        6
    },
    {
        "ORA (IND),Y", 
        {0x11, 0},
        5
    },
    {
        "ORA (IND),Y w/Crossing", 
        {0x11, 0x02},
        6,
        0xFF,
        0xFF,
        0xFF
    },

    // PEA
    {
        "PEA $ABS 16", 
        {0xF4, 0, 0},  // PEA
        5,
        0x42, 0, 0, m16x8 
    },

    {
        "PEI (DP) 16", 
        {0xD4, 0},
        6,
        0x42, 0, 0, m16x8 
    },
    { 
        "PEI (DP) 16 DP!=0", 
        {0xD4, 0},
        7,
        0x42, 0, 0, m16x8, 0x1234
    },

    // PHA
    {
        "PHA", 
        {0x48},  // PHA
        3,
        0x42, 0, 0, m8x8  // A=0x42 to test pushing to stack
    },
    {
        "PHD",
        {0x0b},
        4,
        0, 0, 0, m16x8
    },
    {
        "PLD",
        {0x2b},
        5,
        0, 0, 0, m16x8
    },
    {
        "PHP", 
        {0x08},  // PHP
        3,
        0, 0, 0, 0xFF  // All flags set to test pushing status register
    },
    {
        "PHX 8",
        {0xDA},
        3,
        0, 0x42, 0, m8x8
    },
    {
        "PHX 16",
        {0xDA},
        4,
        0, 0x42, 0, m8x16
    },
    {
        "PHY 8",
        {0x5A},
        3,
        0, 0x42, 0, m8x8
    },
    {
        "PHY 16",
        {0x5A},
        4,
        0, 0x42, 0, m8x16
    },

    {
        "PLA", 
        {0x68},  // PLA
        4,
        0, 0, 0, m8x8  // Initial A value doesn't matter as we're pulling from stack
    },

    {
        "PLP", 
        {0x28},  // PLP
        4,
        0, 0, 0, m8x8  // Initial status doesn't matter as we're pulling from stack
    },

    {
        "REP",
        {0xC2, 0x08},
        3,
        0, 0, 0, m8x8
    },
    {
        "SEP",
        {0xE2, 0x08},
        3,
        0, 0, 0, m8x8
    },
    
    // ROL
    {
        "ROL A", 
        {0x2A},  // ROL A
        2
    },
    {
        "ROL ZP", 
        {0x26, 0},  // ROL $00
        5
    },
    {
        "ROL ZP,X", 
        {0x36, 0},  // ROL $00,X
        6
    },
    {
        "ROL ABS", 
        {0x2E, 0, 0},  // ROL $0000
        6
    },
    {
        "ROL ABS,X", 
        {0x3E, 0, 0},  // ROL $0000,X
        7
    },

    // ROR 

    {
        "ROR A", 
        {0x6A},
        2
    },
    {
        "ROR ZP", 
        {0x66, 0 },
        5
    },
    {
        "ROR ZP,X", 
        {0x76, 0}, 
        6
    },
    {
        "ROR ABS", 
        {0x6E, 0, 0}, 
        6
    },
    {
        "ROR ABS,X", 
        {0x7E, 0, 0}, 
        7
    },

    // RTI
    {
        "RTI", 
        {0x40},  // RTI
        7, // always 7 in native mode
        0, 0, 0, 0x00  // Initial status register value (will be pulled from stack)
    },

    // RTS
    {
        "RTS", 
        {0x60},  // RTS
        6
    },

    // SBC tests
    {
        "SBC Immediate", 
        {0xE9, 0x42},  // SBC #$42
        2,
        0x50, 0, 0, 0x01|m8x8  // A=0x50, C=1 to test subtraction with borrow
    },
    {
        "SBC Zero Page", 
        {0xE5, 0x42},  // SBC $42
        3,
        0x50, 0, 0, 0x01|m8x8  // A=0x50, C=1 to test subtraction with borrow
    },
    {
        "SBC Zero Page,X", 
        {0xF5, 0x40},  // SBC $40,X
        4,
        0x50, 0x02, 0, 0x01|m8x8  // A=0x50, X=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC Absolute", 
        {0xED, 0x42, 0x00},  // SBC $0042
        4,
        0x50, 0, 0, 0x01|m8x8  // A=0x50, C=1 to test subtraction with borrow
    },
    {
        "SBC Absolute,X No Page Cross", 
        {0xFD, 0x40, 0x00},  // SBC $0040,X
        4,
        0x50, 0x02, 0, 0x01|m8x8  // A=0x50, X=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC Absolute,X Page Cross", 
        {0xFD, 0xFF, 0x00},  // SBC $00FF,X
        5,
        0x50, 0x02, 0, 0x01|m8x8  // A=0x50, X=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC Absolute,Y No Page Cross", 
        {0xF9, 0x40, 0x00},  // SBC $0040,Y
        4,
        0x50, 0, 0x02, 0x01|m8x8  // A=0x50, Y=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC Absolute,Y Page Cross", 
        {0xF9, 0xFF, 0x00},  // SBC $00FF,Y
        5,
        0x50, 0, 0x02, 0x01|m8x8  // A=0x50, Y=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC (Indirect,X)", 
        {0xE1, 0x40},  // SBC ($40,X)
        6,
        0x50, 0x02, 0, 0x01|m8x8  // A=0x50, X=0x02, C=1 to test subtraction with borrow
    },
    {
        "SBC (Indirect),Y No Page Cross", 
        {0xF1, 0x00},  // SBC ($00),Y
        5,
        0x50, 0, 0xFF, 0x01|m8x8  // A=0x50, Y=0xFF, C=1 to test subtraction with borrow
    },
    {
        "SBC (Indirect),Y Page Cross", 
        {0xF1, 0x02},  // SBC ($02),Y
        6,
        0x50, 0, 0xFF, 0x01|m8x8  // A=0x50, Y=0xFF, C=1 to test subtraction with borrow
    },

    // SEC
    {
        "SEC", 
        {0x38},  // SEC
        2,
        0, 0, 0, 0x00  // Clear carry flag (C=0) to test setting
    },

    // SED
    {
        "SED", 
        {0xF8},  // SED
        2,
        0, 0, 0, 0x00  // Clear decimal flag (D=0) to test setting
    },

    // SEI
    {
        "SEI", 
        {0x78},  // SEI
        2,
        0, 0, 0, 0x00  // Clear interrupt disable flag (I=0) to test setting
    },

    // STA
    {
        "STA Zero Page", 
        {0x85, 0x42},  // STA $42
        3,
        0x50, 0, 0, m8x8  // A=0x50 to test storing
    },
    {
        "STA Zero Page,X", 
        {0x95, 0x40},  // STA $40,X
        4,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test storing at $42
    },
    {
        "STA Absolute", 
        {0x8D, 0x42, 0x00},  // STA $0042
        4,
        0x50, 0, 0, m8x8  // A=0x50 to test storing
    },
    {
        "STA Absolute,X", 
        {0x9D, 0x40, 0x00},  // STA $0040,X
        5,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test storing at $0042
    },
    {
        "STA Absolute,Y", 
        {0x99, 0x40, 0x00},  // STA $0040,Y
        5,
        0x50, 0, 0x02, m8x8  // A=0x50, Y=0x02 to test storing at $0042
    },
    {
        "STA (Indirect,X)", 
        {0x81, 0x40},  // STA ($40,X)
        6,
        0x50, 0x02, 0, m8x8  // A=0x50, X=0x02 to test storing at ($42)
    },
    {
        "STA (Indirect),Y", 
        {0x91, 0x00},  // STA ($00),Y
        6,
        0x50, 0, 0xFF, m8x8  // A=0x50, Y=0xFF to test storing
    },

    // STX tests
    {
        "STX Zero Page 8", 
        {0x86, 0x42},  // STX $42
        3,
        0, 0x50, 0, m8x8  // X=0x50 to test storing
    },
    {
        "STX ZP 8 DP!=0", 
        {0x86, 0x42},  // STX $42
        4,
        0, 0x50, 0, m8x8, 0x1234  // X=0x50 to test storing
    },
    {
        "STX ZP 16", 
        {0x86, 0x42},  // STX $42
        4,
        0, 0x50, 0, m8x16  // X=0x50 to test storing
    },
    {
        "STX ZP 16 DP!=0", 
        {0x86, 0x42},  // STX $42
        5,
        0, 0x50, 0, m8x16, 0x1234  // X=0x50 to test storing
    },

    {
        "STX Zero Page,Y", 
        {0x96, 0x40},  // STX $40,Y
        4,
        0, 0x50, 0x02, m8x8  // X=0x50, Y=0x02 to test storing at $42
    },
    {
        "STX Absolute", 
        {0x8E, 0x42, 0x00},  // STX $0042
        4,
        0, 0x50, 0, m8x8  // X=0x50 to test storing
    },

    // STY tests
    {
        "STY Zero Page", 
        {0x84, 0x42},  // STY $42
        3,
        0, 0, 0x50, m8x8  // Y=0x50 to test storing
    },
    {
        "STY Zero Page,X", 
        {0x94, 0x40},  // STY $40,X
        4,
        0, 0x02, 0x50, m8x8  // X=0x02, Y=0x50 to test storing at $42
    },
    {
        "STY Absolute", 
        {0x8C, 0x42, 0x00},  // STY $0042
        4,
        0, 0, 0x50, m8x8 
    },

    {
        "STZ ZP",
        {0x64, 0x42},
        3,
        0, 0, 0x50, m8x8 
    },
    {
        "STZ ZP 16",
        {0x64, 0x42},
        4,
        0, 0, 0x50, m16x8
    },
    {
        "STZ ZP DP!=0",
        {0x64, 0x42},
        4,
        0, 0, 0x50, m8x8, 0x1234
    },

    // TAX
    {
        "TAX", 
        {0xAA},  // TAX
        2,
        0x42, 0, 0, m8x8  // A=0x42 to test transfer to X
    },

    // TAY
    {
        "TAY", 
        {0xA8},  // TAY
        2,
        0x42, 0, 0, m8x8  // A=0x42 to test transfer to Y
    },

    { 
        "TCS",
        {0x1B},
        2,
        0x1234, 0, 0, m16x8
    },
    {
        "TSB DP",
        {0x04, 0x10},
        5,
        0, 0, 0, m8x8,
    },
    {
        "TSB DP DP!=0",
        {0x04, 0x10},
        6,
        0, 0, 0, m8x8, 0x1234,
    },
    {
        "TSB DP 16",
        {0x04, 0x10},
        7,
        0, 0, 0, m16x8,
    },
    {
        "TSB DP 16 DP!=0",
        {0x04, 0x10},
        8,
        0, 0, 0, m16x8, 0x1234,
    },
    {
        "TSB ABS",
        {0x0C, 0x10, 0x10},
        6,
        0, 0, 0, m8x8,
    },
    {
        "TSB ABS 16",
        {0x0C, 0x10, 0x10},
        8,
        0, 0, 0, m16x8,
    },
    {
        "TSB ABS 16 DP!=0",
        {0x0C, 0x10, 0x10},
        8,
        0, 0, 0, m16x8, 0x1234,
    },
    // TSX
    {
        "TSX", 
        {0xBA},  // TSX
        2,
        0, 0, 0, m8x8  // Initial A value doesn't matter as we're transferring from SP
    },

    // TXA
    {
        "TXA", 
        {0x8A},  // TXA
        2,
        0, 0x42, 0, m8x8  // X=0x42 to test transfer to A
    },

    // TXS
    {
        "TXS", 
        {0x9A},  // TXS
        2,
        0, 0x42, 0, m8x8  // X=0x42 to test transfer to SP
    },

    // TYA
    {
        "TYA", 
        {0x98},  // TYA
        2,
        0, 0, 0x42, m8x8  // Y=0x42 to test transfer to A
    },

    {
        "XBA",
        {0xEB},
        3,
        0, 0, 0, m8x8  // X=0x42 to test transfer to A
    },

    {
        "XCE",
        {0xFB},
        2,
        0, 0, 0, m8x8  // native (E=0), C=0: stay native; phantom read is cycle 2
    }
};

int test_records_count = sizeof(test_records) / sizeof(test_records[0]);



bool test_instruction(std::unique_ptr<BaseCPU> &cpux, cpu_state *cpu, test_record *testrec, NClock *clock) {
    uint64_t start_cycles = clock->get_cycles();

    (cpux->execute_next)(cpu);
    uint64_t elapsed = clock->get_cycles() - start_cycles;
    //printf("Instruction %04X took %llu cycles\n", testrec->operation.op[0], elapsed);
    uint64_t expected_cycles = testrec->expected_cycles;
    if (elapsed != expected_cycles) {
        //printf("Expected %llu cycles, got %llu cycles\n", expected_cycles, elapsed);
        return false;
    }
    return true;
}

/**
 * ------------------------------------------------------------------------------------
 * Main
 */

// A scanline timer must allow long batches in fast RAM, yet stop the
// batch at the first instruction boundary after the actual deadline.
static int check_batch_deadline(MMU *mmu) {
    NClockIIgs clock(CLOCK_SET_US, CLOCK_FREE_RUN);
    cpu_state cpu(PROCESSOR_65816);
    cpu.cpun = createCPU(PROCESSOR_65816, &clock);
    cpu.core = cpu.cpun.get();
    cpu.set_mmu(mmu);
    cpu.reset();
    cpu._reset_pending = false;
    cpu.trace = false;
    cpu.E = 0;
    cpu.pc = 0x800;
    mmu->write(0x800, 0x4c); // JMP $0800
    mmu->write(0x801, 0);
    mmu->write(0x802, 8);
    clock.process_due();
    clock.set_cpu_per_14m(8);
    unsigned callbacks = 0;
    auto schedule = [&](unsigned ticks) {
        clock.c14m.schedule_after(C14mTicks{ticks}, [](uint64_t, void *p) {
            ++*static_cast<unsigned *>(p);
        }, 1, &callbacks);
    };
    auto run = [&] { return cpu.core->execute_batch(&cpu, clock.max_safe_batch_insns(128)); };
    schedule(912);
    if (run() != 128 || callbacks || clock.get_c14m() != 48) return 1;
    schedule(8); // 64 fast cycles, so the 22nd JMP crosses the deadline.
    if (run() != 22 || callbacks || !clock.c14m.due()) return 1;
    clock.process_due();
    if (callbacks != 1) return 1;

    // REP changes the active CPU template on the same instruction as
    // the deadline. The dispatcher must yield before the next opcode.
    mmu->write(0x800, 0xc2);
    mmu->write(0x801, 0x20);
    clock.set_cpu_per_14m(2);
    schedule(1);
    if (run() != 1 || cpu.pc != 0x802 || cpu._M || !clock.c14m.due()) return 1;
    clock.process_due();
    return callbacks != 2;
}

// Reads that take turns between three memory ranges must scan each range only
// once, and must see a new mapping at once.
static int check_read_ranges() {
    struct CountingMMU : MMU {
        unsigned scans = 0;
        CountingMMU() : MMU(256, 0x10000) {}
        ReadRange get_read_range(uint32_t address) override {
            ++scans;
            return MMU::get_read_range(address);
        }
    } mmu;
    std::vector<uint8_t> bank0(0x10000), bank2(0x10000), bank4(0x10000), other(0x10000);
    mmu.map_page_both(0, bank0.data(), "BANK 0");
    mmu.map_page_both(2, bank2.data(), "BANK 2");
    mmu.map_page_both(4, bank4.data(), "BANK 4");
    bank4[0] = 0x44;
    other[0] = 0x55;
    const uint8_t code[] = {0xa5, 0x10,             // LDA $10
                            0xaf, 0x00, 0x00, 0x02, // LDA $020000
                            0xaf, 0x00, 0x00, 0x04, // LDA $040000
                            0x4c, 0x00, 0x08};      // JMP $0800
    std::copy(std::begin(code), std::end(code), &bank0[0x800]);

    NClock clock(CLOCK_SET_US, CLOCK_FREE_RUN);
    cpu_state cpu(PROCESSOR_65816);
    cpu.cpun = createCPU(PROCESSOR_65816, &clock);
    cpu.core = cpu.cpun.get();
    cpu.set_mmu(&mmu);
    cpu.reset();
    cpu._reset_pending = false;
    cpu.trace = false;
    cpu.E = 0;
    cpu.pc = 0x800;
    auto run = [&](int insns) {
        for (int i = 0; i < insns; ++i) cpu.core->execute_next(&cpu);
    };
    run(4 * 50 + 3);
    if (mmu.scans != 4 || cpu.a_lo != 0x44) return 1; // one for code, three for data
    mmu.map_page_both(4, other.data(), "BANK 4");
    run(4);
    return cpu.a_lo != 0x55;
}

int main(int argc, char **argv) {
    bool trace_on = true;
    bool verbose = false;
    bool measure = false;
    processor_type cputype = PROCESSOR_65816;


    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--measure") == 0) {
            measure = true;
        } else if (strcmp(argv[i], "trace") == 0) {
            trace_on = true;
        } else if (strcmp(argv[i], "quiet") == 0) {
            verbose = false;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "6502") == 0) {
            cputype = PROCESSOR_6502;
        } else if (strcmp(argv[i], "65c02") == 0) {
            cputype = PROCESSOR_65C02;
        } else if (strcmp(argv[i], "65816") == 0) {
            cputype = PROCESSOR_65816;
        } else {
            fprintf(stderr, "usage: cycletest816 [-v] [trace] [quiet] [--measure] [6502|65c02|65816]\n");
            return 2;
        }
    }

    if (verbose) {
        const char *name = cputype == PROCESSOR_6502 ? "6502" :
                           cputype == PROCESSOR_65C02 ? "65c02" : "65816";
        printf("   CPU Type:  %s\nStarting CPU Cycle Counts test...\n", name);
    }

    gs2_app_inues.pref_path = "./";
    gs2_app_inues.console_mode = false;


// create MMU, map all pages to our "ram"
    MMU *mmu = new MMU(256, 0x10000); // 16M for testing 816
    for (int i = 0; i < 256; i++) {
        mmu->map_page_both(i, &memory[i*256], "TEST RAM");
    }

    cpu_state *cpu = new cpu_state(cputype);
    //cpu->set_processor(PROCESSOR_6502);
    NClock *clock = new NClock(CLOCK_SET_US, CLOCK_FREE_RUN);
    cpu->cpun = createCPU(cputype, clock);
    cpu->core = cpu->cpun.get();

    //cpu->init();
    cpu->trace = trace_on;
    cpu->set_mmu(mmu);

    cpu->reset(); // reset the CPU - AFTER setting MMU - required to set additional registers etc on powerup/reset.
    // Each case plants its own opcode at $1000. Leave the deferred reset sequence unrun so the first execute_next fetches that opcode instead of a fake BRK from $FFFC.
    cpu->_reset_pending = false;

    uint64_t start_time = SDL_GetTicksNS();

// set up page crossing test for (ZP),Y
    mmu->write(0x0002, 0xFF);
    mmu->write(0x0003, 0x10);

    int failedtests = 0;
    for (int i = 0; i < test_records_count; i++) {

        mmu->write(0x0000, 0x00);
        mmu->write(0x0001, 0x00);
        
        //cpu->cycles = 0;
        cpu->E = 0;
        cpu->pc = 0x1000;
        cpu->pb = 0x00;
        cpu->a = test_records[i].a_in;
        cpu->x = test_records[i].x_in;
        cpu->y = test_records[i].y_in;
        cpu->p = test_records[i].p_in;
        cpu->d = test_records[i].dp_in;
        mmu->write(0x1000, test_records[i].operation.op[0]);
        mmu->write(0x1001, test_records[i].operation.op[1]);
        mmu->write(0x1002, test_records[i].operation.op[2]);

        uint64_t start_cycles = clock->get_cycles();
        bool result = test_instruction(cpu->cpun, cpu, &test_records[i], clock);
        if (measure) {
            const auto &test = test_records[i];
            printf("CYCLE %02X %llu %llu %s\n", test.operation.op[0],
                   u64_t(test.expected_cycles), u64_t(clock->get_cycles() - start_cycles),
                   test.description.c_str());
            if (!result) ++failedtests;
            continue;
        }
        if (!verbose && result) {
            continue;
        }
        const TraceFormatter formatter(cpu->cpu_type);
        line_buffer row;
        const char *trace_entry = formatter.format_row(cpu->trace_entry, RowKind::Completed, row);
        // trim the start (cycles always 0 is not informative)
        printf("%-30s [%1llu] %.70s ", test_records[i].description.c_str(), u64_t(test_records[i].expected_cycles), trace_entry + 20);

        if (!result) {
            printf("FAILED [%llu, should be %llu]", u64_t(clock->get_cycles()-start_cycles), u64_t(test_records[i].expected_cycles));
            failedtests++;
        }
        printf("\n");
    }

    if (cputype == PROCESSOR_65816 && check_batch_deadline(mmu)) {
        fprintf(stderr, "Failed IIgs accelerated batch deadline test\n");
        ++failedtests;
    }
    if (cputype == PROCESSOR_65816 && check_read_ranges()) {
        fprintf(stderr, "Failed read range cache test\n");
        ++failedtests;
    }
    printf("Failed tests: %d\n", failedtests);

    return failedtests ? 1 : 0;
}
