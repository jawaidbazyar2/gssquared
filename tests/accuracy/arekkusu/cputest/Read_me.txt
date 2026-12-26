CpuTest_260818

This 140k ProDOS disk image contains tests written to verify Apple IIgs hardware behavior, resolve documentation ambiguities, and improve MAME emulation.



The disk uses Prodos 2.4.3 and FP BASIC, all tests require a IIgs.  All tests were written by verifying against hardware behavior on:
* Apple IIgs ROM3

Tests run for a few seconds and then return to the BASIC prompt.  You may then RUN STARTUP, BYE, or reboot.



Brief for each test:

(1) CPUCYCLES
Pass/fail.  Verifies total instruction cycle counts for all opcodes (except STP), in all execution modes, with all combinations of cycle penalties applicable to each opcode.


(Additional tests may follow, to validate false reads and other per-cycle behavior.)
