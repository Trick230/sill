#!/usr/bin/env python3
"""Drives the Linux window of Sill from outside, with real X events (xdotool).

Run under a bare X server:
  xvfb-run -a -s "-screen 0 1280x800x24" timeout 120 python3 tests/linux/window.py \
      [--wm] [--shots=DIR] build/linux/bin/sill

State is read from outside only: the window title, the requests our own server sees, the window
with the focus and screenshots. With --wm it runs under openbox, which it starts and ends itself.
"""
import ctypes
import http.server
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

LIMIT = 20  # seconds, for every wait
STEP = 0.1
CLICK_GAP = 0.5  # clicks closer than 400 ms select a word
PASTE_SETTLE = 0.5  # a paste into the field arrives as text, which only the next key can follow
PASTE_LIMIT = 3  # seconds for the page to get what the field copied

# Sizes of the interface, as src/ui/metrics.h and the window: dpi 96 * 108 %.
DPI = 104
CAPTION = 40
ADDRESS = 30


def scale(value):
    return (value * DPI + 48) // 96


# Every page reports through its title. A page that does not take keys in an input counts them.
PAGES = {
    "/one": "<!doctype html><title>One</title><style>html,body{margin:0;height:100%}"
    "input{width:100%;height:100%;box-sizing:border-box;font-size:40px}</style>"
    '<input autofocus oninput="document.title=this.value" onfocus="fetch(\'/focused\')">',
    "/two": "<!doctype html><title>Two</title><style>html,body{margin:0;height:100%}"
    "input{width:100%;height:100%;box-sizing:border-box;font-size:40px}</style>"
    '<input autofocus oninput="document.title=this.value">',
    "/slow": "<!doctype html><title>Slow 0</title><script>var n=0;"
    "addEventListener('keydown',function(e){n++;document.title='Slow '+n+' '+e.key;});</script>",
    "/size": "<!doctype html><title>W</title><script>var n=0;"
    "function t(k){document.title='W'+innerWidth+' K'+n+(k?' '+k:'');}t();"
    "addEventListener('resize',function(){t();});"
    "addEventListener('keydown',function(e){n++;t(e.key);});</script>",
}


class Failed(Exception):
    pass


class Server:
    """The pages, from memory, on 127.0.0.1; it keeps the paths asked for."""

    def __init__(self):
        self.paths = []
        lock = threading.Lock()
        paths = self.paths

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                path = self.path.split("?")[0]
                with lock:
                    paths.append(self.path)
                if path == "/slow":
                    time.sleep(1)
                body = PAGES.get(path)
                if body is None:
                    self.send_error(404)  # also /favicon.ico
                    return
                data = body.encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.httpd.daemon_threads = True
        self.port = self.httpd.server_address[1]
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.thread.start()

    def address(self, path):
        return "127.0.0.1:%d%s" % (self.port, path)

    def stop(self):
        self.httpd.shutdown()
        self.httpd.server_close()


def processes():
    """pid -> (parent, state, name), from /proc."""
    found = {}
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            with open("/proc/%s/stat" % entry, "rb") as stat:
                line = stat.read().decode("utf-8", "replace")
        except OSError:
            continue
        # "pid (name) state ppid ...", the name may hold spaces and brackets.
        close = line.rfind(")")
        fields = line[close + 2:].split()
        if close < 0 or len(fields) < 2:
            continue
        found[int(entry)] = (int(fields[1]), fields[0], line[line.find("(") + 1:close])
    return found


def below(table, root):
    """Every process below root, whoever is the parent now."""
    queue = [root]
    for pid in queue:
        queue.extend(p for p, (parent, _, _) in table.items() if parent == pid)
    return queue[1:]


def command_line(pid):
    try:
        with open("/proc/%d/cmdline" % pid, "rb") as cmdline:
            return cmdline.read().decode("utf-8", "replace").replace("\0", " ").strip()
    except OSError:
        return ""


def describe(table, pids):
    return ", ".join("%d %s (%s)" % (p, table[p][2], table[p][1]) for p in pids) or "none"


def run(*command):
    """Output of a command, or None when it failed or took too long."""
    try:
        done = subprocess.run(command, capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return None
    return done.stdout.strip() if done.returncode == 0 else None


class Test:
    def __init__(self, program, use_wm, shots):
        self.program = os.path.abspath(program)
        self.use_wm = use_wm
        self.shots = os.path.abspath(shots) if shots else None
        self.temp = tempfile.mkdtemp(prefix="sill-window-")
        self.server = None
        self.wm = None
        self.sill = None
        self.stderr_path = None
        self.window = None
        self.last_click = 0.0
        self.starts = 0
        self.number = 0
        self.xclip = None

    # Processes

    def start_wm(self):
        self.wm = subprocess.Popen(["openbox"], stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        # It answers EWMH queries once it runs.
        self.wait("openbox to run", lambda: (run("xdotool", "get_desktop") is not None, ""))

    def start_sill(self, *arguments):
        self.starts += 1
        data = os.path.join(self.temp, "data%d" % self.starts)
        self.stderr_path = os.path.join(self.temp, "stderr%d" % self.starts)
        with open(self.stderr_path, "wb") as stderr:
            self.sill = subprocess.Popen([self.program, "--data-dir=" + data, *arguments],
                                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                         stderr=stderr)
        self.window = None

    def leftover(self):
        """What is below this process, except the window manager and what it started."""
        table = processes()
        skip = set()
        if self.wm is not None:
            skip = {self.wm.pid, *below(table, self.wm.pid)}
        mine = [p for p in below(table, os.getpid()) if p not in skip]
        # Orphans that ended come to this process: reap them, the others are reaped by their own.
        tracked = {p.pid for p in (self.sill, self.wm, self.xclip) if p is not None}
        for pid in mine:
            if table[pid][1] == "Z" and table[pid][0] == os.getpid() and pid not in tracked:
                try:
                    os.waitpid(pid, os.WNOHANG)
                except OSError:
                    pass
        table = processes()
        return table, [p for p in mine if p in table]

    def wait_none_left(self, limit=5):
        end = time.monotonic() + limit
        while True:
            table, left = self.leftover()
            if not left:
                return
            if time.monotonic() >= end:
                raise Failed("processes still there %d s after the end: %s" %
                             (limit, describe(table, left)))
            time.sleep(STEP)

    def wait_exit(self):
        self.wait("sill to exit", lambda: (self.sill.poll() is not None, "still running"))
        return self.sill.returncode

    # Waiting

    def wait(self, what, check, limit=LIMIT):
        """Polls check() -> (done, what was seen) until it is done or the limit is over."""
        end = time.monotonic() + limit
        while True:
            done, seen = check()
            if done:
                return seen
            if time.monotonic() >= end:
                raise Failed("%s: not within %d s, saw %s" % (what, limit, seen))
            time.sleep(STEP)

    def wait_title(self, what, pattern):
        regex = re.compile(pattern)
        return self.wait("title " + what, lambda: self.title_matches(regex))

    def title_matches(self, regex):
        title = self.title()
        match = regex.fullmatch(title)
        return (match is not None, match or repr(title))

    def wait_request(self, path):
        self.wait("request " + path, lambda: (
            any(p.split("?")[0] == path for p in self.server.paths), self.server.paths))

    def wait_requests(self, path, count):
        """Until the exact path (with its query) was asked for `count` times in all."""
        self.wait("request %s x%d" % (path, count), lambda: (
            self.server.paths.count(path) >= count, self.server.paths))

    # What the window shows

    def find_window(self):
        if self.window is None:
            found = run("xdotool", "search", "--all", "--onlyvisible", "--pid",
                        str(self.sill.pid), "--class", "^Sill$")
            if found:
                self.window = found.split()[0]
        return self.window

    def wait_window(self):
        self.wait("the window", lambda: (self.find_window() is not None, "no window"))

    def title(self):
        window = self.find_window()
        return (run("xdotool", "getwindowname", window) or "") if window else ""

    def focus(self):
        return run("xdotool", "getwindowfocus")

    def wait_focus(self):
        self.wait("the focus on the window", lambda: (self.focus() == self.window, self.focus()))

    def geometry(self):
        shell = run("xdotool", "getwindowgeometry", "--shell", self.window) or ""
        values = dict(line.split("=", 1) for line in shell.splitlines() if "=" in line)
        return int(values.get("WIDTH", 0)), int(values.get("HEIGHT", 0))

    def shot(self, name):
        if not self.shots:
            return
        os.makedirs(self.shots, exist_ok=True)
        run("import", "-window", "root", os.path.join(self.shots, name + ".png"))

    # What the user does

    def type(self, text):
        run("xdotool", "type", "--delay", "20", text)

    def key(self, name):
        run("xdotool", "key", name)

    def click(self, x, y):
        wait = self.last_click + CLICK_GAP - time.monotonic()
        if wait > 0:
            time.sleep(wait)
        run("xdotool", "mousemove", "--window", self.window, str(x), str(y), "click", "1")
        self.last_click = time.monotonic()

    def click_field(self):
        width, _ = self.geometry()
        strip = scale(CAPTION)
        height = scale(ADDRESS)
        self.click(width // 2, (strip - height) // 2 + height // 2)

    def click_page(self):
        width, _ = self.geometry()
        self.click(width // 2, 300)

    def go(self, path):
        """Types an address in the field with a click, and submits it."""
        self.click_field()
        self.type(self.server.address(path))
        self.key("Return")

    # The steps

    def step_start(self):
        self.start_sill()
        self.wait_window()
        self.wait_title("Sill", r"Sill")
        self.wait_focus()
        # The focus is the positive event after which the engine would have been started.
        table = processes()
        engine = [p for p in below(table, self.sill.pid) if "--type=" in command_line(p)]
        if engine:
            raise Failed("the engine runs without an address: %s" % describe(table, engine))
        self.shot("1-blank")

    def step_address(self):
        self.type(self.server.address("/one"))
        self.key("Return")
        self.wait_request("/one")
        self.wait_title("One - Sill", r"One - Sill")

    def step_page_focus(self):
        # The title comes before the input is there to take a key.
        self.wait_request("/focused")
        self.type("abc")
        self.wait_title("abc - Sill", r"abc - Sill")
        self.shot("3-typed")

    def step_second_address(self):
        self.go("/two")
        self.wait_request("/two")
        self.wait_title("Two - Sill", r"Two - Sill")
        self.shot("4-two")

    def step_keys_to_page(self):
        self.click_field()
        self.click_page()
        self.type("xyz")
        self.wait_title("xyz - Sill", r"xyz - Sill")

    def step_slow(self):
        self.go("/slow")
        self.click_field()
        self.type("zz")
        self.wait_request("/slow")
        self.wait_title("Slow 0 - Sill", r"Slow 0 - Sill")
        self.type("q")
        # The key to the page bounds the wait: the ones before it would have come first.
        self.click_page()
        self.type("k")
        seen = self.wait_title("Slow N k - Sill", r"Slow (\d+) k - Sill")
        if seen.group(1) != "1":
            raise Failed("the page got %s keys, expected only the last one: %s" %
                         (seen.group(1), seen.group(0)))

    def step_resize(self):
        self.go("/size")
        self.wait_title("W K0 - Sill", r"W\d+ K0 - Sill")
        before = int(re.match(r"W(\d+)", self.title()).group(1))
        width = 900 if before != 900 else 1000
        run("xdotool", "windowsize", self.window, str(width), "600")
        self.wait_title("W%d - Sill" % width, r"W%d K0 - Sill" % width)

    def step_escape(self):
        self.click_field()
        self.type("junk")
        self.key("Escape")
        self.shot("8-escape")
        # The keys are in the page again, and the typed text did not reach it.
        self.key("e")
        seen = self.wait_title("W K1 e - Sill", r"W\d+ K(\d+) e - Sill")
        if seen.group(1) != "1":
            raise Failed("the page got %s keys, expected 1: %s" % (seen.group(1), seen.group(0)))

    def clipboard(self):
        return run("xclip", "-selection", "clipboard", "-o")

    def wait_copied(self, path):
        """Until another program reads the address from the clipboard: it is taken by a thread."""
        address = self.server.address(path)

        def check():
            seen = self.clipboard() or ""
            return seen.endswith(address), repr(seen)

        self.wait("the clipboard has the address", check)

    def paste_in_field(self):
        """Ctrl+V in the field, and Return once the text can have come."""
        self.key("ctrl+v")
        time.sleep(PASTE_SETTLE)
        self.key("Return")

    def step_copy_to_page(self):
        # A fresh query: the request tells this load from the ones before.
        self.go("/one?c1")
        self.wait_requests("/one?c1", 1)
        self.wait_title("One - Sill", r"One - Sill")
        self.click_field()  # the click that gives the focus selects everything
        self.key("ctrl+c")
        self.click_page()
        # Chromium reads the selection blocking its thread, which is ours: the owner answers from
        # a thread of its own.
        self.key("ctrl+v")
        address = re.escape(self.server.address("/one?c1"))
        self.wait("title is the address", lambda: (
            re.fullmatch(r"(.*%s) - Sill" % address, self.title()) is not None, repr(self.title())),
            PASTE_LIMIT)
        self.shot("9-copied")

    def step_paste_from_page(self):
        self.key("ctrl+a")
        self.type(self.server.address("/two?c2"))
        self.wait_title("typed address", re.escape(self.server.address("/two?c2") + " - Sill"))
        self.key("ctrl+a")
        self.key("ctrl+c")
        self.wait_copied("/two?c2")
        self.click_field()
        self.paste_in_field()
        self.wait_requests("/two?c2", 1)
        self.wait_title("Two - Sill", r"Two - Sill")

    def step_cut_and_paste(self):
        self.click_field()
        self.type(self.server.address("/one?c3"))  # not what the clipboard has already
        self.key("ctrl+a")
        self.key("ctrl+x")
        self.wait_copied("/one?c3")
        self.key("End")  # text that was not cut would lose its selection and stay
        self.paste_in_field()
        self.wait_requests("/one?c3", 1)
        self.wait_title("One - Sill", r"One - Sill")

    def step_other_programs(self):
        # What the field copies is what another program reads.
        self.click_field()
        self.type(self.server.address("/two?c5"))
        self.key("ctrl+a")
        self.key("ctrl+c")
        self.wait_copied("/two?c5")
        # Text with a line break from another program. xclip stays alive as the owner, in the
        # foreground and kept here to be ended: no process may be left by it.
        text = self.server.address("/o") + "\nne?c4"
        self.xclip = subprocess.Popen(["xclip", "-selection", "clipboard", "-i", "-verbose"],
                                      stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL)
        self.xclip.stdin.write(text.encode())
        self.xclip.stdin.close()
        try:
            self.wait("xclip owns the clipboard", lambda: (self.clipboard() == text, self.clipboard()))
            self.paste_in_field()
            self.wait_requests("/one?c4", 1)
            self.wait_title("One - Sill", r"One - Sill")
        finally:
            self.stop_process(self.xclip)
        # The window closes next while the clipboard is ours: its thread must end with it.
        self.click_field()
        self.type(self.server.address("/two?c6"))
        self.key("ctrl+a")
        self.key("ctrl+c")
        self.wait_copied("/two?c6")

    def step_close(self):
        if self.use_wm:
            self.key("alt+F4")
            code = self.wait_exit()
            if code != 0:
                raise Failed("exit code %s" % code)
        else:
            # No window manager to send the close request, and no SIGTERM handler: the process
            # ends by the signal. What counts is that nothing stays.
            self.sill.send_signal(signal.SIGTERM)
            self.wait_exit()
        self.wait_none_left()

    def step_close_starting(self):
        if not self.use_wm:
            return "skipped without --wm"
        self.start_sill(self.server.address("/one"))
        self.wait_window()
        self.wait_focus()
        self.key("alt+F4")
        code = self.wait_exit()
        if code != 0:
            raise Failed("exit code %s" % code)
        self.wait_none_left()
        return None

    STEPS = [
        ("start without an address", step_start),
        ("type an address", step_address),
        ("focus in the page", step_page_focus),
        ("click the field, second address", step_second_address),
        ("keys go to the page only", step_keys_to_page),
        ("keys while a page loads stay in the field", step_slow),
        ("resize", step_resize),
        ("escape in the field", step_escape),
        ("copy in the field, paste in the page", step_copy_to_page),
        ("copy in the page, paste in the field", step_paste_from_page),
        ("cut and paste in the field", step_cut_and_paste),
        ("clipboard with other programs", step_other_programs),
        ("close", step_close),
        ("close while the engine starts", step_close_starting),
    ]

    # Report

    def report_failure(self):
        print("--- window with the focus: %s" % self.focus(), flush=True)
        print("--- requests seen: %s" % (self.server.paths if self.server else None), flush=True)
        if self.sill is not None:
            print("--- sill: %s" % ("running" if self.sill.poll() is None
                                    else "exit code %s" % self.sill.returncode), flush=True)
        if self.stderr_path and os.path.exists(self.stderr_path):
            with open(self.stderr_path, "rb") as stderr:
                tail = stderr.read().decode("utf-8", "replace").splitlines()[-20:]
            print("--- stderr of sill, last lines:", flush=True)
            print("\n".join(tail), flush=True)
        self.shot("fail-%d" % self.number)

    def run_steps(self):
        if self.use_wm:
            self.start_wm()
        for number, (name, step) in enumerate(self.STEPS, 1):
            self.number = number
            try:
                note = step(self)
            except Failed as failure:
                print("FAIL %d %s: %s" % (number, name, failure), flush=True)
                self.report_failure()
                return False
            print("ok %d %s%s" % (number, name, " (%s)" % note if note else ""), flush=True)
        return True

    # End

    def stop_process(self, process):
        if process is None or process.poll() is not None:
            return
        process.terminate()
        try:
            process.wait(5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()

    def cleanup(self):
        """Ends only what this run started."""
        self.stop_process(self.xclip)
        self.stop_process(self.sill)
        table, left = self.leftover()
        for pid in left:
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
        time.sleep(0.2)
        self.leftover()
        self.stop_process(self.wm)
        if self.server is not None:
            self.server.stop()
        shutil.rmtree(self.temp, ignore_errors=True)


def main():
    use_wm = False
    shots = None
    program = None
    for argument in sys.argv[1:]:
        if argument == "--wm":
            use_wm = True
        elif argument.startswith("--shots="):
            shots = argument[len("--shots="):]
        elif program is None:
            program = argument
        else:
            print("usage: window.py [--wm] [--shots=DIR] PROGRAM")
            return 2
    if program is None:
        print("usage: window.py [--wm] [--shots=DIR] PROGRAM")
        return 2
    # Processes whose parent ends come to this one, so the check at the end sees them.
    try:
        ctypes.CDLL(None, use_errno=True).prctl(36, 1, 0, 0, 0)  # PR_SET_CHILD_SUBREAPER
    except (OSError, AttributeError):
        print("note: PR_SET_CHILD_SUBREAPER failed", flush=True)
    test = Test(program, use_wm, shots)
    ok = False
    try:
        test.server = Server()
        ok = test.run_steps()
    except Exception as error:  # the cleanup below must run, and the cause must be seen
        print("FAIL %d %s: %s: %s" % (test.number, test.STEPS[max(test.number - 1, 0)][0],
                                      type(error).__name__, error), flush=True)
        test.report_failure()
    finally:
        test.cleanup()
    print("window: all ok" if ok else "window: FAILED", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
