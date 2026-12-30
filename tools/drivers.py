"""Compares the phone's own graphics driver with ours: python tools/drivers.py phone/.../ways.txt

Reads what Windows.measurePhonesDriver left there. A time only counts when both drivers drew the same,
and the chip's clock belongs to it: a chip at half its clock needs longer with any driver."""
import re, statistics, sys


def read(text):
    """For each driver and each kind of work: all times in millionths of a second, all clocks, and what was drawn."""
    found, name = {}, None
    for line in text.splitlines():
        if line.startswith("== "):
            name = re.match(r"== (.*?): exit code", line).group(1)
        elif name and name.endswith(" alone") and (part := re.match(r"alone, (\w+):((?: [\d.]+@[\d-]+)+)(?: average ([\d.]+))?", line)):
            times, clocks, drew = found.setdefault(name.removesuffix(" alone"), {}).setdefault(part[1], ([], [], set()))
            for one in part[2].split():
                time, clock = one.split("@")
                times.append(float(time))
                clocks.append(statistics.mean(map(int, clock.split("-"))))
            if part[3]:
                drew.add(float(part[3]))
    return found


def table(text):
    found = read(text)
    names = list(found)
    if not names:
        return "no driver was measured"
    lines = ["work       " + "".join(f"{name[:26]:>28}" for name in names)]
    for part, (times, clocks, drew) in found[names[0]].items():
        line, base = f"{part:11}", statistics.median(times)
        for name in names:
            if part not in found[name]:
                line += f"{'-':>28}"
                continue
            its, at, own = found[name][part]
            # In turns of the clock, where the phone tells it. Work that waits for memory does not follow the clock.
            cycles = f" {statistics.median(its) * statistics.mean(at) / base / statistics.mean(clocks):.2f}" if all(clocks) and all(at) else ""
            same = "" if not drew or not own or abs(min(own) - min(drew)) < 0.5 and max(own) - min(own) < 0.5 else " WRONG"
            line += f"{f'{statistics.median(its):.2f}us {statistics.mean(at):.0f}MHz{cycles}{same}':>28}"
        lines.append(line)
    return "\n".join(lines + ["The last number is the work in turns of the chip's clock, compared with the first driver. Less is better."])


if __name__ == "__main__":
    print(table(open(sys.argv[1], encoding="utf-8").read()))
