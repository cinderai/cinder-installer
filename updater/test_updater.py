import hashlib
import http.server
import io
import json
import os
import shutil
import subprocess
import tarfile
import tempfile
import threading
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "cinder-update.sh")
KEY = "k3y"


def tarball(files, top=""):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz") as tar:
        for name, (data, mode) in files.items():
            info = tarfile.TarInfo(top + name)
            info.size = len(data)
            info.mode = mode
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def zipped(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name, data in files.items():
            z.writestr(name, data)
    return buf.getvalue()


class Stub:
    def __init__(self):
        self.bot = tarball({"cinder": (b"#!/bin/sh\necho new\n", 0o755), "Cinder.Core.dll": (b"new dll", 0o644), "libsodium.so": (b"bundled", 0o644)})
        self.bot_sha = hashlib.sha256(self.bot).hexdigest()
        self.ui = tarball({"persona.md": (b"stock persona v2", 0o644), "ui/index.html": (b"new dashboard", 0o644), "services/tts_server.py": (b"new tts", 0o644), "look.txt": (b"new look", 0o644)}, "cinderai-cinder-ui-abcdef1/")
        self.ui_sha = "abcdef123456"
        self.browser = zipped({"manifest.json": '{"name": "cinder-browser", "version": "2"}', "src/background.js": "new bg"})
        self.browser_sha = hashlib.sha256(self.browser).hexdigest()
        self.installer = tarball({"shims/cinder_whisper_cpp.py": (b"print('new whisper shim')\n", 0o644), "shims/cinder_image_sdcpp.py": (b"print('new image shim')\n", 0o644), "README.md": (b"x", 0o644)}, "cinderai-cinder-installer-1234567/")
        self.installer_sha = "123456789abc"
        self.status = {"voice": {"connected": False}, "gpu": {"manager": {}}}
        self.training = {"run": {"state": "idle"}}
        self.releases = {
            "cinderai/cinder": [
                {"tag_name": "main-1111111", "prerelease": False, "draft": False, "created_at": "2026-01-01"},
                {"tag_name": "beta-2222222", "prerelease": True, "draft": False, "created_at": "2026-01-02"},
                {"tag_name": "beta-3333333", "prerelease": True, "draft": False, "created_at": "2026-01-03"},
                {"tag_name": "dev-4444444", "prerelease": True, "draft": True, "created_at": "2026-01-04"},
            ],
            "cinderai/cinder-browser": [
                {"tag_name": "main-5555555", "prerelease": False, "draft": False, "created_at": "2026-01-01"},
                {"tag_name": "dev-6666666", "prerelease": True, "draft": False, "created_at": "2026-01-05"},
            ],
        }
        self.broken_ui = False
        stub = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def send(self, code, body, kind="application/json"):
                if isinstance(body, (dict, list)):
                    body = json.dumps(body).encode()
                self.send_response(code)
                self.send_header("Content-Type", kind)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                p = self.path
                if p.startswith("/cinder/api/"):
                    if self.headers.get("X-Cinder-Key") != KEY:
                        return self.send(401, {"error": "unauthorized"})
                    return self.send(200, stub.status if p.endswith("/status") else stub.training)
                for repo, rel in stub.releases.items():
                    if p == "/repos/%s/releases/latest" % repo:
                        return self.send(200, rel[0])
                    if p.startswith("/repos/%s/releases?" % repo):
                        return self.send(200, rel)
                if p.startswith("/repos/cinderai/cinder-ui/commits/"):
                    return self.send(200, {"sha": stub.ui_sha + "fffffff"})
                if p.startswith("/repos/cinderai/cinder-installer/commits/"):
                    return self.send(200, {"sha": stub.installer_sha + "eeeeeee"})
                if p.startswith("/repos/cinderai/cinder-ui/tarball/"):
                    if stub.broken_ui:
                        return self.send(200, tarball({"README.md": (b"not cinder-ui", 0o644)}, "x/"), "application/gzip")
                    return self.send(200, stub.ui, "application/gzip")
                if p.startswith("/repos/cinderai/cinder-installer/tarball/"):
                    return self.send(200, stub.installer, "application/gzip")
                if p.endswith("/cinder-linux-x64.tar.gz"):
                    return self.send(200, stub.bot, "application/octet-stream")
                if p.endswith("/cinder-linux-x64.tar.gz.sha256"):
                    return self.send(200, (stub.bot_sha + "  cinder-linux-x64.tar.gz\n").encode(), "text/plain")
                if p.endswith("/cinder-browser.zip"):
                    return self.send(200, stub.browser, "application/zip")
                if p.endswith("/cinder-browser.zip.sha256"):
                    return self.send(200, (stub.browser_sha + "  cinder-browser.zip\n").encode(), "text/plain")
                self.send(404, {"detail": "not found"})

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()


class UpdaterTest(unittest.TestCase):
    def setUp(self):
        self.stub = Stub()
        self.tmp = tempfile.mkdtemp()
        self.cs = os.path.join(self.tmp, "cs")
        self.app = os.path.join(self.tmp, "app")
        self.browser = os.path.join(self.tmp, "browser")
        self.shims = os.path.join(self.tmp, "shims")
        os.makedirs(os.path.join(self.cs, "data"))
        os.makedirs(os.path.join(self.cs, "ui", "site"))
        self.write(os.path.join(self.cs, "cinder"), "#!/bin/sh\necho old\n", 0o755)
        self.write(os.path.join(self.cs, "Cinder.Core.dll"), "old dll")
        self.write(os.path.join(self.cs, "data", "cinder.db"), "her memories")
        self.write(os.path.join(self.cs, "libdave.so"), "dave")
        self.write(os.path.join(self.cs, "ui", "index.html"), "old dashboard")
        self.write(os.path.join(self.cs, "ui", "site", "index.html"), "site")
        os.symlink("/usr/lib/libopus.so.0", os.path.join(self.cs, "libopus.so"))
        self.write(os.path.join(self.cs, "persona.md"), "my persona")
        os.makedirs(os.path.join(self.app, "data"))
        os.makedirs(os.path.join(self.app, "ui"))
        os.makedirs(os.path.join(self.app, "services"))
        self.write(os.path.join(self.app, "persona.md"), "my own persona")
        self.write(os.path.join(self.app, "look.txt"), "old look")
        self.write(os.path.join(self.app, "ui", "index.html"), "old dashboard")
        self.write(os.path.join(self.app, "services", "tts_server.py"), "my edited tts")
        self.write(os.path.join(self.app, "data", "refs.json"), "refs")
        self.write(os.path.join(self.app, "old_file.py"), "gone upstream")
        os.symlink("../cinder.env", os.path.join(self.app, "cinder.env"))
        self.keep = os.path.join(self.tmp, "update-ui-keep.txt")
        self.write(self.keep, "persona.md\nservices/tts_server.py\n\n")
        os.makedirs(self.browser)
        self.write(os.path.join(self.browser, "manifest.json"), '{"version": "1"}')
        os.makedirs(self.shims)
        self.write(os.path.join(self.shims, "cinder_whisper_cpp.py"), "old whisper shim")
        self.cinder_env = os.path.join(self.tmp, "cinder.env")
        self.write(self.cinder_env, "WEB_PORT=%d\nWEB_KEY=%s\n" % (self.stub.port, KEY))
        self.calls = os.path.join(self.tmp, "calls")
        self.active = os.path.join(self.tmp, "active")
        self.write(self.active, "yes")
        self.systemctl = os.path.join(self.tmp, "systemctl")
        self.write(self.systemctl, "#!/bin/sh\necho \"$*\" >> '%s'\ncase \"$*\" in *is-active*) [ \"$(cat '%s')\" = yes ] ;; *) exit 0 ;; esac\n" % (self.calls, self.active), 0o755)
        self.state = os.path.join(self.tmp, "state")
        self.envfile = os.path.join(self.tmp, "auto-update.env")
        self.config()

    def tearDown(self):
        self.stub.close()
        shutil.rmtree(self.tmp)

    def write(self, path, text, mode=0o644):
        with open(path, "w") as f:
            f.write(text)
        os.chmod(path, mode)

    def read(self, path):
        with open(path) as f:
            return f.read()

    def config(self, enabled=1, channel="stable", parts="bot", **channels):
        lines = [
            "AUTO_UPDATE_ENABLED=%d" % enabled,
            "REPO=cinderai/cinder",
            "CHANNEL=%s" % channel,
            "ASSET=cinder-linux-x64.tar.gz",
            "TARGET_DIR=%s" % self.cs,
            "SERVICE=cinder-bot",
            "SERVICE_SCOPE=system",
            "CINDER_ENV=%s" % self.cinder_env,
            "STATE_DIR=%s" % self.state,
            "HEALTH_TIMEOUT=4",
            "EXCLUDES=\"data/ ui/ logs/ *.env .env cinder.env* persona.md appearance.md look.txt desktop_apps.json libdave.so libopus.so libsodium.so\"",
            "PARTS=\"%s\"" % parts,
            "UI_REPO=cinderai/cinder-ui",
            "UI_CHANNEL=%s" % channels.get("ui", channel),
            "UI_DIR=%s" % self.app,
            "UI_KEEP_FILE=%s" % self.keep,
            "BROWSER_REPO=cinderai/cinder-browser",
            "BROWSER_CHANNEL=%s" % channels.get("browser", channel),
            "BROWSER_ASSET=cinder-browser.zip",
            "BROWSER_DIR=%s" % self.browser,
            "SHIMS_REPO=cinderai/cinder-installer",
            "SHIMS_CHANNEL=%s" % channels.get("shims", channel),
            "SHIMS_DIR=%s" % self.shims,
            "SHIM_SERVICES=\"cinder-whisper\"",
        ]
        self.write(self.envfile, "\n".join(lines) + "\n", 0o600)

    def run_it(self, *args):
        env = dict(os.environ, CINDER_UPDATE_ENV=self.envfile, GITHUB_API="http://127.0.0.1:%d" % self.stub.port,
                   GITHUB_DOWNLOAD="http://127.0.0.1:%d" % self.stub.port, SYSTEMCTL=self.systemctl)
        return subprocess.run(["sh", SCRIPT, *args], env=env, capture_output=True, text=True, timeout=90)

    def snapshot(self):
        out = {}
        for top in (self.cs, self.app, self.browser, self.shims):
            for root, dirs, files in os.walk(top):
                for f in files:
                    p = os.path.join(root, f)
                    out[p] = "link" if os.path.islink(p) else self.read(p)
        return out

    def test_disabled_does_nothing(self):
        self.config(enabled=0, parts="bot ui browser shims")
        before = self.snapshot()
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertEqual(before, self.snapshot())
        self.assertFalse(os.path.exists(self.calls))

    def test_now_updates_even_when_the_timer_is_off(self):
        self.config(enabled=0)
        r = self.run_it("--now")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("new", self.read(os.path.join(self.cs, "cinder")))
        r = self.run_it("--now")
        self.assertEqual(r.returncode, 0)
        self.assertIn("nothing to update", r.stdout)

    def test_now_says_when_she_is_busy(self):
        self.config(enabled=0)
        self.stub.status = {"voice": {"connected": True}, "gpu": {"manager": {}}}
        before = self.snapshot()
        r = self.run_it("--now")
        self.assertEqual(r.returncode, 3)
        self.assertIn("try again when she is free", r.stdout)
        self.assertEqual(before, self.snapshot())

    def test_status_shows_every_part_and_dry_run_changes_nothing(self):
        self.config(enabled=0, parts="bot ui browser shims")
        before = self.snapshot()
        r = self.run_it("--status")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertRegex(r.stdout, r"bot +stable +current unknown +available main-1111111 +update ready")
        self.assertRegex(r.stdout, r"ui +stable +current unknown +available abcdef123456 +update ready")
        self.assertRegex(r.stdout, r"browser +stable +current unknown +available main-5555555")
        self.assertRegex(r.stdout, r"shims +stable +current unknown +available 123456789abc")
        r = self.run_it("--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("would update: bot ui browser shims", r.stdout)
        self.assertEqual(before, self.snapshot())
        self.assertFalse(os.path.exists(self.calls))

    def test_update_bot_keeps_data_config_and_voice_libs(self):
        r = self.run_it()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("new", self.read(os.path.join(self.cs, "cinder")))
        self.assertEqual(self.read(os.path.join(self.cs, "Cinder.Core.dll")), "new dll")
        self.assertEqual(self.read(os.path.join(self.cs, "data", "cinder.db")), "her memories")
        self.assertEqual(self.read(os.path.join(self.cs, "libdave.so")), "dave")
        self.assertEqual(self.read(os.path.join(self.cs, "persona.md")), "my persona")
        self.assertTrue(os.path.islink(os.path.join(self.cs, "libopus.so")))
        self.assertEqual(self.read(os.path.join(self.cs, "libsodium.so")), "bundled")
        self.assertEqual(self.read(os.path.join(self.state, "bot.last")).strip(), "main-1111111")
        self.assertEqual(self.read(self.calls).count("restart cinder-bot"), 1)
        r = self.run_it("--dry-run")
        self.assertIn("nothing to update", r.stdout)

    def test_all_parts_in_one_go_with_exclusions(self):
        self.config(parts="bot ui browser shims")
        r = self.run_it()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("updated: bot ui browser shims", r.stdout)
        self.assertEqual(self.read(os.path.join(self.app, "persona.md")), "my own persona")
        self.assertEqual(self.read(os.path.join(self.app, "services", "tts_server.py")), "my edited tts")
        self.assertEqual(self.read(os.path.join(self.app, "look.txt")), "new look")
        self.assertEqual(self.read(os.path.join(self.app, "ui", "index.html")), "new dashboard")
        self.assertEqual(self.read(os.path.join(self.app, "data", "refs.json")), "refs")
        self.assertTrue(os.path.islink(os.path.join(self.app, "cinder.env")))
        self.assertFalse(os.path.exists(os.path.join(self.app, "old_file.py")))
        self.assertEqual(self.read(os.path.join(self.cs, "ui", "index.html")), "new dashboard")
        self.assertEqual(self.read(os.path.join(self.cs, "ui", "site", "index.html")), "site")
        self.assertIn('"version": "2"', self.read(os.path.join(self.browser, "manifest.json")))
        self.assertIn("new whisper shim", self.read(os.path.join(self.shims, "cinder_whisper_cpp.py")))
        self.assertFalse(os.path.exists(os.path.join(self.shims, "cinder_image_sdcpp.py")))
        calls = self.read(self.calls)
        self.assertEqual(calls.count("restart cinder-bot"), 1)
        self.assertEqual(calls.count("restart cinder-whisper"), 1)
        for part, want in (("bot", "main-1111111"), ("ui", "abcdef123456"), ("browser", "main-5555555"), ("shims", "123456789abc")):
            self.assertEqual(self.read(os.path.join(self.state, part + ".last")).strip(), want)

    def test_ui_only_update_refreshes_the_bot_ui(self):
        self.config(parts="bot ui")
        os.makedirs(self.state, exist_ok=True)
        self.write(os.path.join(self.state, "bot.last"), "main-1111111\n")
        r = self.run_it()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))
        self.assertEqual(self.read(os.path.join(self.cs, "ui", "index.html")), "new dashboard")
        self.assertEqual(self.read(os.path.join(self.state, "bot.last")).strip(), "main-1111111")

    def test_rolls_back_every_part_when_she_does_not_come_up(self):
        self.config(parts="bot ui browser shims")
        before = self.snapshot()
        self.write(self.active, "no")
        r = self.run_it()
        self.assertEqual(r.returncode, 1)
        self.assertIn("rolling everything back", r.stdout)
        self.assertEqual(before, self.snapshot())
        for part in ("bot", "ui", "browser", "shims"):
            self.assertTrue(os.path.exists(os.path.join(self.state, part + ".failed")), part)
            self.assertFalse(os.path.exists(os.path.join(self.state, part + ".last")), part)
        self.write(self.active, "yes")
        r = self.run_it("--status")
        self.assertIn("skipped, failed before", r.stdout)
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertEqual(before, self.snapshot())

    def test_a_broken_part_stops_everything_before_anything_changes(self):
        self.config(parts="bot ui browser")
        self.stub.broken_ui = True
        before = self.snapshot()
        r = self.run_it()
        self.assertEqual(r.returncode, 1)
        self.assertIn("does not look like cinder-ui", r.stdout)
        self.assertEqual(before, self.snapshot())
        self.assertFalse(os.path.exists(self.calls))
        self.assertTrue(os.path.exists(os.path.join(self.state, "ui.failed")))
        self.assertFalse(os.path.exists(self.app + ".new"))
        self.assertFalse(os.path.exists(self.cs + ".new"))

    def test_waits_while_she_is_busy(self):
        self.config(parts="bot ui")
        self.stub.status = {"voice": {"connected": True}, "gpu": {"manager": {}}}
        before = self.snapshot()
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertIn("waiting: she is in a voice call", r.stdout)
        self.assertEqual(before, self.snapshot())
        self.stub.status = {"voice": {"connected": False}, "gpu": {"manager": {"leases": {"game": 4000}}}}
        self.stub.training = {"run": {"state": "training"}}
        r = self.run_it()
        self.assertIn("a game holds the GPU, training is training", r.stdout)

    def test_bad_checksum_is_not_deployed(self):
        self.stub.bot_sha = "0" * 64
        r = self.run_it()
        self.assertEqual(r.returncode, 1)
        self.assertIn("sha256 does not match", r.stdout)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))

    def test_each_part_follows_its_own_channel(self):
        self.config(channel="beta", parts="bot ui browser shims", browser="dev", ui="stable", shims="dev")
        r = self.run_it("--status")
        self.assertRegex(r.stdout, r"bot +beta +current unknown +available beta-3333333")
        self.assertRegex(r.stdout, r"ui +stable ")
        self.assertRegex(r.stdout, r"browser +dev +current unknown +available dev-6666666")
        self.assertRegex(r.stdout, r"shims +dev ")
        self.config(channel="dev")
        r = self.run_it("--status")
        self.assertIn("no dev release yet", r.stdout)
        self.config(channel="nightly")
        r = self.run_it("--status")
        self.assertEqual(r.returncode, 2)
        self.config(parts="bot toaster")
        r = self.run_it("--status")
        self.assertEqual(r.returncode, 2)


if __name__ == "__main__":
    unittest.main()
