import json
import os
import signal
import subprocess
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from term import Term

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, "build", "cinder-installer")
TOKEN = "MTIzNDU2Nzg5MDEyMzQ1Njc4OQ.Gexamp.le0000000000000000000000000000000000000"
NET = "127.0.77"


def serve(host, port, pages):
    class Page(BaseHTTPRequestHandler):
        def do_GET(self):
            code, body = pages.get(self.path, (404, {}))
            raw = json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def log_message(self, *a):
            pass

    s = ThreadingHTTPServer((host, port), Page)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.env = {"CINDER_TEST_FAST": "1", "XDG_STATE_HOME": self.tmp.name, "TMPDIR": self.tmp.name}

    def term(self, *flags, w=80, h=24, env=None):
        t = Term([EXE, *flags], w, h, {**self.env, **(env or {})})
        self.addCleanup(t.close)
        return t

    def plain(self, *flags, env=None, stdin=""):
        full = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "GOOME_BACKEND")}
        full.update(self.env)
        full.update(env or {})
        return subprocess.run([EXE, *flags], input=stdin, capture_output=True, text=True, env=full, timeout=60, start_new_session=True)


class Walk(Base):
    def walk(self, t):
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Step 1 of 9")
        for i, name in enumerate(["What to install", "Models", "Settings", "Access", "Channel", "Review", "Install"], 2):
            t.key("n")
            t.wait("Step %d of 9: %s" % (i, name) if i < 8 else "of 9")
        t.wait("no checks ran", 60)
        t.key("enter")
        t.wait("Done")
        t.key("enter")
        self.assertEqual(t.done(), 0)
        self.assertTrue(t.restored())
        self.assertIn("TEST MODE: nothing was changed", t.raw.decode())

    def test_sizes(self):
        for w, h in [(80, 24), (40, 12), (60, 15), (132, 50), (260, 100)]:
            with self.subTest(size=(w, h)):
                self.walk(self.term("--test", "--tui", w=w, h=h))

    def test_terminals(self):
        for name, env in {"linux": {"TERM": "linux"}, "vt220": {"TERM": "vt220"}, "vt100": {"TERM": "vt100"}, "no colour": {"NO_COLOR": "1"}, "latin1": {"LC_ALL": "C", "LANG": "C"}}.items():
            with self.subTest(name):
                t = self.term("--test", env=env)
                self.walk(t)
                body = t.raw.split(b"\x1b[?1049l")[0]
                if name == "latin1":
                    self.assertTrue(all(b < 0x80 for b in body))
                if name in ("vt220", "vt100", "no colour"):
                    self.assertNotIn(b";31m", body)
                    self.assertNotIn(b";90m", body)

    def test_no_window_size(self):
        t = self.term("--test", "--tui", w=0, h=0)
        self.walk(t)

    def test_too_small_then_resized(self):
        t = self.term("--test", "--tui", w=30, h=8)
        t.wait("too small: 30x8")
        t.resize(80, 24)
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Servers found")
        t.resize(50, 14)
        t.wait("Continue")
        t.key("ctrl-c")
        self.assertEqual(t.done(), 1)
        self.assertTrue(t.restored())

    def test_opens_by_itself(self):
        t = self.term("--test")
        t.wait("Hi! This")
        t.key("q")
        self.assertEqual(t.done(), 1)

    def test_dumb_terminal(self):
        t = self.term("--test", env={"TERM": "dumb"})
        t.wait("using plain questions")
        t = self.term("--test", "--tui", env={"TERM": "dumb"})
        self.assertEqual(t.done(), 1)
        self.assertIn(b"can't move the cursor", t.raw)


class Leaving(Base):
    def test_ctrl_c_in_the_middle_of_the_install(self):
        t = self.term("--test", "--tui", "--goto-step", "7", env={"CINDER_TEST_FAST": None})
        t.wait("Review")
        t.key("enter")
        t.wait("Install")
        t.key("ctrl-c")
        t.wait("Stop the install?")
        t.key("2")
        t.wait("Working")
        t.key("ctrl-c")
        t.wait("Stop the install?")
        t.key("1")
        self.assertEqual(t.done(), 1)
        self.assertTrue(t.restored())

    def test_signals(self):
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP, signal.SIGQUIT, signal.SIGSEGV):
            with self.subTest(sig=sig):
                t = self.term("--test", "--tui", "--goto-step", "4")
                t.wait("Settings")
                t.p.send_signal(sig)
                self.assertNotEqual(t.done(), 0)
                self.assertTrue(t.restored())

    def test_ctrl_c_in_a_box(self):
        t = self.term("--test", "--tui", "--goto-step", "4")
        t.wait("Settings")
        t.key("tab", "enter")
        t.wait("Enter saves")
        t.key("ctrl-c")
        t.done()
        self.assertTrue(t.restored())


class Picking(Base):
    def test_token_never_shows(self):
        t = self.term("--test", "--tui", "--goto-step", "4")
        t.wait("Settings")
        t.key("tab", "enter")
        t.wait("Enter saves")
        os.write(t.master, b"\x1b[200~" + TOKEN.encode() + b"\n\x1b[201~")
        t.pump(0.3)
        t.wait("*****")
        t.key("enter")
        t.wait("Test the token")
        t.key("n", "n", "n")
        t.wait("Review")
        t.key("end")
        t.key("n")
        t.wait("no checks ran", 60)
        t.key("n")
        t.wait("Done")
        self.assertNotIn(TOKEN.encode(), t.raw)
        self.assertIn(b"client_id=1234567890123456789", t.raw)

    def test_bad_value_is_refused(self):
        t = self.term("--test", "--tui", "--goto-step", "4")
        t.wait("Settings")
        t.key("tab", "enter")
        t.key("nope", "enter")
        t.wait("doesnt look like a Discord bot token")
        t.key("esc")
        t.wait("(empty)")

    def test_server_with_one_key(self):
        t = self.term("--test", "--tui", w=100, h=50)
        t.wait("Hi! This")
        t.key("enter")
        t.wait("servers on the local network")
        t.key("tab")
        while "\u25b8 Look for" not in t.screen.text():
            t.key("down")
        t.key("enter")
        t.wait("found 6 more")
        t.wait("needs a login")
        t.key("n", "n")
        t.wait("Models")
        t.key("tab", "enter")
        t.wait("2  Use Ollama at 192.0.2.30:11434")
        t.key("2")
        t.wait("192.0.2.30:11434, huihui_ai/qwen3-abliterated:8b")
        t.wait("192.0.2.30:11434, qwen2.5vl:7b")

    def test_ssh_host(self):
        t = self.term("--test", "--tui")
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Servers found")
        t.key("home", "tab", "right")
        t.wait("Pick from your ssh hosts")
        t.key("down", "enter")
        t.wait("cinder-host.example")
        t.key("1")
        t.wait("First time on this machine")
        t.key("1")
        t.wait("Ubuntu")
        self.assertIn("cinder-host.example", t.screen.text())

    def test_existing_install_is_kept(self):
        t = self.term("--test", "--tui", env={"CINDER_TEST_FOUND": "/srv/cinder"})
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Cinder already lives in /srv/cinder")
        t.wait("Update it, keep every setting")
        t.key("n")
        t.wait("Step 2 of 4: Review")
        t.wait("leave cinder.env")
        self.assertNotIn("System packages", t.screen.text())

    def test_settings_step_asks_about_her(self):
        t = self.term("--test", "--tui", "--goto-step", "4", h=40)
        t.wait("Settings")
        for label in ("Her name", "Your name", "Her time zone", "Where she talks", "Tools she may use"):
            t.wait(label)

    def test_container(self):
        t = self.term("--test", "--tui", w=100, h=40)
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Servers found")
        t.key("home", "tab", "left")
        t.wait("A container on this machine")
        t.wait("Servers found")
        t.key("n")
        t.wait("Step 2 of 7: Models")
        t.wait("Voice                                       off")
        t.key("n", "n", "n")
        t.wait("Build and start her")
        self.assertNotIn("System packages", t.screen.text())

    def test_write_answers(self):
        out = os.path.join(self.tmp.name, "answers")
        t = self.term("--test", "--tui", "--write-answers", out, "--goto-step", "7")
        t.wait("Review")
        t.key("q")
        t.done()
        with open(out) as f:
            text = f.read()
        self.assertIn("\n#discord_token=\n", text)
        self.assertIn("\naccess=Only this machine (localhost)\n", text)
        self.assertEqual(os.stat(out).st_mode & 0o777, 0o600)
        r = self.plain("--test", "--answers", out, "--yes")
        self.assertEqual(r.returncode, 0, r.stderr)


class Answers(Base):
    def file(self, text):
        path = os.path.join(self.tmp.name, "a.env")
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, 0o600)
        return path

    def test_whole_run(self):
        a = self.file("bot_name = Ember\nguild_id=123456789012345678\ntts=no\nchannel=beta\nchat_server=192.0.2.9\nam_chat=qwen3:14b\nvision_server=192.0.2.9:11434\n")
        r = self.plain("--test", "--answers", a, "--yes", env={"CINDER_ANSWER_DISCORD_TOKEN": TOKEN})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for want in ("OLLAMA_URL=http://192.0.2.9:11434", "LOCAL_MODEL=qwen3:14b", "ALLOWED_GUILD_ID=123456789012345678", "CHANNEL=beta", "TEST MODE: nothing was changed"):
            self.assertIn(want, r.stdout)
        self.assertNotIn(TOKEN, r.stdout + r.stderr)
        self.assertNotIn("== Voice for text to speech", r.stdout)

    def test_her_settings(self):
        a = self.file("bot_name=Luna\nowner_name=Alex\ntimezone=Asia/Tokyo\nguild_id=123456789012345678\ntalk_where=Only some channels\ntalk_channels=100000000000000005, 100000000000000006\ntools=Safe only\n")
        r = self.plain("--test", "--answers", a, "--yes", env={"CINDER_ANSWER_DISCORD_TOKEN": TOKEN})
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for want in ("BOT_NAME=Luna", "OWNER_NAME=Alex", "BOT_TIMEZONE=Asia/Tokyo", "CHANNELS_ONLY=100000000000000005,100000000000000006", "TOOLS_OFF=shell,desktop,games,messaging,profile", "CINDER_SHELL=off", "config init --env"):
            self.assertIn(want, r.stdout)
        r = self.plain("--test", "--answers", self.file("tools=No tools\n"), "--yes")
        self.assertIn("TOOLS_OFF=web,pictures", r.stdout)
        r = self.plain("--test", "--answers", self.file("bot=yes\n"), "--yes")
        for gone in ("OWNER_NAME=", "CHANNELS_ONLY=", "TOOLS_OFF="):
            self.assertNotIn(gone, r.stdout)

    def test_her_settings_mistakes(self):
        for text, want in [("talk_where=Only some channels\n", "Her channels"), ("talk_where=Only some channels\ntalk_channels=general\n", "Discord ids"), ("timezone=Europe Berlin\n", "Europe/Berlin"), ("tools=everything and more\n", "tools takes one of")]:
            with self.subTest(text):
                r = self.plain("--test", "--answers", self.file(text), "--yes")
                self.assertEqual(r.returncode, 2, r.stdout)
                self.assertIn(want, r.stderr)

    def test_headless_writes_shell_off(self):
        r = self.plain("--test", "--gpu", "none", "--yes")
        self.assertIn("CINDER_DESKTOP=off\nCINDER_SHELL=off", r.stdout)
        r = self.plain("--test", "--gpu", "amd", "--answers", self.file("desktop=yes\nsudoers=yes\n"), "--yes")
        self.assertIn("CINDER_DESKTOP=on\nCINDER_SHELL=on", r.stdout)

    def test_mistakes(self):
        for text, want in [("nope=1\n", "line 1: there is no setting called nope"), ("bot=yes\nchannel=nightly\n", "line 2: channel takes one of"), ("hello\n", "expected key=value"), ("tts=maybe\n", "yes or no")]:
            with self.subTest(text):
                r = self.plain("--test", "--answers", self.file(text), "--yes")
                self.assertEqual(r.returncode, 2)
                self.assertIn(want, r.stderr)

    def test_sudo_rule_needs_a_yes(self):
        r = self.plain("--test", "--gpu", "amd", "--answers", self.file("desktop=yes\n"), "--yes")
        self.assertEqual(r.returncode, 2)
        self.assertIn("confirm the sudo rule", r.stderr)
        r = self.plain("--test", "--gpu", "amd", "--answers", self.file("desktop=yes\nsudoers=yes\n"), "--yes")
        self.assertEqual(r.returncode, 0)

    def test_no_terminal(self):
        r = self.plain("--test")
        self.assertEqual(r.returncode, 2)
        self.assertIn("--answers FILE --yes", r.stderr)
        r = self.plain("--test", "-gui")
        self.assertEqual(r.returncode, 1)
        self.assertIn("no display here", r.stderr)
        r = self.plain("--test", "-tui")
        self.assertEqual(r.returncode, 1)

    def test_headless_needs_no_xfce(self):
        r = self.plain("--test", "--gpu", "none", "--yes")
        self.assertEqual(r.returncode, 0)
        self.assertNotIn("xfce4", r.stdout)
        self.assertNotIn("xvfb", r.stdout)
        self.assertIn("desktop, terminal and game tools switched off", r.stdout)


class Finding(Base):
    def test_stub_servers(self):
        stubs = [
            serve(NET + ".5", 11434, {"/api/tags": (200, {"models": [{"name": "nomic-embed-text:latest"}, {"name": "qwen3:14b"}, {"name": "llava:7b"}, {"name": "evil\x1b[2J|x"}]})}),
            serve(NET + ".5", 7871, {"/health": (200, {"ok": True, "loaded": False})}),
            serve(NET + ".6", 7872, {"/health": (200, {"ok": True, "voice": "jenny"})}),
            serve(NET + ".6", 7870, {"/health": (200, {"ok": True, "loaded": False, "tier": None})}),
            serve(NET + ".7", 8088, {"/cinder/health": (401, {"error": "unauthorized"})}),
            serve(NET + ".7", 8188, {"/system_stats": (200, {"system": {}})}),
            serve(NET + ".8", 8080, {"/v1/models": (200, {"data": [{"id": "local-model"}]})}),
            serve(NET + ".9", 7871, {"/health": (200, {"status": "something else"})}),
        ]
        for s in stubs:
            self.addCleanup(s.server_close)
            self.addCleanup(s.shutdown)
        t = self.term("--dry-run", "--tui", "--fresh", w=110, h=60, env={"CINDER_SCAN_NET": NET + ".0/24"})
        t.wait("Hi! This")
        t.key("enter")
        t.wait("Look for servers on the local network (%s.0/24)" % NET, 40)
        t.key("tab")
        for _ in range(30):
            if "\u25b8 Look for" in t.screen.text():
                break
            t.key("down")
        t.key("enter")
        text = t.wait("found 7 more", 40)
        for want in ("Ollama at %s.5:11434" % NET, "Speech to text at %s.5:7871" % NET, "Voice at %s.6:7872" % NET, "Pictures at %s.6:7870" % NET, "OpenAI-compatible at %s.8:8080" % NET):
            self.assertIn(want, text)
        self.assertRegex(text, r"needs a login +Cinder at 127\.0\.77\.7:8088")
        self.assertRegex(text, r"can't use it +ComfyUI at 127\.0\.77\.7:8188")
        self.assertNotIn(NET + ".9", text)
        t.key("ctrl-c")
        t.done()


if __name__ == "__main__":
    unittest.main()
