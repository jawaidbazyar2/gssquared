// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Z8S180 registers inside Z180Core (UM0050 pp. 55-64 MMU, 65-115 interrupts
 *   and DMA, 157-164 timers, 173-179 CPU registers, 293-302 internal ports).
 *
 *   Names are Zilog's; a 2 marks the alternate register set. R2 keeps bit 7 of
 *   R, which only LD R,A changes.
 */

// Reading a timer's low byte latches its high byte in tmdrh, so that both bytes
// come from the same count. Reading both TCR and TMDR clears the timeout flag
// (UM0050 pp. 159-162).
uint8_t tmdr_latch{};          // bit n: tmdrh[n] holds a high byte
uint8_t read_tcr_tmdr[2]{};    // which of TCR (1) and TMDR (2) was read, or 0
uint8_t dreq{};                // DREQ0-1 line states, one bit for each channel
Z180Word tmdr[2]{};            // PRT data register ch 0-1, the live down-counter
Z180Word rldr[2]{};            // PRT reload register ch 0-1
uint8_t tcr = 0;               // PRT control register
bool prt1_timeout_odd = false; // odd number of timer 1 timeouts so far, also counted while the pin is A18
bool tout_level = true;        // timer 1 output
uint8_t frc{};          // free running counter (also time base for ASCI, CSI/O & PRT)
uint8_t frc_prescale{}; // PHI periods since the last FRC step, 0-9
bool bus_released = false; // BUSREQ input
Z180Address dma_sar0{};        // DMA source address register ch 0
Z180Address dma_dar0{};        // DMA destination address register ch 0
Z180Word dma_bcr[2]{};         // DMA byte count register ch 0-1
Z180Address dma_mar1{};        // DMA memory address register ch 1
Z180Address dma_iar1{};        // DMA I/O address register ch 1
uint8_t dstat{};               // DMA status register
uint8_t dmode{};               // DMA mode register
uint8_t dcntl{};               // DMA/WAIT control register
uint8_t il{};                  // INT vector low register
uint8_t itc{};                 // INT/TRAP control register
uint8_t rcr{};                 // refresh control register
uint8_t mmu_cbr{};             // MMU common base register
uint8_t mmu_bbr{};             // MMU bank base register
uint8_t mmu_cbar{};            // MMU common/bank area register
uint8_t omcr{};                // operation mode control register
uint8_t iocr{};                // I/O control register
// Physical address of each logical 4 KiB page. Recalculated when CBR, BBR or
// CBAR is written.
uint32_t mmu[16]{};
uint8_t tmdrh[2]{};
uint8_t nmi_state{};           // NMI input
uint8_t nmi_pending{};         // NMI that the CPU has not taken yet
uint8_t irq_state[3]{};        // INT0, INT1 and INT2 inputs
// Allow no interrupt before the next instruction. whole_end = 0 ends the loop
// in execute_instructions(), which doesn't test after_EI.
void defer_interrupts() {
    after_EI = 1;
    whole_end = 0;
}
// Address of the current instruction's memory operand: IX+d, IY+d or nn.
uint32_t ea{};
