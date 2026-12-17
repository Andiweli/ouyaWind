"""Vita-Wind Converter: makes the folder the Vita needs from the player's own Morrowind. A small window (tkinter, which comes
with Python), or questions in the terminal where there is none. The converting itself is tools/convert/level.py, run beside it;
this only finds Morrowind, asks where to, shows how far it is and tidies up.

The launchers (Windows.bat, Mac.command, Linux.sh) bring a Python and the packages of requirements.txt. By hand, with those:

    python tools/converter/app.py                                                # the window
    python tools/converter/app.py --morrowind <folder> --to <folder>             # no window: converts and ends
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONVERT = ROOT / "tools" / "convert"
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

# What the converter says as it goes -> what is shown, and how far that is (a share of the whole, from a run of the whole game)
STAGES = [("cells on", "Building the world", 0.03), ("movies:", "Converting the movies", 0.80), ("  art:", "Saving the pictures", 0.84),
          ("zlib:", "Packing", 0.90), ("refnums.bin:", "Finishing", 0.97), ("converted.txt:", "Done", 1.0)]


class Conversion:
    """level.py beside this program, read as it goes. step(text, share) is called from a thread of its own."""

    def __init__(self, game, to, names, area=None, jobs=0):
        self.game, self.out, self.names, self.area, self.jobs = Path(game), Path(to) / MADE / "data", names, area, jobs
        self.log = Path(to) / MADE / "converter-log.txt"
        self.proc, self.stopped, self.error = None, False, ""

    def command(self):
        args = [sys.executable, "-u", str(ROOT / "tools" / "vita" / "convert.py")]
        args += ["--towns", self.area] if self.area else ["--world"]
        args += ["--" + n.lower() for n in self.names]
        return args + (["--jobs", str(self.jobs)] if self.jobs else [])

    def run(self, step):
        self.out.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, VITAWIND_MORROWIND_DIR=str(self.game), VITAWIND_OUT=str(self.out), PYTHONIOENCODING="utf-8",
                   PYTHONUTF8="1", PYTHONDONTWRITEBYTECODE="1",
                   PYTHONHASHSEED="0")         # (the same files each time, in the same order)
        for k in ("VITAWIND_PLUGINS", "VITAWIND_OVERLAY_DIRS", "VITAWIND_TRIBUNAL", "VITAWIND_BLOODMOON"):
            env.pop(k, None)
        flags = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
        what, share, last = "Reading Morrowind", 0.01, []
        step(what, share)
        with open(self.log, "w", encoding="utf-8") as log:
            self.proc = subprocess.Popen(self.command(), cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                         text=True, encoding="utf-8", errors="replace", **flags)
            for line in self.proc.stdout:
                log.write(line)
                log.flush()
                last = (last + [line.rstrip()])[-12:]
                for start, says, at in STAGES:
                    if line.startswith(start) or line.startswith("  " + start):
                        what, share = says, max(share, at)
                m = re.match(r"\s+(\d+)/(\d+) cells", line)
                if m:
                    share = max(share, 0.03 + 0.72 * int(m[1]) / int(m[2]))
                    step(f"{what}: {int(m[1]):,} of {int(m[2]):,} places", share)
                else:
                    step(what, share)
            code = self.proc.wait()
        if self.stopped:
            self.error = "Stopped. Convert again to go on from there."
        elif code or not (self.out / "converted.txt").is_file():
            said = [x for x in last if x.strip()]
            self.error = (said[-1] if said else f"the converter ended with {code}") + f"\n\nAll it said is in {self.log}"
        if not self.error:
            # (what it keeps so that a second run is quick: as big as the rest, and nobody's to copy)
            for name in ("cell_cache", "map_base"):
                shutil.rmtree(self.out.parent / name, ignore_errors=True)
            self.log.unlink(missing_ok=True)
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
    state = label("", 12)
    state.grid(row=9, column=0, columnspan=2, sticky="w", pady=(16, 4))
    bar = ttk.Progressbar(app, style="Gold.Horizontal.TProgressbar", maximum=1.0, length=640)
    bar.grid(row=10, column=0, columnspan=2, sticky="we")
    go = ttk.Button(app, text="Convert", style="Go.TButton")
    go.grid(row=11, column=0, columnspan=2, pady=(18, 0))
    app.columnconfigure(0, weight=1, minsize=610)
    now = {"job": None, "says": ("", 0.0), "began": 0.0, "done": None}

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
        says, share = now["says"]
        bar["value"] = share
        gone = time.time() - now["began"]
        state.config(text=f"{says}...   {took(gone)}", fg=BONE)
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
        job = now["job"] = Conversion(f, Path(to.get()).expanduser(), addons(f))
        now.update(began=time.time(), done=None, says=("Starting", 0.0))
        busy(True)

        def work():
            ok = False
            try:
                ok = job.run(lambda says, share: now.update(says=(says, share)))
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

    def step(says, share):
        line = f"{int(share * 100):3d}%  {says}"
        if line != shown[0]:
            shown[0] = line
            print(line, flush=True)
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
    ap.add_argument("--jobs", type=int, default=0)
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
