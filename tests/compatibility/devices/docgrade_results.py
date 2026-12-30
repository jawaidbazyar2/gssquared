"""Replay the 59 existing DOCGRADE predicates against saved readings.

Supply the unmodified DOCGRADE.SYSTEM and one or more RESULTSn.BIN files
or private compatibility run JSON files. No emulator or guest code runs.
"""
import argparse
import base64
from collections import Counter
import hashlib
import json
import operator
from pathlib import Path
import zlib

SYSTEM_SHA256 = "59d63b9dd32d9000f5da8052cef8f0c506b8e51c8c7a075a73e622480ba6634b"


class Grader:
    """Interpret the predicate table at $01:2E53, including native statistics."""

    def __init__(self, program):
        if hashlib.sha256(program).hexdigest() != SYSTEM_SHA256:
            raise ValueError("Expected the DOCGRADE.SYSTEM from Ensoniq Test Suite v1.1")
        self.program = program

    def word(self, offset):
        return int.from_bytes(self.program[offset:offset + 2], "little")

    def pointer(self, table, test):
        # $01:2000 was copied from $00:7000. The original load address is $2000.
        return 0x3000 + self.word(table + 2 * test)

    def label(self, test):
        return self.program[self.pointer(0x5ec9, test):].split(b"\0")[0].decode("ascii")

    def weight(self, value):
        # $01:2DE3 normalizes the fraction, then interpolates between table entries.
        value &= 0xffff
        exponent = value.bit_length() - 1
        normalized = value << (15 - exponent)
        k = ((normalized >> 7) & 255) * 2
        fraction = self.word(0x9034 + k) + (self.word(0x9234 + k) * (normalized & 127) >> 7) + 0x9e40
        return ((exponent - 2 + (fraction >> 16)) * 4096 + ((fraction & 65535) >> 4)) & 65535

    def scan_score(self, data):
        # $01:2BF6. Estimate the phase with voice 0, then compare the other
        # three histograms with and without the slot-dependent adjustment.
        histograms = [Counter(data[i:i+96]) for i in range(0x30c, 0x48c, 96)]
        first = histograms[0]
        k = max(range(256), key=lambda i: first[i] + first[(i + 1) & 255])
        upper = first[(k + 1) & 255]
        pair = first[k] + upper
        phase = min(65535, (upper << 16) // pair)

        def fit(histogram, x):
            x = min(0xfae1, max(0x051f, x & 65535))
            lo, hi = self.weight(-x), self.weight(x)
            return max(histogram[i] * lo + histogram[(i + 1) & 255] * hi for i in range(256))

        score = sum(fit(histograms[i], phase - self.word(0x943c + 2 * i)) - fit(histograms[i], phase)
                    for i in (1, 2, 3))
        return pair >= 87 and score >= 59093, f"pair={pair}/96 (min 87) score={score} (min 59093)"

    def statistics(self, data, index):
        if index == 0:
            return self.scan_score(data)

        def trials(which):
            # +810 holds 200 rounds of eight probes each. Discard invalid
            # records and skip the flag/delay byte in each remaining record.
            return [data[p+1:p+8] for p in range(0x810 + 8*which, 0x3a10, 64) if not data[p] & 128]

        if index == 1:
            def frequency(probe, value):
                values = [v[0] for v in trials(probe)]
                values.extend(data[i+1] for i in range(0x3a10 + 2*probe, len(data), 4)
                              if not data[i] & 128)
                return values.count(value), len(values)
            hi, a = frequency(0, 0x66)
            lo, b = frequency(1, 0x44)
            diff = hi*b - lo*a
            ok = bool(a and b) and hi*2 >= a and 16*diff >= a*b >= 4*diff
            return ok, f"redirected high={hi}/{a} low={lo}/{b}"
        if index == 2:
            # The six reference weights are the immediate constants at $01:270A–2A12.
            def distribution(probe, targets, size):
                samples = trials(probe)
                n = len(samples)
                if not n:
                    return False, "no samples"
                counts = Counter(r[:size] for r in samples if not self.program[0x8e32+r[0]])
                measured = [counts[bytes.fromhex(pattern)] for pattern in targets]
                other = n-sum(measured)
                error = other*2560 + sum(abs(num*2560 - weight*n)
                                         for num, weight in zip(measured, targets.values()))
                return error * 10 <= n * 2560 * 3, (
                    f"counts={measured}, other={other}, error={error/(n*2560):.4f}")
            a, off = distribution(2, {"d7805ad722": 1968, "11805a1122": 592}, 5)
            b, on = distribution(3, {"22825ad72233": 662, "33835a11d733": 653,
                                     "22825a112233": 650, "33835ad72233": 595}, 6)
            return a and b, f"off {off}, on {on} (max 0.30 each)"
        if index == 3:
            samples = trials(7)
            n = len(samples)
            reg = sum(x[3] == 0xb6 for x in samples)
            ram = sum(x[3] != 0xb6 and x[4] == 0xb6 for x in samples)
            lost = n - reg - ram
            return (n > 0 and 20*lost >= n >= 4*lost and 5*min(reg, ram) >= n,
                    f"RAM={ram} register={reg} lost={lost}/{n} (5–25% lost, at least 20% each destination)")
        if index == 4:
            samples = trials(4)
            found = [x[0] for x in samples if self.program[0x8e32 + x[0]]]
            unique = len(set(found))
            return 5*len(found) >= len(samples) and unique >= 4, (
                f"recognized fetches={len(found)}/{len(samples)} (min 20%), distinct={unique} (min 4)")
        if index == 5:
            a, b = trials(5), trials(6)
            first = sum(x[3:5] == b"\xa7\x72" for x in a)
            second = sum(self.program[0x8f33 + x[0]] != 0 for x in b)
            return (bool(a and b) and 25*first >= 2*len(a) and 100*second >= 3*len(b),
                    f"INC={first}/{len(a)} (min 8%), MVN={second}/{len(b)} (min 3%)")
        raise ValueError(f"Unknown statistic {index}")

    def evaluate(self, test, data):
        # $01:2334 uses postfix operations on unsigned words. Only the
        # subtraction of two DATA readings wraps at eight bits.
        op2 = {7: operator.add, 8: operator.eq, 9: operator.ne, 10: operator.lt,
               11: operator.le, 12: operator.gt, 13: operator.ge, 14: operator.and_, 15: operator.or_}
        pc = self.pointer(0x5e53, test)
        stack = []
        seen = {}
        while True:
            op = self.program[pc]
            pc += 1
            if op == 0:
                if len(stack) != 1:
                    raise ValueError("Unexpected predicate stack depth")
                return bool(stack.pop()), " ".join(f"+{k:03X}={v:02X}" for k, v in seen.items())
            if op == 1:
                k = self.word(pc)
                pc += 2
                seen[k] = data[k]
                stack.append(data[k])
            elif op == 2:
                stack.append(self.program[pc])
                pc += 1
            elif op == 4:
                y = stack.pop()
                stack[-1] = (stack[-1] - y) & 255
            elif op == 6:
                stack[-1] = 1 if stack[-1] == 255 else stack[-1] + 1
            elif op in op2:
                y = stack.pop()
                stack[-1] = op2[op](stack[-1], y)
            elif op == 16:
                stack[-1] = not stack[-1]
            elif op in (17, 18):
                a, b = self.program[pc:pc+2]
                pc += 2
                stack[-1] = a <= stack[-1] <= b if op == 17 else (stack[-1] & a) == b
            elif op == 19:
                return self.statistics(data, self.program[pc])
            elif op == 20:
                stack[-1] *= self.program[pc]
                pc += 1
            else:
                raise ValueError(f"Unknown predicate opcode {op:02X} at {pc-1:04X}")

    def failures(self, data):
        if len(data) != 18384 or data[0x800:0x808] != bytes.fromhex("47580101c8000808"):
            raise ValueError("Expected 18,384-byte DOCGRADE v1.1 readings with a GX header")
        failed = {}
        for test in range(59):
            passed, detail = self.evaluate(test, data)
            if not passed:
                failed[self.label(test)] = detail
        return failed


def captures(path):
    if path.suffix.lower() != ".json":
        yield str(path), path.read_bytes()
        return
    found = False
    for case in json.loads(path.read_text(encoding="utf-8"))["cases"]:
        for event in case.get("events", []):
            if event["action"] != "docgrade":
                continue
            details = event["details"]
            data = zlib.decompress(base64.b64decode(details["bin_zlib_base64"]))
            if hashlib.sha256(data).hexdigest() != details["sha256"]:
                raise ValueError("Corrupt DOCGRADE readings in " + str(path))
            found = True
            yield f"{path} {case['id']}", data
    if not found:
        raise ValueError(f"No DOCGRADE captures in {path}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path, help="extracted DOCGRADE.SYSTEM")
    parser.add_argument("files", type=Path, nargs="+", help="RESULTSn.BIN or compatibility run JSON")
    parser.add_argument("--details", action="store_true", help="show failed inputs and statistics")
    args = parser.parse_args()
    try:
        grader = Grader(args.program.read_bytes())
        for path in args.files:
            for name, data in captures(path):
                failed = grader.failures(data)
                print(f"{name}  {59-len(failed)}/59", *failed)
                if args.details:
                    for test, evidence in failed.items():
                        print(f"  {test}  {evidence}")
    except (OSError, ValueError, KeyError, zlib.error) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
