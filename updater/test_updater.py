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

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "cinder-update.sh")
KEY = "k3y"


def tarball(files):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz") as tar:
        for name, (data, mode) in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            info.mode = mode
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


class Stub:
    def __init__(self):
        self.asset = tarball({"cinder": (b"#!/bin/sh\necho new\n", 0o755), "Cinder.Core.dll": (b"new dll", 0o644), "libsodium.so": (b"bundled", 0o644)})
        self.sha = hashlib.sha256(self.asset).hexdigest()
        self.status = {"voice": {"connected": False}, "gpu": {"manager": {}}}
        self.training = {"run": {"state": "idle"}}
        self.releases = [
            {"tag_name": "main-1111111", "prerelease": False, "draft": False, "created_at": "2026-01-01"},
            {"tag_name": "beta-2222222", "prerelease": True, "draft": False, "created_at": "2026-01-02"},
            {"tag_name": "beta-3333333", "prerelease": True, "draft": False, "created_at": "2026-01-03"},
            {"tag_name": "dev-4444444", "prerelease": True, "draft": True, "created_at": "2026-01-04"},
        ]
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
                if p == "/repos/cinderai/cinder/releases/latest":
                    return self.send(200, stub.releases[0])
                if p.startswith("/repos/cinderai/cinder/releases?"):
                    return self.send(200, stub.releases)
                if p.endswith("/cinder-linux-x64.tar.gz"):
                    return self.send(200, stub.asset, "application/octet-stream")
                if p.endswith("/cinder-linux-x64.tar.gz.sha256"):
                    return self.send(200, (stub.sha + "  cinder-linux-x64.tar.gz\n").encode(), "text/plain")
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
        os.makedirs(os.path.join(self.cs, "data"))
        self.write(os.path.join(self.cs, "cinder"), "#!/bin/sh\necho old\n", 0o755)
        self.write(os.path.join(self.cs, "Cinder.Core.dll"), "old dll")
        self.write(os.path.join(self.cs, "data", "cinder.db"), "her memories")
        self.write(os.path.join(self.cs, "libdave.so"), "dave")
        os.symlink("/usr/lib/libopus.so.0", os.path.join(self.cs, "libopus.so"))
        self.write(os.path.join(self.cs, "persona.md"), "my persona")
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

    def config(self, enabled=1, channel="stable"):
        self.write(self.envfile, "\n".join([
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
        ]) + "\n", 0o600)

    def run_it(self, *args):
        env = dict(os.environ, CINDER_UPDATE_ENV=self.envfile, GITHUB_API="http://127.0.0.1:%d" % self.stub.port,
                   GITHUB_DOWNLOAD="http://127.0.0.1:%d" % self.stub.port, SYSTEMCTL=self.systemctl)
        return subprocess.run(["sh", SCRIPT, *args], env=env, capture_output=True, text=True, timeout=60)

    def test_disabled_does_nothing(self):
        self.config(enabled=0)
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))
        self.assertFalse(os.path.exists(self.calls))

    def test_status_and_dry_run_change_nothing(self):
        self.config(enabled=0)
        r = self.run_it("--status")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("channel:  stable (follows main)", r.stdout)
        self.assertIn("latest:   main-1111111", r.stdout)
        r = self.run_it("--dry-run")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("would update cinder-bot", r.stdout)
        self.assertIn("main-1111111", r.stdout)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))
        self.assertFalse(os.path.exists(self.calls))

    def test_update_keeps_data_config_and_voice_libs(self):
        r = self.run_it()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("new", self.read(os.path.join(self.cs, "cinder")))
        self.assertEqual(self.read(os.path.join(self.cs, "Cinder.Core.dll")), "new dll")
        self.assertEqual(self.read(os.path.join(self.cs, "data", "cinder.db")), "her memories")
        self.assertEqual(self.read(os.path.join(self.cs, "libdave.so")), "dave")
        self.assertEqual(self.read(os.path.join(self.cs, "persona.md")), "my persona")
        self.assertTrue(os.path.islink(os.path.join(self.cs, "libopus.so")))
        self.assertEqual(self.read(os.path.join(self.cs, "libsodium.so")), "bundled")
        self.assertEqual(self.read(os.path.join(self.state, "last")).strip(), "main-1111111")
        self.assertIn("restart cinder-bot", self.read(self.calls))
        self.assertTrue(os.path.exists(self.cs + ".prev"))
        r = self.run_it("--dry-run")
        self.assertIn("already deployed", r.stdout)

    def test_waits_while_she_is_busy(self):
        self.stub.status = {"voice": {"connected": True}, "gpu": {"manager": {}}}
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertIn("waiting: she is in a voice call", r.stdout)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))
        self.stub.status = {"voice": {"connected": False}, "gpu": {"manager": {"leases": {"game": 4000}}}}
        self.stub.training = {"run": {"state": "training"}}
        r = self.run_it()
        self.assertIn("a game holds the GPU, training is training", r.stdout)

    def test_bad_checksum_is_not_deployed(self):
        self.stub.sha = "0" * 64
        r = self.run_it()
        self.assertEqual(r.returncode, 1)
        self.assertIn("sha256 does not match", r.stdout)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))

    def test_rolls_back_when_it_does_not_come_up(self):
        self.write(self.active, "no")
        r = self.run_it()
        self.assertEqual(r.returncode, 1)
        self.assertIn("rolling back", r.stdout)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))
        self.assertEqual(self.read(os.path.join(self.cs, "data", "cinder.db")), "her memories")
        self.assertEqual(self.read(os.path.join(self.state, "failed")).strip(), "main-1111111")
        self.write(self.active, "yes")
        r = self.run_it()
        self.assertEqual(r.returncode, 0)
        self.assertIn("old", self.read(os.path.join(self.cs, "cinder")))

    def test_beta_takes_the_newest_beta_prerelease(self):
        self.config(channel="beta")
        r = self.run_it("--status")
        self.assertIn("latest:   beta-3333333", r.stdout)
        self.config(channel="dev")
        r = self.run_it("--status")
        self.assertIn("no dev release yet", r.stdout)
        self.config(channel="nightly")
        r = self.run_it("--status")
        self.assertEqual(r.returncode, 2)


if __name__ == "__main__":
    unittest.main()
