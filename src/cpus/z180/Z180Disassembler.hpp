// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller
/*
 *   Show Zilog Z8S180 or Z80 instructions as text for the debugger. The caller
 *   supplies the four bytes at the address; nothing here reads a bus or runs
 *   the processor. The tables and the operand notation come from MAME's
 *   src/devices/cpu/z180/z180dasm.cpp. See LICENSE for BSD-3-Clause terms.
 */

#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <ostream>
#include <string>
#include <vector>

class Z180Disassembler
{
public:
	// Decode at logical pc; returns the instruction length (one to four bytes).
	// Addresses wrap at 16 bits, as the processor's program counter does.
	static unsigned disassemble(std::ostream &stream, uint16_t pc, const std::array<uint8_t, 4> &bytes, bool z80 = false);
	// Lines of text for count instructions from pc, with their bytes. Moves pc
	// to the next instruction. read gives the byte at a logical address.
	static std::vector<std::string> list(uint16_t &pc, unsigned count, const std::function<uint8_t(uint16_t)> &read,
	                                     bool z80 = false);

private:
	// Each table entry names an instruction and a compact operand template.
	struct z80dasm {
		uint8_t mnemonic;
		const char *arguments;
	};

	enum e_mnemonics {
		zADC   ,zADD   ,zAND   ,zBIT   ,zCALL  ,zCCF   ,zCP    ,zCPD   ,
		zCPDR  ,zCPI   ,zCPIR  ,zCPL   ,zDAA   ,zDB    ,zDEC   ,zDI    ,
		zDJNZ  ,zEI    ,zEX    ,zEXX   ,zHLT   ,zIM    ,zIN    ,zIN0   ,
		zINC   ,zIND   ,zINDR  ,zINI   ,zINIR  ,zJP    ,zJR    ,zLD    ,
		zLDD   ,zLDDR  ,zLDI   ,zLDIR  ,zMLT   ,zNEG   ,zNOP   ,zOR    ,
		zOTDM  ,zOTDMR ,zOTDR  ,zOTIM  ,zOTIMR ,zOTIR  ,zOUT   ,zOUT0  ,
		zOUTD  ,zOUTI  ,zPOP   ,zPUSH  ,zRES   ,zRET   ,zRETI  ,zRETN  ,
		zRL    ,zRLA   ,zRLC   ,zRLCA  ,zRLD   ,zRR    ,zRRA   ,zRRC   ,
		zRRCA  ,zRRD   ,zRST   ,zSBC   ,zSCF   ,zSET   ,zSLA   ,zSLL   ,
		zSLP   ,zSRA   ,zSRL   ,zSUB   ,zTST   ,zTSTIO ,zXOR
	};

	static const char *const s_mnemonic[];
	static const z80dasm mnemonic_xx_cb[256];
	static const z80dasm mnemonic_cb[256];
	static const z80dasm mnemonic_ed[256];
	static const z80dasm mnemonic_xx[256];
	static const z80dasm mnemonic_main[256];

	// The Z80 instruction of an ED opcode.
	static z80dasm z80_ed(uint8_t op);

	// Signed displacement formatting for IX/IY indexed memory operands.
	static char sign(int8_t offset);
	static int offs(int8_t offset);
};
