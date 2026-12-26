# Writing a test package

Start with [debug-smoke](../system/debug-smoke/). Each directory with a
`manifest.json` under `tests/` needs a sibling `run.py`. The runner validates
the whole catalog before launching anything. Use the same direct-entry block
as the example, adjusting its path depth and test ID. Packages are trusted
checkout code. The temporary home and input copies isolate normal writes,
but do not sandbox arbitrary scripts.

## Informational guest captures

For an observational program without pass/fail criteria, set
`"capture_only": true`, declare the guest platforms, use `"checks": {}`
and include the `informational` tag. Verify the guest identity and terminal
screen in the collector. Use `ctx.event()` for measurements. The runner
requires a completed collector and an archived result PNG. Capture errors
produce exit 2. A completed capture contributes to neither check nor program
success. See [the Arekkusu collectors](../accuracy/arekkusu/capture.py).

## Declare the checks first

Example native package manifest for a hypothetical decoder.

```json
{
  "id": "decoder",
  "suite": "storage",
  "version": "1",
  "scoring": "1",
  "tags": ["disk"],
  "timeout": 10,
  "completion": "One terminal result and a count",
  "checks": {
    "result": {"description": "Decoded successfully", "source": "fixture", "expected": true},
    "ticks": {"description": "Elapsed cycles", "source": "hardware capture", "range": [15, 17], "units": "cycles"}
  }
}
```

Set `"host_sensitive": true` when host OS and architecture affect
comparability. Performance packages include both by default. Record other
comparison settings such as a renderer in `ctx.data["settings"]` before
taking observations. Use stable values and avoid temporary paths.

Use stable lowercase identifiers. Omit `platforms` for a single native
case or supply integer IDs such as `[3, 5]` for separate guest cases. Bump
`version` when inputs or the meaning of a measurement change. Bump
`scoring` for revised expectations on the same observations. Each case
starts with the full declared check set. The runner qualifies names as
`<test-id>.<check>`. Every declared name needs one observation.

Use an optional `inputs` object to request disposable media. For example,
the following property inside a manifest maps a package-relative file to
`ctx.inputs["boot"]`. Replace the example digest with the actual SHA-256.

```json
{
  "inputs": {
    "boot": {
      "path": "disks/boot.po",
      "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
      "writable": false
    }
  }
}
```

If absent locally, the runner looks for `<media-dir>/<sha256>` when
`--media-dir` is set. Missing inputs yield SKIP. A mismatched digest is
an ERROR. Only the copies are made writable when requested. Use the copy
for every guest mount, and use `ctx.host` for guest-accessible host files.

## Collect evidence

Define `collect(ctx)` in the package. The worker runs in `ctx.work` with
the package directory and in-tree Python client on the import path.
Keep data compact. The parent keeps checkpoints and removes the workspace
afterward, including on timeouts.

- `ctx.native(executable, *args)` runs a build-relative or absolute program
  and returns its status and combined output. Parse an explicit verdict.
  `ctx.ctest(name)` runs one named CTest case and requires a verdict line.
- `ctx.terminal("result", "decoder", passed=r"OK", failed=r"FAIL")` handles
  programs with a single terminal marker. Patterns match complete lines.
  Missing or conflicting markers and success with nonzero status are errors.
- `with ctx.emulator(*args, rom=path) as client:` launches the selected
  platform with a private debug socket. Use the connected client and
  `ctx.hello`. The context manager handles QUIT and exit verification.
  Pass the main ROM path to record its hash. Record other relevant settings,
  seeds and input actions via `ctx.event("action", key=value)`.
- Inside `ctx.emulator()`, call `ctx.screenshot("menu")` for a milestone
  after the guest has rendered it. Use unique lowercase names with digits,
  underscores or hyphens. Reserve `result` and `failure` for automatic
  captures at context exit. The parent archives checkpointed images
  alongside the run, including after a worker timeout. Leave time for
  readback and QUIT when setting the case deadline.
- `ctx.wait_for(predicate, "milestone")` returns the first truthy result.
  Prefer guest counters for timing measurements. The manifest timeout is
  the wall-clock watchdog for the entire case, including startup.
- `ctx.observe("ticks", count, address="...")` saves an observation and
  optional JSON evidence. Exact expectations require matching scalar types.
  Numeric ranges include both endpoints. Use
  `ctx.unresolved("ticks", "MANUAL", "needs visual inspection")` when an
  observation is unavailable. Other unresolved states are SKIP, TIMEOUT
  and ERROR. Unexpected exceptions also mark the case incomplete.

## Records and replay

Schema 1 records include run identity, environment, selection arguments,
case identity, process and input digests, observations, individual verdicts
and counts. A dirty checkout is labeled as such. Commit and digest fields
identify the build context but cannot reconstruct uncommitted edits.

`--replay UUID` reads the original observations and applies the current
manifest scoring rules. It requires the same package ID, suite version and
supported profile. It never reruns the collector or recovers missing evidence.
A new result references its source and preserves the collection environment.
Use a fresh run for changed collection logic or test media.
