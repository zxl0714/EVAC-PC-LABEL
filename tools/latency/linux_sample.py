"""Sample a running game, its threads and discharging system batteries. No game input."""
import argparse
import json
import math
import os
from pathlib import Path
import time


def stat(path):
    raw = (path / "stat").read_text()
    fields = raw[raw.rindex(")") + 2:].split()
    if fields[0] in {"Z", "X"}:
        raise ProcessLookupError(path.name)
    return int(fields[19]), int(fields[11]) + int(fields[12])


def threads(process):
    snapshot = {}
    for task in (process / "task").iterdir():
        try:
            started, ticks = stat(task)
            switches = sum(int(line.split()[1]) for line in (task / "status").read_text().splitlines()
                           if line.startswith(("voluntary_ctxt_switches:", "nonvoluntary_ctxt_switches:")))
            snapshot[(task.name, started)] = ((task / "comm").read_text().strip(), ticks, switches)
        except (FileNotFoundError, ProcessLookupError):
            continue
    return snapshot


def watts(root=Path("/sys/class/power_supply")):
    total = 0
    try:
        for device in root.iterdir():
            if (device / "type").read_text().strip() != "Battery":
                continue
            if (device / "scope").exists() and (device / "scope").read_text().strip() == "Device":
                continue
            if (device / "status").read_text().strip() != "Discharging":
                return None
            if (device / "power_now").exists():
                total += abs(int((device / "power_now").read_text())) / 1e6
            else:
                total += abs(int((device / "current_now").read_text()) *
                             int((device / "voltage_now").read_text())) / 1e12
    except (OSError, ValueError):
        return None
    return total or None


def sample(pid, seconds):
    proc = Path("/proc") / str(pid)
    hz = os.sysconf("SC_CLK_TCK")
    before = threads(proc)
    start_id, start_cpu = stat(proc)
    start = time.monotonic()
    readings = []
    while True:
        readings.append(watts())
        left = seconds - (time.monotonic() - start)
        if left <= 0:
            break
        time.sleep(min(1.0, left))
    end_id, end_cpu = stat(proc)
    elapsed = time.monotonic() - start
    if start_id != end_id:
        raise RuntimeError("PID changed during sample")
    scale = 100 / (hz * elapsed)
    rows = []
    for key, (name, ticks, switches) in threads(proc).items():
        if key in before:
            _, t0, s0 = before[key]
            rows.append(dict(tid=int(key[0]), name=name, cpu_pct=round((ticks - t0) * scale, 2),
                             context_switches_per_sec=round((switches - s0) / elapsed, 2)))
    return dict(pid=pid, seconds=round(elapsed, 3), cpu_pct=round((end_cpu - start_cpu) * scale, 2),
                battery_watts=round(sum(readings) / len(readings), 3) if None not in readings else None,
                battery_samples=readings, threads=sorted(rows, key=lambda row: -row["cpu_pct"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int)
    parser.add_argument("--seconds", type=float, default=50.0)
    args = parser.parse_args()
    if args.pid < 1 or not math.isfinite(args.seconds) or args.seconds <= 0:
        parser.error("PID and duration must be positive")
    try:
        print(json.dumps(sample(args.pid, args.seconds), indent=2))
    except (OSError, RuntimeError) as error:
        parser.error(f"Sample unavailable: {error}")
