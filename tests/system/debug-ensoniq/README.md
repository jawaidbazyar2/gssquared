# Ensoniq debugger regression

Run `python3 tests/run.py debug-ensoniq` on IIgs ROM 01 and 03.
The runner pauses an offscreen session, reads DOC RAM, writes a marker
and checks the [client example](../../../clients/python/examples/test_ensoniq_debug.py)
against the documented [STATE_GET](../../../Docs/DebugProtocol.md) format.

The client check requests the snapshot using the Python library constant.
The independent size and version checks use device 21 from
[Device_ID.hpp](../../../src/Device_ID.hpp). Review that value when the enum
changes. During initial testing the client and protocol manual specified
22. Both machines returned “unknown device” for that request and a 784-byte
v1 snapshot for 21. The client failure remains visible in the scoreboard.

Oscillator count and output rate are informational. These checks cover the
debugger interface only. Audio fidelity requires separate evidence.

Run the offline fixtures with
`python3 -B -m unittest discover -s tests/system/debug-ensoniq`.
