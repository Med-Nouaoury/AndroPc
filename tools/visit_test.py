"""Tests visit.py against a pretended phone: python tools/visit_test.py"""
import os, pathlib, shutil, subprocess, sys, tempfile, time

HERE = pathlib.Path(__file__).resolve().parent
FAKE = '''
import os, sys, time
words = [w for w in sys.argv[1:]]
if words[0] == "-s": words = words[2:]
line = " ".join(words)
with open(os.environ["CALLS"], "a") as f: f.write(line + "\\n")
if os.environ.get("SLOW", "?") in line: time.sleep(60)
if os.environ.get("BREAK", "?") in line: sys.exit(1)
if line == "devices": print("List of devices attached" + os.environ.get("PHONES", "\\nA1\\tdevice"))
elif "ps -A" in line: print("ARGS\\nC:\\\\windows\\\\system32\\\\services.exe\\n" + os.environ.get("GAME", ""))
elif "ls files/sessions" in line: print("one.csv\\ntwo.csv")
elif " du " in line: print("4 .")
elif "cat files/ways-so-far.txt" in line: print("half of it")
elif "cat files/ways.txt files/ways-so-far.txt" in line: print("late")
elif "cat files/ways.txt" in line: print(os.environ.get("WAYS", "Playcrest 1\\nchosen: own, old ways: m"))
elif " cat " in line: print("time,pictures")
elif " tar " in line: print("x" * 5000)
elif "logcat" in line: print("Numbers")
elif "vkjson" in line: print("{}")
elif "pidof" in line: print("77")
elif "rm -f" in line: print("done")
elif "sha256sum" in line: print("0" * 64)
'''


def visit(folder, *words, **env):
    calls = folder / "calls"
    calls.unlink(missing_ok=True)
    (folder / "adb.py").write_text(FAKE)
    start = time.monotonic()
    done = subprocess.run([sys.executable, HERE / "visit.py", *words, "--keep", folder / "keep",
                           "--adb", sys.executable, str(folder / "adb.py")],
                          env={**os.environ, "CALLS": str(calls), **env}, capture_output=True, text=True)
    return done.stdout + done.stderr, calls.read_text() if calls.exists() else "", time.monotonic() - start, done.returncode


def fresh():
    return pathlib.Path(tempfile.mkdtemp(prefix="visit-"))


f = fresh()
out, calls, took, code = visit(f)
assert "2 new" in out and "MB copied" in out and "install -r" in calls and "notification" in calls, out + calls
assert calls.index(" tar ") < calls.index("rm -f") < calls.index("install -r"), calls
starts = [x for x in calls.splitlines() if "am start" in x]
assert len(starts) == 2 and all("/.MainActivity" in x for x in starts) and "find-ways" in starts[1], calls
assert "ways: chosen: own, old ways: m" in out and calls.index("install -r") < calls.index("find-ways") < calls.index("notification"), out + calls
assert "facts: 11 of 11" in out and "is open" in out, out
out, calls, took, code = visit(f)
assert "less than half a day ago" in out and not calls and code, out + calls
out, calls, took, code = visit(f, "--again", "--look")
assert "0 new" in out and " tar " in calls and not any(x in calls for x in ("install", "rm -f", "am start")), out + calls

out, calls, took, code = visit(fresh(), GAME="G:\\Game\\Game.exe")
assert "a game is running" in out and "install" not in calls and code, out + calls
out, calls, took, code = visit(fresh(), "--live", "--limit", "46", GAME="G:\\Game\\Game.exe")
assert "goes on" in out and "4 of 4" in out and "5 of 5" in out and not code, out
assert not any(x in calls for x in ("install", "rm -f", "am start", "input ", " tar ", "force-stop")), calls
out, calls, took, code = visit(fresh(), "--live", "--limit", "62")
assert "no game was opened" in out and code and took < 8, f"{out} {took}"
out, calls, took, code = visit(fresh(), PHONES="")
assert "no phone" in out and code, out
out, calls, took, code = visit(fresh(), BREAK=" tar ")
assert "without a copy" in out and "rm -f" not in calls and "install" not in calls and code, out + calls
out, calls, took, code = visit(fresh(), "--limit", "6", SLOW="install -r")
assert "time for this visit is over" in out and took < 9 and code, f"{out} {took}"
out, calls, took, code = visit(fresh(), "--limit", "24", WAYS="")
assert "not finished yet, what there is was copied" in out and "notification" in calls and took < 24, f"{out} {took}"

# The table of the two graphics drivers: the clock counts, and so does what was drawn.
sys.path.insert(0, str(HERE))
import drivers
made = drivers.table("""== own driver alone: exit code 0, 4000 ms
alone, now rooms
alone, rooms: 200.00@600 210.00@500-700 200.00@600 average 82.250
alone, plain: 1.00@600 average 62.309
== phone's driver alone: exit code 0, 4000 ms
alone, rooms: 160.00@600 160.00@600 average 82.260
alone, plain: 0.50@600 average 11.000
alone, now near
== something else: exit code 0, 1 ms
alone, plain: 9.00@600""")
assert "200.00us 600MHz 1.00" in made and "160.00us 600MHz 0.80\n" in made and made.count("WRONG") == 1 and "0.50us 600MHz 0.50 WRONG" in made, made

# The line for crashes, in a real shell with pretended programs: only a number may reach logcat, and the newest lines of our
# own programs are kept. logcat counts with -t before it looks at whose lines they are.
import visit as real
shell = shutil.which("sh")
if shell:
    for answer, wanted in (("echo 10467", "crashes of user 10467:\n-d -b crash -v time --uid=10467\n" + "\n".join(["last"] * 699)), ("echo run-as: unknown package; false", ""), ("false", "")):
        line = f"run_as() {{ {answer}; }}; logcat() {{ seq 9; echo \"$@\"; yes last | head -n 699; }}; " + real.FACTS["crashes.txt"].replace("run-as", "run_as")
        done = subprocess.run([shell, "-c", line], capture_output=True, text=True)
        assert done.stdout.strip() == wanted, (answer, done)
# The look at a game's memory, on a pretended process.
awk = shutil.which("awk")
if shell and awk:
    text = real.PIECES
    program = text[text.index("awk '") + 5:text.index("' $d/smaps")]
    pieces = '''7000000000-7008800000 rw-s 00000000 00:10 1  /dev/kgsl-3d0
Size:             139264 kB
Rss:                2048 kB
Swap:                  0 kB
7100000000-7100800000 rw-p 00000000 00:00 0
Size:               8192 kB
Rss:                4096 kB
Swap:               2048 kB
7200000000-7200800000 r-xp 00000000 fd:01 9  /data/a b/Game.exe
Size:               8192 kB
Rss:                5120 kB
Swap:                  0 kB
'''
    done = subprocess.run([awk, program], input=pieces, capture_output=True, text=True)
    assert sorted(done.stdout.splitlines()) == ["piece 1 136 2 0 kgsl 139264", "piece 1 8 4 2 nameless rw-p from 4096", "piece 1 8 5 0 Game.exe r-xp"], done
print("TEST passed")
