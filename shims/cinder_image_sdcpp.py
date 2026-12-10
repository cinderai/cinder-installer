import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

MAX_PIXELS = 1024 * 1216
MAX_BODY = 40 * 1024 * 1024
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
DEFAULT_LOOK = "1girl, cat girl, ash gray hair, black cat ears, black cat tail"
NEGATIVE = (
    "lowres, bad anatomy, bad hands, extra fingers, worst quality, low quality, "
    "jpeg artifacts, watermark, text, nsfw, nude, child, loli, "
    "signature, speech bubble, scribble, multiple views, extra limbs, deformed"
)
TIERS = {"sfw"}

MINOR = re.compile(
    r"\b(child|children|kid|kids|minor|minors|underage|under-age|toddler|infant|baby|"
    r"loli|lolicon|shota|shotacon|preteen|pre-teen|schoolgirl|schoolboy|"
    r"(?:[1-9]|1[0-7])[ -]?(?:yo|y/o|years? old|year-old))\b",
    re.I,
)
SEXUAL = re.compile(
    r"\b(nsfw|nude|nudes|naked|topless|nipples?|genitals?|pussy|penis|sex|sexual|sexy|"
    r"erotic|porn|porno|hentai|explicit|lewd|fellatio|cum|masturbat\w*|bondage|undressed)\b",
    re.I,
)
STEP_LINE = re.compile(r"(\d+)/(\d+)")


def blocked(prompt, negative=False):
    if re.search(r"\b(loli|lolicon|shota|shotacon)\b", prompt, re.I):
        return "no"
    if SEXUAL.search(prompt) and (not negative or MINOR.search(prompt)):
        return "no"
    return None


def clamp(value, low, high):
    return max(low, min(high, value))


def fit(width, height):
    width = clamp(width, 512, 1536)
    height = clamp(height, 512, 1536)
    if width * height > MAX_PIXELS:
        shrink = (MAX_PIXELS / (width * height)) ** 0.5
        width, height = int(width * shrink), int(height * shrink)
    return width // 8 * 8, height // 8 * 8


def read_look():
    path = os.environ.get("LOOK_FILE")
    if path and Path(path).is_file():
        return Path(path).read_text().strip()
    return DEFAULT_LOOK


class Settings:
    def __init__(self, env=None):
        env = os.environ if env is None else env
        self.cli = env.get("SD_CLI", "sd-cli")
        self.model = env.get("SD_MODEL", "")
        self.steps = int(env.get("SD_STEPS", "20"))
        self.cfg = float(env.get("SD_CFG", "6.0"))
        self.sampler = env.get("SD_SAMPLER", "euler_a")
        self.threads = env.get("SD_THREADS", "").strip()
        self.extra = env.get("SD_EXTRA", "").split()
        self.timeout = float(env.get("SD_TIMEOUT", "900"))


class HttpError(Exception):
    def __init__(self, status, detail):
        super().__init__(detail)
        self.status = status
        self.detail = detail


class Progress:
    def __init__(self):
        self.lock = threading.Lock()
        self.state = {"phase": "idle", "tier": None, "percent": 0, "step": 0, "steps": 0}
        self.began = None

    def start(self, tier, steps):
        with self.lock:
            self.state = {"phase": "generating", "tier": tier, "percent": 0, "step": 0, "steps": steps}
            self.began = time.monotonic()

    def step(self, i, steps):
        with self.lock:
            if self.state["phase"] == "generating":
                self.state.update(step=i, steps=steps, percent=min(97, int(i * 97 / max(1, steps))))

    def stop(self, ok):
        with self.lock:
            self.state = dict(self.state, phase="idle", percent=100 if ok else 0)
            self.began = None

    def snap(self):
        with self.lock:
            out = dict(self.state)
            out["elapsed"] = round(time.monotonic() - self.began, 1) if self.began is not None else 0
        return out


def pick(body, name, kinds, default=None, required=False):
    if name not in body or body[name] is None:
        if required:
            raise HttpError(400, "missing " + name)
        return default
    value = body[name]
    if isinstance(value, bool) and bool not in kinds:
        raise HttpError(400, "bad " + name)
    if not isinstance(value, kinds):
        raise HttpError(400, "bad " + name)
    return value


def parse_job(body, settings):
    if not isinstance(body, dict):
        raise HttpError(400, "bad body")
    text = pick(body, "prompt", (str,), required=True).strip()
    negative = pick(body, "negative", (str,), "")
    self_portrait = pick(body, "self_portrait", (bool,), False)
    tier = pick(body, "tier", (str,), "sfw")
    width = pick(body, "width", (int,), 832)
    height = pick(body, "height", (int,), 1216)
    steps = pick(body, "steps", (int,))
    seed = pick(body, "seed", (int,))
    refs = pick(body, "refs", (list,))
    pick(body, "ref_scale", (int, float))
    if refs and not all(isinstance(r, str) for r in refs):
        raise HttpError(400, "bad refs")
    if tier not in TIERS:
        raise HttpError(400, "unknown tier")
    if not text:
        raise HttpError(400, "empty prompt")
    if blocked(text) or blocked(negative, negative=True):
        raise HttpError(400, "refused")
    width, height = fit(width, height)
    return {
        "tier": tier,
        "prompt": read_look() + ", " + text if self_portrait else text,
        "negative": NEGATIVE + (", " + negative if negative else ""),
        "width": width,
        "height": height,
        "steps": clamp(settings.steps if steps is None else steps, 1, 40),
        "cfg": settings.cfg,
        "seed": -1 if seed is None else seed,
        "refs": bool(refs),
    }


def command(settings, job, out):
    args = [
        settings.cli, "-m", settings.model, "-p", job["prompt"], "-n", job["negative"],
        "-W", str(job["width"]), "-H", str(job["height"]), "--steps", str(job["steps"]),
        "--cfg-scale", str(job["cfg"]), "--sampling-method", settings.sampler,
        "-s", str(job["seed"]), "-o", out,
    ]
    if settings.threads:
        args += ["-t", settings.threads]
    return args + settings.extra


class ImageShim:
    def __init__(self, settings=None):
        self.settings = settings or Settings()
        self.progress = Progress()
        self.job_lock = threading.Lock()
        self.loaded = False

    def missing(self):
        cli = self.settings.cli
        if not (os.path.isfile(cli) and os.access(cli, os.X_OK)) and not shutil.which(cli):
            return "sd-cli not found: " + cli
        if not self.settings.model or not os.path.isfile(self.settings.model):
            return "model not found: " + (self.settings.model or "SD_MODEL not set")
        return None

    def health(self):
        return {"ok": True, "loaded": self.loaded, "tier": "sfw" if self.loaded else None}

    def load(self, body):
        if body is not None and not isinstance(body, dict):
            raise HttpError(400, "bad body")
        tier = (body or {}).get("tier") or "sfw"
        if not isinstance(tier, str) or tier not in TIERS:
            raise HttpError(400, "unknown tier")
        problem = self.missing()
        if problem:
            raise HttpError(503, problem)
        self.loaded = True
        return {"loaded": True, "tier": tier}

    def unload(self):
        self.loaded = False
        return {"loaded": False}

    def watch(self, stream, tail, steps):
        buf = b""
        while True:
            chunk = stream.read1(4096) if hasattr(stream, "read1") else stream.read(4096)
            if not chunk:
                break
            buf += chunk
            parts = re.split(rb"[\r\n]", buf)
            buf = parts.pop()
            for line in parts:
                self.read_line(line.decode("utf-8", "replace"), tail, steps)
        if buf:
            self.read_line(buf.decode("utf-8", "replace"), tail, steps)

    def read_line(self, line, tail, steps):
        if line.strip():
            tail.append(line.strip())
            del tail[:-20]
        found = STEP_LINE.findall(line)
        if found:
            i, n = (int(x) for x in found[-1])
            if n == steps and i <= n:
                self.progress.step(i, n)

    def generate(self, job):
        with self.job_lock:
            work = tempfile.mkdtemp(prefix="cinder-sd-")
            out = os.path.join(work, "out.png")
            self.progress.start(job["tier"], job["steps"])
            ok = False
            try:
                png = self.run(command(self.settings, job, out), out, job["steps"])
                ok = True
                self.loaded = True
                return png
            finally:
                self.progress.stop(ok)
                shutil.rmtree(work, ignore_errors=True)

    def run(self, args, out, steps):
        try:
            proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        except OSError as e:
            raise HttpError(503, "cannot start sd-cli: %s" % e)
        tail = []
        reader = threading.Thread(target=self.watch, args=(proc.stdout, tail, steps), daemon=True)
        reader.start()
        try:
            code = proc.wait(timeout=self.settings.timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            reader.join(2)
            proc.stdout.close()
            raise HttpError(504, "sd-cli timed out")
        reader.join(5)
        proc.stdout.close()
        if code != 0:
            print("sd-cli exit %d: %s" % (code, " | ".join(tail[-5:])), file=sys.stderr)
            raise HttpError(500, "sd-cli failed (exit %d)" % code)
        try:
            with open(out, "rb") as f:
                png = f.read()
        except OSError:
            raise HttpError(500, "sd-cli wrote no image")
        if not png.startswith(PNG_MAGIC):
            raise HttpError(500, "sd-cli output is not a png")
        return png


class Handler(BaseHTTPRequestHandler):
    shim = None
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def send(self, status, body, kind="application/json", headers=()):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def raw(self):
        if "chunked" in self.headers.get("Transfer-Encoding", "").lower():
            return self.chunks()
        try:
            size = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            raise HttpError(400, "bad length")
        if size > MAX_BODY:
            self.close_connection = True
            raise HttpError(413, "body too large")
        return self.rfile.read(size) if size > 0 else b""

    def chunks(self):
        out = bytearray()
        while True:
            try:
                size = int(self.rfile.readline(1024).split(b";", 1)[0].strip(), 16)
            except ValueError:
                self.close_connection = True
                raise HttpError(400, "bad chunk")
            if size == 0:
                while self.rfile.readline(1024).strip():
                    pass
                return bytes(out)
            if len(out) + size > MAX_BODY:
                self.close_connection = True
                raise HttpError(413, "body too large")
            out += self.rfile.read(size)
            self.rfile.readline(1024)

    def parsed(self):
        if not self.payload.strip():
            return None
        try:
            return json.loads(self.payload)
        except ValueError:
            raise HttpError(400, "bad json")

    def do_GET(self):
        self.route({
            "/health": self.shim.health,
            "/progress": self.shim.progress.snap,
            "/refs/status": lambda: {"adapter_downloaded": False, "loaded": False},
        })

    def do_POST(self):
        self.route({
            "/load": lambda: self.shim.load(self.parsed()),
            "/unload": self.shim.unload,
            "/generate": self.generate,
        })

    def route(self, table):
        action = table.get(self.path.split("?", 1)[0])
        try:
            self.payload = self.raw() if self.command == "POST" else b""
            if action is None:
                raise HttpError(404, "not found")
            result = action()
            if result is not None:
                self.send(200, result)
        except HttpError as e:
            self.send(e.status, {"detail": e.detail})
        except Exception as e:
            print("error on %s: %r" % (self.path, e), file=sys.stderr)
            self.send(500, {"detail": "internal error"})

    def generate(self):
        job = parse_job(self.parsed(), self.shim.settings)
        png = self.shim.generate(job)
        extra = [("X-Cinder-Refs", "ignored")] if job["refs"] else []
        self.send(200, png, "image/png", extra)


def make_server(host="127.0.0.1", port=7870, shim=None):
    handler = type("ImageHandler", (Handler,), {"shim": shim or ImageShim()})
    return ThreadingHTTPServer((host, port), handler)


def main():
    server = make_server(os.environ.get("IMAGE_HOST", "127.0.0.1"), int(os.environ.get("IMAGE_PORT", "7870")))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
