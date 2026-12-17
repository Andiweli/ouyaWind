"""Vita-Wind Converter: makes the folder the Vita needs from the player's own Morrowind. A small window (tkinter, which comes
with Python), or questions in the terminal where there is none. The converting itself is tools/convert/level.py, run beside it;
this only finds Morrowind, asks where to, shows how far it is and tidies up.

The launchers (Windows.bat, Mac.command, Linux.sh) bring a Python and the packages of requirements.txt. By hand, with those:

    python tools/converter/app.py                                                # the window
    python tools/converter/app.py --morrowind <folder> --to <folder>             # no window: converts and ends
"""
import argparse
import math
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONVERT = ROOT / "tools" / "convert"
sys.path.insert(0, str(CONVERT))
import crew                             # how many processes convert cells (tools/convert/crew.py)

MADE = "vitawind"                       # the folder made, as it goes on the card: ux0:data/vitawind
NEED_GB = 4                             # free space: 1.2 GB kept, as much again while it works


# ---- Morrowind

def entry(folder, name):
    """folder/name in whatever case it has there, or None."""
    try:
        return next((p for p in Path(folder).iterdir() if p.name.lower() == name.lower()), None)
    except OSError:
        return None


def morrowind(folder):
    """The Morrowind folder of one picked: itself, the one above (Data Files picked) or one inside. None: not there."""
    folder = Path(folder).expanduser()
    for f in (folder, folder.parent, folder / "Morrowind"):
        data = entry(f, "Data Files")
        if data and entry(data, "Morrowind.esm") and entry(data, "Morrowind.bsa"):
            return f
    return None


def steam_libraries(steam):
    out = [steam]
    for vdf in (steam / "steamapps" / "libraryfolders.vdf", steam / "config" / "libraryfolders.vdf"):
        try:
            out += [Path(m.replace("\\\\", "\\")) for m in re.findall(r'"path"\s+"([^"]+)"', vdf.read_text(errors="replace"))]
        except OSError:
            pass
    return out


def guesses():
    home = Path.home()
    steam = [home / "Library/Application Support/Steam", home / ".steam/steam", home / ".local/share/Steam",
             home / ".var/app/com.valvesoftware.Steam/.local/share/Steam"]
    out = []
    if os.name == "nt":
        import winreg
        for root, key, value in ((winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Bethesda Softworks\Morrowind", "Installed Path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Bethesda Softworks\Morrowind", "Installed Path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\GOG.com\Games\1440163901", "path"),
                                 (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\GOG.com\Games\1435828767", "path")):
            try:
                with winreg.OpenKey(root, key) as k:
                    out.append(Path(winreg.QueryValueEx(k, value)[0]))
            except OSError:
                pass
        for drive in "CDEFG":
            out += [Path(f"{drive}:/GOG Games/Morrowind"), Path(f"{drive}:/Games/Morrowind")]
            steam += [Path(f"{drive}:/Program Files (x86)/Steam"), Path(f"{drive}:/Program Files/Steam"), Path(f"{drive}:/SteamLibrary")]
    # (Windows programs kept by CrossOver, Whisky and Wine: their drive C:)
    bottles = [home / ".wine"]
    for shelf in (home / "Library/Application Support/CrossOver/Bottles", home / ".cxoffice", home / "Library/Containers/com.isaacmarovitz.Whisky/Bottles"):
        try:
            bottles += list(shelf.iterdir())
        except OSError:
            pass
    for b in bottles:
        for programs in ("Program Files (x86)", "Program Files"):
            steam.append(b / "drive_c" / programs / "Steam")
            out.append(b / "drive_c" / programs / "Bethesda Softworks/Morrowind")
        out.append(b / "drive_c/GOG Games/Morrowind")
    for s in steam:
        for lib in steam_libraries(s):
            out.append(lib / "steamapps/common/Morrowind")
    return out


def find_morrowind():
    for g in guesses():
        try:
            found = morrowind(g) if g.is_dir() else None
        except OSError:
            found = None
        if found:
            return found
    return None


def example():
    """Where Morrowind's folder usually is, on a computer like this one."""
    if os.name == "nt":
        return ("Steam: C:\\Program Files (x86)\\Steam\\steamapps\\common\\Morrowind\n"
                "GOG: C:\\GOG Games\\Morrowind")
    if sys.platform == "darwin":
        return ("CrossOver, Whisky or Wine: on the bottle's drive C, in steamapps/common/Morrowind\n"
                "From a PC: copy the whole Morrowind folder to this Mac and choose that")
    return "Steam: ~/.local/share/Steam/steamapps/common/Morrowind\nGOG: where you installed it"


def addons(folder):
    data = entry(folder, "Data Files")
    return [n for n in ("Tribunal", "Bloodmoon") if data and entry(data, n + ".esm") and entry(data, n + ".bsa")]


# ---- converting

# What the converter says as a step begins, what is shown for it, and the seconds it took in a run of the whole game on the
# Mac it was timed on; the world, before them, got WORLD_RATE of its work done a second there with each process
WORLD_RATE = 0.00149
STEPS = [("  placed 0/", "Putting the world together", 15), ("placeable at", "Reading the characters", 5),
         ("skeletons:", "Reading the conversations", 8), ("  travel:", "Preparing the effects", 17),
         ("particle pieces", "Drawing the map", 16), ("  movie 1/", "Converting the movies", 45),
         ("  movies:", "Saving the pictures", 1), ("  packed 0/", "Packing", 31), ("zlib:", "Finishing", 6)]


class Estimate:
    """How far a conversion is and how long is left, from what it says and when. Nothing here knows the edition of the game
    or the computer: the world's share done and the time it took give this computer's speed, with as many processes as work
    on it at the moment; the steps after it are taken to be as much slower than on the Mac they were timed on as the world
    was, until they show otherwise."""

    def __init__(self, now):
        self.began = self.last = self.step_at = now
        self.text, self.world, self.jobs = "Reading Morrowind", 0.0, 1
        self.recent = []                        # (when, share of the world, processes x seconds so far)
        self.worked = 0.0                       # processes x seconds
        self.slow = 1.0                         # this computer's time for what took the Mac 1
        self.step, self.part, self.took = -1, 0.0, []    # the step it is at, how far into it, (here, on the Mac) of those done
        self.end, self.asked, self.shown = None, now, 0.0

    def line(self, line, now):
        m = re.match(r"\s+(\d+)/(\d+) cells, ([\d.]+)% of the work, [\d.]+s, (\d+) proc", line)
        if m:
            self.worked += (now - self.last) * self.jobs
            self.last, self.world, self.jobs = now, float(m[3]) / 100, int(m[4])
            self.text = f"Building the world: {int(m[1]):,} of {int(m[2]):,} places"
            self.recent.append((now, self.world, self.worked))
            while len(self.recent) > 2 and now - self.recent[1][0] > 60:
                self.recent.pop(0)
            if self.world > 0.02:
                self.slow = WORLD_RATE / (self.world / max(1.0, self.worked))
        elif line.startswith("cells on") and " in " not in line:
            self.last, self.text = now, "Building the world"
            self.jobs = int(re.search(r"\d+", line)[0])
            self.recent = []                    # (from the first places on: the processes take a while to start)
        elif m := re.match(r"  (?:placed|packed) (\d+)/(\d+)|  movie .* (\d+)% done", line):
            self.part = int(m[3]) / 100 if m[3] else int(m[1]) / max(1, int(m[2]))
        for k in range(self.step + 1, len(STEPS)):
            if line.lstrip().startswith(STEPS[k][0].lstrip()):
                if self.step >= 0:
                    self.took.append((now - self.step_at, sum(s[2] for s in STEPS[self.step:k])))
                self.step, self.step_at, self.text = k, now, STEPS[k][1]
                if not line.startswith("  placed"):
                    self.part = 0.0

    def left(self, now):
        here, mac = (sum(t[k] for t in self.took) for k in (0, 1))
        slow = here / mac if mac >= 15 else self.slow
        if self.step < 0:
            (_, w0, j0), (_, w1, j1) = (self.recent[0], self.recent[-1]) if self.recent else ((0, 0, 0), (0, 0, 0))
            if w1 - w0 < 0.03 or j1 <= j0:
                return None
            return (1 - self.world) / ((w1 - w0) / (j1 - j0) * self.jobs) + sum(s[2] for s in STEPS) * slow
        gone, whole = now - self.step_at, STEPS[self.step][2] * slow
        rest = gone * (1 - self.part) / self.part if self.part > 0.1 else max(whole - gone, 0.1 * whole)
        return rest + sum(s[2] for s in STEPS[self.step + 1:]) * slow

    def says(self, now):
        """(what it does, share of the whole, what is left in words or "")"""
        left = self.left(now)
        if left is not None:
            # (eased over some seconds: one slow place isn't ten minutes more)
            ease = 1 - math.exp((self.asked - now) / (12 if self.step < 0 else 4))
            self.end = now + left if self.end is None else self.end + ease * (now + left - self.end)
        self.asked = now
        if self.end is None:
            self.shown = max(self.shown, min(0.03, (now - self.began) / 3000))
            return self.text, self.shown, ""
        left = max(3.0, self.end - now)
        self.shown = max(self.shown, min(0.995, (now - self.began) / (now - self.began + left)))
        return self.text, self.shown, "less than a minute left" if left < 55 else f"about {int(left / 60 + 0.75)} min left"


class Conversion:
    """level.py beside this program, read as it goes. It runs in a thread of its own: how (an Estimate) says how far it is."""

    def __init__(self, game, to, names, area=None, jobs=0):
        self.game, self.out, self.names, self.area, self.jobs = Path(game), Path(to) / MADE / "data", names, area, jobs
        self.log = Path(to) / MADE / "converter-log.txt"
        self.wanted = Path(to) / MADE / "converter-cores.txt"      # (crew.jobs_wanted reads it as it goes)
        self.how = Estimate(time.time())
        self.proc, self.stopped, self.error = None, False, ""

    def command(self):
        args = [sys.executable, "-u", str(ROOT / "tools" / "vita" / "convert.py")]
        args += ["--towns", self.area] if self.area else ["--world"]
        args += ["--" + n.lower() for n in self.names]
        return args + (["--jobs", str(self.jobs)] if self.jobs else [])

    def use(self, jobs):
        """That many processes from now on."""
        self.jobs = jobs
        try:
            self.wanted.write_text(str(jobs))
        except OSError:
            pass

    def run(self, step=lambda how: None):
        self.out.mkdir(parents=True, exist_ok=True)
        self.jobs = self.jobs or crew.default_jobs()
        self.use(self.jobs)
        env = dict(os.environ, VITAWIND_MORROWIND_DIR=str(self.game), VITAWIND_OUT=str(self.out), PYTHONIOENCODING="utf-8",
                   PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1",
                   PYTHONHASHSEED="0",          # (the same files each time, in the same order)
                   VITAWIND_JOBS_FILE=str(self.wanted))
        for k in ("VITAWIND_PLUGINS", "VITAWIND_OVERLAY_DIRS", "VITAWIND_TRIBUNAL", "VITAWIND_BLOODMOON"):
            env.pop(k, None)
        flags = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
        last = []
        self.how = Estimate(time.time())
        with open(self.log, "w", encoding="utf-8") as log:
            self.proc = subprocess.Popen(self.command(), cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                         text=True, encoding="utf-8", errors="replace", **flags)
            for line in self.proc.stdout:
                log.write(f"{time.time() - self.how.began:7.1f} {line}")
                log.flush()
                last = (last + [line.rstrip()])[-12:]
                self.how.line(line, time.time())
                step(self.how)
            code = self.proc.wait()
        self.wanted.unlink(missing_ok=True)
        if self.stopped:
            self.error = "Stopped. Convert again to go on from there."
        elif code or not (self.out / "converted.txt").is_file():
            said = [x for x in last if x.strip()]
            self.error = (said[-1] if said else f"the converter ended with {code}") + f"\n\nAll it said is in {self.log}"
        if not self.error:
            # (what it keeps so that a second run is quick: as big as the rest, and nobody's to copy)
            for name in ("cell_cache", "map_base"):
                shutil.rmtree(self.out.parent / name, ignore_errors=True)
            # (of all it said, what each step took stays: how good the time it showed was on this computer)
            how, now = self.how, time.time()
            steps = [(STEPS[k][1], a, b) for k, (a, b) in enumerate(how.took)] + [(STEPS[how.step][1], now - how.step_at, STEPS[how.step][2])]
            self.log.write_text(
                f"Converted in {took(now - how.began)}.\n{platform.platform()}, {crew.most_jobs()} cores, {self.jobs} used at the end, "
                f"{crew.free_mb() or 0} MB of memory free now\n\nThe world: {how.worked:.0f} s x processes (this computer / the "
                f"Mac: {how.slow:.2f})\n" + "".join(f"{name}: {a:.0f} s ({b} s on the Mac)\n" for name, a, b in steps), encoding="utf-8")
        return not self.error

    def stop(self):
        self.stopped = True
        if self.proc and self.proc.poll() is None:
            # (with the processes it started)
            if os.name == "nt":
                subprocess.run(["taskkill", "/F", "/T", "/PID", str(self.proc.pid)], capture_output=True)
            else:
                import signal
                try:
                    os.killpg(self.proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass


def problem(game, to):
    """Why it can't start, or None."""
    if not game or not morrowind(game):
        return "That folder isn't Morrowind's: it should have a Data Files folder with Morrowind.esm and Morrowind.bsa in it."
    if not entry(morrowind(game), "Morrowind.ini"):
        return ("Morrowind.ini is missing from that folder: the weather, the water and the questions about your character are in "
                "it. Copy it there from where Morrowind was installed, or install Morrowind again.")
    to = Path(to).expanduser()
    if not to.is_dir():
        return "The folder to save to isn't there."
    found = morrowind(game).resolve()
    if found == to.resolve() or found in to.resolve().parents:
        return "Choose a folder outside Morrowind's own to save to."
    free = shutil.disk_usage(to).free / 1e9
    if free < NEED_GB:
        return f"That needs about {NEED_GB} GB free, and there are {free:.1f} GB."
    return None


def after(to, game):
    """What to do with it."""
    return (f"Copy this folder to the Vita's memory card, so that it becomes ux0:data/{MADE}:\n\n    {Path(to) / MADE}\n\n"
            f"Copy Morrowind's own files too, so that they become ux0:data/{MADE}/Data Files (not needed with OpenMW's Vita port "
            f"installed: its copy is used):\n\n    {entry(game, 'Data Files')}\n\nVitaShell copies over USB: press Select in it.")


def took(seconds):
    m = int(seconds // 60)
    return f"{m} min {int(seconds % 60)} s" if m else f"{int(seconds)} s"


# ---- the window

NIGHT, PLATE, BRONZE, GOLD, BONE, ASH = "#0c0a08", "#1c1712", "#8c5c26", "#d4ac66", "#eedebe", "#968a74"


def window(tk, filedialog, ttk):
    app = tk.Tk()
    app.title("Vita-Wind Converter")
    app.configure(bg=NIGHT, padx=28, pady=22)
    app.resizable(False, False)
    style = ttk.Style(app)
    style.theme_use("clam")
    style.configure("Gold.Horizontal.TProgressbar", troughcolor=PLATE, background=GOLD, bordercolor=PLATE, lightcolor=GOLD, darkcolor=GOLD)
    style.configure("TButton", background=PLATE, foreground=BONE, bordercolor=BRONZE, focuscolor=GOLD, padding=(14, 7))
    style.map("TButton", background=[("active", BRONZE), ("disabled", NIGHT)], foreground=[("disabled", ASH)])
    style.configure("Go.TButton", background=BRONZE, foreground=BONE, font=("", 13, "bold"), padding=(24, 9))
    style.map("Go.TButton", background=[("active", GOLD), ("disabled", PLATE)], foreground=[("active", NIGHT), ("disabled", ASH)])

    def label(text, size=12, color=BONE, **k):
        return tk.Label(app, text=text, bg=NIGHT, fg=color, font=("", size), justify="left", anchor="w", wraplength=590, **k)

    label("Vita-Wind Converter", 20, GOLD).grid(row=0, column=0, columnspan=2, sticky="w")
    label("Makes the files Vita-Wind needs from your own copy of Morrowind. Your Morrowind folder is only read.", 12, ASH).grid(
        row=1, column=0, columnspan=2, sticky="w", pady=(2, 18))

    game, to = tk.StringVar(), tk.StringVar()

    def field(row, title, about, var, ask):
        label(title, 14, GOLD).grid(row=row, column=0, columnspan=2, sticky="w")
        label(about, 12).grid(row=row + 1, column=0, columnspan=2, sticky="w", pady=(2, 4))
        e = tk.Entry(app, textvariable=var, width=62, bg=PLATE, fg=BONE, insertbackground=GOLD, relief="flat", highlightthickness=1,
                     highlightbackground=BRONZE, highlightcolor=GOLD, disabledbackground=PLATE, disabledforeground=ASH)
        e.grid(row=row + 2, column=0, sticky="we", ipady=6, pady=(3, 2))

        def browse():
            d = filedialog.askdirectory(title=ask, initialdir=var.get() or str(Path.home()))
            if d:
                var.set(str(Path(d)))
        b = ttk.Button(app, text="Choose...", command=browse)
        b.grid(row=row + 2, column=1, padx=(10, 0), sticky="we")
        return e, b
    widgets = [*field(2, "1. Your Morrowind folder", "The folder the game is installed in. It has Morrowind.exe and a folder named "
                      "Data Files in it. The Steam version is recommended.", game, "Your Morrowind folder (the one with Data Files in it)")]
    note = label("", 11, ASH, height=2)
    note.config(anchor="nw")
    note.grid(row=5, column=0, sticky="nw", pady=(2, 18))
    find = ttk.Button(app, text="Find it for me")
    find.grid(row=5, column=1, padx=(10, 0), pady=(4, 18), sticky="nwe")
    widgets += [find, *field(6, "2. Where to save", f"A new folder named {MADE} is made in here. That is the one to copy to your Vita.",
                             to, "Where to make the folder to copy")]
    # How many cores, and whether there is memory for that many: it can be changed while it converts
    label(f"3. Processor cores to use (1 to {crew.most_jobs()} on this computer)", 14, GOLD).grid(row=9, column=0, columnspan=2, sticky="w", pady=(16, 0))
    cores = tk.Frame(app, bg=NIGHT)
    cores.grid(row=10, column=0, columnspan=2, sticky="w", pady=(6, 0))
    fewer, more = ttk.Button(cores, text="\u2212", width=2), ttk.Button(cores, text="+", width=2)
    number = tk.Label(cores, text="", bg=NIGHT, fg=BONE, font=("", 16, "bold"), width=3)
    room = tk.Label(cores, text="", bg=NIGHT, fg=ASH, font=("", 11), justify="left", anchor="w")
    for k, x in enumerate((fewer, number, more, room)):
        x.grid(row=0, column=k, padx=(0, 14 if x is more else 4))
    state = label("", 12)
    state.grid(row=11, column=0, columnspan=2, sticky="w", pady=(16, 4))
    bar = ttk.Progressbar(app, style="Gold.Horizontal.TProgressbar", maximum=1.0, length=640)
    bar.grid(row=12, column=0, columnspan=2, sticky="we")
    go = ttk.Button(app, text="Convert", style="Go.TButton")
    go.grid(row=13, column=0, columnspan=2, pady=(18, 0))
    app.columnconfigure(0, weight=1, minsize=610)
    now = {"job": None, "began": 0.0, "done": None, "cores": crew.default_jobs()}

    def change(by=0):
        now["cores"] = n = min(crew.most_jobs(), max(1, now["cores"] + by))
        number.config(text=str(n))
        job = now["job"]
        world = not job or job.how.step < 0             # (the steps after the world use one)
        if job and by and world:
            job.use(n)
        fewer.config(state="normal" if n > 1 and world else "disabled")
        more.config(state="normal" if n < crew.most_jobs() and world else "disabled")
        free = crew.free_mb()
        if not world:
            room.config(text="The rest is done by one.", fg=ASH)
        elif free is None:
            room.config(text="More is faster. Each needs about 2 GB of memory.", fg=ASH)
        elif job:
            # (what is free is what those at work have left)
            room.config(text=f"{free / 1000:.1f} GB of memory free." + (" That may be too many." if free < 1500 else " You can change it now."),
                        fg=GOLD if free < 1500 else ASH)
        else:
            fit = crew.jobs_with_room(free)
            room.config(text=f"More is faster. Each needs about 2 GB of memory: {free / 1000:.0f} GB is free, enough for {fit}.",
                        fg=GOLD if n > fit else ASH)

    def watch():
        change()
        app.after(4000, watch)
    fewer.config(command=lambda: change(-1))
    more.config(command=lambda: change(1))
    watch()

    def look(*_):
        f = morrowind(game.get()) if game.get() else None
        have = addons(f) if f else []
        note.config(text=example() if not game.get() else "That isn't it: a Data Files folder with Morrowind.esm and Morrowind.bsa "
                    "should be in there." if not f else
                    "That's it: Morrowind" + (" with " + " and ".join(have) if have else "") + ".", fg=GOLD if game.get() and not f else ASH)
        state.config(text="")
    game.trace_add("write", look)
    look()

    def search():
        found = find_morrowind()
        if found:
            game.set(str(found))
        else:
            note.config(text="It isn't in any of the usual places. Choose the folder the game is installed in above.", fg=GOLD)
    find.config(command=search)

    def busy(on):
        for x in widgets:
            x.configure(state="disabled" if on else "normal")
        go.config(text="Stop" if on else "Convert")

    def tick():
        job = now["job"]
        if not job:
            return
        gone = time.time() - now["began"]
        says, bar["value"], left = job.how.says(time.time())
        state.config(text=f"{says}...\n{took(gone)} so far" + (f", {left}" if left else ""), fg=BONE)
        if now["done"] is None:
            app.after(200, tick)
            return
        now["job"] = None
        busy(False)
        if now["done"]:
            bar["value"] = 1.0
            state.config(text=f"Done in {took(gone)}.\n\n" + after(to.get(), morrowind(game.get())), fg=BONE)
        else:
            bar["value"] = 0.0
            state.config(text=job.error, fg=GOLD)

    def press():
        if now["job"]:
            now["job"].stop()
            return
        why = problem(game.get(), to.get()) if game.get() else "Choose your Morrowind folder first."
        if why:
            state.config(text=why, fg=GOLD)
            return
        f = morrowind(game.get())
        job = now["job"] = Conversion(f, Path(to.get()).expanduser(), addons(f), jobs=now["cores"])
        now.update(began=time.time(), done=None)
        busy(True)

        def work():
            ok = False
            try:
                ok = job.run()
            except Exception as e:
                job.error = f"{type(e).__name__}: {e}"
            now["done"] = ok
        threading.Thread(target=work, daemon=True).start()
        tick()
    go.config(command=press)

    def close():
        if now["job"]:
            now["job"].stop()
        app.destroy()
    app.protocol("WM_DELETE_WINDOW", close)
    desk = Path.home() / "Desktop"
    to.set(str(desk if desk.is_dir() else Path.home()))
    return app


# ---- no window

def terminal(a):
    game = a.morrowind
    ask = sys.stdin and sys.stdin.isatty() and not (a.morrowind and a.to)
    if ask:
        if not game:
            print(f"Your Morrowind folder is the one with Morrowind.exe and Data Files in it. The Steam version is recommended.\n{example()}\n")
            game = input("Your Morrowind folder (Enter alone: look for it): ").strip().strip('"')
        if not game:
            game = find_morrowind()
            print(f"Found {game}" if game else "It isn't in any of the usual places.")
        if game and not a.to:
            a.to = input(f"Where to save the {MADE} folder [{Path.cwd()}]: ").strip().strip('"')
    if not game:
        sys.exit("Say which folder is Morrowind's: --morrowind <folder>, the one with Data Files in it.")
    to = Path(a.to or Path.cwd()).expanduser()
    why = problem(game, to)
    if why:
        sys.exit(why)
    game = morrowind(game)
    names = addons(game)
    print(f"Morrowind: {game}" + (f", with {' and '.join(names)}" if names else ""))
    job, began, shown = Conversion(game, to, names, a.towns, a.jobs), time.time(), [None]

    def step(how):
        says, share, left = how.says(time.time())
        if int(share * 100) != shown[0]:
            shown[0] = int(share * 100)
            print(f"{shown[0]:3d}%  {says}" + (f", {left}" if left else ""), flush=True)
    try:
        ok = job.run(step)
    except KeyboardInterrupt:
        job.stop()
        sys.exit("Stopped.")
    if not ok:
        sys.exit(job.error)
    print(f"Done in {took(time.time() - began)}.\n\n{after(to, game)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--morrowind", help="the Morrowind folder: the one with Data Files in it")
    ap.add_argument("--to", help="where the vitawind folder is made")
    ap.add_argument("--towns", help="only the land round these towns (Balmora,Seyda Neen): a quick try")
    ap.add_argument("--jobs", type=int, default=0, help="processor cores to use (each needs about 2 GB of memory)")
    ap.add_argument("--no-window", action="store_true")
    a = ap.parse_args()
    if not (a.no_window or a.morrowind or a.to):
        try:
            import tkinter as tk
            from tkinter import filedialog, ttk
            window(tk, filedialog, ttk).mainloop()
            return
        except Exception as e:          # (no tkinter in this Python, or no screen)
            print(f"No window here ({e}): asking here instead.\n")
    terminal(a)


if __name__ == "__main__":
    main()
