"""One short visit to the phone, so that its owner gets it back quickly.

    python tools/visit.py              everything below, at most three minutes in all
    python tools/visit.py --look       only read the recordings
    python tools/visit.py --live       only read, while the owner opens a game themselves: where its memory goes

In this order: read what the app recorded while its owner played, its log and settings
and the phone's heat and memory, copy the saved games to this computer, remove what
earlier measuring left behind, install the app if the phone has another build, open its
own page once, and let the app find out with its own small test programs which ways of its
graphics driver are fast here. Then a notification says that the cable can go.

Rules that are kept here, and not left to whoever runs it:
  - the whole visit ends after LIMIT seconds, whatever is still open;
  - it never opens a game, and leaves at once if one is running (with --live the owner opens it, and nothing is changed);
  - one visit per half day. Another one needs --again, and that needs the owner's word.
"""
import argparse, datetime, hashlib, pathlib, subprocess, sys, time

LIMIT = 180
PAUSE = 12 * 3600
APP = "com.andropc.app"
ROOT = pathlib.Path(__file__).resolve().parent.parent
APK = ROOT / "app/build/outputs/apk/debug/app-debug.apk"
ADB = pathlib.Path.home() / "AppData/Local/Android/Sdk/platform-tools/adb.exe"
# Files that our own measuring put on the phone. Nothing else there is touched.
OURS = "ballast hold.txt who.sh a1 a2 f1 f2 settings.txt u.xml".split()


class TimeUp(Exception):
    pass


class Phone:
    def __init__(self, adb, limit):
        self.adb, self.end, self.serial = adb, time.monotonic() + limit, []

    def left(self):
        return self.end - time.monotonic()

    def run(self, *words, most=20, to=None, say=None):
        """Runs one adb command. Returns its text, or None if it failed or took too long."""
        wait = min(most, self.left())
        if wait <= 0:
            raise TimeUp
        try:
            done = subprocess.run([*self.adb, *self.serial, *words], **({"input": say.encode()} if say else {"stdin": subprocess.DEVNULL}),
                                  stdout=to or subprocess.PIPE, stderr=subprocess.STDOUT if not to else subprocess.DEVNULL,
                                  timeout=wait)
        except subprocess.TimeoutExpired:
            if self.left() <= 0:
                raise TimeUp from None
            return None
        if done.returncode:
            return None
        return "" if to else done.stdout.decode("utf-8", "replace").replace("\r", "").strip()

    def shell(self, line, most=20):
        return self.run("shell", line, most=most)

    def find(self):
        lines = (self.run("devices", most=10) or "").splitlines()[1:]
        ready = [x.split()[0] for x in lines if x.endswith("\tdevice")]
        if len(ready) != 1:
            return "no phone" if not lines else "the phone has not allowed this computer" if not ready else "more than one phone"
        self.serial = ["-s", ready[0]]

    def playing(self):
        """Whether a Windows game runs: its programs are named after a drive, unlike Wine's own."""
        out = self.shell("ps -A -o ARGS")
        if out is None:
            return True
        return any(x[1:3] == ":\\" and "\\windows\\" not in x.lower() for x in out.splitlines())


def recordings(phone, folder):
    names = phone.shell(f"run-as {APP} ls files/sessions")
    if not names:
        return "none"
    old = {p.name for p in folder.parent.glob("*/*.csv")}
    new = [n for n in names.split() if n.endswith(".csv") and n not in old]
    for name in new[-8:]:
        with open(folder / name, "wb") as f:
            if phone.run("exec-out", "run-as", APP, "cat", f"files/sessions/{name}", to=f) is None:
                f.close()
                (folder / name).unlink()
                return "failed"
    ends = phone.shell(f"dumpsys activity exit-info {APP}")
    (folder / "ended.txt").write_text(ends or "", encoding="utf-8")
    return f"{len(new[-8:])} new"


# What one visit has to bring, so that no second one is needed. Only about our app and the
# phone's heat, clocks and memory: other apps, their crashes and their messages are not read.
FACTS = {
    "log.txt": "logcat -d -v time -s AndroPC",
    "options.xml": f"run-as {APP} cat shared_prefs/options.xml",
    "learned.xml": f"run-as {APP} cat shared_prefs/learned.xml",
    # Which graphics driver the app chose after its test, and how our own programs crashed.
    "driver.txt": f"run-as {APP} cat files/windows/playcrest-driver",
    # The first line shows that the phone was asked at all: up to 0.9.3 this held only an error, because a phone with a second
    # user (Samsung's Secure Folder) does not list packages to a computer.
    "crashes.txt": f"u=$(run-as {APP} id -u); case $u in ''|*[!0-9]*) ;; *) echo \"crashes of user $u:\"; logcat -d -b crash -v time --uid=$u | tail -n 700;; esac",
    # What the last two games printed, also when Android closed them (KeptLog.kt).
    "games.txt": f"run-as {APP} sh -c 'cat files/logs/earlier-*.txt; echo; echo ==== the last game; cat files/logs/last-*.txt'",
    "phone.txt": "getprop ro.build.version.release; cat /proc/meminfo; df /data; dumpsys battery; dumpsys thermalservice;"
                 " for f in gpu_available_frequencies thermal_pwrlevel num_pwrlevels gpuclk; do echo $f; cat /sys/class/kgsl/kgsl-3d0/$f; done",
    # What an earlier visit measured and was over too soon to bring along. The next measurement writes over it.
    "ways-late.txt": f"run-as {APP} sh -c 'cat files/ways.txt files/ways-so-far.txt'",
    # What the phone's own graphics driver says about itself.
    "vulkan.txt": "cmd gpu vkjson",
    # How full the graphics driver's own store of prepared shaders is (it forgets some when it is full), and for which games.
    "shaders.txt": f"run-as {APP} sh -c 'cd no_backup/shaders && du -sk . && find . -type f | wc -l && ls -la . *' | head -n 60;"
                   f" run-as {APP} ls -la files/windows/drive_c/users/player/AppData/Local/dxvk; grep ' /data ' /proc/mounts",
    # Which programs Android closed to get memory, in what order and why. A game is the last of them.
    "closed.txt": "logcat -d -b main,system,events -v time -t \"$(date -d @$(($(date +%s) - 1800)) '+%m-%d %H:%M:%S.000')\""
                  " lmkd:I killinfo:I lowmemorykiller:I am_kill:I am_proc_died:I am_low_memory:I '*:S' | grep -v 'cached 0' | tail -n 900",
}


def facts(phone, folder, only=None):
    missing = []
    for name, line in FACTS.items():
        if only and name not in only:
            continue
        text = phone.shell(line + " 2>/dev/null; true", most=10)
        if text:
            (folder / name).write_text(text, encoding="utf-8")
        else:
            missing.append(name)
    asked = len(only or FACTS)
    return f"{asked - len(missing)} of {asked}" + (", without " + " ".join(missing) if missing else "")


# One look at our own processes: how much memory each has, and for the game what kinds of memory it is made of. A piece that
# the graphics chip can read ("kgsl") counts as "touched" only where the processor has written or read it, so a large piece
# that is hardly touched is memory which the phone gives away for nothing.
PIECES = r"""
exec 2>/dev/null
grep -E '^(MemFree|MemAvailable|Cached|SwapFree|AnonPages|Mapped|Shmem|Slab|SUnreclaim|KernelStack|PageTables|Kgsl)' /proc/meminfo
for d in /proc/[0-9]*; do
  [ -r $d/smaps ] || continue
  n=$(tr '\0' ' ' < $d/cmdline | cut -c1-70); [ -n "$n" ] || continue
  echo "process ${d#/proc/} $(grep -E '^(RssAnon|RssFile|RssShmem|VmSwap)' $d/status | tr -s '\t \n' ' ') $n"
done
for d in /proc/[0-9]*; do
  [ -r $d/smaps ] || continue
  case "$(tr '\0' ' ' < $d/cmdline)" in [D-Zd-z]:*) ;; *) continue ;; esac
  echo "pieces of ${d#/proc/}"
  awk '
    function done_() {
      if (!size) return
      if (name ~ /kgsl/) { if (size >= 4096) { k = "kgsl " size; } else k = "kgsl small" }
      else if (name == "") { b = 1; while (b * 4 <= size) b *= 4; k = "nameless " perm " from " b }
      else { n = split(name, part, "/"); k = part[n] " " perm }
      c[k]++; s[k] += size; r[k] += rss; w[k] += swap
    }
    /^[0-9a-f]+-[0-9a-f]+ / { done_(); perm = $2; name = $6; for (i = 7; i <= NF; i++) name = name " " $i; size = rss = swap = 0; next }
    /^Size:/ { size = $2 } /^Rss:/ { rss = $2 } /^Swap:/ { swap = $2 }
    END { done_(); for (k in c) if (r[k] + w[k] > 1024 || s[k] > 16384) print "piece", c[k], int(s[k] / 1024), int(r[k] / 1024), int(w[k] / 1024), k }
  ' $d/smaps
done
"""
# What a game has written into its own part of the registry: many keep their picture settings there.
REGISTRY = r"""awk '/^\[/ { on = tolower($0) ~ /^\[software/ && tolower($0) !~ /wine|microsoft|classes|andropc/ } on' files/windows/user.reg | cut -c1-300 | head -n 400"""


def live(phone, folder):
    """The owner opens a game, and this looks at it every few seconds until it ends. It presses, opens and stops nothing."""
    if not phone.playing():
        phone.shell("cmd notification post -t Playcrest playcrest-visit 'Open the game now.'", most=5)
        print("         Now the owner opens the game.", flush=True)
    while not phone.playing():
        if phone.left() < 60:
            return "failed, no game was opened"
        time.sleep(2)
    start, looks = time.monotonic(), 0
    with open(folder / "pieces.txt", "w", encoding="utf-8") as f:
        while phone.left() > 35 and phone.playing():
            text = phone.run("shell", f"run-as {APP} sh", most=20, say=PIECES)
            f.write(f"=== {time.monotonic() - start:.0f} s\n{text or 'no answer'}\n")
            f.flush()
            looks += bool(text)
            time.sleep(6)
    ended = not phone.playing()
    (folder / "registry.txt").write_text(phone.run("shell", f"run-as {APP} sh", most=8, say=REGISTRY) or "", encoding="utf-8")
    return f"{looks} looks in {time.monotonic() - start:.0f} s, the game " + ("ended" if ended else "goes on")


def before(phone, folder):
    """The logs that a new start pushes out."""
    result = facts(phone, folder, {"games.txt", "log.txt", "closed.txt", "learned.xml"})
    (folder / "games.txt").exists() and (folder / "games.txt").rename(folder / "games-before.txt")
    return result


def after(phone, folder):
    return facts(phone, folder, {"games.txt", "log.txt", "closed.txt", "crashes.txt", "learned.xml"})


def saves(phone, folder):
    """The saved games of every Windows program. Prepared shaders and crash dumps are most of
    this folder (600 of 630 MB once), and the phone makes them again, so they stay there."""
    file = folder / "saves.tar"
    with open(file, "wb") as f:
        out = phone.run("exec-out", "run-as", APP, "tar", "-C", "files/windows/drive_c/users",
                        "--exclude=dxvk", "--exclude=*.dmp", "-cf", "-", "player", most=45, to=f)
    if out is None or file.stat().st_size < 1024:
        file.unlink()
        return "failed"
    return f"{file.stat().st_size / 1e6:.1f} MB copied"


def clean(phone, _):
    out = phone.shell("cd /data/local/tmp && rm -f " + " ".join(OURS) + " && echo done")
    return "done" if out == "done" else "failed"


def install(phone, _):
    if not APK.exists():
        return "there is no build"
    want = hashlib.sha256(APK.read_bytes()).hexdigest()
    sum_ = f"sha256sum $(pm path {APP} | sed -n s/package://p | head -1)"
    if (phone.shell(sum_) or "").startswith(want):
        return "already there"
    if phone.playing():
        return "not installed, a game started"
    phone.run("install", "-r", str(APK), most=110)
    return "installed" if (phone.shell(sum_) or "").startswith(want) else "failed, the old build stays"


def opens(phone, _):
    """Opens the app's own page, not a game, so that a build that cannot start is not left behind unseen."""
    if phone.playing():
        return "not tried, a game started"
    phone.shell(f"am start -n {APP}/.MainActivity >/dev/null; sleep 4", most=12)
    version = phone.shell(f"dumpsys package {APP} 2>/dev/null | grep -m1 versionName | cut -d= -f2")
    return f"{version} is open" if phone.shell(f"pidof {APP}") else "failed, the app does not stay open"


def ways(phone, folder):
    """What the app would do before the first game after an update, about a minute: compares the ways of its graphics driver.
    The owner's first game then starts at once, and what was measured is known without a game."""
    if phone.playing():
        return "not tried, a game started"
    phone.shell(f"run-as {APP} sh -c 'rm -f files/ways.txt files/ways-so-far.txt; touch files/find-ways'; am start -S -n {APP}/.MainActivity >/dev/null", most=12)
    while phone.left() > 12:
        time.sleep(3)
        text = phone.shell(f"run-as {APP} cat files/ways.txt 2>/dev/null; true", most=8)
        if text:
            (folder / "ways.txt").write_text(text, encoding="utf-8")
            chosen = [x for x in text.splitlines() if x.startswith("chosen: ")]
            return chosen[0] if chosen else "failed, see ways.txt"
    text = phone.shell(f"run-as {APP} cat files/ways-so-far.txt 2>/dev/null; true", most=8)
    if text:
        (folder / "ways-so-far.txt").write_text(text, encoding="utf-8")
    return "not finished yet" + (", what there is was copied" if text else "") + ". The app goes on by itself, and the next visit brings the rest"


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument("--look", action="store_true")
    ask.add_argument("--live", action="store_true")
    ask.add_argument("--again", action="store_true")
    ask.add_argument("--adb", nargs="+", default=[str(ADB)], help="for the test")
    ask.add_argument("--limit", type=float, default=LIMIT)
    ask.add_argument("--keep", type=pathlib.Path, default=ROOT / "phone")
    a = ask.parse_args()
    stamp = a.keep / "last-visit"
    if stamp.exists() and time.time() - stamp.stat().st_mtime < PAUSE and not a.again:
        sys.exit("There was a visit less than half a day ago. Work with what it brought.")
    start = time.monotonic()
    phone = Phone(a.adb, min(a.limit, LIMIT))
    bad = 0
    try:
        why = phone.find() or ("a game is running" if not a.live and phone.playing() else None)
        if why:
            sys.exit(f"No visit: {why}.")
        folder = a.keep / datetime.datetime.now().strftime("%Y-%m-%d-%H%M%S")
        folder.mkdir(parents=True)
        stamp.touch()
        for step in [recordings, before, live, after, recordings] if a.live else [recordings, facts, saves] if a.look else [recordings, facts, saves, clean, install, opens, ways]:
            result = step(phone, folder)
            bad += "failed" in result
            print(f"{time.monotonic() - start:5.0f} s  {step.__name__}: {result}", flush=True)
            if step is saves and "failed" in result:
                print("         Nothing is changed on the phone without a copy of the saved games.")
                break
        phone.shell(f"cmd notification post -t Playcrest playcrest-visit '{'Something failed' if bad else 'Done'}. You can unplug the cable.'", most=5)
    except TimeUp:
        bad += 1
        print(f"Stopped after {time.monotonic() - start:.0f} s: the time for this visit is over.")
    print(f"The visit took {time.monotonic() - start:.0f} s. The cable can go.")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
