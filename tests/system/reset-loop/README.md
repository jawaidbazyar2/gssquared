# Repeated cold resets

Run `python3 tests/run.py reset-loop` for all three profiles, or add
`--platform 3`, `5` or `6`. Use `--repeat N` to start independent sessions.
Each 240-second session boots MemState once and issues three consecutive
cold resets. The collector clears text page 1 before each reset and waits
for the correct machine ID and menu entries to reappear. It records the
elapsed host time and a screenshot for each boot. A timeout leaves pending
checks unresolved and preserves the prior observations.

Use [boot-storage](../boot-storage/README.md) for the complementary
slot 7 write, eject, remount and readback workload.
