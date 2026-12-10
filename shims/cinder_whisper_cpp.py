import json
import os
import re
import sys
import uuid
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MAX_BODY = 50 * 1024 * 1024
JUNK = {
    "", "you", "thank you", "thanks", "thanks for watching", "thank you for watching",
    "thank you so much for watching", "bye", "okay", "so", "beep", "music", "bzzz",
    "subtitles by the amaraorg community", "please subscribe", "cinder", "hotwords cinder",
}


def clean(text):
    low = re.sub(r"[^a-z ]", "", text.lower()).strip()
    if low in JUNK:
        return ""
    return text.strip()


def multipart(fields, audio):
    edge = "cinder" + uuid.uuid4().hex
    out = []
    for name, value in fields:
        out.append(("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n" % (edge, name, value)).encode())
    out.append(("--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
                "Content-Type: audio/wav\r\n\r\n" % edge).encode())
    out.append(audio)
    out.append(("\r\n--%s--\r\n" % edge).encode())
    return b"".join(out), "multipart/form-data; boundary=" + edge


class HttpError(Exception):
    def __init__(self, status, detail):
        super().__init__(detail)
        self.status = status
        self.detail = detail


class WhisperShim:
    def __init__(self, backend=None, hotwords=None):
        self.backend = (backend or os.environ.get("WHISPERCPP_URL", "http://127.0.0.1:7881")).rstrip("/")
        self.hotwords = os.environ.get("WHISPER_HOTWORDS", "Cinder") if hotwords is None else hotwords

    def reachable(self):
        try:
            with urllib.request.urlopen(self.backend + "/", timeout=2):
                return True
        except urllib.error.HTTPError:
            return True
        except Exception:
            return False

    def health(self):
        return {"ok": True, "loaded": self.reachable()}

    def load(self):
        if not self.reachable():
            raise HttpError(503, "whisper-server not reachable at " + self.backend)
        return {"loaded": True}

    def unload(self):
        return {"loaded": False}

    def transcribe(self, audio):
        if len(audio) < 44:
            raise HttpError(400, "no audio")
        fields = [("temperature", "0.0"), ("response_format", "json"), ("language", "en"), ("prompt", self.hotwords)]
        data, kind = multipart(fields, audio)
        req = urllib.request.Request(self.backend + "/inference", data=data, headers={"Content-Type": kind})
        try:
            with urllib.request.urlopen(req, timeout=300) as res:
                reply = json.loads(res.read())
        except urllib.error.HTTPError as e:
            raise HttpError(502, "whisper-server error %d" % e.code)
        except (OSError, ValueError) as e:
            print("whisper-server failed: %r" % e, file=sys.stderr)
            raise HttpError(502, "whisper-server unreachable")
        text = reply.get("text") if isinstance(reply, dict) else None
        if not isinstance(text, str):
            raise HttpError(502, "whisper-server sent no text")
        return clean(text)


class Handler(BaseHTTPRequestHandler):
    shim = None
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def send(self, status, body, kind="application/json"):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def body(self):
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

    def do_GET(self):
        self.route({"/health": self.shim.health})

    def do_POST(self):
        self.route({
            "/load": self.shim.load,
            "/unload": self.shim.unload,
            "/transcribe": self.transcribe,
        })

    def route(self, table):
        action = table.get(self.path.split("?", 1)[0])
        try:
            self.payload = self.body() if self.command == "POST" else b""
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

    def transcribe(self):
        text = self.shim.transcribe(self.payload)
        self.send(200, text.encode("utf-8"), "text/plain; charset=utf-8")


def make_server(host="127.0.0.1", port=7871, shim=None):
    handler = type("WhisperHandler", (Handler,), {"shim": shim or WhisperShim()})
    return ThreadingHTTPServer((host, port), handler)


def main():
    server = make_server(os.environ.get("WHISPER_HOST", "127.0.0.1"), int(os.environ.get("WHISPER_PORT", "7871")))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
