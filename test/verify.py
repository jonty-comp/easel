#!/usr/bin/env python3
"""Build and run the native checks:  python3 verify.py [PICTURE...]"""
import os
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
sys.path.insert(0, os.path.join(here, ".."))
import art
import mkpic


def decode(d):
    """An independent MacPaint decoder, to compare with the C one."""
    out, i = bytearray(), 512
    while len(out) < 72 * 720:
        c = d[i]
        if c < 128:
            out += d[i + 1:i + 2 + c]
            i += c + 2
        else:
            out += d[i + 1:i + 2] * (257 - c if c > 128 else 0)
            i += 2 if c > 128 else 1
    return bytes(out)


with tempfile.TemporaryDirectory() as tmp:
    exe = os.path.join(tmp, "easel_test")
    subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-function",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    os.path.join(here, "easel_test.c"), "-o", exe], check=True)

    files = art.make()
    names = list(files)
    for n in names:
        open(os.path.join(tmp, n), "wb").write(files[n][0])
    good = [os.path.join(tmp, n) for n in ("1 Sphere", "3 Rings", "4 Chart", "6 Wrapped")]
    # Independent pieces, so they run side by side.
    jobs = [[exe], [exe] + [os.path.join(tmp, n) for n in names]] + [[exe, "--damage", g] for g in good]
    procs = [subprocess.Popen(j, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for j in jobs]
    outs = [p.communicate()[0] for p in procs]
    for p, o in zip(procs, outs):
        if p.returncode:
            sys.exit("FAILED %s\n%s" % (p.args[1:], o))

    for n, line in zip(names, outs[1].splitlines()):
        data, want = files[n]
        got = line.split()
        assert got[0] == want, (n, line)
        if want == "paint":
            page = decode(data[128:] if n == "6 Wrapped" else data)
            s = 0
            for b in page:
                s = (s * 31 + b) & 0xFFFFFFFF
            assert int(got[1]) == s, (n, "decoded differently")
    print(outs[0] + "".join(outs[2:]), end="")

    for f in sys.argv[1:]:                      # files of your own to try
        print(os.path.basename(f), subprocess.run([exe, f], capture_output=True, text=True, check=True).stdout.strip())
print("all ok")
