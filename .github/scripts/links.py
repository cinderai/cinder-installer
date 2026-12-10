import json
import subprocess
import sys

models = json.load(open("models.json"))["models"]
urls = []
for m in models:
    if m.get("url"):
        urls.append((m["id"], m["url"]))
        if m["source"] == "piper":
            urls.append((m["id"] + " json", m["url"] + ".json"))
    if m["source"] == "whisper":
        repo = "Systran/faster-distil-whisper-" + m["name"][7:] if m["name"].startswith("distil-") else "Systran/faster-whisper-" + m["name"]
        urls.append((m["id"], "https://huggingface.co/%s/resolve/main/model.bin" % repo))
    if m["source"] == "ollama":
        name, _, tag = m["name"].partition(":")
        path = name if "/" in name else "library/" + name
        urls.append((m["id"], "https://registry.ollama.ai/v2/%s/manifests/%s" % (path, tag or "latest")))
for m in models:
    if m["source"] == "whisper" and not m["name"].startswith("distil"):
        urls.append((m["id"] + " ggml", "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-%s.bin" % m["name"]))
urls.append(("whisper.cpp", "https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.6.tar.gz"))
for v in ("", "-vulkan", "-rocm-10.1.0"):
    urls.append(("sd.cpp" + v, "https://github.com/leejet/stable-diffusion.cpp/releases/download/master-1218-1f84309/sd-master-1f84309-bin-Linux-Ubuntu-24.04-x86_64%s.zip" % v))
urls.append(("libdave", "https://github.com/discord/libdave/releases/download/v1.2.1%2Fcpp/libdave-Linux-X64-boringssl.zip"))
urls.append(("oauth2-proxy", "https://github.com/oauth2-proxy/oauth2-proxy/releases/download/v7.15.6/oauth2-proxy-v7.15.6.linux-amd64.tar.gz"))

bad = []
for name, url in urls:
    head = ["-I"] if "registry.ollama.ai" not in url else ["-H", "Accept: application/vnd.docker.distribution.manifest.v2+json", "-o", "/dev/null"]
    out = subprocess.run(["curl", "-sL", "-m", "30", *head, "-w", "%{http_code}", "-o", "/dev/null", url], capture_output=True, text=True).stdout.strip()[-3:]
    ok = out in ("200", "302")
    print("| %s | %s | %s |" % ("ok" if ok else "BROKEN", name, url))
    if not ok:
        bad.append(name)
print()
print("%d of %d links broken" % (len(bad), len(urls)) if bad else "all %d links work" % len(urls))
sys.exit(1 if bad else 0)
