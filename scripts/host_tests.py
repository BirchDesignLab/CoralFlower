#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""CI's host tests (.github/workflows/check.yml, step "Host tests"), locally and side by side.

    wsl -- sh -c '~/cf-venv/bin/python scripts/host_tests.py [WORD ...]'     (WORD: only the groups naming it)

The tests are read from check.yml, so CI stays the one list. They run in a copy of the tree on WSL's own disk (fast,
and the checkout stays as it was). A group is a compile and what runs it; groups share nothing, so they run together.
Needs scripts/build_wsl.sh to have run once (the Python environment)."""
import concurrent.futures, os, re, shutil, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def statements(text):
    """the step's top-level shell statements: a loop with its body, a command with its continued lines"""
    out, cur, depth = [], [], 0
    for line in text.splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        cur.append(line)
        depth += len(re.findall(r"^\s*(?:for|while|if)\b", line)) - len(re.findall(r"^\s*(?:done|fi)\b|;\s*done\b", line))
        if depth == 0 and not line.endswith("\\"):
            out.append("\n".join(cur))
            cur = []
    return out


def groups(stmts):
    out = []
    for s in stmts:
        if re.match(r"set |mkdir|python3 -m pip", s):
            continue
        compiles = re.search(r"^\s*cc ", s, re.M)
        ran = out and any(not x.startswith("cc ") for x in out[-1])
        alone = re.match(r"python3 tests/(ble_tests|cf_headless_clock|cf_diag_build)", s)
        if not out or alone or (compiles and ran):
            out.append([])
        out[-1].append(s)
    return out


def main():
    yml = (ROOT / ".github/workflows/check.yml").read_text(encoding="utf-8")
    m = re.search(r"- name: Host tests\n\s+run: \|\n(.*?)\n\s+- name:", yml, re.S)
    text = "\n".join(l[10:] for l in m[1].splitlines())
    todo = [g for g in groups(statements(text)) if not sys.argv[1:] or any(w in "\n".join(g) for w in sys.argv[1:])]
    work = Path(tempfile.mkdtemp(prefix="cf-tests-", dir=Path.home()))
    env = dict(os.environ, PATH=f"{Path.home()}/cf-venv/bin:/usr/local/bin:/usr/bin:/bin")
    try:
        names = subprocess.run(["git", "-c", "safe.directory=*", "ls-files", "-coz", "--exclude-standard"], cwd=ROOT,
                               check=True, capture_output=True).stdout.decode().split("\0")
        for n in filter(None, names):
            if (ROOT / n).is_file():
                (work / n).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(ROOT / n, work / n)
        subprocess.run(["python3", "tools/build.py", "--gen-only"], cwd=work, env=env, check=True, capture_output=True)
        (work / "build/host").mkdir(parents=True, exist_ok=True)
        (work / "build/smoke.txt").write_text("wait 200\ndump\n")   # CI's step before builds the headless runner
        subprocess.run(["sh", "tools/emu/cf_headless.sh", "build/smoke.txt", "build/smoke"], cwd=work, env=env, check=True,
                       capture_output=True)

        def run(g):
            t = time.time()
            try:
                p = subprocess.run(["bash", "-euo", "pipefail", "-c", "\n".join(g)], cwd=work, env=env, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, errors="replace", timeout=540)
                return g, p.returncode, p.stdout, time.time() - t
            except subprocess.TimeoutExpired as e:
                return g, "timeout", (e.stdout or b"").decode(errors="replace"), time.time() - t

        bad = 0
        with concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) * 3 // 4)) as ex:
            for f in concurrent.futures.as_completed([ex.submit(run, g) for g in todo]):
                g, rc, out, dt = f.result()
                name = re.search(r"tests/(\w+)\.(?:c|py)|tests/\$(\w+)", "\n".join(g))
                print(f"{'ok  ' if rc == 0 else 'FAIL'} {name[0] if name else g[0][:60]}  {dt:.1f} s", flush=True)
                if rc != 0:
                    bad += 1
                    print(f"     exit {rc}\n     " + "\n     ".join(out.strip().splitlines()[-12:]), flush=True)
        print(f"{len(todo) - bad} of {len(todo)} groups passed")
        return 1 if bad else 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
