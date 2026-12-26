"""One package per worker. The parent owns the workspace and wall-clock limit."""
import json
import os
import re
import runpy
import shutil
import struct
import subprocess
import sys
import time
import traceback
from contextlib import contextmanager
from pathlib import Path

from .model import ROOT, UNRESOLVED, digest, read


class Missing(Exception):
    """A required local input is unavailable."""


class Context:
    def __init__(self, request):
        self.work = Path(request["work"])
        self.build = Path(request["build"])
        self.package = Path(request["package"])
        self.platform = request["platform"]
        self.manifest = request["manifest"]
        self.host = self.work / "host"
        self.host.mkdir()
        self.inputs = {}
        self.media = request["media"]
        self.data = dict(observations={}, inputs={}, processes=[], events=[], cleanup=[])
        self.deadline = time.monotonic() + self.manifest["timeout"]

    def save(self):
        tmp = self.work / "checkpoint.tmp"
        tmp.write_text(json.dumps(self.data, allow_nan=False), encoding="utf-8")
        tmp.replace(self.work / "checkpoint.json")

    def observe(self, name, actual, **evidence):
        if actual is None:
            raise ValueError("use unresolved() for absent observations")
        self._add(name, dict(actual=actual, evidence=evidence))

    def observe_many(self, values):
        """Checkpoint a batch once after validating every key and scalar value."""
        for name, actual in values.items():
            if name not in self.manifest["checks"] or name in self.data["observations"]:
                raise ValueError(f"unknown or repeated check {name}")
            if type(actual) not in (int, float, str, bool):
                raise ValueError(f"invalid observation for {name}")
        json.dumps(values, allow_nan=False)
        self.data["observations"].update({k: dict(actual=v) for k, v in values.items()})
        self.save()

    def unresolved(self, name, verdict, reason):
        if verdict not in UNRESOLVED or not reason:
            raise ValueError("invalid unresolved check")
        self._add(name, dict(verdict=verdict, reason=reason))

    def _add(self, name, data):
        if name not in self.manifest["checks"] or name in self.data["observations"]:
            raise ValueError(f"unknown or repeated check {name}")
        json.dumps(data, allow_nan=False)
        self.data["observations"][name] = data
        self.save()

    def event(self, action, **details):
        self.data["events"].append(dict(action=action, details=details))
        self.save()

    def prepare(self):
        media = self.media
        directory = self.work / "inputs"
        directory.mkdir()
        for name, spec in self.manifest.get("inputs", {}).items():
            path = self.package / spec["path"]
            expected = spec["sha256"]
            if not path.is_file() and media:
                path = Path(media) / expected
            if not path.is_file():
                raise Missing(f"{name}: supply {spec['path']} or --media-dir containing {expected}")
            dst = directory / name / Path(spec["path"]).name
            dst.parent.mkdir()
            shutil.copyfile(path, dst)
            actual = digest(dst)
            writable = spec.get("writable", False)
            self.data["inputs"][name] = dict(sha256=actual, writable=writable)
            if actual != expected:
                raise ValueError(f"{name}: SHA-256 {actual}, expected {expected}")
            dst.chmod(0o600 if writable else 0o400)
            self.inputs[name] = dst
        self.save()

    def remaining(self):
        seconds = self.deadline - time.monotonic()
        if seconds <= 0:
            raise TimeoutError("case deadline exceeded")
        return seconds

    def wait_for(self, predicate, description, interval=0.05):
        while True:
            if value := predicate():
                return value
            if time.monotonic() >= self.deadline:
                raise TimeoutError(f"waiting for {description}")
            time.sleep(interval)

    def _process(self, argv):
        path = Path(argv[0])
        if not path.is_file():
            raise Missing(f"missing executable {path}, build it first")
        info = dict(argv=[str(x).replace(str(self.work), "$WORK") for x in argv],
                    sha256=digest(path), returncode=None)
        self.data["processes"].append(info)
        self.save()
        return info

    def native(self, executable, *args):
        """Return combined output and status for explicit package-level scoring."""
        binary = self.build / executable
        if os.name == "nt" and not binary.suffix:
            binary = binary.with_suffix(".exe")
        argv = [binary, *args]
        info = self._process(argv)
        with subprocess.Popen(argv, cwd=self.work, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT) as proc:
            try:
                output, _ = proc.communicate(timeout=self.remaining())
            except BaseException:
                proc.kill()
                proc.wait()
                info["returncode"] = proc.returncode
                self.save()
                raise
        info["returncode"] = proc.returncode
        self.save()
        if proc.returncode < 0:
            raise RuntimeError(f"{executable} crashed ({proc.returncode})")
        return proc.returncode, output.decode()

    def terminal(self, check, executable, *args, passed, failed):
        """Match exactly one terminal line, even for programs that fail with exit 0."""
        code, output = self.native(executable, *args)
        matches = [(ok, line) for line in output.splitlines()
                   for ok, pattern in ((True, passed), (False, failed))
                   if re.fullmatch(pattern, line)]
        if len(matches) != 1:
            raise ValueError(f"expected a single terminal marker, got {len(matches)}")
        ok, line = matches[0]
        if ok and code:
            raise RuntimeError(f"success marker with nonzero status {code}")
        self.observe(check, ok, marker=line, returncode=code)

    def ctest(self, name):
        tool = shutil.which("ctest")
        if not tool:
            raise Missing("ctest is unavailable")
        selection = ("--test-dir", self.build, "-R", "^" + re.escape(name) + "$")
        status, listing = self.native(tool, *selection, "--show-only=json-v1")
        if status:
            raise RuntimeError(f"cannot list CTest case {name}: {listing[-500:]}")
        tests = json.loads(listing)["tests"]
        if len(tests) != 1 or not tests[0].get("command"):
            raise RuntimeError(f"missing CTest verdict for {name}: check registration and build")
        command = tests[0]["command"]
        self.event("ctest", name=name, command=command, sha256=digest(Path(command[0])))
        code, output = self.native(tool, *selection, "--no-tests=error", "--output-on-failure")
        verdict = re.search(r"1/1 Test +#\d+: " + re.escape(name) + r" .*?(Passed|Failed)", output)
        if not verdict or (verdict[1] == "Passed") != (code == 0):
            raise RuntimeError(f"missing or inconsistent CTest verdict for {name}: {output[-500:]}")
        return code, output

    def registered_checks(self):
        """Score each named CTest independently, preserving its failure diagnostics."""
        for name in self.manifest["checks"]:
            try:
                code, output = self.ctest(name)
            except (RuntimeError, OSError, ValueError) as exc:
                self.unresolved(name, "ERROR", str(exc))
                continue
            evidence = {"diagnostic": output[-1200:]} if code else {}
            self.observe(name, code == 0, **evidence)

    def screenshot(self, name):
        """Checkpoint a named guest frame while the debug session is active."""
        if not re.fullmatch(r"[a-z0-9][a-z0-9_-]*", name):
            raise ValueError("invalid screenshot name")
        data = self._client.video_png()
        width, height = struct.unpack_from(">II", data, 16)
        path = self.work / (name + ".png")
        with path.open("xb") as f:
            f.write(data)
        self.data.setdefault("screenshots", []).append(
            dict(name=name, width=width, height=height, sha256=digest(path)))
        self.save()

    @contextmanager
    def emulator(self, *args, rom=None):
        """Use only disposable paths from inputs or work for mounted media."""
        from gs2debug import Client
        if self.platform is None:
            raise ValueError("emulator requires a platform")
        sock = str(self.work / "debug.sock")
        argv = [self.build / "GSSquared", "--no-quit-confirm", "--debug", sock,
                "-p", str(self.platform), *args]
        if rom is not None:
            if not rom.is_file():
                raise Missing(f"missing ROM {rom}")
            self.data["rom_sha256"] = digest(rom)
        info = self._process(argv)
        client = Client()
        connected = False
        proc = subprocess.Popen(argv, cwd=self.work)
        try:
            def connect():
                if proc.poll() is not None:
                    raise RuntimeError(f"emulator exited during startup ({proc.returncode})")
                try:
                    client.connect(sock)
                except (FileNotFoundError, ConnectionRefusedError):
                    return False
                return True

            self.wait_for(connect, "debug socket")
            self.hello = client.hello()
            connected = True
            self._client = client
            # Reserve time for failure readback and protocol QUIT before the parent watchdog.
            self.deadline -= min(3, self.manifest["timeout"] / 5)
            try:
                yield client
            finally:
                failed = sys.exc_info()[0] is not None
                try:
                    self.screenshot("failure" if failed else "result")
                except Exception as exc:
                    self.data["screenshot_error"] = str(exc)
                    if not failed:
                        raise RuntimeError(f"result screenshot: {exc}") from exc
                finally:
                    self._client = None
        finally:
            errors = self.data["cleanup"]
            if connected:
                try:
                    client.quit()
                except Exception as exc:
                    errors.append(f"QUIT: {exc}")
            client.close()
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                errors.append("emulator did not exit after QUIT")
                proc.terminate()
                try:
                    proc.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            info["returncode"] = proc.returncode
            if proc.returncode:
                errors.append(f"emulator exit {proc.returncode}")
            self.save()
            if errors and sys.exc_info()[0] is None:
                raise RuntimeError("; ".join(errors))


def main():
    ctx = Context(read(Path(sys.argv[1])))
    sys.path[:0] = [str(ROOT / "clients/python/src"), str(ctx.package)]
    os.chdir(ctx.work)
    try:
        ctx.prepare()
        runpy.run_path(str(ctx.package / "run.py"))["collect"](ctx)
        ctx.data["finished"] = True
    except (Exception, KeyboardInterrupt) as exc:
        kind = "ERROR"
        if isinstance(exc, Missing):
            kind = "SKIP"
        elif isinstance(exc, (TimeoutError, subprocess.TimeoutExpired)):
            kind = "TIMEOUT"
        ctx.data.update(error_kind=kind, error=f"{type(exc).__name__}: {exc}")
        traceback.print_exc()
    ctx.save()


if __name__ == "__main__":
    main()
