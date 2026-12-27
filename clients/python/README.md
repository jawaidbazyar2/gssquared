# gs2debug

Python client for the GSSquared external debug protocol.

- **Agent cookbook:** [Docs/gs2debug.md](../../Docs/gs2debug.md)
- Wire format: [Docs/DebugProtocol.md](../../Docs/DebugProtocol.md)
- Client design notes: [Docs/DebugClient.md](../../Docs/DebugClient.md)

## Install (editable)

```bash
cd clients/python
pip install -e .
```

## Smoke test

With the emulator listening (separate terminals):

```bash
# terminal 1 — IIe
./build/GSSquared --debug /tmp/gs2.sock -p 2

# terminal 2
cd clients/python
PYTHONPATH=src python examples/hello_ping.py /tmp/gs2.sock
```

`hello_ping.py` prints `execution_mode` and `platform_id` from `GET_STATUS`.

## Scanner captures

After `hello()`, use `c.get_scanner()` to check availability. Call
`c.set_scanner(True, dimming=False)` before running to a breakpoint and
`c.video_png()` after `c.wait_stopped()`. The debugger shares the settings.
See the [capture example](../../Docs/gs2debug.md#capture-a-beam-racing-program-at-a-stop).
Run `python3 clients/python/examples/test_scanner.py /tmp/gs2.sock`
against a fresh emulator to exercise both views. The example sends QUIT.

## Tests

```bash
cd clients/python
pip install -e ".[dev]"
pytest
```
