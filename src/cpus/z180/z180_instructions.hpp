// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Instructions inside Z180Core. z180ops.hpp has their shared operations, the
 *   opcode .hxx files the handlers. Handlers have no arguments, because
 *   operands and results are the CPU's registers and memory.
 *
 *   Handler names are prefix plus opcode byte: op has no prefix, dd and fd use
 *   IX and IY, and xycb has its address in ea. Only opcodes that the Z180
 *   accepts have a handler. For all others, the decoder makes the undefined
 *   opcode trap, or on a Z80 calls the functions in z80.hxx.
 *
 *   Source: Zilog UM005004-0918 pp. 68-72, 173-183, 211-236 and 247-280.
 */

// Fill the page map from CBAR, BBR and CBR (UM0050 pp. 58-64), then the pages
// that can be read directly.
void z180_mmu();
// Memory at a logical address, modulo 64 KiB, through the MMU and with its bus
// cycles (UM0050 pp. 21-22, 58-64).
inline uint8_t RM(uint32_t addr);
inline void write_mem(uint32_t addr, uint8_t data);
// 16-bit port, on-chip or external (UM0050 pp. 23, 42-48, 231).
inline uint8_t IN(uint16_t port);
inline void OUT(uint16_t port, uint8_t value);
// Low byte first, in two cycles; addr + 1 wraps at 64 KiB (UM0050 pp. 258-261).
// Stack pushes go high byte first (pp. 272-273).
inline void RM16(uint32_t addr, Z180Word *r);
inline void WM16(uint32_t addr, Z180Word *r);
// Fetch the opcode at PC and advance PC and R. Opcodes are read earlier in T3
// than data (UM0050 pp. 19-22, 177).
inline uint8_t ROP();
// Read the operand at PC, with data timing and without advancing R (UM0050 pp.
// 177, 251-278).
inline uint8_t ARG();
inline uint32_t ARG16();
// 8-bit operations: return the result and set flags (UM0050 pp. 213-220). INC
// and DEC keep carry; RES and SET change no flags.
inline uint8_t INC(uint8_t value);
inline uint8_t DEC(uint8_t value);
inline uint8_t RLC(uint8_t value);
inline uint8_t RRC(uint8_t value);
inline uint8_t RL(uint8_t value);
inline uint8_t RR(uint8_t value);
inline uint8_t SLA(uint8_t value);
inline uint8_t SRA(uint8_t value);
inline uint8_t SRL(uint8_t value);
inline uint8_t RES(uint8_t bit, uint8_t value);
inline uint8_t SET(uint8_t bit, uint8_t value);
// Run one opcode of a family, or trap, and return its PHI without waits (UM0050
// pp. 247-280).
[[gnu::always_inline]] inline int exec_op(const uint8_t opcode_arg);
inline int exec_cb(const uint8_t opcode_arg);
inline int exec_dd(const uint8_t opcode_arg);
inline int exec_ed(const uint8_t opcode_arg);
inline int exec_fd(const uint8_t opcode_arg);
inline int exec_xycb(const uint8_t opcode_arg);
// Shared parts of the block instructions. step is 1 if HL counts up, -1 if
// down.
void block_copy_registers(uint8_t io, int step);
void block_compare(int step);
uint8_t block_io_flags(uint8_t io, int step, uint8_t z80_addend) const;
// Opcodes that only a Z80 has, and its block I/O flags (z80.hxx).
int z80_cb(uint8_t opcode_arg);
int z80_ed(uint8_t opcode_arg);
int z80_xycb(uint8_t opcode_arg);
int z80_index(uint8_t prefix, uint8_t opcode_arg);
uint8_t SLL(uint8_t value);
uint8_t &z80_register(unsigned number);
uint8_t z80_block_io_flags(uint8_t data, uint8_t addend) const;
// Z80 only: copy bits 3 and 5 of value to flag bits 3 and 5, which Zilog
// doesn't document.
inline void z80_xy(uint8_t value);
// Trap for an undefined opcode: continue at address 0 and keep the interrupt
// enables. third: the third opcode is undefined, which adds its operand read
// and changes the PC on the stack (UM0050 pp. 68-72, Figs. 32-33).
int take_trap(bool third);
// Internal registers, by the low bits of a port address.
uint8_t z180_readcontrol(uint32_t port);
void z180_writecontrol(uint32_t port, uint8_t data);
// Count the FRC and timers for this many PHI (UM0050 pp. 157-164).
void handle_io_timers(int cycles);

// One handler per opcode that the Z180 accepts, for example op_00.
#define Z180_DECLARE_HANDLER(prefix, opcode) void prefix##_##opcode();
Z180_VALID_op(Z180_DECLARE_HANDLER)
Z180_VALID_cb(Z180_DECLARE_HANDLER)
Z180_VALID_dd(Z180_DECLARE_HANDLER)
Z180_VALID_fd(Z180_DECLARE_HANDLER)
Z180_VALID_ed(Z180_DECLARE_HANDLER)
Z180_VALID_xycb(Z180_DECLARE_HANDLER)
#undef Z180_DECLARE_HANDLER
