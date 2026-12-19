#!/usr/bin/env python3
"""Parallel, resumable runner for the Phase 3 experiment matrix.

Firmware (one image per scheduler and traffic profile) is compiled once and
copied into each run directory. Every run executes in its own headless Cooja JVM
and writes logs/phase3_matrix/<run>.log. A log gets its final name only after
Cooja reports TEST OK, so an interrupted matrix continues where it stopped.

  run_matrix.py                     full matrix
  run_matrix.py --jobs 4            limit parallelism
  run_matrix.py --only n20_mixed    substring filter on run names
  run_matrix.py --list              print the plan and its completion state
  run_matrix.py --smoke             lossy-channel smoke tests (6 nodes, 600 s)
"""
import argparse
import concurrent.futures as cf
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from xml.sax.saxutils import escape

import topology

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
CONTIKI = ROOT / "third_party" / "contiki-ng"
COOJA = CONTIKI / "tools" / "cooja"
JAVA = ROOT / "third_party" / "jdk-25" / "bin" / "java"
FW_SRC = ROOT / "simulations" / "phase2_smoke"
BUILD = HERE / "build"
LOGS = ROOT / "logs" / "phase3_matrix"

# Variant name -> (SCHED of the Makefile, extra compiler flags). Orchestra runs
# with its default unicast period (17 slots, low energy) and with 7 slots, the
# best-delivering period of a sweep over {7, 11, 17, 31} at 30 nodes.
VARIANTS = {
    "orchestra": ("orchestra", ""),
    "orchestra7": ("orchestra", "-DORCHESTRA_CONF_UNICAST_PERIOD=7"),
    "msf": ("msf", ""),
    "schc_aware": ("schc_aware", ""),
}
SCHEDULERS = tuple(VARIANTS)
DURATION_S = 1800
SUCCESS_RATIO_RX = 0.85

# Per-node offered load. telem_s / bulk_s: periods in seconds (bulk_s 0 = off).
PROFILES = {
    "mixed": {"telem_s": 20, "bulk_s": 120},
    "telemetry": {"telem_s": 10, "bulk_s": 0},
    "burst": {"telem_s": 60, "bulk_s": 40},
}
SCENARIOS = ((10, "mixed"), (20, "mixed"), (30, "mixed"), (20, "telemetry"), (20, "burst"))
# Seeds 1-10 cover every scenario. Seeds 11-20 were added later, with frozen
# sources, for the scenarios whose results vary most between topologies.
SEEDS = range(1, 21)
EXTENDED = ((20, "mixed"), (30, "mixed"), (20, "burst"))

SMOKE_NODES = [(0, 0), (40, 0), (0, 40), (80, 0), (40, 40), (0, 80)]
SMOKE_DURATION_S = 600
# With the stock 7 link-layer retries TSCH hides all channel losses from SCHC.
# "smoke_l2r1" allows one retry only, to exercise ACK-on-Error recovery.
SMOKE_PROFILES = {
    "smoke": {"telem_s": 10, "bulk_s": 60},
    "smoke_l2r1": {"telem_s": 10, "bulk_s": 60, "flags": "-DTSCH_CONF_MAC_MAX_FRAME_RETRIES=1"},
}


def cooja_build_version():
    """Firmware interface version Cooja passes to make (checked by Contiki-NG)."""
    src = COOJA / "java" / "org" / "contikios" / "cooja" / "Cooja.java"
    m = re.search(r'CONTIKI_NG_BUILD_VERSION\s*=\s*"(\d+)"', src.read_text(encoding="utf-8"))
    return m.group(1)


def build_firmware(sched, profile):
    """Compile node.c once for (scheduler, profile) and return the image."""
    cfg = PROFILES[profile]
    d = BUILD / "fw" / f"{sched}_{profile}"
    make_sched, sched_flags = VARIANTS[sched]
    flags = f"{sched_flags} {cfg.get('flags', '')}" + (f" -DTELEM_S={cfg['telem_s']} -DBULK_S={cfg['bulk_s']} "
             f"\"-DBULK_FIRST_S=(60+random_rand()%{max(1, cfg['bulk_s'])})\"")
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for f in ("node.c", "project-conf.h", "Makefile"):
        shutil.copy(FW_SRC / f, d / f)
    with open(d / "build.out", "w", encoding="utf-8") as out:
        subprocess.run(
            ["make", "-j2", "node.cooja", "TARGET=cooja", f"SCHED={make_sched}",
             f"CONTIKI={CONTIKI}", f"SRC={ROOT / 'src'}", f"PROFILE_FLAGS={flags}",
             "LIBNAME=build/cooja/node.cooja", f"COOJA_VERSION={cooja_build_version()}"],
            cwd=d, stdout=out, stderr=subprocess.STDOUT, check=True)
    image = d / "build" / "cooja" / "node.cooja"
    if not image.exists():
        raise RuntimeError(f"no firmware in {d}")
    return image


def source_digest():
    """Hash of everything that determines the firmware and the scenarios."""
    h = hashlib.sha256()
    files = [p for p in sorted((ROOT / "src").rglob("*")) if p.suffix in (".c", ".h")]
    files += [FW_SRC / f for f in ("node.c", "project-conf.h", "Makefile")]
    files += [HERE / "topology.py"]
    for p in files:
        h.update(p.read_bytes())
    h.update(repr((VARIANTS, PROFILES, DURATION_S, SUCCESS_RATIO_RX)).encode())
    return h.hexdigest()


def make_csc(name, fw, nodes, seed, duration_s, ratio):
    motes = "\n".join(f"""      <mote>
        <interface_config>
          org.contikios.cooja.interfaces.Position
          <pos x="{x}" y="{y}" />
        </interface_config>
        <interface_config>
          org.contikios.cooja.contikimote.interfaces.ContikiMoteID
          <id>{i}</id>
        </interface_config>
      </mote>""" for i, (x, y) in enumerate(nodes, 1))
    script = (f"TIMEOUT({duration_s * 1000}, log.testOK());\n"
              "while(true) {\n"
              "  log.log(time + \"\\tID:\" + id + \"\\t\" + msg + \"\\n\");\n"
              "  YIELD();\n}")
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<simconf>
  <simulation>
    <title>{name}</title>
    <randomseed>{seed}</randomseed>
    <motedelay_us>1000000</motedelay_us>
    <radiomedium>
      org.contikios.cooja.radiomediums.UDGM
      <transmitting_range>{topology.TX_RANGE_M}</transmitting_range>
      <interference_range>{topology.INTERFERENCE_RANGE_M}</interference_range>
      <success_ratio_tx>1.0</success_ratio_tx>
      <success_ratio_rx>{ratio}</success_ratio_rx>
    </radiomedium>
    <events>
      <logoutput>40000</logoutput>
    </events>
    <motetype>
      org.contikios.cooja.contikimote.ContikiMoteType
      <description>{name}</description>
      <source>[CONFIG_DIR]/node.c</source>
      <commands>{HERE / 'install_fw.sh'} {fw}</commands>
{motes}
    </motetype>
  </simulation>
  <plugin>
    org.contikios.cooja.plugins.ScriptRunner
    <plugin_config>
      <script>{escape(script)}</script>
      <active>true</active>
    </plugin_config>
  </plugin>
</simconf>
"""


def run_one(name, fw, nodes, seed, duration_s, ratio, final):
    """Run one simulation; returns (name, ok, wall seconds)."""
    work = BUILD / "runs" / name
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    shutil.copy(FW_SRC / "node.c", work / "node.c")
    csc = work / f"{name}.csc"
    csc.write_text(make_csc(name, fw, nodes, seed, duration_s, ratio), encoding="utf-8")
    t0 = time.time()
    with open(work / "cooja.out", "w", encoding="utf-8") as out:
        rc = subprocess.run(
            [str(JAVA), "-Xms128M", "-Xmx512M", "-XX:+UseSerialGC", "-XX:TieredStopAtLevel=4",
             "--enable-native-access", "ALL-UNNAMED",
             "-cp", f"{COOJA / 'build/libs/cooja.jar'}:{COOJA / 'build/libs/lib'}/*",
             "org.contikios.cooja.Main", "--no-gui", f"--contiki={CONTIKI}", f"--cooja={COOJA}",
             f"--logdir={work}", f"--random-seed={seed}", str(csc)],
            cwd=work, stdout=out, stderr=subprocess.STDOUT).returncode
    log = work / "COOJA.testlog"
    ok = rc == 0 and log.exists() and "TEST OK" in _tail(log, work / "cooja.out")
    if ok:
        shutil.move(log, final)
        shutil.rmtree(work, ignore_errors=True)
    return name, ok, time.time() - t0


def _tail(*paths):
    text = ""
    for p in paths:
        with open(p, "rb") as f:
            f.seek(max(0, p.stat().st_size - 4096))
            text += f.read().decode("utf-8", "replace")
    return text


def plan(smoke):
    if smoke:
        return [(f"phase3_lossy_{p}_{s}", s, p, SMOKE_NODES, 1, SMOKE_DURATION_S,
                 ROOT / "logs" / f"phase3_lossy_{p}_{s}.log")
                for p in SMOKE_PROFILES for s in SCHEDULERS]
    runs = []
    for seed in SEEDS:  # seed-major order: every prefix of the matrix is balanced
        for n, profile in SCENARIOS if seed <= 10 else EXTENDED:
            for s in SCHEDULERS:
                name = f"n{n}_{profile}_{s}_s{seed:02d}"
                runs.append((name, s, profile, topology.generate(n, seed), seed, DURATION_S,
                             LOGS / f"{name}.log"))
    return runs


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    ap.add_argument("--only", default="", help="run names containing this substring")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--smoke", action="store_true")
    ap.add_argument("--force", action="store_true", help="rerun completed runs")
    args = ap.parse_args()

    if args.smoke:
        PROFILES.update(SMOKE_PROFILES)
        args.force = True
    runs = [r for r in plan(args.smoke) if args.only in r[0]]
    todo = [r for r in runs if args.force or not r[6].exists()]
    print(f"{len(runs)} runs planned, {len(runs) - len(todo)} complete, {len(todo)} to run, "
          f"{args.jobs} jobs", flush=True)
    if args.list:
        for r in runs:
            print(("done " if r[6].exists() else "todo ") + r[0])
        return 0
    if not todo:
        return 0

    LOGS.mkdir(parents=True, exist_ok=True)
    if not args.smoke:
        # Never mix logs of different firmware or parameters in one matrix.
        stamp, digest = LOGS / "SOURCE_DIGEST", source_digest()
        if any(r[6].exists() for r in plan(False)) and (
                not stamp.exists() or stamp.read_text().strip() != digest):
            print("existing logs were produced by different sources; move them away first")
            return 2
        stamp.write_text(digest + "\n")
    images = sorted({(r[1], r[2]) for r in todo})
    with cf.ThreadPoolExecutor(max(1, args.jobs // 2)) as ex:
        fw = dict(zip(images, ex.map(lambda a: build_firmware(*a), images)))
    print(f"{len(fw)} firmware images built", flush=True)

    failed, t0 = [], time.time()
    with cf.ThreadPoolExecutor(args.jobs) as ex:
        futs = [ex.submit(run_one, name, fw[(s, prof)], nodes, seed, dur, SUCCESS_RATIO_RX, final)
                for name, s, prof, nodes, seed, dur, final in todo]
        for i, f in enumerate(cf.as_completed(futs), 1):
            name, ok, wall = f.result()
            if not ok:
                failed.append(name)
            print(f"[{i}/{len(todo)}] {'ok  ' if ok else 'FAIL'} {name} {wall:.0f}s "
                  f"(elapsed {(time.time() - t0) / 60:.1f} min)", flush=True)
    print(f"finished: {len(todo) - len(failed)} ok, {len(failed)} failed {failed}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
