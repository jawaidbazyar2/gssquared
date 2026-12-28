// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Private instruction entry points for the Zilog Z8S180 CPU.
 *   This fragment is included inside Z180. The CPU owns all implicit operands.
 *   z180ops.hpp supplies the shared helpers; the opcode .hxx files supply the
 *   byte-specific handlers.
 *   Memory/port helpers call the bus scheduler, which calls the board at the
 *   proper edge. Handler methods have no parameters or return value: their
 *   inputs and results are CPU registers, flags and emulated memory.
 *
 *   PC is the program counter, SP the stack pointer, A the accumulator and F
 *   the flags. BC/DE/HL are register pairs; IX/IY are address index registers.
 *   I supplies interrupt-vector high bits; R counts opcode fetches. A prime
 *   means an alternate register set. PHI is the CPU clock and one T-state is
 *   one PHI. MMU is the memory management unit translating program addresses.
 *   The declaration suffix is the hexadecimal instruction byte. op has no
 *   prefix; cb is bit operations; ed extensions; dd/fd select IX/IY; xycb
 *   uses a previously computed indexed address. Only the encodings the Z180
 *   accepts have handlers; the decoder traps the others.
 *
 *   NMI is the non-maskable interrupt; INT0 is the first maskable input.
 *   M1 identifies an opcode fetch. IOCR controls internal I/O and CCR the
 *   processor clock. An interrupt-enable flag decides whether a request
 *   may be accepted between instructions.
 *
 *   Sources: Zilog UM005004-0918 pp. 68-72, 173-183, 211-236, 247-280.
 *   Page numbers are the printed manual pages. The opcode .hxx files describe
 *   each handler.
 */

// Rebuild sixteen 4-KiB translated page bases. CBAR selects the bank/common
// boundaries; BBR/CBR add page offsets above them. Mask to 20 bits, then
// refresh direct-read views (UM0050 pp. 58-64).
void z180_mmu();
// Read and return a byte at logical address addr modulo 64 KiB. Translate
// through the MMU and retain bus waits/sample timing (UM0050 pp. 21-22, 58-64).
inline uint8_t RM(uint32_t addr);
// Write data at logical address addr modulo 64 KiB through the same MMU
// and bus timing path as RM (UM0050 pp. 21-22, 58-64).
inline void write_mem(uint32_t addr, uint8_t data);
// Read one byte from a 16-bit port, internal or external
// (UM0050 pp. 23, 42-48, 231). Return the sampled byte.
inline uint8_t IN(uint16_t port);
// Write value to a 16-bit port, internal or external (UM0050 pp. 23, 42-48, 231).
inline void OUT(uint16_t port, uint8_t value);
// Read low then high bytes at logical addr and addr+1 into r. Each read
// is a distinct cycle; address wrap occurs at 64 KiB (UM0050 pp. 258-261).
inline void RM16(uint32_t addr, Z180Word *r);
// Write r low then high bytes to logical addr and addr+1 as distinct
// cycles. Stack pushes use their own high-first order (UM0050 pp. 258-261, 272-273).
inline void WM16(uint32_t addr, Z180Word *r);
// Fetch and return the instruction byte at PC, then advance PC and R.
// Opcode sampling occurs earlier in T3 than ordinary data (UM0050 pp. 19-22, 177).
inline uint8_t ROP();
// Read and return the next instruction operand byte, advancing PC without
// advancing R. Operand reads use memory-data timing (UM0050 pp. 177, 251-278).
inline uint8_t ARG();
// Read two consecutive instruction operands, low byte first, and return
// the 16-bit word. Separate calls preserve cycle ordering and PC wrap.
inline uint32_t ARG16();
// Return value+1 with 8-bit wrap. Set result/half-carry/overflow flags and
// preserve carry; 0x7f to 0x80 is signed overflow (UM0050 p. 213).
inline uint8_t INC(uint8_t value);
// Return value-1 with 8-bit wrap. Set subtract/result/half-borrow/overflow
// flags and preserve carry; 0x80 to 0x7f overflows (UM0050 p. 213).
inline uint8_t DEC(uint8_t value);
// Return value rotated left with bit 7 wrapping into bit 0 and carry.
// Set sign/zero/parity from the result (UM0050 pp. 216-217).
inline uint8_t RLC(uint8_t value);
// Return value rotated right with bit 0 wrapping into bit 7 and carry.
// Set sign/zero/parity from the result (UM0050 pp. 216-217).
inline uint8_t RRC(uint8_t value);
// Return value rotated left through carry; its old bit 7 becomes carry.
// Set sign/zero/parity from the result (UM0050 pp. 216-217).
inline uint8_t RL(uint8_t value);
// Return value rotated right through carry; its old bit 0 becomes carry.
// Set sign/zero/parity from the result (UM0050 pp. 216-217).
inline uint8_t RR(uint8_t value);
// Return value shifted left with zero inserted; bit 7 becomes carry.
// Set sign/zero/parity from the result (UM0050 pp. 218-219).
inline uint8_t SLA(uint8_t value);
// Return value shifted right with its sign bit retained; bit 0 becomes
// carry. Set sign/zero/parity from the result (UM0050 pp. 218-219).
inline uint8_t SRA(uint8_t value);
// Return value shifted right with zero inserted; bit 0 becomes carry.
// Set sign/zero/parity from the result (UM0050 pp. 218-219).
inline uint8_t SRL(uint8_t value);
// Return value with bit (0-7) cleared; leave flags unchanged (UM0050 p. 220).
inline uint8_t RES(uint8_t bit, uint8_t value);
// Return value with bit (0-7) set; leave flags unchanged (UM0050 p. 220).
inline uint8_t SET(uint8_t bit, uint8_t value);
// Decode opcode_arg in the op family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
[[gnu::always_inline]] inline int exec_op(const uint8_t opcode_arg);
// Decode opcode_arg in the cb family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
inline int exec_cb(const uint8_t opcode_arg);
// Decode opcode_arg in the dd family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
inline int exec_dd(const uint8_t opcode_arg);
// Decode opcode_arg in the ed family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
inline int exec_ed(const uint8_t opcode_arg);
// Decode opcode_arg in the fd family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
inline int exec_fd(const uint8_t opcode_arg);
// Decode opcode_arg in the xycb family, trap unsupported bytes and return
// nominal whole-PHI timing. Operands/results are the owning CPU state (UM0050 pp. 247-280).
inline int exec_xycb(const uint8_t opcode_arg);
// The common parts of the block instructions. step is the direction of HL.
void block_copy_registers(uint8_t io, int step);
void block_compare(int step);
uint8_t block_io_flags(uint8_t io, int step, uint8_t z80_addend) const;
// The opcodes that only a Z80 has, and its block I/O flags (z80.hxx).
int z80_cb(uint8_t opcode_arg);
int z80_ed(uint8_t opcode_arg);
int z80_xycb(uint8_t opcode_arg);
int z80_index(uint8_t prefix, uint8_t opcode_arg);
uint8_t SLL(uint8_t value);
uint8_t &z80_register(unsigned number);
uint8_t z80_block_io_flags(uint8_t data, uint8_t addend) const;
// Zilog does not document flag bits 3 and 5. After these instructions a Z80
// has bits 3 and 5 of value there.
inline void z80_xy(uint8_t value);
// Enter undefined-instruction handling at address zero and return its
// nominal PHI count. third selects the indexed third-opcode trap, including
// its operand read and stacked PC offset; interrupt enables stay unchanged
// (UM0050 pp. 68-72, Figs. 32-33).
int take_trap(bool third);
// Read the internal-register offset from a decoded 16-bit port; return its byte.
uint8_t z180_readcontrol(uint32_t port);
// Write data to the internal-register offset of a decoded port.
void z180_writecontrol(uint32_t port, uint8_t data);
// Advance the free-running divider and reload timers by cycles whole PHI.
void handle_io_timers(int cycles);

// One handler for each opcode that the Z180 accepts, for example op_00.
#define Z180_DECLARE_HANDLER(prefix, opcode) void prefix##_##opcode();
Z180_VALID_op(Z180_DECLARE_HANDLER)
Z180_VALID_cb(Z180_DECLARE_HANDLER)
Z180_VALID_dd(Z180_DECLARE_HANDLER)
Z180_VALID_fd(Z180_DECLARE_HANDLER)
Z180_VALID_ed(Z180_DECLARE_HANDLER)
Z180_VALID_xycb(Z180_DECLARE_HANDLER)
#undef Z180_DECLARE_HANDLER
