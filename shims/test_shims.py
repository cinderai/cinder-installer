import http.client
import json
import os
import shutil
import stat
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import cinder_image_sdcpp as image
import cinder_whisper_cpp as whisper

TINY_PNG = (
    b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00\x1f\x15\xc4\x89"
    b"\x00\x00\x00\rIDATx\x9cc\xf8\x0f\x00\x00\x01\x01\x00\x05\x18\xd8N\x00\x00\x00\x00IEND\xaeB`\x82"
)
WAV = b"RIFF" + b"\x00" * 60

FAKE_SD = """#!{python}
import sys, time, json
args = sys.argv[1:]
open({log!r}, "w").write(json.dumps(args))
mode = {mode!r}
steps = int(args[args.index("--steps") + 1])
print("loading tensors 5/700", file=sys.stderr, flush=True)
for i in range(1, 4):
    print("  %d/%d - 0.1s/it" % (i, steps), file=sys.stderr, flush=True)
print("decoding tiles 7/9", file=sys.stderr, flush=True)
if mode == "fail":
    sys.exit(3)
if mode == "sleep":
    time.sleep(10)
out = args[args.index("-o") + 1]
open(out, "wb").write(b"not a png at all" if mode == "garbage" else {png!r})
"""


def call(port, method, path, body=None, headers=None):
    req = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=body, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=10) as res:
            return res.status, res.headers, res.read()
    except urllib.error.HTTPError as e:
        with e:
            return e.code, e.headers, e.read()


def serve(server):
    threading.Thread(target=server.serve_forever, args=(0.05,), daemon=True).start()
    return server.server_address[1]


class FakeWhisperServer(BaseHTTPRequestHandler):
    reply = {"text": " hello there "}
    seen = []

    def log_message(self, format, *args):
        pass

    def answer(self, status, body):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        self.answer(200, {"ok": True})

    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"]))
        kind = self.headers.get("Content-Type", "")
        edge = kind.split("boundary=", 1)[-1].encode()
        parts = {}
        for chunk in raw.split(b"--" + edge)[1:-1]:
            head, _, value = chunk.strip(b"\r\n").partition(b"\r\n\r\n")
            name = head.split(b'name="', 1)[1].split(b'"', 1)[0].decode()
            parts[name] = (head, value)
        self.seen.append((self.path, kind, parts))
        self.answer(200, self.reply)


class WhisperTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.backend = ThreadingHTTPServer(("127.0.0.1", 0), FakeWhisperServer)
        cls.backend_port = serve(cls.backend)
        cls.server = whisper.make_server("127.0.0.1", 0, whisper.WhisperShim("http://127.0.0.1:%d" % cls.backend_port, "Cinder"))
        cls.port = serve(cls.server)
        dead = ThreadingHTTPServer(("127.0.0.1", 0), FakeWhisperServer)
        cls.dead_port = dead.server_address[1]
        dead.server_close()
        cls.down = whisper.make_server("127.0.0.1", 0, whisper.WhisperShim("http://127.0.0.1:%d" % cls.dead_port, "Cinder"))
        cls.down_port = serve(cls.down)

    @classmethod
    def tearDownClass(cls):
        for s in (cls.server, cls.backend, cls.down):
            s.shutdown()
            s.server_close()

    def setUp(self):
        FakeWhisperServer.reply = {"text": " hello there "}
        FakeWhisperServer.seen.clear()

    def post_wav(self, port, body=WAV):
        return call(port, "POST", "/transcribe", body, {"Content-Type": "audio/wav"})

    def test_health_and_load(self):
        status, _, body = call(self.port, "GET", "/health")
        self.assertEqual((status, json.loads(body)), (200, {"ok": True, "loaded": True}))
        status, _, body = call(self.port, "POST", "/load", b"")
        self.assertEqual((status, json.loads(body)), (200, {"loaded": True}))
        status, _, body = call(self.port, "POST", "/unload", b"")
        self.assertEqual((status, json.loads(body)), (200, {"loaded": False}))

    def test_backend_down(self):
        status, _, body = call(self.down_port, "GET", "/health")
        self.assertEqual((status, json.loads(body)), (200, {"ok": True, "loaded": False}))
        self.assertEqual(call(self.down_port, "POST", "/load", b"")[0], 503)
        self.assertEqual(self.post_wav(self.down_port)[0], 502)

    def test_transcribe_sends_multipart(self):
        status, headers, body = self.post_wav(self.port)
        self.assertEqual(status, 200)
        self.assertTrue(headers["Content-Type"].startswith("text/plain"))
        self.assertEqual(body.decode(), "hello there")
        path, kind, parts = FakeWhisperServer.seen[0]
        self.assertEqual(path, "/inference")
        self.assertTrue(kind.startswith("multipart/form-data"))
        self.assertEqual(parts["file"][1], WAV)
        self.assertIn(b'filename="audio.wav"', parts["file"][0])
        self.assertIn(b"Content-Type: audio/wav", parts["file"][0])
        self.assertEqual(parts["temperature"][1], b"0.0")
        self.assertEqual(parts["response_format"][1], b"json")
        self.assertEqual(parts["language"][1], b"en")
        self.assertEqual(parts["prompt"][1], b"Cinder")

    def test_junk_filtered(self):
        for junk in ["Thank you.", " you", "Thanks for watching!", "Cinder.", "[Music]", "Hotwords: Cinder", "", "Subtitles by the Amara.org community"]:
            FakeWhisperServer.reply = {"text": junk}
            status, _, body = self.post_wav(self.port)
            self.assertEqual((status, body), (200, b""), junk)
        FakeWhisperServer.reply = {"text": " Cinder, draw a cat "}
        self.assertEqual(self.post_wav(self.port)[2].decode(), "Cinder, draw a cat")

    def test_unicode_text(self):
        FakeWhisperServer.reply = {"text": "café ünïcode"}
        self.assertEqual(self.post_wav(self.port)[2].decode("utf-8"), "café ünïcode")

    def test_no_audio(self):
        status, _, body = self.post_wav(self.port, b"RIFF")
        self.assertEqual((status, json.loads(body)), (400, {"detail": "no audio"}))
        self.assertEqual(FakeWhisperServer.seen, [])

    def test_bad_backend_reply(self):
        FakeWhisperServer.reply = {"nope": 1}
        self.assertEqual(self.post_wav(self.port)[0], 502)

    def test_not_found_and_too_large(self):
        status, _, body = call(self.port, "GET", "/nope")
        self.assertEqual((status, json.loads(body)), (404, {"detail": "not found"}))
        status, _, _ = call(self.port, "POST", "/transcribe", b"", {"Content-Length": str(whisper.MAX_BODY + 1)})
        self.assertEqual(status, 413)

    def test_chunked_upload(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        try:
            for _ in range(2):
                conn.request("POST", "/transcribe", body=iter([WAV[:10], WAV[10:]]), headers={"Content-Type": "audio/wav"}, encode_chunked=True)
                res = conn.getresponse()
                self.assertEqual((res.status, res.read()), (200, b"hello there"))
        finally:
            conn.close()
        self.assertEqual(FakeWhisperServer.seen[-1][2]["file"][1], WAV)

    def test_clean(self):
        self.assertEqual(whisper.clean("  Bye! "), "")
        self.assertEqual(whisper.clean("  Bye bye now "), "Bye bye now")


class ImageRules(unittest.TestCase):
    def test_blocked(self):
        for prompt in ["nude woman", "a SEXY pose", "hentai art", "masturbating", "lewd cat", "porn"]:
            self.assertTrue(image.blocked(prompt), prompt)
        for prompt in ["loli", "cute shota", "lolicon style", "Shotacon"]:
            self.assertTrue(image.blocked(prompt), prompt)
            self.assertTrue(image.blocked(prompt, negative=True), prompt)
        for prompt in ["a cat on a roof", "sunset over hills", "child playing in a park", "sextant on a desk", "cumulus clouds"]:
            self.assertIsNone(image.blocked(prompt), prompt)
        self.assertIsNone(image.blocked("nsfw, nude, explicit", negative=True))
        self.assertTrue(image.blocked("child, nude", negative=True))
        self.assertTrue(image.blocked("12 year old, sexy", negative=True))
        self.assertTrue(image.blocked("15yo nsfw", negative=True))
        self.assertIsNone(image.blocked("18 year old, nsfw", negative=True))

    def test_fit(self):
        self.assertEqual(image.fit(832, 1216), (832, 1216))
        self.assertEqual(image.fit(100, 100), (512, 512))
        self.assertEqual(image.fit(1000, 1000), (1000, 1000))
        self.assertEqual(image.fit(5000, 5000), (1112, 1112))
        self.assertEqual(image.fit(1536, 512), (1536, 512))
        self.assertEqual(image.fit(1536, 1024), (1360, 904))
        self.assertEqual(image.fit(513, 517), (512, 512))
        for w, h in [(4000, 300), (1536, 1536), (900, 1400)]:
            fw, fh = image.fit(w, h)
            self.assertLessEqual(fw * fh, image.MAX_PIXELS)
            self.assertEqual((fw % 8, fh % 8), (0, 0))

    def test_clamp(self):
        self.assertEqual(image.clamp(50, 1, 40), 40)
        self.assertEqual(image.clamp(0, 1, 40), 1)
        self.assertEqual(image.clamp(7, 1, 40), 7)


class ImageTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="cinder-shim-test-")
        self.model = os.path.join(self.dir, "model.gguf")
        with open(self.model, "wb") as f:
            f.write(b"m")
        self.log = os.path.join(self.dir, "argv.json")
        self.servers = []
        self.old_look = os.environ.pop("LOOK_FILE", None)

    def tearDown(self):
        for s in self.servers:
            s.shutdown()
            s.server_close()
        shutil.rmtree(self.dir, ignore_errors=True)
        os.environ.pop("LOOK_FILE", None)
        if self.old_look is not None:
            os.environ["LOOK_FILE"] = self.old_look

    def start(self, mode="ok", **env):
        cli = os.path.join(self.dir, "sd-cli-" + mode)
        with open(cli, "w") as f:
            f.write(FAKE_SD.format(python=sys.executable, log=self.log, mode=mode, png=TINY_PNG))
        os.chmod(cli, os.stat(cli).st_mode | stat.S_IEXEC)
        settings = dict(SD_CLI=cli, SD_MODEL=self.model, SD_STEPS="20", SD_CFG="6.0")
        settings.update(env)
        self.shim = image.ImageShim(image.Settings(settings))
        server = image.make_server("127.0.0.1", 0, self.shim)
        self.servers.append(server)
        return serve(server)

    def gen(self, port, **body):
        body.setdefault("prompt", "a cat on a roof")
        return call(port, "POST", "/generate", json.dumps(body).encode(), {"Content-Type": "application/json"})

    def argv(self):
        with open(self.log) as f:
            args = json.load(f)
        return {args[i]: args[i + 1] for i in range(0, len(args) - 1) if args[i].startswith("-")}, args

    def test_status_endpoints(self):
        port = self.start()
        status, _, body = call(port, "GET", "/health")
        self.assertEqual((status, json.loads(body)), (200, {"ok": True, "loaded": False, "tier": None}))
        status, _, body = call(port, "GET", "/progress")
        snap = json.loads(body)
        self.assertEqual(status, 200)
        self.assertEqual(set(snap), {"phase", "tier", "percent", "step", "steps", "elapsed"})
        self.assertEqual(snap["phase"], "idle")
        status, _, body = call(port, "GET", "/refs/status")
        self.assertEqual((status, json.loads(body)), (200, {"adapter_downloaded": False, "loaded": False}))
        status, _, body = call(port, "GET", "/nope")
        self.assertEqual((status, json.loads(body)), (404, {"detail": "not found"}))

    def test_load_unload(self):
        port = self.start()
        status, _, body = call(port, "POST", "/load", b'{"tier": "sfw"}', {"Content-Type": "application/json"})
        self.assertEqual((status, json.loads(body)), (200, {"loaded": True, "tier": "sfw"}))
        self.assertEqual(json.loads(call(port, "GET", "/health")[2]), {"ok": True, "loaded": True, "tier": "sfw"})
        self.assertEqual(json.loads(call(port, "POST", "/load", b"")[2]), {"loaded": True, "tier": "sfw"})
        status, _, body = call(port, "POST", "/load", b'{"tier": "nsfw"}')
        self.assertEqual((status, json.loads(body)), (400, {"detail": "unknown tier"}))
        status, _, body = call(port, "POST", "/unload", b"")
        self.assertEqual((status, json.loads(body)), (200, {"loaded": False}))
        self.assertFalse(json.loads(call(port, "GET", "/health")[2])["loaded"])

    def test_load_missing_files(self):
        port = self.start(SD_CLI=os.path.join(self.dir, "nope"))
        status, _, body = call(port, "POST", "/load", b"")
        self.assertEqual(status, 503)
        self.assertIn("sd-cli not found", json.loads(body)["detail"])
        port = self.start(SD_MODEL=os.path.join(self.dir, "missing.gguf"))
        status, _, body = call(port, "POST", "/load", b"")
        self.assertEqual(status, 503)
        self.assertIn("model not found", json.loads(body)["detail"])

    def test_generate_happy_path(self):
        port = self.start(SD_THREADS="4", SD_EXTRA="--vae-tiling  --diffusion-fa")
        status, headers, body = self.gen(port, prompt="  a cat on a roof  ", negative="blurry", width=5000, height=5000, steps=99, seed=42)
        self.assertEqual(status, 200)
        self.assertEqual(headers["Content-Type"], "image/png")
        self.assertEqual(body, TINY_PNG)
        self.assertIsNone(headers.get("X-Cinder-Refs"))
        flags, args = self.argv()
        self.assertEqual(flags["-m"], self.model)
        self.assertEqual(flags["-p"], "a cat on a roof")
        self.assertEqual(flags["-n"], image.NEGATIVE + ", blurry")
        self.assertEqual((flags["-W"], flags["-H"]), ("1112", "1112"))
        self.assertEqual(flags["--steps"], "40")
        self.assertEqual(flags["--cfg-scale"], "6.0")
        self.assertEqual(flags["--sampling-method"], "euler_a")
        self.assertEqual(flags["-s"], "42")
        self.assertEqual(flags["-t"], "4")
        self.assertEqual(args[-2:], ["--vae-tiling", "--diffusion-fa"])
        self.assertEqual(os.path.basename(flags["-o"]), "out.png")
        self.assertFalse(os.path.exists(os.path.dirname(flags["-o"])))
        snap = json.loads(call(port, "GET", "/progress")[2])
        self.assertEqual((snap["phase"], snap["percent"], snap["tier"]), ("idle", 100, "sfw"))
        self.assertEqual((snap["step"], snap["steps"]), (3, 40))
        self.assertEqual(json.loads(call(port, "GET", "/health")[2])["loaded"], True)

    def test_generate_defaults(self):
        port = self.start(SD_STEPS="12", SD_CFG="4.5", SD_SAMPLER="dpm++2m")
        self.assertEqual(self.gen(port)[0], 200)
        flags, args = self.argv()
        self.assertEqual(flags["-n"], image.NEGATIVE)
        self.assertEqual((flags["-W"], flags["-H"]), ("832", "1216"))
        self.assertEqual(flags["--steps"], "12")
        self.assertEqual(flags["--cfg-scale"], "4.5")
        self.assertEqual(flags["--sampling-method"], "dpm++2m")
        self.assertEqual(flags["-s"], "-1")
        self.assertNotIn("-t", args)
        self.assertEqual(self.gen(port, steps=0)[0], 200)
        self.assertEqual(self.argv()[0]["--steps"], "1")

    def test_self_portrait(self):
        port = self.start()
        self.assertEqual(self.gen(port, prompt="waving", self_portrait=True)[0], 200)
        self.assertEqual(self.argv()[0]["-p"], image.DEFAULT_LOOK + ", waving")
        look = os.path.join(self.dir, "look.txt")
        with open(look, "w") as f:
            f.write("  fox girl, red hair \n")
        os.environ["LOOK_FILE"] = look
        self.assertEqual(self.gen(port, prompt="waving", self_portrait=True)[0], 200)
        self.assertEqual(self.argv()[0]["-p"], "fox girl, red hair, waving")

    def test_refs_ignored(self):
        port = self.start()
        status, headers, body = self.gen(port, refs=["aGVsbG8="], ref_scale=0.5)
        self.assertEqual(status, 200)
        self.assertEqual(headers["X-Cinder-Refs"], "ignored")
        self.assertEqual(body, TINY_PNG)

    def test_rejections(self):
        port = self.start()
        cases = [
            ({"tier": "nsfw"}, "unknown tier"),
            ({"prompt": "   "}, "empty prompt"),
            ({"prompt": "nude woman"}, "refused"),
            ({"prompt": "a loli"}, "refused"),
            ({"negative": "child, nude"}, "refused"),
            ({"negative": "shota"}, "refused"),
        ]
        for body, detail in cases:
            status, _, raw = self.gen(port, **body)
            self.assertEqual((status, json.loads(raw)), (400, {"detail": detail}), body)
        self.assertFalse(os.path.exists(self.log))
        self.assertEqual(self.gen(port, negative="nsfw, nude, explicit")[0], 200)

    def test_bad_bodies(self):
        port = self.start()
        for raw in [b"{nope", b"[1, 2]", b'{"width": 800}', b'{"prompt": 5}', b'{"prompt": "x", "width": "800"}',
                    b'{"prompt": "x", "self_portrait": "yes"}', b'{"prompt": "x", "steps": true}',
                    b'{"prompt": "x", "refs": "abc"}', b'{"prompt": "x", "refs": [1]}', b'{"prompt": "x", "ref_scale": "hi"}', b""]:
            self.assertEqual(call(port, "POST", "/generate", raw)[0], 400, raw)

    def test_chunked_json(self):
        port = self.start()
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
        body = json.dumps({"prompt": "a cat on a roof", "width": 1024, "height": 1024}).encode()
        try:
            conn.request("POST", "/generate", body=iter([body[:7], body[7:]]), headers={"Content-Type": "application/json"}, encode_chunked=True)
            res = conn.getresponse()
            self.assertEqual((res.status, res.read()), (200, TINY_PNG))
            conn.request("GET", "/health")
            res = conn.getresponse()
            self.assertEqual(json.loads(res.read())["loaded"], True)
        finally:
            conn.close()
        self.assertEqual(self.argv()[0]["-W"], "1024")

    def test_load_bad_tier_type(self):
        port = self.start()
        self.assertEqual(call(port, "POST", "/load", b'{"tier": ["sfw"]}')[0], 400)

    def test_failures(self):
        port = self.start("garbage")
        status, _, body = self.gen(port)
        self.assertEqual(status, 500)
        self.assertIn("not a png", json.loads(body)["detail"])
        port = self.start("fail")
        self.assertEqual(self.gen(port)[0], 500)
        self.assertEqual(json.loads(call(port, "GET", "/progress")[2])["phase"], "idle")
        self.assertFalse(json.loads(call(port, "GET", "/health")[2])["loaded"])

    def test_timeout(self):
        port = self.start("sleep", SD_TIMEOUT="0.5")
        status, _, body = self.gen(port)
        self.assertEqual((status, json.loads(body)), (504, {"detail": "sd-cli timed out"}))
        out = self.argv()[0]["-o"]
        self.assertFalse(os.path.exists(os.path.dirname(out)))

    def test_body_too_large(self):
        port = self.start()
        status, _, _ = call(port, "POST", "/generate", b"", {"Content-Length": str(image.MAX_BODY + 1)})
        self.assertEqual(status, 413)

    def test_progress_while_running(self):
        port = self.start("sleep", SD_TIMEOUT="1.5")
        done = []
        worker = threading.Thread(target=lambda: done.append(self.gen(port)))
        worker.start()
        snap = {}
        for _ in range(100):
            snap = json.loads(call(port, "GET", "/progress")[2])
            if snap["step"] == 3:
                break
            threading.Event().wait(0.05)
        self.assertEqual((snap["phase"], snap["step"], snap["steps"], snap["percent"]), ("generating", 3, 20, 14))
        worker.join(10)


if __name__ == "__main__":
    unittest.main()
