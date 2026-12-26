# Debug protocol smoke test

Run from the checkout root with a native build and a graphical session.

```sh
python3 tests/run.py debug-smoke
python3 tests/system/debug-smoke/run.py --platform 5 --json
```

The [collector](run.py) starts a fresh GSSquared with no disk on the enhanced
IIe (3) and IIgs ROM 01 (5). It records the main ROM digest under
`build/resources/roms/` and the executable digest. See the
[manifest](manifest.json) for the timeout and declared checks.

To repeat manually, start `./build/GSSquared -p 3 --debug /tmp/gs2-smoke.sock --no-quit-confirm`
with an unused socket path and run
`python3 clients/python/examples/hello_ping.py /tmp/gs2-smoke.sock` in a
second terminal. Check that GET_STATUS reports platform 3 and PING succeeds.
Close the emulator after the example disconnects. Repeat with platform 5.

The package uses the [debug protocol](../../../Docs/DebugProtocol.md)
directly. The client verifies HELLO and an empty PING reply. A mismatched
platform fails its check. A missing reply, failed QUIT or unexpected process
exit leaves the run incomplete. This measures protocol behavior at startup.
It provides no evidence about disk boot or CPU accuracy.
