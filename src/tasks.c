#define _DEFAULT_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"

#define WHISPERCPP_VERSION "v1.9.6"
#define SDCPP_TAG "master-1218-1f84309"
#define SDCPP_COMMIT "master-1f84309"
#define SDCPP_SHA_CPU "e5e609cb3c200defa9ba501bff5a9d866a58ae17b392dd70aeacb4096fbfa284"
#define SDCPP_SHA_VULKAN "4eeca7c5e0d1178f9d1a3cdf0e8c8e584b9bf061229e5d86ee0f0b17c5956b0e"
#define SDCPP_SHA_ROCM "380d7421cd443d92f1e6d9b2ab37bccaa89827fcb7c8aef89812e25285193ff3"

static const char WHISPER_SHIM[] =
    "import os\n"
    "import faster_whisper\n"
    "\n"
    "Base = faster_whisper.WhisperModel\n"
    "\n"
    "\n"
    "class CpuModel(Base):\n"
    "    def __init__(self, model_size_or_path, device=\"auto\", compute_type=\"default\", **kw):\n"
    "        super().__init__(model_size_or_path, device=os.environ.get(\"WHISPER_DEVICE\", \"cpu\"), compute_type=os.environ.get(\"WHISPER_COMPUTE\", \"int8\"), **kw)\n"
    "\n"
    "\n"
    "faster_whisper.WhisperModel = CpuModel\n"
    "\n"
    "from whisper_server import app\n";

typedef struct {
    const char *pm, *base, *venv, *bot, *desktop, *virt, *proxy, *xfce, *dm;
} pkgmap;

static const pkgmap PKGS[] = {
    {"apt-get", "curl ca-certificates tar gzip bash python3 openssl", "python3-venv python3-pip", "ffmpeg libopus0 libsodium23 libicu-dev", "xvfb xdotool wmctrl tesseract-ocr dbus-x11 x11-utils", "tigervnc-standalone-server", "caddy",
     "xfce4 xfce4-session xfwm4 xfce4-panel xfdesktop4 xfce4-terminal thunar xdotool wmctrl dbus-x11 x11-utils", "lightdm lightdm-gtk-greeter"},
    {"dnf", "curl ca-certificates tar gzip bash python3 openssl", "python3-pip", "ffmpeg-free opus libsodium libicu", "xorg-x11-server-Xvfb xdotool wmctrl tesseract dbus-x11 xdpyinfo", "tigervnc-server-minimal", "caddy",
     "xfce4-session xfwm4 xfce4-panel xfdesktop xfce4-settings xfce4-terminal Thunar xdotool wmctrl dbus-x11 xdpyinfo", "lightdm lightdm-gtk"},
    {"pacman", "curl ca-certificates tar gzip bash python openssl", "python-pip", "ffmpeg opus libsodium icu", "xorg-server-xvfb xdotool wmctrl tesseract tesseract-data-eng xorg-xdpyinfo", "tigervnc", "caddy",
     "xfce4 xdotool wmctrl xorg-xdpyinfo", "lightdm lightdm-gtk-greeter"},
    {"zypper", "curl ca-certificates tar gzip bash python3 openssl", "python3-pip", "ffmpeg libopus0 libsodium23 libicu", "xorg-x11-server-Xvfb xdotool wmctrl tesseract-ocr dbus-1-x11 xdpyinfo", "xorg-x11-Xvnc", "caddy",
     "xfce4-session xfwm4 xfce4-panel xfdesktop xfce4-settings xfce4-terminal thunar xdotool wmctrl dbus-1-x11 xdpyinfo", "lightdm lightdm-gtk-greeter"},
    {"apk", "curl ca-certificates tar gzip bash python3 openssl", "py3-pip", "ffmpeg opus libsodium icu-libs", "xvfb xdotool wmctrl tesseract-ocr dbus-x11 xdpyinfo", "tigervnc", "caddy",
     "xfce4 xfce4-terminal xdotool wmctrl dbus-x11 xdpyinfo", "lightdm lightdm-gtk-greeter"},
    {"xbps-install", "curl ca-certificates tar gzip bash python3 openssl", "python3-pip", "ffmpeg opus libsodium icu-libs", "xorg-server-xvfb xdotool wmctrl tesseract-ocr dbus-x11 xdpyinfo", "tigervnc", "caddy",
     "xfce4 xdotool wmctrl dbus-x11 xdpyinfo", "lightdm lightdm-gtk3-greeter"},
};

static const pkgmap *find_pm(const char *pm)
{
    for (size_t i = 0; i < sizeof(PKGS) / sizeof(PKGS[0]); i++)
        if (!strcmp(PKGS[i].pm, pm)) return &PKGS[i];
    return NULL;
}

const char *pm_install_cmd(const char *pm)
{
    if (!strcmp(pm, "apt-get")) return "DEBIAN_FRONTEND=noninteractive apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends";
    if (!strcmp(pm, "dnf")) return "dnf install -y";
    if (!strcmp(pm, "pacman")) return "pacman -Syu --needed --noconfirm";
    if (!strcmp(pm, "zypper")) return "zypper --non-interactive install --no-recommends";
    if (!strcmp(pm, "apk")) return "apk add --no-cache";
    if (!strcmp(pm, "xbps-install")) return "xbps-install -Sy";
    return NULL;
}

static void cat_words(char *out, size_t cap, const char *words)
{
    if (!words || !*words) return;
    size_t o = strlen(out);
    snprintf(out + o, cap > o ? cap - o : 0, "%s%s", o ? " " : "", words);
}

typedef struct {
    const char *pm, *vk, *build;
} gpupkg;

static const gpupkg GPUPKGS[] = {
    {"apt-get", "mesa-vulkan-drivers vulkan-tools libvulkan1", "cmake g++ make libvulkan-dev glslc"},
    {"dnf", "mesa-vulkan-drivers vulkan-tools vulkan-loader", "cmake gcc-c++ make vulkan-loader-devel glslc"},
    {"pacman", "vulkan-icd-loader vulkan-tools vulkan-radeon vulkan-intel", "cmake gcc make vulkan-headers shaderc"},
    {"zypper", "libvulkan1 vulkan-tools libvulkan_radeon libvulkan_intel", "cmake gcc-c++ make vulkan-devel shaderc"},
    {"apk", "vulkan-loader vulkan-tools mesa-vulkan-ati mesa-vulkan-intel", "cmake g++ make vulkan-loader-dev shaderc"},
    {"xbps-install", "vulkan-loader Vulkan-Tools mesa-vulkan-radeon mesa-vulkan-intel", "cmake gcc make Vulkan-Headers vulkan-loader-devel shaderc"},
};

static const gpupkg *find_gpupkg(const char *pm)
{
    for (size_t i = 0; i < sizeof(GPUPKGS) / sizeof(GPUPKGS[0]); i++)
        if (!strcmp(GPUPKGS[i].pm, pm)) return &GPUPKGS[i];
    return NULL;
}

static int stt_cpp(const cfg *c) { return local_on(c, MK_STT) && (be_stt(c) == B_VULKAN || be_stt(c) == B_ROCM); }
static int img_cpp(const cfg *c) { return local_on(c, MK_IMAGE) && be_img(c) != B_CUDA; }
int uses_shims(const cfg *c) { return stt_cpp(c) || img_cpp(c); }

const char *shim_services(const cfg *c, char *out, size_t cap)
{
    snprintf(out, cap, "%s%s%s", stt_cpp(c) ? "cinder-whispercpp cinder-whisper" : "", stt_cpp(c) && img_cpp(c) ? " " : "", img_cpp(c) ? "cinder-image" : "");
    return out;
}

static int needs_venv(const cfg *c) { return (local_on(c, MK_STT) && !stt_cpp(c)) || local_on(c, MK_TTS) || (local_on(c, MK_IMAGE) && !img_cpp(c)); }
static int uses_vulkan(const cfg *c)
{
    return ((local_on(c, MK_CHAT) || local_on(c, MK_VISION)) && be_llm(c) == B_VULKAN) || stt_cpp(c) || (img_cpp(c) && be_img(c) == B_VULKAN);
}

const char *shim_dir = "shims";

const char *pkg_list(const cfg *c, const char *pm, char *out, size_t cap)
{
    out[0] = 0;
    const pkgmap *p = find_pm(pm);
    if (!p) return out;
    cat_words(out, cap, p->base);
    if (needs_venv(c)) cat_words(out, cap, p->venv);
    const gpupkg *g = find_gpupkg(pm);
    if (g && uses_vulkan(c)) cat_words(out, cap, g->vk);
    if (g && stt_cpp(c)) cat_words(out, cap, g->build);
    if (cfg_on(c, F_BOT) || local_on(c, MK_TTS) || cfg_on(c, F_DESKTOP)) cat_words(out, cap, p->bot);
    if (cfg_on(c, F_DESKTOP)) {
        cat_words(out, cap, p->desktop);
        if (cfg_on(c, F_VNC)) cat_words(out, cap, p->virt);
    }
    if (cfg_on(c, F_BOT)) cat_words(out, cap, p->proxy);
    return out;
}

const char *xfce_pkgs(const char *pm, int with_dm, int virt, char *out, size_t cap)
{
    out[0] = 0;
    const pkgmap *p = find_pm(pm);
    if (!p) return out;
    cat_words(out, cap, p->xfce);
    if (with_dm) cat_words(out, cap, p->dm);
    if (virt) {
        cat_words(out, cap, p->desktop);
        cat_words(out, cap, p->virt);
    }
    return out;
}

task *task_add(task_list *l, const char *id, const char *title, int root)
{
    task *n = realloc(l->t, sizeof(task) * (size_t)(l->n + 1));
    if (!n) return NULL;
    l->t = n;
    task *t = &l->t[l->n++];
    memset(t, 0, sizeof(*t));
    snprintf(t->id, sizeof(t->id), "%s", id);
    snprintf(t->title, sizeof(t->title), "%s", title);
    t->root = root;
    return t;
}

void tasks_free(task_list *l)
{
    for (int i = 0; i < l->n; i++) sb_free(&l->t[i].script), sb_free(&l->t[i].does);
    free(l->t);
    l->t = NULL, l->n = 0;
}

void shq(sbuf *b, const char *s)
{
    char tmp[VAL_CAP * 4 + 8];
    sb_add(b, sh_quote(s, tmp, sizeof(tmp)) ? tmp : "''");
}

static const char HELPERS[] =
    "fail() { echo \"ERROR: $*\" >&2; exit 1; }\n"
    "say() { echo \"==> $*\"; }\n"
    "gh_auth() {\n"
    "  printf 'header = \"Authorization: Bearer %s\"\\n' \"$GH_TOKEN\" | curl -fsSL --retry 3 -K - -H \"Accept: $3\" -o \"$2\" \"$1\"\n"
    "}\n"
    "gh_tarball() {\n"
    "  b=${3:-main}\n"
    "  if curl -fsSL --retry 3 -o \"$2\" \"https://github.com/$1/archive/refs/heads/$b.tar.gz\" 2>/dev/null; then return 0; fi\n"
    "  [ -n \"${GH_TOKEN:-}\" ] || fail \"cant download $1 $b (if it is a private repo, add a GitHub token)\"\n"
    "  gh_auth \"https://api.github.com/repos/$1/tarball/$b\" \"$2\" application/vnd.github+json || fail \"cant download $1 $b with the token either\"\n"
    "}\n"
    "channel_tag() {\n"
    "  rm -f \"$S/rels.json\"\n"
    "  u=\"https://api.github.com/repos/$1/releases?per_page=50\"\n"
    "  if [ -n \"${GH_TOKEN:-}\" ]; then gh_auth \"$u\" \"$S/rels.json\" application/vnd.github+json || return 0\n"
    "  else curl -fsSL --retry 3 -o \"$S/rels.json\" \"$u\" 2>/dev/null || return 0; fi\n"
    "  python3 -c 'import json,re,sys; p=re.compile(\"^\"+sys.argv[2]+\"-[0-9a-f]{7,40}$\"); r=sorted((x for x in json.load(open(sys.argv[1])) if x.get(\"prerelease\") and not x.get(\"draft\") and p.match(x.get(\"tag_name\",\"\"))), key=lambda x: x.get(\"created_at\",\"\")); print(r[-1][\"tag_name\"] if r else \"\")' \"$S/rels.json\" \"$2\" 2>/dev/null || true\n"
    "}\n"
    "asset_url() {\n"
    "  python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(next((a[\"url\"] for a in d.get(\"assets\",[]) if a[\"name\"]==sys.argv[2]), \"\"))' \"$1\" \"$2\"\n"
    "}\n"
    "gh_release() {\n"
    "  rm -f \"$3.sha256\"\n"
    "  if [ -n \"${4:-}\" ]; then base=\"https://github.com/$1/releases/download/$4\"; api=\"https://api.github.com/repos/$1/releases/tags/$4\"\n"
    "  else base=\"https://github.com/$1/releases/latest/download\"; api=\"https://api.github.com/repos/$1/releases/latest\"; fi\n"
    "  if curl -fsSL --retry 3 -o \"$3\" \"$base/$2\" 2>/dev/null; then\n"
    "    curl -fsSL -o \"$3.sha256\" \"$base/$2.sha256\" 2>/dev/null || rm -f \"$3.sha256\"\n"
    "  elif [ -n \"${GH_TOKEN:-}\" ]; then\n"
    "    gh_auth \"$api\" \"$S/rel.json\" application/vnd.github+json || fail \"cant read the ${4:-latest} release of $1\"\n"
    "    u=$(asset_url \"$S/rel.json\" \"$2\"); [ -n \"$u\" ] || fail \"release of $1 has no $2\"\n"
    "    gh_auth \"$u\" \"$3\" application/octet-stream || fail \"download of $2 failed\"\n"
    "    u=$(asset_url \"$S/rel.json\" \"$2.sha256\"); if [ -n \"$u\" ]; then gh_auth \"$u\" \"$3.sha256\" application/octet-stream || rm -f \"$3.sha256\"; fi\n"
    "  else fail \"cant download $2 from $1 (if it is a private repo, add a GitHub token)\"; fi\n"
    "  if [ -s \"$3.sha256\" ]; then want=$(cut -d' ' -f1 \"$3.sha256\"); got=$(sha256sum \"$3\" | cut -d' ' -f1); [ \"$want\" = \"$got\" ] || fail \"checksum of $2 does not match\"; say \"checksum ok\"; fi\n"
    "}\n"
    "unpack() {\n"
    "  rm -rf \"$2\"; mkdir -p \"$2\"\n"
    "  if [ -d \"$1\" ]; then cp -a \"$1/.\" \"$2/\"; else tar -xzf \"$1\" -C \"$2\" || fail \"cant unpack $1\"; fi\n"
    "  n=$(ls -A \"$2\" | wc -l)\n"
    "  if [ \"$n\" = 1 ] && [ -d \"$2/$(ls -A \"$2\")\" ]; then d=\"$2/$(ls -A \"$2\")\"; mv \"$d\" \"$2.inner\"; rm -rf \"$2\"; mv \"$2.inner\" \"$2\"; fi\n"
    "}\n"
    "fetch() {\n"
    "  if [ -s \"$2\" ] && [ ! -e \"$2.part\" ]; then say \"already have $(basename \"$2\")\"; return 0; fi\n"
    "  say \"downloading $(basename \"$2\")\"\n"
    "  touch \"$2.part\"; curl -fL --retry 3 -C - --progress-bar -o \"$2\" \"$1\" 2>&1 | tr '\\r' '\\n' | awk 'NR%40==0' || true\n"
    "  [ -s \"$2\" ] || fail \"download of $1 failed\"; rm -f \"$2.part\"\n"
    "}\n";

void task_header(sbuf *b, const cfg *c, const char *prefix, const char *run_user)
{
    sb_add(b, "set -e\numask 022\n");
    sb_add(b, "P=");
    shq(b, prefix);
    sb_add(b, "\nS=\"$P/staging\"\nU=");
    shq(b, run_user);
    sb_add(b, "\n");
    sb_add(b, HELPERS);
}

static void own(sbuf *b, const cfg *c, const char *what)
{
    if (!cfg_user_units(c)) sb_addf(b, "chown -R \"$U\" %s\n", what);
}

static void does(task *t, const char *fmt, const char *arg)
{
    sb_addf(&t->does, fmt, arg ? arg : "");
    sb_add(&t->does, "\n");
}

static void doesf(task *t, const char *fmt, ...)
{
    char line[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    does(t, "%s", line);
}

static void gh_token(sbuf *b, const cfg *c)
{
    if (!cfg_get(c, F_GH_TOKEN)[0]) return;
    sb_add(b, "GH_TOKEN=");
    shq(b, cfg_get(c, F_GH_TOKEN));
    sb_add(b, "\nexport GH_TOKEN\n");
}

static void staged(const cfg *c, const hw *h, task *t, int f, const char *name, char *out, size_t cap)
{
    const char *src = cfg_get(c, f);
    if (cfg_remote(c)) {
        snprintf(t->upload_src, sizeof(t->upload_src), "%s", src);
        snprintf(out, cap, "%s/.cinder-installer/%s", h->home[0] ? h->home : "/tmp", name);
        snprintf(t->upload_dst, sizeof(t->upload_dst), "%s", out);
    } else
        snprintf(out, cap, "%s", src);
}

static void shim_file(sbuf *b, const char *name)
{
    char path[700];
    snprintf(path, sizeof(path), "%s/%s", shim_dir, name);
    sbuf f = {0};
    if (read_file(path, &f)) {
        sb_addf(b, "fail \"the installer is missing %s\"\n", path);
        return;
    }
    sb_addf(b, "cat > \"$P/shims/%s\" <<'CINDER_SHIM_END'\n%s%sCINDER_SHIM_END\nchmod 644 \"$P/shims/%s\"\n", name, f.s, f.len && f.s[f.len - 1] == '\n' ? "" : "\n", name);
    sb_free(&f);
}

static void updater_task(const cfg *c, const char *prefix, const char *ru, task_list *out)
{
    task *t = task_add(out, "auto-update", "Auto-update", 1);
    if (!t) return;
    int on = cfg_on(c, F_AUTO_UPDATE), user = cfg_user_units(c);
    t->root = !user;
    task_header(&t->script, c, prefix, ru);
    char path[700];
    snprintf(path, sizeof(path), "%s/../updater/cinder-update.sh", shim_dir);
    sbuf f = {0};
    if (read_file(path, &f)) sb_addf(&t->script, "fail \"the installer is missing %s\"\n", path);
    else
        sb_addf(&t->script, "mkdir -p \"$P/updater\" \"$P/update-state\"\ncat > \"$P/updater/cinder-update.sh\" <<'CINDER_UPDATER_END'\n%s%sCINDER_UPDATER_END\nchmod 755 \"$P/updater/cinder-update.sh\"\n", f.s, f.len && f.s[f.len - 1] == '\n' ? "" : "\n");
    sb_free(&f);
    if (!user) sb_add(&t->script, "chown root:root \"$P/updater/cinder-update.sh\"\n");
    else sb_add(&t->script, "chown \"$U\" \"$P/update-state\" 2>/dev/null || true\n");
    units_prelude(&t->script, c);
    sbuf svc = {0}, tim = {0};
    render_update_units(c, "@P@", &svc, &tim);
    sb_addf(&t->script, "cat > \"$UD/cinder-update.service\" <<'CINDER_UNIT_END'\n%sCINDER_UNIT_END\ncat > \"$UD/cinder-update.timer\" <<'CINDER_UNIT_END'\n%sCINDER_UNIT_END\nsed -i \"s|@P@|$P|g\" \"$UD/cinder-update.service\"\n$SC daemon-reload\n", svc.s, tim.s);
    sb_free(&svc);
    sb_free(&tim);
    if (on)
        sb_addf(&t->script, "$SC enable --now cinder-update.timer >/dev/null 2>&1 || fail \"cant start cinder-update.timer\"\nsay \"auto-update is on, every %d minutes, %s channel\"\n", au_minutes(c), channel_name(channel_of(c, CP_BOT)));
    else
        sb_add(&t->script, "$SC disable --now cinder-update.timer >/dev/null 2>&1 || true\nsay \"auto-update is installed but off (turn it on by running the installer again)\"\n");
    sb_addf(&t->script, "CINDER_UPDATE_ENV=\"$P/auto-update.env\" sh \"$P/updater/cinder-update.sh\" --status || echo \"note: the updater could not read the %s releases yet\"\n", channel_name(channel_of(c, CP_BOT)));
    if (on) doesf(t, "turn on the auto-update timer: every %d minutes it looks for new versions of every installed part (the bot on %s), waits until she is idle, restarts her and rolls back if she does not come up", au_minutes(c), channel_name(channel_of(c, CP_BOT)));
    else doesf(t, "install the updater with its timer switched off%s", "");
}

static void services_list(const cfg *c, char *out, size_t cap)
{
    out[0] = 0;
    if (cfg_on(c, F_DESKTOP)) cat_words(out, cap, "cinder-desktop cinder-desktop-session");
    if (stt_cpp(c)) cat_words(out, cap, "cinder-whispercpp");
    if (local_on(c, MK_STT)) cat_words(out, cap, "cinder-whisper");
    if (local_on(c, MK_TTS)) cat_words(out, cap, "cinder-tts");
    if (local_on(c, MK_IMAGE)) cat_words(out, cap, "cinder-image");
    if (cfg_on(c, F_BOT)) cat_words(out, cap, "cinder-bot");
}

const char *env_path(const cfg *c, char *out, size_t cap)
{
    char p[VAL_CAP];
    resolve_prefix(c, NULL, p, sizeof(p));
    snprintf(out, cap, "%s/cinder.env", p);
    return out;
}

const char *dash_url(const cfg *c, char *out, size_t cap) { return public_url(c, out, cap); }

void task_unit(sbuf *b, const cfg *c, const char *name, const char *desc, const char *after, const char *body, int harden)
{
    sb_addf(b, "cat > \"$UD/%s.service\" <<'CINDER_UNIT_END'\n[Unit]\nDescription=%s\nAfter=network-online.target %s\nWants=network-online.target\n%s%s%s\n[Service]\n", name, desc, after,
            strstr(after, "cinder-desktop") ? "Requires=" : "", strstr(after, "cinder-desktop") ? after : "", strstr(after, "cinder-desktop") ? "\n" : "");
    if (!cfg_user_units(c)) sb_add(b, harden ? "User=@USER@\nNoNewPrivileges=yes\nPrivateTmp=yes\n" : "User=@USER@\n");
    sb_addf(b, "%sRestart=on-failure\nRestartSec=10\n\n[Install]\nWantedBy=%s\nCINDER_UNIT_END\n", body, cfg_user_units(c) ? "default.target" : "multi-user.target");
    sb_addf(b, "sed -i \"s|@P@|$P|g; s|@USER@|$U|g; s|@PY@|$PYV|g\" \"$UD/%s.service\"\n", name);
}

void units_prelude(sbuf *b, const cfg *c)
{
    if (!cfg_user_units(c)) {
        sb_add(b, "UD=/etc/systemd/system\nSC=systemctl\n");
        return;
    }
    sb_add(b, "UD=\"$HOME/.config/systemd/user\"\nmkdir -p \"$UD\"\nexport XDG_RUNTIME_DIR=\"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}\"\nSC=\"systemctl --user\"\n"
              "if command -v loginctl >/dev/null 2>&1; then loginctl enable-linger \"$(id -un)\" 2>/dev/null || sudo -n loginctl enable-linger \"$(id -un)\" 2>/dev/null || echo \"warning: could not turn on lingering, services stop when you log out (run: sudo loginctl enable-linger $(id -un))\"; fi\n"
              "i=0; while ! systemctl --user show-environment >/dev/null 2>&1; do i=$((i+1)); [ $i -lt 20 ] || { echo \"ERROR: this login has no systemd user session, pick System services instead\" >&2; exit 1; }; sleep 0.5; done\n");
}

void rocm_task(const cfg *c, const hw *h, const char *prefix, const char *ru, task_list *out)
{
    if (cfg_int(c, F_PROFILE) != P_AMD || !cfg_on(c, F_ROCM_INSTALL)) return;
    task *t = task_add(out, "rocm", "AMD ROCm", 1);
    if (!t) return;
    task_header(&t->script, c, prefix, ru);
    char repo[64];
    const char *kind = rocm_distro(h, repo, sizeof(repo));
    sb_add(&t->script, "set +e\nrocm_ok() { for r in rocminfo /opt/rocm/bin/rocminfo; do if command -v \"$r\" >/dev/null 2>&1 && \"$r\" 2>/dev/null | grep -q gfx; then return 0; fi; done; return 1; }\n"
                       "fallback() { echo \"note: $1, so chat, vision and pictures stay on Vulkan\"; touch \"$P/rocm-failed\"; exit 0; }\n"
                       "if rocm_ok; then say \"ROCm already works here\"; exit 0; fi\n");
    if (!h->rocm_card) sb_addf(&t->script, "echo \"note: %s (%s) is not on ROCm's supported list, trying anyway\"\n", h->amd_name[0] ? h->amd_name : "this card", h->gfx[0] ? h->gfx : "unknown chip");
    if (!kind) {
        sb_addf(&t->script, "fallback \"ROCm has no install route for %s\"\n", h->os[0] ? h->os : "this system");
        doesf(t, "skip ROCm: no supported install route for %s, stay on Vulkan", h->os[0] ? h->os : "this system");
        return;
    }
    if (!strcmp(kind, "deb") || !strcmp(kind, "rpm") || !strcmp(kind, "suse")) {
        const char *pat = !strcmp(kind, "deb") ? "amdgpu-install_[^\\\"]*_all\\.deb" : "amdgpu-install-[^\\\"]*\\.noarch\\.rpm";
        sb_addf(&t->script, "U=https://repo.radeon.com/amdgpu-install/latest/%s/\n"
                            "F=$(curl -fsSL \"$U\" | grep -o '%s' | head -n 1)\n"
                            "[ -n \"$F\" ] || fallback \"AMD's package list for %s could not be read\"\n"
                            "say \"downloading $F from repo.radeon.com\"\n"
                            "curl -fsSL --retry 3 -o \"$S/$F\" \"$U$F\" || fallback \"the amdgpu-install download failed\"\n", repo, pat, repo);
        if (!strcmp(kind, "deb")) sb_add(&t->script, "DEBIAN_FRONTEND=noninteractive apt-get install -y -q \"$S/$F\" || fallback \"amdgpu-install did not install\"\nDEBIAN_FRONTEND=noninteractive apt-get update -q\n");
        else if (!strcmp(kind, "rpm")) sb_add(&t->script, "dnf install -y \"$S/$F\" || fallback \"amdgpu-install did not install\"\n");
        else sb_add(&t->script, "zypper --non-interactive install --allow-unsigned-rpm \"$S/$F\" || fallback \"amdgpu-install did not install\"\n");
        sb_add(&t->script, "say \"installing ROCm (several GB, this takes a while)\"\n"
                           "DEBIAN_FRONTEND=noninteractive amdgpu-install -y --usecase=rocm --no-dkms 2>&1 | tail -n 5\n"
                           "rm -f \"$S/$F\"\n");
        doesf(t, "install AMD's ROCm with amdgpu-install from repo.radeon.com (%s, --usecase=rocm --no-dkms)", repo);
    } else if (!strcmp(kind, "fedora")) {
        sb_add(&t->script, "say \"installing ROCm from Fedora's packages\"\ndnf install -y rocminfo rocm-hip rocm-runtime rocm-smi || fallback \"the ROCm packages did not install\"\n");
        doesf(t, "install ROCm from Fedora's own packages (rocminfo, rocm-hip, rocm-runtime, rocm-smi)%s", "");
    } else {
        sb_add(&t->script, "say \"installing ROCm from Arch's packages\"\npacman -Syu --needed --noconfirm rocm-hip-runtime rocminfo || fallback \"the ROCm packages did not install\"\n");
        doesf(t, "install ROCm from Arch's packages (rocm-hip-runtime, rocminfo)%s", "");
    }
    sb_add(&t->script, "for u in \"$U\" \"${SUDO_USER:-}\" ollama; do [ -n \"$u\" ] && id \"$u\" >/dev/null 2>&1 && usermod -aG render,video \"$u\"; done\n"
                       "if rocm_ok; then rm -f \"$P/rocm-failed\"; say \"ROCm works: $( (rocminfo 2>/dev/null || /opt/rocm/bin/rocminfo) | grep -m1 -o 'gfx[0-9a-f]*')\"; else fallback \"rocminfo shows no GPU after the install (a reboot may be needed)\"; fi\n");
    doesf(t, "add the service user and ollama to the render and video groups, check rocminfo, and fall back to Vulkan if ROCm does not work%s", "");
}

void xfce_task(const cfg *c, const hw *h, task *t)
{
    memset(t, 0, sizeof(*t));
    snprintf(t->id, sizeof(t->id), "xfce");
    snprintf(t->title, sizeof(t->title), "Install XFCE");
    t->root = 1;
    char pk[1024];
    int virt = desk_state(h) == DESK_HEADLESS;
    const char *cmd = pm_install_cmd(h->pm);
    xfce_pkgs(h->pm, 0, virt, pk, sizeof(pk));
    if (!cmd || !pk[0]) {
        sb_add(&t->script, "echo \"ERROR: no package map for this system, install xfce4 by hand\" >&2\nexit 1\n");
        does(t, "nothing: this package manager is not supported, install XFCE by hand", NULL);
        return;
    }
    sb_add(&t->script, "set -e\nsay() { echo \"==> $*\"; }\n");
    sb_addf(&t->script, "say \"installing XFCE (your current desktop stays installed)\"\n%s %s\n", cmd, pk);
    const pkgmap *pm = find_pm(h->pm);
    if (!virt && pm && pm->dm[0]) sb_addf(&t->script, "if [ ! -e /etc/systemd/system/display-manager.service ]; then say \"no login screen found, adding lightdm\"; %s %s; fi\n", cmd, pm->dm);
    sb_add(&t->script, "command -v xfce4-session >/dev/null 2>&1 || { echo \"ERROR: xfce4-session is still missing\" >&2; exit 1; }\nsay \"XFCE is installed\"\n");
    does(t, "install the XFCE packages: %s", pk);
    if (!virt) does(t, "add a login screen (lightdm) only if the machine has none%s", "");
    else does(t, "add a virtual X server and VNC so XFCE runs without a monitor%s", "");
    does(t, "keep the current desktop installed, nothing is removed%s", "");
}

static void update_tasks(const cfg *c, const char *prefix, const char *ru, task_list *out)
{
    int sys = !cfg_user_units(c);
    task *t = task_add(out, "update", "Update Cinder", sys);
    if (!t) return;
    task_header(&t->script, c, prefix, ru);
    sb_add(&t->script, "[ -f \"$P/cinder.env\" ] || fail \"there is no cinder.env in $P. Go back and pick Change its settings to finish that install\"\n"
                       "for x in curl python3 tar sha256sum; do command -v $x >/dev/null 2>&1 || fail \"$x is missing, install it and press retry\"; done\n"
                       "before=$(sha256sum \"$P/cinder.env\")\nmkdir -p \"$P/updater\" \"$P/update-state\"\n");
    char path[700];
    snprintf(path, sizeof(path), "%s/../updater/cinder-update.sh", shim_dir);
    sbuf f = {0}, au = {0};
    if (read_file(path, &f)) sb_addf(&t->script, "fail \"the installer is missing %s\"\n", path);
    else sb_addf(&t->script, "cat > \"$P/updater/cinder-update.sh\" <<'CINDER_UPDATER_END'\n%sCINDER_UPDATER_END\nchmod 755 \"$P/updater/cinder-update.sh\"\n", f.s);
    render_autoupdate(c, prefix, &au);
    sb_addf(&t->script, "if [ ! -f \"$P/auto-update.env\" ]; then\ncat > \"$P/auto-update.env\" <<'CINDER_AU_END'\n%sCINDER_AU_END\nchmod 600 \"$P/auto-update.env\"\nfi\n", au.s);
    sb_free(&f);
    sb_free(&au);
    if (!sys) sb_add(&t->script, "export XDG_RUNTIME_DIR=\"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}\"\n");
    gh_token(&t->script, c);
    sb_add(&t->script, "r=0; CINDER_UPDATE_ENV=\"$P/auto-update.env\" sh \"$P/updater/cinder-update.sh\" --now || r=$?\n"
                       "[ \"$before\" = \"$(sha256sum \"$P/cinder.env\")\" ] || fail \"cinder.env changed during the update, that should not happen: look at the backups in $P\"\n"
                       "[ $r = 0 ] || exit $r\nsay \"cinder.env is unchanged\"\n");
    doesf(t, "bring in the newest version of every part in %s, on the channel it already follows", prefix);
    does(t, "wait if she is in a call, playing or training, restart her once, and roll back if she does not come up%s", "");
    does(t, "leave cinder.env, the dashboard login, the keys, the models and her memories alone%s", "");
}

static void merge_env(sbuf *b, const char *file)
{
    sb_addf(b, "if [ -f \"%s\" ]; then\n  awk -v carry=\" %s \" -v managed=\" %s \" '\n"
               "    function key(l) { return substr(l, 1, index(l, \"=\") - 1) }\n"
               "    FNR == NR { if ($0 ~ /^[A-Z][A-Z0-9_]*=/) { k = key($0); if (!(k in old)) order[++n] = k; old[k] = substr($0, length(k) + 2) } next }\n"
               "    /^[A-Z][A-Z0-9_]*=/ { k = key($0); seen[k] = 1; if ($0 == k \"=\" && index(carry, \" \" k \" \") && old[k] != \"\") { print k \"=\" old[k]; next } }\n"
               "    { print }\n"
               "    END { for (i = 1; i <= n; i++) if (!(order[i] in seen) && !index(managed, \" \" order[i] \" \")) print order[i] \"=\" old[order[i]] }\n"
               "  ' \"%s\" \"%s.new\" > \"%s.merge\" && mv \"%s.merge\" \"%s.new\"\nfi\n", file, ENV_CARRY, ENV_MANAGED, file, file, file, file, file);
}

static int in_words(const char *words, const char *w, size_t n)
{
    for (const char *p = words; (p = strstr(p, w)); p++)
        if ((p == words || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return 1;
    return 0;
}

void render_container_env(const cfg *c, const model_list *ml, sbuf *out)
{
    static const char skip[] = "CINDER_ROOT CINDER_UI HF_HOME PIPER_DIR IMAGE_CHECKPOINT WHISPER_DEVICE WHISPER_COMPUTE WEB_BIND WEB_PORT CINDER_DESKTOP CINDER_SHELL CINDER_AVATAR CINDER_BRIDGE CINDER_BRIDGE_BIND CINDER_BRIDGE_PORT CINDER_BRIDGE_TOKEN";
    sbuf env = {0};
    render_env(c, "/cinder", ml, &env);
    for (const char *p = env.s; p && *p;) {
        const char *nl = strchr(p, '\n'), *eq = strchr(p, '=');
        char k[64] = "", line[1200];
        snprintf(line, sizeof(line), "%.*s", (int)(nl ? nl - p : (long)strlen(p)), p);
        if (eq && (!nl || eq < nl) && (size_t)(eq - p) < sizeof(k)) snprintf(k, sizeof(k), "%.*s", (int)(eq - p), p);
        p = nl ? nl + 1 : NULL;
        if (k[0] && in_words(skip, k, strlen(k))) continue;
        char *here = k[0] ? strstr(line, "//127.0.0.1") : NULL;
        if (!strcmp(k, "OLLAMA_URL") && (local_on(c, MK_CHAT) || local_on(c, MK_VISION))) sb_add(out, "OLLAMA_URL=http://ollama:11434\n");
        else if (!strcmp(k, "WHISPER_URL") && local_on(c, MK_STT)) sb_add(out, "WHISPER_URL=http://whisper:7871\n");
        else if (here) sb_addf(out, "%.*s//host.docker.internal%s\n", (int)(here - line), line, here + 11);
        else sb_addf(out, "%s\n", line);
    }
    sb_free(&env);
}

static const char *engine_for(const cfg *c, const hw *h)
{
    int e = cfg_int(c, F_ENGINE);
    return e == 1 || (e == 0 && (h ? h->docker : 1)) ? "docker" : "podman";
}

static void container_tasks(const cfg *c, const hw *h, const model_list *ml, const char *prefix, task_list *out)
{
    int ollama = local_on(c, MK_CHAT) || local_on(c, MK_VISION), whisper = local_on(c, MK_STT);
    const char *branch = channel_branch(channel_of(c, CP_BOT)), *ui = channel_branch(channel_of(c, CP_UI)), *e = engine_for(c, h);
    char opts[64];
    task *t = task_add(out, "container-files", "Get the container files", 0);
    if (!t) return;
    task_header(&t->script, c, prefix, h->user);
    gh_token(&t->script, c);
    sb_addf(&t->script, "command -v %s >/dev/null 2>&1 || fail \"%s is not installed\"\n%s info >/dev/null 2>&1 || fail \"%s is installed but does not answer. Start it, or add yourself to the docker group and log in again\"\n", e, e, e, e);
    sb_add(&t->script, "mkdir -p \"$S\" || fail \"cant write to $P, pick a folder you own\"\n"
                       "get_repo() {\n"
                       "  d=\"$P/$1\"\n"
                       "  if [ -d \"$d/.git\" ]; then say \"updating $1\"; git -C \"$d\" pull -q --ff-only || fail \"could not update $d, look at it with git status\"; return 0; fi\n"
                       "  say \"downloading $1 ($2)\"\n"
                       "  if [ ! -e \"$d\" ] && command -v git >/dev/null 2>&1 && GIT_TERMINAL_PROMPT=0 git clone -q --depth 1 -b \"$2\" \"https://github.com/cinderai/$1\" \"$d\" 2>/dev/null; then return 0; fi\n"
                       "  gh_tarball \"cinderai/$1\" \"$S/$1.tar.gz\" \"$2\"\n  unpack \"$S/$1.tar.gz\" \"$S/$1\"\n"
                       "  for k in container/cinder.env container/.env; do if [ -f \"$d/$k\" ]; then mkdir -p \"$S/$1/container\"; cp -p \"$d/$k\" \"$S/$1/$k\"; fi; done\n"
                       "  rm -rf \"$d\"; mv \"$S/$1\" \"$d\"\n}\n");
    sb_addf(&t->script, "get_repo cinder %s\nget_repo cinder-ui %s\nrm -rf \"$S\"\n[ -f \"$P/cinder/container/run.sh\" ] || fail \"the %s branch of cinder has no container files yet, pick another channel\"\nsay \"the files are in $P/cinder/container\"\n", branch, ui, branch);
    doesf(t, "download cinder (%s) and cinder-ui (%s) into %s, or update them when they are there", branch, ui, prefix);

    if (!(t = task_add(out, "container-config", "Write the config", 0))) return;
    task_header(&t->script, c, prefix, h->user);
    sbuf env = {0};
    render_container_env(c, ml, &env);
    sb_addf(&t->script, "F=\"$P/cinder/container/cinder.env\"\numask 077\ncat > \"$F.new\" <<'CINDER_ENV_END'\n%sCINDER_ENV_END\n", env.s);
    sb_free(&env);
    merge_env(&t->script, "$F");
    sb_addf(&t->script, "o=$(sed -n 's/^WEB_KEY=//p' \"$F\" 2>/dev/null | head -n1)\n[ -n \"$o\" ] && [ %d = 0 ] || o=$(od -An -N24 -tx1 /dev/urandom | tr -d ' \\n')\n"
                        "sed \"s|^WEB_KEY=@AUTO@\\$|WEB_KEY=$o|\" \"$F.new\" > \"$F.key\" && mv \"$F.key\" \"$F.new\"\n"
                        "if [ -f \"$F\" ] && ! cmp -s \"$F\" \"$F.new\"; then cp -p \"$F\" \"$F.bak-$(date +%%Y%%m%%d-%%H%%M%%S)\"; say \"old config saved next to it\"; fi\n"
                        "mv \"$F.new\" \"$F\"\nchmod 600 \"$F\"\nsay \"wrote $F (mode 600)\"\n", cfg_on(c, F_REGEN));
    doesf(t, "write %s/cinder/container/cinder.env (mode 600, an old one is backed up and what you added stays)", prefix);

    if (!(t = task_add(out, "container", "Build and start her", 0))) return;
    task_header(&t->script, c, prefix, h->user);
    snprintf(opts, sizeof(opts), "%s%s", ollama ? " --ollama" : "", whisper ? " --whisper" : "");
    sb_addf(&t->script, "export CINDER_ENGINE=%s CINDER_UI_DIR=\"$P/cinder-ui\"\nG=\n", e);
    if (opts[0] && !cfg_cpu(c)) sb_add(&t->script, "if command -v nvidia-ctk >/dev/null 2>&1; then G=--gpu; else echo \"note: the NVIDIA Container Toolkit is not installed, so the models run on the CPU. cinder/docs/CONTAINERS.md says how to add it\"; fi\n");
    sb_addf(&t->script, "sh \"$P/cinder/container/run.sh\" prepare --bot-only%s $G\nsh \"$P/cinder/container/run.sh\"\n", opts);
    doesf(t, "build her image with %s (a few minutes the first time), check the config and start her", e);
    if (ollama) does(t, "run Ollama in a container next to her and download the models%s", "");
    if (whisper) does(t, "run speech to text in a container next to her%s", "");
    if (strstr(cfg_get(c, F_AU_CHAT), "127.0.0.1") && api_on(c, MK_CHAT)) does(t, "reach the Ollama on this machine as host.docker.internal: it has to listen on more than 127.0.0.1 (OLLAMA_HOST=0.0.0.0)%s", "");
}

static void container_verify(const cfg *c, task *t)
{
    sb_addf(&t->script, "ok() { echo \"CHECK|$1|ok|$2\"; }\nbad() { echo \"CHECK|$1|fail|$2\"; }\nE=%s; command -v \"$E\" >/dev/null 2>&1 || E=podman\nfor n in cinder%s%s; do if [ \"$(\"$E\" inspect -f '{{.State.Running}}' \"$n\" 2>/dev/null)\" = true ]; then ok \"$n\" \"the container runs\"; else bad \"$n\" \"not running, look at: $E logs $n\"; fi; done\n", engine_for(c, NULL),
            local_on(c, MK_CHAT) || local_on(c, MK_VISION) ? " cinder-ollama" : "", local_on(c, MK_STT) ? " cinder-whisper" : "");
    sb_add(&t->script, "i=0; up=0\nwhile [ $i -lt 20 ]; do if \"$E\" logs cinder 2>&1 | grep -q 'cinder is up as'; then up=1; break; fi; i=$((i+1)); sleep 2; done\n"
                       "if [ $up = 1 ]; then ok login \"she logged in to Discord\"; else bad login \"no login seen yet. Check the token and guild id, then: $E logs cinder\"; fi\n");
    does(t, "check that the containers run and that she logged in to Discord%s", "");
}

#define CONFIG_VERDICT                                                                                                              \
    "r=0; v=$(check_config) || r=$?\n"                                                                                              \
    "case $r in 0) ok settings \"her own config check is happy\" ;; 9) ok settings \"$v\" ;; *) bad settings \"her config check says:\" ;; esac\n" \
    "if [ $r != 9 ]; then printf '%s\\n' \"$v\" | sed -n 's/^  \\(fix\\|note\\)  *\\(.*\\)/CHECK|\\1|note|\\2/p'; fi\n"

static const char CHECK_CONFIG[] =
    "check_config() {\n"
    "  if ! grep -q CINDER_DESKTOP \"$P/cs/cinder.env.example\" 2>/dev/null; then echo \"this build of her has no config check\"; return 9; fi\n"
    "  if [ ! -f \"$P/app/persona.md\" ]; then echo \"persona.md is missing in $P/app, install cinder-ui again\"; return 78; fi\n"
    "  (cd \"$P/cs\" && CINDER_ROOT=\"$P/app\" CINDER_UI=\"$P/cs/ui\" LD_LIBRARY_PATH=\"$P/cs\" ./cinder config check --env \"$P/cinder.env\" 2>&1)\n"
    "}\n";

static void seed_switches(const cfg *c, task *t)
{
    sb_addf(&t->script, "python3 - \"$P/app/data\" %d <<'CINDER_PY_END'\n"
                        "import os, sqlite3, sys\n"
                        "folder, desktop = sys.argv[1], sys.argv[2] == '1'\n"
                        "mark = os.path.join(folder, '.desktop-off')\n"
                        "keys = ['desktop_on', 'shell_on', 'steam_on']\n"
                        "os.makedirs(folder, exist_ok=True)\n"
                        "if not desktop or os.path.exists(mark):\n"
                        "    db = sqlite3.connect(os.path.join(folder, 'cinder.db'), timeout=20)\n"
                        "    db.execute('CREATE TABLE IF NOT EXISTS gate_state (\\n    key TEXT PRIMARY KEY,\\n    value TEXT NOT NULL\\n)')\n"
                        "    for k in keys:\n"
                        "        if desktop: db.execute('DELETE FROM gate_state WHERE key=? AND value=?', (k, '0'))\n"
                        "        else: db.execute('INSERT OR IGNORE INTO gate_state(key, value) VALUES (?, ?)', (k, '0'))\n"
                        "    db.commit()\n    db.close()\n"
                        "    if desktop: os.remove(mark)\n"
                        "    else: open(mark, 'w').close()\n"
                        "CINDER_PY_END\n", cfg_on(c, F_DESKTOP));
    own(&t->script, c, "\"$P/app/data\"");
    if (!cfg_on(c, F_DESKTOP)) {
        sb_add(&t->script, "say \"her desktop, terminal and game tools start switched off\"\n");
        does(t, "start her with the desktop, terminal and game tools switched off (this machine needs no display)%s", "");
    }
}

void tasks_build(const cfg *c, const hw *h, const model_list *ml, task_list *out)
{
    memset(out, 0, sizeof(*out));
    char prefix[VAL_CAP], pk[2048], tmp[VAL_CAP * 2];
    resolve_prefix(c, h->home, prefix, sizeof(prefix));
    const char *ru = cfg_user_units(c) ? (h->user[0] ? h->user : "root") : cfg_get(c, F_SVC_USER);
    int sys = !cfg_user_units(c), bot = cfg_on(c, F_BOT);
    task *t;
    if (cfg_container(c)) {
        container_tasks(c, h, ml, prefix, out);
        return;
    }
    if (cfg_updating(c)) {
        update_tasks(c, prefix, ru, out);
        return;
    }

    const char *cmd = pm_install_cmd(h->pm);
    pkg_list(c, h->pm, pk, sizeof(pk));
    if (bot && (t = task_add(out, "preflight", "Look for another Cinder", 1))) {
        t->readonly = 1;
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "set +e\nT=");
        shq(&t->script, cfg_get(c, F_DISCORD_TOKEN));
        sb_add(&t->script, "\nbad=0\n"
                           "if [ -n \"$T\" ]; then\n"
                           "  for f in $(find /etc /srv /opt /home /root -maxdepth 5 -type f -name '*.env' 2>/dev/null | grep -i cinder); do\n"
                           "    [ \"$f\" = \"$P/cinder.env\" ] && continue\n"
                           "    case \"$f\" in \"$P\"/cinder.env.bak-*) continue ;; esac\n"
                           "    if grep -qxF \"DISCORD_TOKEN=$T\" \"$f\" 2>/dev/null; then echo \"ERROR: $f already uses this bot token. Two bots on one token fight over every message: stop that install or use another bot.\"; bad=1; fi\n"
                           "  done\n"
                           "fi\n"
                           "for pid in $(pgrep -x cinder 2>/dev/null); do\n"
                           "  exe=$(readlink \"/proc/$pid/exe\" 2>/dev/null)\n"
                           "  [ \"$exe\" = \"$P/cs/cinder\" ] || echo \"warning: another Cinder is running from ${exe:-somewhere} (pid $pid), make sure it uses a different bot token\"\n"
                           "done\n"
                           "if [ ! -f \"$P/cinder.env\" ] && command -v ss >/dev/null 2>&1; then\n");
        sb_addf(&t->script, "  for port in %s %s %s; do\n", cfg_get(c, F_WEB_PORT), cfg_get(c, F_PROXY_PORT), cfg_on(c, F_BROWSER) ? cfg_get(c, F_BRIDGE_PORT) : "");
        sb_add(&t->script, "    if ss -Hltn \"sport = :$port\" 2>/dev/null | grep -q .; then echo \"ERROR: port $port is already in use, pick another one in the installer\"; bad=1; fi\n  done\nfi\n"
                           "[ $bad = 0 ] && say \"no other Cinder on this token, ports are free\"\nexit $bad\n");
        does(t, "check that no other Cinder install uses the same bot token and that the ports are free (read only)%s", "");
    }

    if ((t = task_add(out, "packages", "System packages", 1))) {
        task_header(&t->script, c, prefix, ru);
        if (cmd && pk[0]) {
            sb_addf(&t->script, "say \"installing packages with %s\"\n%s %s\n", h->pm, cmd, pk);
            does(t, "install packages: %s", pk);
        } else {
            sb_add(&t->script, "fail \"no supported package manager, install curl, python3, ffmpeg, opus and libsodium by hand\"\n");
            does(t, "stop: no supported package manager%s", "");
        }
    }

    size_t hl = strlen(h->home);
    int in_home = hl > 1 && !strncmp(prefix, h->home, hl) && prefix[hl] == '/';
    rocm_task(c, h, prefix, ru, out);

    if ((t = task_add(out, "folders", "Folders and service user", sys || !in_home))) {
        task_header(&t->script, c, prefix, ru);
        if (sys) {
            sb_add(&t->script, "if ! id -u \"$U\" >/dev/null 2>&1; then\n  say \"creating user $U\"\n  if command -v useradd >/dev/null 2>&1; then useradd --system --home-dir \"$P\" --shell /usr/sbin/nologin \"$U\"; else adduser -S -D -h \"$P\" \"$U\"; fi\nfi\n");
            does(t, "create the service user %s if it is missing", ru);
            if (cfg_on(c, F_DESKTOP)) {
                sb_add(&t->script, "if ! id -u cinder >/dev/null 2>&1; then\n  say \"creating her desktop account cinder\"\n  mkdir -p \"$P/home\"\n  if command -v useradd >/dev/null 2>&1; then useradd --create-home --home-dir \"$P/home/cinder\" --shell /bin/sh cinder; else adduser -D -h \"$P/home/cinder\" cinder; fi\nfi\n");
                does(t, "create her own desktop account cinder (no sudo) if it is missing%s", "");
            }
        }
        sb_add(&t->script, "mkdir -p \"$P\" \"$P/app\" \"$P/cs\" \"$P/hf\" \"$P/piper\" \"$P/checkpoints\" \"$S\"\nchown \"$U\" \"$P\" \"$P/app\" \"$P/cs\" \"$P/hf\" \"$P/piper\" \"$P/checkpoints\" \"$S\"\n");
        sb_add(&t->script, "chmod 750 \"$P\"\nsay \"folders ready in $P\"\n");
        does(t, "create %s and its subfolders", prefix);
    }

    if (bot && sys && cfg_on(c, F_DESKTOP) && cfg_on(c, F_SUDOERS) && (t = task_add(out, "sudoers", "Sudo rule for her desktop apps", 1))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "R=\"$U ALL=(root) NOPASSWD: $(command -v systemd-run), $(command -v systemctl), $(command -v install)\"\n"
                           "printf '%s\\n' \"$R\" > \"$S/sudoers\"\n"
                           "visudo -cf \"$S/sudoers\" >/dev/null || fail \"the sudo rule did not pass visudo\"\n"
                           "install -m 440 -o root -g root \"$S/sudoers\" /etc/sudoers.d/cinder-bot\nrm -f \"$S/sudoers\"\nsay \"added /etc/sudoers.d/cinder-bot\"\n");
        does(t, "add /etc/sudoers.d/cinder-bot so %s can run systemd-run, systemctl and install as root without a password (you confirmed this)", ru);
    }

    if (bot && (t = task_add(out, "cinder-ui", "Get cinder-ui (dashboard files, persona, services)", sys))) {
        task_header(&t->script, c, prefix, ru);
        if (cfg_int(c, F_UI_SRC) == 0) {
            gh_token(&t->script, c);
            const char *ub = channel_branch(channel_of(c, CP_UI));
            sb_addf(&t->script, "say \"downloading cinder-ui (%s)\"\ngh_tarball cinderai/cinder-ui \"$S/cinder-ui.tar.gz\" %s\nunpack \"$S/cinder-ui.tar.gz\" \"$S/ui-new\"\n", ub, ub);
            doesf(t, "download cinder-ui %s from GitHub (%s) into %s/app", ub, channel_tarball_url("cinderai/cinder-ui", channel_of(c, CP_UI), tmp, sizeof(tmp)), prefix);
        } else {
            staged(c, h, t, F_UI_PATH, "cinder-ui.tar.gz", tmp, sizeof(tmp));
            sb_add(&t->script, "unpack ");
            shq(&t->script, tmp);
            sb_add(&t->script, " \"$S/ui-new\"\n");
            does(t, "copy cinder-ui from %s", cfg_get(c, F_UI_PATH));
        }
        sb_add(&t->script, "[ -f \"$S/ui-new/persona.md\" ] && [ -d \"$S/ui-new/ui\" ] || fail \"that does not look like cinder-ui (no persona.md or ui/)\"\nrm -rf \"$S/ui-new/.git\" \"$S/ui-new/data\" \"$S/ui-new/cinder.env\"\ncp -a \"$S/ui-new/.\" \"$P/app/\"\nrm -rf \"$S/ui-new\"\nmkdir -p \"$P/app/data\"\n");
        own(&t->script, c, "\"$P/app\"");
        sb_add(&t->script, "say \"cinder-ui is in $P/app\"\n");
    }

    if (bot && (t = task_add(out, "bot", "Get the Cinder bot", sys))) {
        task_header(&t->script, c, prefix, ru);
        int src = cfg_int(c, F_BOT_SRC);
        const char *build =
            "if [ ! -x \"$P/dotnet/dotnet\" ]; then\n  say \"installing the .NET 10 SDK into $P/dotnet\"\n  curl -fsSL https://dot.net/v1/dotnet-install.sh -o \"$S/dotnet-install.sh\"\n  bash \"$S/dotnet-install.sh\" --channel 10.0 --install-dir \"$P/dotnet\" --no-path\nfi\n"
            "export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 DOTNET_CLI_HOME=\"$S/dotnet-home\"\n"
            "say \"building (takes a few minutes)\"\n\"$P/dotnet/dotnet\" publish \"$S/bot-src/src/Cinder.Host/Cinder.Host.csproj\" -c Release -r linux-x64 --self-contained true -o \"$S/bot-new\" -p:DebugType=none\n"
            "if [ -d \"$S/bot-src/ui/site\" ]; then mkdir -p \"$S/bot-new/ui-site\"; cp -a \"$S/bot-src/ui/site/.\" \"$S/bot-new/ui-site/\"; fi\n";
        int bch = channel_of(c, CP_BOT);
        const char *bb = channel_branch(bch);
        if (src == 0 && bch == CH_STABLE) {
            gh_token(&t->script, c);
            sb_add(&t->script, "say \"downloading the latest cinder release\"\ngh_release cinderai/cinder cinder-linux-x64.tar.gz \"$S/cinder-linux-x64.tar.gz\"\nunpack \"$S/cinder-linux-x64.tar.gz\" \"$S/bot-new\"\n");
            does(t, "download the latest cinder release (cinder-linux-x64.tar.gz), check its sha256%s", "");
        } else if (src == 0) {
            gh_token(&t->script, c);
            sb_addf(&t->script, "say \"looking for the newest %s release of cinder\"\nT=$(channel_tag cinderai/cinder %s)\nif [ -n \"$T\" ]; then\n"
                                "say \"downloading cinder $T\"\ngh_release cinderai/cinder cinder-linux-x64.tar.gz \"$S/cinder-linux-x64.tar.gz\" \"$T\"\nunpack \"$S/cinder-linux-x64.tar.gz\" \"$S/bot-new\"\nelse\n"
                                "say \"no %s release of cinder yet, building the %s branch from source\"\ngh_tarball cinderai/cinder \"$S/cinder-src.tar.gz\" %s\nunpack \"$S/cinder-src.tar.gz\" \"$S/bot-src\"\n",
                    bb, bb, bb, bb, bb);
            sb_add(&t->script, build);
            sb_add(&t->script, "fi\n");
            doesf(t, "download the newest %s prerelease of cinder (cinder-linux-x64.tar.gz) and check its sha256; if there is none yet, build the %s branch with the .NET 10 SDK", bb, bb);
        } else if (src == 1) {
            gh_token(&t->script, c);
            sb_addf(&t->script, "say \"downloading the cinder source (%s)\"\ngh_tarball cinderai/cinder \"$S/cinder-src.tar.gz\" %s\nunpack \"$S/cinder-src.tar.gz\" \"$S/bot-src\"\n", bb, bb);
            sb_add(&t->script, build);
            doesf(t, "download the cinder source (%s branch) and build it with the .NET 10 SDK (installed into %s/dotnet)", bb, prefix);
        } else {
            staged(c, h, t, F_BOT_PATH, "cinder-bot.tar.gz", tmp, sizeof(tmp));
            sb_add(&t->script, "unpack ");
            shq(&t->script, tmp);
            sb_add(&t->script, " \"$S/bot-src\"\nif [ -x \"$S/bot-src/cinder\" ]; then mv \"$S/bot-src\" \"$S/bot-new\"\nelif [ -f \"$S/bot-src/Cinder.sln\" ]; then\n");
            sb_add(&t->script, build);
            sb_add(&t->script, "else fail \"that folder has neither a cinder binary nor Cinder.sln\"; fi\n");
            does(t, "use the bot from %s (built if it is source)", cfg_get(c, F_BOT_PATH));
        }
        sb_add(&t->script,
               "[ -x \"$S/bot-new/cinder\" ] || fail \"no cinder binary after the fetch\"\n"
               "find \"$P/cs\" -maxdepth 1 -type l -exec rm -f {} +\n"
               "cp -a \"$S/bot-new/.\" \"$P/cs/\"\nrm -rf \"$S/bot-new\" \"$S/bot-src\"\n"
               "rm -rf \"$P/cs/ui\"; cp -a \"$P/app/ui\" \"$P/cs/ui\"\n"
               "if [ -d \"$P/cs/ui-site\" ]; then rm -rf \"$P/cs/ui/site\"; mv \"$P/cs/ui-site\" \"$P/cs/ui/site\"; fi\n"
               "for f in persona.md appearance.md look.txt desktop_apps.json; do if [ -f \"$P/app/$f\" ]; then cp \"$P/app/$f\" \"$P/cs/$f\"; fi; done\n");
        own(&t->script, c, "\"$P/cs\"");
        sb_add(&t->script, "say \"bot is in $P/cs\"\n");
        does(t, "copy the dashboard files and persona from cinder-ui next to the bot%s", "");
    }

    if (bot && (t = task_add(out, "voice-libs", "Voice libraries (libdave, opus, sodium)", sys))) {
        task_header(&t->script, c, prefix, ru);
        int d = cfg_int(c, F_DAVE);
        if (d == 0) {
            sb_add(&t->script,
                   "if [ ! -s \"$P/cs/libdave.so\" ]; then\n  say \"downloading libdave 1.2.1\"\n"
                   "  curl -fsSL --retry 3 -o \"$S/libdave.zip\" 'https://github.com/discord/libdave/releases/download/v1.2.1%2Fcpp/libdave-Linux-X64-boringssl.zip'\n"
                   "  python3 -c 'import sys,zipfile; open(sys.argv[2],\"wb\").write(zipfile.ZipFile(sys.argv[1]).read(\"lib/libdave.so\"))' \"$S/libdave.zip\" \"$P/cs/libdave.so\"\n"
                   "  rm -f \"$S/libdave.zip\"\nfi\n");
            does(t, "download Discord's libdave 1.2.1 into %s/cs", prefix);
        } else if (d == 1) {
            sb_add(&t->script, "D=");
            shq(&t->script, cfg_get(c, F_DAVE_PATH));
            sb_add(&t->script, "\n[ -s \"$D\" ] || fail \"no libdave.so at $D\"\ncp \"$D\" \"$P/cs/libdave.so\"\n");
            does(t, "copy libdave.so from %s", cfg_get(c, F_DAVE_PATH));
        } else {
            sb_add(&t->script, "say \"skipping libdave, voice calls will not work\"\n");
            does(t, "skip libdave (no voice calls)%s", "");
        }
        sb_add(&t->script,
               "for l in opus sodium; do\n"
               "  if [ -f \"$P/cs/lib$l.so\" ] && [ ! -L \"$P/cs/lib$l.so\" ]; then say \"keeping the lib$l.so that came with the bot\"; continue; fi\n"
               "  f=$( (ldconfig -p 2>/dev/null || /sbin/ldconfig -p 2>/dev/null) | awk -v n=\"lib$l.so\" 'index($1, n)==1 {print $NF; exit}')\n"
               "  if [ -z \"$f\" ]; then for g in /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib; do for h in \"$g\"/lib$l.so*; do if [ -e \"$h\" ]; then f=$h; break 2; fi; done; done; fi\n"
               "  if [ -n \"$f\" ]; then ln -sf \"$f\" \"$P/cs/lib$l.so\"; say \"lib$l.so -> $f\"; else echo \"warning: lib$l not found, voice may fail\"; fi\n"
               "done\n");
        own(&t->script, c, "\"$P/cs\"");
        does(t, "link the system libopus and libsodium next to the bot%s", "");
    }

    if (local_on(c, MK_CHAT) || local_on(c, MK_VISION)) {
        if ((t = task_add(out, "ollama", "Ollama", 1))) {
            task_header(&t->script, c, prefix, ru);
            sb_add(&t->script,
                   "if ! command -v ollama >/dev/null 2>&1; then\n  say \"installing Ollama with its official script\"\n  curl -fsSL https://ollama.com/install.sh -o \"$S/ollama-install.sh\"\n  sh \"$S/ollama-install.sh\"\nelse say \"Ollama is already installed\"; fi\n"
                   "if [ -d /run/systemd/system ] && systemctl list-unit-files ollama.service >/dev/null 2>&1; then systemctl enable --now ollama >/dev/null 2>&1 || true; fi\n"
                   "i=0; until curl -fsS http://127.0.0.1:11434/api/version >/dev/null 2>&1; do i=$((i+1)); [ $i -lt 60 ] || fail \"Ollama did not come up on 127.0.0.1:11434\"; sleep 1; done\nsay \"Ollama is up\"\n");
            does(t, "install Ollama if it is missing (ollama.com/install.sh) and start it%s", "");
            int lb = be_llm(c);
            if (lb == B_ROCM) sb_add(&t->script, "ROCM_OK=0; for r in rocminfo /opt/rocm/bin/rocminfo; do if command -v \"$r\" >/dev/null 2>&1 && \"$r\" 2>/dev/null | grep -q gfx; then ROCM_OK=1; break; fi; done\nif [ \"$ROCM_OK\" = 0 ]; then echo \"note: ROCm is not working here (rocminfo shows no GPU), Ollama uses Vulkan instead\"; fi\n");
            sb_add(&t->script, "if [ -d /run/systemd/system ]; then\n  mkdir -p /etc/systemd/system/ollama.service.d\n");
            if (lb == B_CPU) sb_add(&t->script, "  printf '[Service]\\nEnvironment=CUDA_VISIBLE_DEVICES=-1\\nEnvironment=HIP_VISIBLE_DEVICES=-1\\nEnvironment=ROCR_VISIBLE_DEVICES=-1\\nEnvironment=OLLAMA_VULKAN=0\\n' > /etc/systemd/system/ollama.service.d/cinder.conf\n");
            else if (lb == B_VULKAN) sb_add(&t->script, "  printf '[Service]\\nEnvironment=OLLAMA_VULKAN=1\\nEnvironment=HIP_VISIBLE_DEVICES=-1\\n' > /etc/systemd/system/ollama.service.d/cinder.conf\n");
            else if (lb == B_ROCM) sb_add(&t->script, "  if [ \"$ROCM_OK\" = 1 ]; then printf '[Service]\\nEnvironment=OLLAMA_VULKAN=0\\n' > /etc/systemd/system/ollama.service.d/cinder.conf; else printf '[Service]\\nEnvironment=OLLAMA_VULKAN=1\\nEnvironment=HIP_VISIBLE_DEVICES=-1\\n' > /etc/systemd/system/ollama.service.d/cinder.conf; fi\n");
            else sb_add(&t->script, "  printf '[Service]\\nEnvironment=OLLAMA_VULKAN=0\\n' > /etc/systemd/system/ollama.service.d/cinder.conf\n");
            if (lb == B_VULKAN || lb == B_ROCM) sb_add(&t->script, "  for g in render video; do if getent group \"$g\" >/dev/null 2>&1 && id ollama >/dev/null 2>&1; then usermod -aG \"$g\" ollama; fi; done\n");
            sb_add(&t->script, "  systemctl daemon-reload\n  systemctl restart ollama\n  i=0; until curl -fsS http://127.0.0.1:11434/api/version >/dev/null 2>&1; do i=$((i+1)); [ $i -lt 60 ] || fail \"Ollama did not come back\"; sleep 1; done\nfi\n");
            if (lb == B_VULKAN) sb_add(&t->script, "vulkaninfo --summary 2>/dev/null | grep -m1 deviceName || echo \"note: vulkaninfo found no GPU, Ollama will fall back to the CPU\"\n");
            does(t, lb == B_CPU ? "run Ollama on the CPU (GPU libraries switched off for it)%s" : lb == B_VULKAN ? "run Ollama on Vulkan (OLLAMA_VULKAN=1, ollama in the render and video groups)%s" : lb == B_ROCM ? "run Ollama on ROCm, or on Vulkan if rocminfo shows no GPU%s" : "run Ollama on CUDA%s", "");
        }
        if ((t = task_add(out, "llm-models", "Chat and vision models", 0))) {
            task_header(&t->script, c, prefix, ru);
            for (int k = MK_CHAT; k <= MK_VISION; k++) {
                if (!local_on(c, k)) continue;
                int mode = cfg_int(c, model_mode_field(k));
                if (mode == MM_PATH) {
                    const char *nm = k == MK_CHAT ? "cinder-chat" : "cinder-vision";
                    sb_add(&t->script, "G=");
                    shq(&t->script, cfg_get(c, model_value_field(k)));
                    sb_addf(&t->script, "\n[ -r \"$G\" ] || fail \"cant read $G\"\nmkdir -p \"$HOME/.cinder-installer\"\nprintf 'FROM %%s\\n' \"$G\" > \"$HOME/.cinder-installer/Modelfile-%s\"\nsay \"importing $G as %s\"\nollama create %s -f \"$HOME/.cinder-installer/Modelfile-%s\"\n", nm, nm, nm, nm);
                    snprintf(tmp, sizeof(tmp), "import %s into Ollama as %s", cfg_get(c, model_value_field(k)), nm);
                    does(t, "%s", tmp);
                } else {
                    const model *m = model_pick(ml, c, k);
                    if (!m) continue;
                    sb_addf(&t->script, "if ollama list 2>/dev/null | awk 'NR>1{print $1}' | grep -qx '%s'; then say \"%s is already there\"; else say \"pulling %s (%d MB)\"; ollama pull '%s' 2>&1 | tr '\\r' '\\n' | awk 'NR%%25==0 || /success|error/'; ollama list | awk 'NR>1{print $1}' | grep -qx '%s' || fail \"pull of %s failed\"; fi\n",
                                m->name, m->name, m->name, m->size_mb, m->name, m->name, m->name);
                    snprintf(tmp, sizeof(tmp), "pull %s (%d MB)", m->name, m->size_mb);
                    does(t, "%s", tmp);
                }
            }
        }
    }

    int need_venv = needs_venv(c);
    if (need_venv && (t = task_add(out, "venv", "Python services (speech, voice, pictures)", sys))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "[ -f \"$P/app/services/requirements-services.txt\" ] || fail \"cinder-ui is missing services/requirements-services.txt\"\n"
                           "[ -x \"$P/venv-services/bin/python\" ] || python3 -m venv \"$P/venv-services\"\n"
                           "\"$P/venv-services/bin/pip\" install -q --upgrade pip\n");
        int cuda_py = (local_on(c, MK_STT) && be_stt(c) == B_CUDA) || (local_on(c, MK_IMAGE) && be_img(c) == B_CUDA);
        sb_addf(&t->script, "say \"installing torch (%s)\"\n\"$P/venv-services/bin/pip\" install -q torch --index-url %s\n", cuda_py ? "CUDA build, big download" : "CPU build, no CUDA", cuda_py ? "https://download.pytorch.org/whl/cu126" : "https://download.pytorch.org/whl/cpu");
        sb_add(&t->script, "say \"installing the service requirements\"\n\"$P/venv-services/bin/pip\" install -q -r \"$P/app/services/requirements-services.txt\" 'av<17' numpy\n");
        own(&t->script, c, "\"$P/venv-services\"");
        does(t, !cuda_py ? "make a venv in %s/venv-services with CPU-only torch and the service requirements (about 1.5 GB)" : "make a venv in %s/venv-services with CUDA torch and the service requirements (about 5 GB)", prefix);
    }

    if (stt_cpp(c) && (t = task_add(out, "whisper-cpp", "whisper.cpp (speech to text on the GPU)", sys))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "V=" WHISPERCPP_VERSION "\n"
                           "if [ ! -x \"$P/whispercpp/bin/whisper-server\" ] || [ \"$(cat \"$P/whispercpp/VERSION\" 2>/dev/null)\" != \"$V\" ]; then\n"
                           "  say \"building whisper.cpp $V with Vulkan (a few minutes)\"\n"
                           "  curl -fsSL --retry 3 -o \"$S/whispercpp.tar.gz\" \"https://github.com/ggml-org/whisper.cpp/archive/refs/tags/$V.tar.gz\"\n"
                           "  unpack \"$S/whispercpp.tar.gz\" \"$S/whispercpp-src\"\n"
                           "  cmake -S \"$S/whispercpp-src\" -B \"$S/whispercpp-build\" -DCMAKE_BUILD_TYPE=Release -DGGML_VULKAN=ON -DBUILD_SHARED_LIBS=OFF -DWHISPER_BUILD_TESTS=OFF >/dev/null\n"
                           "  cmake --build \"$S/whispercpp-build\" -j \"$(nproc)\" --target whisper-server 2>&1 | tail -n 3\n"
                           "  mkdir -p \"$P/whispercpp/bin\"\n  install -m 755 \"$S/whispercpp-build/bin/whisper-server\" \"$P/whispercpp/bin/whisper-server\"\n"
                           "  echo \"$V\" > \"$P/whispercpp/VERSION\"\n  rm -rf \"$S/whispercpp-src\" \"$S/whispercpp-build\" \"$S/whispercpp.tar.gz\"\nelse say \"whisper.cpp $V is already built\"; fi\n");
        if (cfg_int(c, F_M_STT_MODE) == MM_PATH) {
            sb_add(&t->script, "W=");
            shq(&t->script, cfg_get(c, F_M_STT));
            sb_add(&t->script, "\n[ -f \"$W\" ] || fail \"no ggml model at $W (whisper.cpp needs a ggml-*.bin file)\"\n");
        } else {
            const model *m = model_pick(ml, c, MK_STT);
            sb_addf(&t->script, "mkdir -p \"$P/whispercpp/models\"\nfetch 'https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-%s.bin' \"$P/whispercpp/models/ggml-%s.bin\"\n", m ? m->name : "small", m ? m->name : "small");
        }
        own(&t->script, c, "\"$P/whispercpp\"");
        does(t, "build whisper.cpp " WHISPERCPP_VERSION " with Vulkan in %s/whispercpp and download its ggml model", prefix);
    }

    if (local_on(c, MK_STT) && !stt_cpp(c) && (t = task_add(out, "stt-model", "Speech to text model", sys))) {
        task_header(&t->script, c, prefix, ru);
        if (cfg_int(c, F_M_STT_MODE) == MM_PATH) {
            sb_add(&t->script, "W=");
            shq(&t->script, cfg_get(c, F_M_STT));
            sb_add(&t->script, "\n[ -f \"$W/model.bin\" ] || fail \"$W has no model.bin (needs a CTranslate2 faster-whisper model folder)\"\nsay \"using $W\"\n");
            does(t, "use the Whisper model folder %s", cfg_get(c, F_M_STT));
        } else {
            const model *m = model_pick(ml, c, MK_STT);
            const char *nm = m ? m->name : "small";
            sb_addf(&t->script, "say \"downloading Whisper %s\"\nHF_HOME=\"$P/hf\" \"$P/venv-services/bin/python\" -c 'import sys; from faster_whisper import download_model; print(download_model(sys.argv[1]))' '%s'\n", nm, nm);
            own(&t->script, c, "\"$P/hf\"");
            snprintf(tmp, sizeof(tmp), "download Whisper %s into %s/hf", nm, prefix);
            does(t, "%s", tmp);
        }
    }

    if (local_on(c, MK_TTS) && (t = task_add(out, "tts-model", "Voice for text to speech", sys))) {
        task_header(&t->script, c, prefix, ru);
        if (cfg_int(c, F_M_TTS_MODE) == MM_PATH) {
            sb_add(&t->script, "V=");
            shq(&t->script, cfg_get(c, F_M_TTS));
            sb_add(&t->script, "\n[ -f \"$V\" ] || fail \"no voice file at $V\"\n[ -f \"$V.json\" ] || fail \"$V.json is missing (Piper needs the .onnx.json next to the .onnx)\"\n");
            does(t, "use the Piper voice %s", cfg_get(c, F_M_TTS));
        } else {
            const model *m = model_pick(ml, c, MK_TTS);
            if (m) {
                sb_addf(&t->script, "fetch '%s' \"$P/piper/%s.onnx\"\nfetch '%s.json' \"$P/piper/%s.onnx.json\"\n", m->url, m->name, m->url, m->name);
                own(&t->script, c, "\"$P/piper\"");
                snprintf(tmp, sizeof(tmp), "download the Piper voice %s (%d MB)", m->name, m->size_mb);
                does(t, "%s", tmp);
            }
        }
    }

    if (img_cpp(c) && (t = task_add(out, "sd-cpp", "stable-diffusion.cpp (pictures)", sys))) {
        task_header(&t->script, c, prefix, ru);
        int ib = be_img(c);
        const char *variant = ib == B_ROCM ? "-rocm-10.1.0" : ib == B_VULKAN ? "-vulkan" : "";
        const char *sum = ib == B_ROCM ? SDCPP_SHA_ROCM : ib == B_VULKAN ? SDCPP_SHA_VULKAN : SDCPP_SHA_CPU;
        sb_addf(&t->script, "T=" SDCPP_TAG "\nZ=sd-%s-bin-Linux-Ubuntu-24.04-x86_64%s.zip\nSUM=%s\n", SDCPP_COMMIT, variant, sum);
        if (ib == B_ROCM) sb_add(&t->script, "ROCM_OK=0; for r in rocminfo /opt/rocm/bin/rocminfo; do if command -v \"$r\" >/dev/null 2>&1 && \"$r\" 2>/dev/null | grep -q gfx; then ROCM_OK=1; break; fi; done\nif [ \"$ROCM_OK\" = 0 ]; then Z=sd-" SDCPP_COMMIT "-bin-Linux-Ubuntu-24.04-x86_64-vulkan.zip; SUM=" SDCPP_SHA_VULKAN "; say \"ROCm is not working here, using the Vulkan build\"; fi\n");
        sb_addf(&t->script, "if [ \"$(cat \"$P/sdcpp/VERSION\" 2>/dev/null)\" != \"$T$Z\" ]; then\n"
                            "  say \"downloading stable-diffusion.cpp ($Z)\"\n"
                            "  curl -fsSL --retry 3 -o \"$S/$Z\" \"https://github.com/leejet/stable-diffusion.cpp/releases/download/$T/$Z\"\n"
                            "  [ \"$(sha256sum \"$S/$Z\" | cut -d' ' -f1)\" = \"$SUM\" ] || fail \"stable-diffusion.cpp checksum does not match\"\n"
                            "  say \"checksum ok\"\n  rm -rf \"$P/sdcpp\"; mkdir -p \"$P/sdcpp\"\n"
                            "  python3 -c 'import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \"$S/$Z\" \"$P/sdcpp\"\n"
                            "  chmod 755 \"$P/sdcpp/sd-cli\"\n  echo \"$T$Z\" > \"$P/sdcpp/VERSION\"\n  rm -f \"$S/$Z\"\nelse say \"stable-diffusion.cpp is already there\"; fi\n"
                            "LD_LIBRARY_PATH=\"$P/sdcpp\" \"$P/sdcpp/sd-cli\" --help >/dev/null 2>&1 || fail \"sd-cli does not run on this system\"\n");
        own(&t->script, c, "\"$P/sdcpp\"");
        does(t, ib == B_CPU ? "download stable-diffusion.cpp (CPU build, sha256 checked) into %s/sdcpp" : "download stable-diffusion.cpp (GPU build, sha256 checked) into %s/sdcpp", prefix);
    }

    if (local_on(c, MK_IMAGE) && (t = task_add(out, "image-model", "Picture model", sys))) {
        task_header(&t->script, c, prefix, ru);
        if (cfg_int(c, F_M_IMAGE_MODE) == MM_PATH) {
            sb_add(&t->script, "M=");
            shq(&t->script, cfg_get(c, F_M_IMAGE));
            sb_add(&t->script, "\n[ -s \"$M\" ] || fail \"no checkpoint at $M\"\n");
            does(t, "use the checkpoint %s", cfg_get(c, F_M_IMAGE));
        } else {
            const model *m = model_pick(ml, c, MK_IMAGE);
            if (m) {
                sb_addf(&t->script, "fetch '%s' \"$P/checkpoints/%s\"\n", m->url, m->name);
                own(&t->script, c, "\"$P/checkpoints\"");
                snprintf(tmp, sizeof(tmp), "download %s (%d MB)", m->name, m->size_mb);
                does(t, "%s", tmp);
            }
        }
    }

    if (bot && cfg_on(c, F_BROWSER) && (t = task_add(out, "browser", "Browser extension", sys))) {
        task_header(&t->script, c, prefix, ru);
        gh_token(&t->script, c);
        int wch = channel_of(c, CP_BROWSER);
        const char *wb = channel_branch(wch);
        const char *zip = "gh_release cinderai/cinder-browser cinder-browser.zip \"$S/cinder-browser.zip\" \"$T\"\nrm -rf \"$P/browser\"; mkdir -p \"$P/browser\"\n"
                          "python3 -c 'import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \"$S/cinder-browser.zip\" \"$P/browser\"\n";
        if (wch == CH_STABLE) {
            sb_add(&t->script, "say \"downloading cinder-browser\"\nT=\n");
            sb_add(&t->script, zip);
        } else {
            sb_addf(&t->script, "say \"looking for the newest %s release of cinder-browser\"\nT=$(channel_tag cinderai/cinder-browser %s)\nif [ -n \"$T\" ]; then\nsay \"downloading cinder-browser $T\"\n", wb, wb);
            sb_add(&t->script, zip);
            sb_addf(&t->script, "else\nsay \"no %s release of cinder-browser yet, taking the %s branch\"\ngh_tarball cinderai/cinder-browser \"$S/cinder-browser.tar.gz\" %s\nunpack \"$S/cinder-browser.tar.gz\" \"$P/browser\"\nfi\n", wb, wb, wb);
        }
        sb_add(&t->script, "if [ ! -f \"$P/browser/manifest.json\" ]; then d=$(dirname \"$(find \"$P/browser\" -name manifest.json | head -n1)\"); [ -n \"$d\" ] && [ \"$d\" != . ] || fail \"no manifest.json in the extension zip\"; P2=\"$P/browser\"; mv \"$d\" \"$P/browser.inner\"; rm -rf \"$P2\"; mv \"$P/browser.inner\" \"$P2\"; fi\n"
                           "chmod -R a+rX \"$P/browser\"\nsay \"extension is in $P/browser\"\n");
        if (wch == CH_STABLE) does(t, "download the cinder-browser release into %s/browser", prefix);
        else doesf(t, "download the newest %s prerelease of cinder-browser into %s/browser, or the %s branch if there is none yet", wb, prefix, wb);
    }

    if (bot && (t = task_add(out, "config", "Write the config", sys))) {
        task_header(&t->script, c, prefix, ru);
        sbuf env = {0};
        render_env(c, prefix, ml, &env);
        sb_add(&t->script, "umask 077\ncat > \"$P/cinder.env.new\" <<'CINDER_ENV_END'\n");
        sb_add(&t->script, env.s);
        sb_addf(&t->script, "CINDER_ENV_END\nREGEN=%d\n", cfg_on(c, F_REGEN));
        merge_env(&t->script, "$P/cinder.env");
        sb_add(&t->script, "gen() { python3 -c 'import secrets,sys; print(secrets.token_hex(int(sys.argv[1])))' \"$1\"; }\n"
                           "keep() {\n  v=$(sed -n \"s/^$1=//p\" \"$P/cinder.env.new\" | head -n1)\n  o=$(sed -n \"s/^$1=//p\" \"$P/cinder.env\" 2>/dev/null | head -n1)\n"
                           "  if [ \"$v\" = @AUTO@ ]; then if [ -n \"$o\" ] && [ \"$REGEN\" = 0 ]; then v=$o; else v=$(gen \"$2\"); fi; sed -i \"s|^$1=@AUTO@\\$|$1=$v|\" \"$P/cinder.env.new\"; fi\n"
                           "  if [ \"$1\" = CINDER_BRIDGE_TOKEN ] && [ \"$v\" != \"$o\" ]; then say \"the bridge token is new: put the CINDER_BRIDGE_TOKEN value from $P/cinder.env in the browser extension's options\"; fi\n}\n"
                           "keep WEB_KEY 24\n");
        if (cfg_on(c, F_BROWSER)) sb_add(&t->script, "keep CINDER_BRIDGE_TOKEN 16\n");
        sb_add(&t->script, "if [ -f \"$P/cinder.env\" ] && ! cmp -s \"$P/cinder.env\" \"$P/cinder.env.new\"; then b=\"$P/cinder.env.bak-$(date +%Y%m%d-%H%M%S)\"; cp -p \"$P/cinder.env\" \"$b\"; say \"old config saved as $b\"; fi\n"
                           "mv \"$P/cinder.env.new\" \"$P/cinder.env\"\nchmod 600 \"$P/cinder.env\"\n");
        own(&t->script, c, "\"$P/cinder.env\"");
        sb_add(&t->script, "ln -sf ../cinder.env \"$P/app/cinder.env\"\nsay \"wrote $P/cinder.env (mode 600)\"\n");
        seed_switches(c, t);
        sb_clear(&env);
        render_autoupdate(c, prefix, &env);
        sb_add(&t->script, "touch \"$P/update-ui-keep.txt\"\nif [ -f \"$P/app/persona.md.orig\" ] && ! grep -qx 'persona.md' \"$P/update-ui-keep.txt\"; then echo persona.md >> \"$P/update-ui-keep.txt\"; fi\n");
        own(&t->script, c, "\"$P/update-ui-keep.txt\"");
        sb_add(&t->script, "cat > \"$P/auto-update.env\" <<'CINDER_AU_END'\n");
        sb_add(&t->script, env.s);
        sb_add(&t->script, "CINDER_AU_END\nchmod 600 \"$P/auto-update.env\"\n");
        own(&t->script, c, "\"$P/auto-update.env\"");
        sb_addf(&t->script, "say \"wrote $P/auto-update.env (auto-update %s, channel %s)\"\n", cfg_on(c, F_AUTO_UPDATE) ? "on" : "off", channel_name(channel_of(c, CP_BOT)));
        sb_free(&env);
        snprintf(tmp, sizeof(tmp), "write %s/cinder.env (mode 600, the old one is backed up if it differs, tokens you left empty and settings of your own are kept, %s)", prefix, cfg_on(c, F_REGEN) ? "with fresh dashboard and bridge keys" : "keeping the dashboard and bridge keys from an earlier install");
        does(t, "%s", tmp);
        doesf(t, "write %s/auto-update.env for the auto-update (%s, follows the %s channel)", prefix, cfg_on(c, F_AUTO_UPDATE) ? "on" : "off", channel_name(channel_of(c, CP_BOT)));
        if (cfg_get(c, F_PERSONA)[0]) {
            task *pt = t;
            staged(c, h, pt, F_PERSONA, "persona.md", tmp, sizeof(tmp));
            sb_add(&t->script, "PM=");
            shq(&t->script, tmp);
            sb_add(&t->script, "\n[ -f \"$P/app/persona.md.orig\" ] || cp \"$P/app/persona.md\" \"$P/app/persona.md.orig\"\ncp \"$PM\" \"$P/app/persona.md\"\ncp \"$PM\" \"$P/cs/persona.md\"\n");
            own(&t->script, c, "\"$P/app/persona.md\" \"$P/cs/persona.md\"");
            does(t, "use your persona file %s (the stock one is kept as persona.md.orig)", cfg_get(c, F_PERSONA));
        }
        sb_add(&t->script, CHECK_CONFIG);
        sb_add(&t->script, "r=0; check_config || r=$?\n[ $r != 78 ] || fail \"her config check found something to fix, the lines above say what. Go back, change it and run this again\"\n");
        does(t, "run her own config check on it and stop if something needs fixing%s", "");
    }

    char svcs[512];
    services_list(c, svcs, sizeof(svcs));
    if (svcs[0] && (t = task_add(out, "services", "Services (systemd)", sys))) {
        task_header(&t->script, c, prefix, ru);
        units_prelude(&t->script, c);
        sb_add(&t->script, "PYV=$(ls -d \"$P\"/venv-services/lib/python3* 2>/dev/null | head -n1 | xargs -r basename)\n");
        if (cfg_on(c, F_DESKTOP)) {
            sb_add(&t->script, "XS=$(command -v Xtigervnc || command -v Xvnc || true)\n");
            if (cfg_on(c, F_VNC)) sb_add(&t->script, "[ -n \"$XS\" ] || fail \"no Xvnc found\"\nXCMD=\"$XS :2 -geometry 1920x1080 -depth 24 -localhost -SecurityTypes None -rfbport 5902\"\n");
            else sb_add(&t->script, "XCMD=\"$(command -v Xvfb) :2 -screen 0 1920x1080x24 -nolisten tcp\"\n");
            task_unit(&t->script, c, "cinder-desktop", "Cinder desktop display :2", "", "ExecStart=@XCMD@\n", 0);
            sb_add(&t->script, "sed -i \"s|@XCMD@|$XCMD|\" \"$UD/cinder-desktop.service\"\n");
            if (sys) sb_add(&t->script, "sed -i \"s|^User=.*|User=cinder|\" \"$UD/cinder-desktop.service\"\n");
            task_unit(&t->script, c, "cinder-desktop-session", "Cinder XFCE session on :2", "cinder-desktop.service", "Environment=DISPLAY=:2\nExecStartPre=/bin/sleep 2\nExecStart=/usr/bin/dbus-run-session /usr/bin/startxfce4\n", 0);
            if (sys) sb_add(&t->script, "sed -i \"s|^User=.*|User=cinder|\" \"$UD/cinder-desktop-session.service\"\n");
        }
        if (stt_cpp(c) || img_cpp(c)) {
            sb_add(&t->script, "mkdir -p \"$P/shims\"\n");
            if (stt_cpp(c)) shim_file(&t->script, "cinder_whisper_cpp.py");
            if (img_cpp(c)) shim_file(&t->script, "cinder_image_sdcpp.py");
        }
        if (stt_cpp(c)) {
            const model *m = model_pick(ml, c, MK_STT);
            char wm[VAL_CAP + 64];
            if (cfg_int(c, F_M_STT_MODE) == MM_PATH) snprintf(wm, sizeof(wm), "%s", cfg_get(c, F_M_STT));
            else snprintf(wm, sizeof(wm), "@P@/whispercpp/models/ggml-%s.bin", m ? m->name : "small");
            char body[VAL_CAP * 2];
            snprintf(body, sizeof(body), "SupplementaryGroups=render video\nExecStart=@P@/whispercpp/bin/whisper-server -m %s --host 127.0.0.1 --port 7881 -l en\n", wm);
            task_unit(&t->script, c, "cinder-whispercpp", "Cinder whisper.cpp backend", "", body, 0);
            task_unit(&t->script, c, "cinder-whisper", "Cinder speech to text (whisper.cpp)", "cinder-whispercpp.service", "EnvironmentFile=@P@/cinder.env\nEnvironment=WHISPERCPP_URL=http://127.0.0.1:7881\nExecStart=/usr/bin/env python3 @P@/shims/cinder_whisper_cpp.py\n", 1);
        } else if (local_on(c, MK_STT))
        {
            if (be_stt(c) == B_CPU) {
                sb_add(&t->script, "mkdir -p \"$P/shim\"\ncat > \"$P/shim/cinder_whisper_cpu.py\" <<'CINDER_SHIM_END'\n");
                sb_add(&t->script, WHISPER_SHIM);
                sb_add(&t->script, "CINDER_SHIM_END\nchmod 644 \"$P/shim/cinder_whisper_cpu.py\"\n");
                task_unit(&t->script, c, "cinder-whisper", "Cinder speech to text (CPU)", "",
                          "WorkingDirectory=@P@/app/services\nEnvironmentFile=@P@/cinder.env\nEnvironment=HF_HOME=@P@/hf\nEnvironment=PYTHONPATH=@P@/shim\nExecStart=@P@/venv-services/bin/uvicorn cinder_whisper_cpu:app --host 127.0.0.1 --port 7871\n", 1);
            } else
                task_unit(&t->script, c, "cinder-whisper", "Cinder speech to text", "",
                          "WorkingDirectory=@P@/app/services\nEnvironmentFile=@P@/cinder.env\nEnvironment=HF_HOME=@P@/hf\nEnvironment=LD_LIBRARY_PATH=@P@/venv-services/lib/@PY@/site-packages/nvidia/cublas/lib:@P@/venv-services/lib/@PY@/site-packages/nvidia/cudnn/lib\nExecStart=@P@/venv-services/bin/uvicorn whisper_server:app --host 127.0.0.1 --port 7871\n", 1);
        }
        if (local_on(c, MK_TTS))
            task_unit(&t->script, c, "cinder-tts", "Cinder text to speech", "", "WorkingDirectory=@P@/app/services\nEnvironmentFile=@P@/cinder.env\nExecStart=@P@/venv-services/bin/uvicorn tts_server:app --host 127.0.0.1 --port 7872\n", 1);
        if (img_cpp(c)) {
            const model *m = model_pick(ml, c, MK_IMAGE);
            char mp[VAL_CAP + 64], body[VAL_CAP * 3];
            if (cfg_int(c, F_M_IMAGE_MODE) == MM_PATH) snprintf(mp, sizeof(mp), "%s", cfg_get(c, F_M_IMAGE));
            else snprintf(mp, sizeof(mp), "@P@/checkpoints/%s", m ? m->name : "model.gguf");
            snprintf(body, sizeof(body), "SupplementaryGroups=render video\nEnvironmentFile=@P@/cinder.env\nEnvironment=SD_CLI=@P@/sdcpp/sd-cli\nEnvironment=LD_LIBRARY_PATH=@P@/sdcpp\nEnvironment=SD_MODEL=%s\nEnvironment=SD_STEPS=%d\nEnvironment=SD_CFG=%.1f\nEnvironment=LOOK_FILE=@P@/app/look.txt\nExecStart=/usr/bin/env python3 @P@/shims/cinder_image_sdcpp.py\n",
                     mp, m && m->steps ? m->steps : 20, m && m->cfg_scale > 0 ? m->cfg_scale : 6.0);
            task_unit(&t->script, c, "cinder-image", "Cinder pictures (stable-diffusion.cpp)", "", body, 0);
        } else if (local_on(c, MK_IMAGE))
            task_unit(&t->script, c, "cinder-image", "Cinder pictures", "", "WorkingDirectory=@P@/app/services\nEnvironmentFile=@P@/cinder.env\nEnvironment=HF_HOME=@P@/hf\nExecStart=@P@/venv-services/bin/uvicorn image_server:app --host 127.0.0.1 --port 7870\n", 1);
        if (bot)
            task_unit(&t->script, c, "cinder-bot", "Cinder Discord bot", local_on(c, MK_CHAT) || local_on(c, MK_VISION) ? "ollama.service" : "",
                 "WorkingDirectory=@P@/cs\nEnvironmentFile=@P@/cinder.env\nEnvironment=CINDER_ROOT=@P@/app\nEnvironment=CINDER_UI=@P@/cs/ui\nEnvironment=LD_LIBRARY_PATH=@P@/cs\nExecStart=@P@/cs/cinder\nRestartPreventExitStatus=78\n", 0);
        sb_addf(&t->script, "$SC daemon-reload\nfor s in %s; do\n  $SC enable \"$s\" >/dev/null 2>&1 || fail \"cant enable $s\"\n  $SC restart \"$s\" || fail \"$s did not start: journalctl %s-u $s -n 50\"\n  say \"$s started\"\ndone\n", svcs, sys ? "" : "--user ");
        snprintf(tmp, sizeof(tmp), "write %s units and enable + start: %s", sys ? "system" : "user", svcs);
        does(t, "%s", tmp);
    }

    access_tasks(c, h, prefix, ru, out);
    if (bot) updater_task(c, prefix, ru, out);

    if ((t = task_add(out, "cleanup", "Clean up", sys))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "rm -rf \"$S\"/*.tar.gz \"$S\"/*.zip \"$S\"/*.sha256 \"$S/rel.json\" \"$S/rels.json\" \"$S/dotnet-install.sh\" \"$S/ollama-install.sh\" \"$S/dotnet-home\"\nrm -rf \"$HOME/.cinder-installer\"\nsay \"done\"\n");
        does(t, "remove downloaded archives from %s/staging", prefix);
    }
}

static void hosted_check(sbuf *b, const cfg *c, int kind)
{
    const provider *p = provider_by_id(cfg_providers, cfg_get(c, F_AP_CHAT + kind));
    if (!p) return;
    int kf = api_key_field(kind);
    const char *key = kf >= 0 && api_key_shown(c, kind) ? cfg_get(c, kf) : kind == PK_VISION && api_key_shown(c, PK_CHAT) ? cfg_get(c, F_AK_CHAT) : "";
    static const char *env_key[PK_COUNT] = {"LLM_API_KEY", "VISION_API_KEY", "WHISPER_API_KEY", "TTS_API_KEY", "IMAGE_API_KEY", "HELPER_API_KEY"};
    sbuf hdr = {0};
    api_curl_headers(p, &hdr);
    sb_add(b, "AU=");
    shq(b, cfg_get(c, F_AU_CHAT + kind));
    sb_add(b, "\nAK=");
    shq(b, key);
    if (!*key) sb_addf(b, "\nAK=$(sed -n 's/^%s=//p' \"$P/cinder.env\" 2>/dev/null | head -n1)", env_key[kind]);
    sb_addf(b, "\nif [ -n \"$AK\" ]; then ac=$(printf '%s' \"$AK\" | curl -s -m 10 -o /dev/null -w '%%{http_code}' -K - \"$AU%s\" 2>/dev/null); else ac=$(curl -s -m 10 -o /dev/null -w '%%{http_code}' \"$AU%s\" 2>/dev/null); fi\n"
               "if [ \"$ac\" = 200 ]; then ok %s \"%s answers and takes the key\"; else bad %s \"%s answered $ac: check the address and the key\"; fi\n",
            hdr.s, p->test, p->test, PK_NAMES[kind], p->label, PK_NAMES[kind], p->label);
    sb_free(&hdr);
}

void verify_build(const cfg *c, const model_list *ml, task_list *out)
{
    memset(out, 0, sizeof(*out));
    task *t = task_add(out, "verify", "Health checks", !cfg_user_units(c));
    if (!t) return;
    t->readonly = 1;
    char prefix[VAL_CAP], svcs[512];
    resolve_prefix(c, NULL, prefix, sizeof(prefix));
    services_list(c, svcs, sizeof(svcs));
    if (cfg_container(c)) {
        t->root = 0;
        container_verify(c, t);
        return;
    }
    sb_add(&t->script, "P=");
    shq(&t->script, cfg_get(c, F_PREFIX));
    sb_add(&t->script, "\ncase \"$P\" in \"~/\"*) P=\"$HOME/${P#\\~/}\" ;; esac\n"
                       "ok() { echo \"CHECK|$1|ok|$2\"; }\nbad() { echo \"CHECK|$1|fail|$2\"; }\n");
    if (cfg_user_units(c)) sb_add(&t->script, "export XDG_RUNTIME_DIR=\"${XDG_RUNTIME_DIR:-/run/user/$(id -u)}\"\nSC=\"systemctl --user\"\nJ=\"journalctl --user\"\n");
    else sb_add(&t->script, "SC=systemctl\nJ=journalctl\n");
    if (cfg_on(c, F_BOT)) sb_add(&t->script, CHECK_CONFIG);
    if (cfg_updating(c)) {
        sb_add(&t->script, "if [ \"$SC\" = systemctl ]; then UD=/etc/systemd/system; else UD=\"$HOME/.config/systemd/user\"; fi\n"
                           "for f in \"$UD\"/cinder-*.service; do\n  s=$(basename \"$f\" .service)\n  $SC is-enabled --quiet \"$s\" 2>/dev/null || continue\n"
                           "  if $SC is-active --quiet \"$s\"; then ok \"$s\" \"running\"; else bad \"$s\" \"not running. Look at: $J -u $s -n 50\"; fi\ndone\n"
                           "if [ \"$(stat -c %a \"$P/cinder.env\" 2>/dev/null)\" = 600 ]; then ok config \"cinder.env is mode 600\"; else bad config \"cinder.env is missing or not mode 600: chmod 600 $P/cinder.env\"; fi\n" CONFIG_VERDICT);
        does(t, "check that every Cinder service on the machine runs%s", "");
        return;
    }
    sb_addf(&t->script, "for s in %s; do\n  if $SC is-active --quiet \"$s\"; then ok \"$s\" \"running\"; else bad \"$s\" \"not running. Look at: $J -u $s -n 50\"; fi\ndone\n", svcs);
    if (cfg_on(c, F_BOT)) {
        sb_add(&t->script, "if [ -f \"$P/cinder.env\" ] && [ \"$(stat -c %a \"$P/cinder.env\")\" = 600 ]; then ok config \"cinder.env is mode 600\"; else bad config \"cinder.env is missing or not mode 600: chmod 600 $P/cinder.env\"; fi\n"
                           CONFIG_VERDICT
                           "i=0; up=0\nwhile [ $i -lt 45 ]; do if $J -u cinder-bot --since '-30min' --no-pager 2>/dev/null | grep -q 'cinder is up as'; then up=1; break; fi; i=$((i+1)); sleep 2; done\n"
                           "if [ $up = 1 ]; then ok login \"she logged in to Discord\"; else bad login \"no login seen yet. Check the token and guild id, then: $J -u cinder-bot -n 80\"; fi\n");
        if (cfg_int(c, F_DAVE) != 2) sb_add(&t->script, "if [ -s \"$P/cs/libdave.so\" ]; then ok voice \"libdave is in place\"; else bad voice \"libdave.so missing in $P/cs, voice calls will fail\"; fi\n");
        if (cfg_on(c, F_BROWSER)) sb_add(&t->script, "if [ -f \"$P/browser/manifest.json\" ]; then ok browser \"extension unpacked\"; else bad browser \"extension missing in $P/browser\"; fi\n");
    }
    int oc = model_enabled(c, MK_CHAT) && !api_hosted(c, MK_CHAT), ov = model_enabled(c, MK_VISION) && !api_hosted(c, MK_VISION);
    for (int k = PK_CHAT; k <= PK_HELPER; k++)
        if ((k == PK_CHAT || k == PK_VISION || k == PK_HELPER) && api_hosted(c, k)) hosted_check(&t->script, c, k);
    if (oc || ov) {
        const char *ou = oc && api_on(c, MK_CHAT) ? cfg_get(c, F_AU_CHAT) : ov && api_on(c, MK_VISION) ? cfg_get(c, F_AU_VISION) : "http://127.0.0.1:11434";
        sb_add(&t->script, "OU=");
        shq(&t->script, ou);
        sb_add(&t->script, "\ntags=$(curl -fsS -m 10 \"$OU/api/tags\" 2>/dev/null || true)\nif [ -n \"$tags\" ]; then ok ollama \"answers on $OU\"; else bad ollama \"$OU is not answering: is Ollama running there?\"; fi\n");
        for (int k = MK_CHAT; k <= MK_VISION; k++) {
            if (!model_enabled(c, k) || api_hosted(c, k)) continue;
            const model *m = model_pick(ml, c, k);
            int mode = cfg_int(c, model_mode_field(k));
            const char *nm = mode == MM_API ? cfg_get(c, F_AM_CHAT + k) : mode == MM_PATH ? (k == MK_CHAT ? "cinder-chat" : "cinder-vision") : m ? m->name : NULL;
            if (!nm || !*nm) continue;
            sb_addf(&t->script, "case \"$tags\" in *'\"%s'*) ok '%s model' '%s is there' ;; *) bad '%s model' 'missing, run on that machine: ollama pull %s' ;; esac\n", nm, MK_NAMES[k], nm, MK_NAMES[k], nm);
        }
    }
    if (local_on(c, MK_CHAT) || local_on(c, MK_VISION)) {
        static const char *want[] = {"cpu", "cuda", "rocm", "vulkan"};
        sb_addf(&t->script, "lib=$(journalctl -u ollama --no-pager -n 2000 2>/dev/null | grep -io 'library=[a-z0-9]*' | tail -n1 | cut -d= -f2 | tr 'A-Z' 'a-z')\n"
                            "case \"$lib\" in *%s*) ok ollama-backend \"Ollama runs on %s\" ;; '') ok ollama-backend \"Ollama has not picked a backend yet (it does on the first model load)\" ;; *) bad ollama-backend \"Ollama runs on $lib, expected %s: journalctl -u ollama | grep -i 'inference compute'\" ;; esac\n",
                    want[be_llm(c)], be_name(be_llm(c)), be_name(be_llm(c)));
    }
    if (stt_cpp(c)) sb_add(&t->script, "if curl -fsS -m 5 http://127.0.0.1:7881/ >/dev/null 2>&1; then ok whisper-cpp \"whisper.cpp answers on :7881\"; else bad whisper-cpp \"whisper.cpp is not answering: $J -u cinder-whispercpp -n 50\"; fi\n");
    static const char *svc[3][3] = {{"whisper", "7871", "cinder-whisper"}, {"tts", "7872", "cinder-tts"}, {"pictures", "7870", "cinder-image"}};
    for (int k = MK_STT; k <= MK_IMAGE; k++) {
        if (!model_enabled(c, k) || (k == MK_IMAGE && !local_on(c, k) && !api_on(c, k))) continue;
        const char *const *s = svc[k - MK_STT];
        const provider *hp = api_hosted(c, k) ? provider_by_id(cfg_providers, cfg_get(c, F_AP_CHAT + k)) : NULL;
        if (hp) {
            sb_add(&t->script, "SU=");
            shq(&t->script, cfg_get(c, F_AU_CHAT + k));
            sb_add(&t->script, "\nSK=");
            shq(&t->script, cfg_get(c, api_key_field(k)));
            sb_addf(&t->script, "\nif [ -n \"$SK\" ]; then sc=$(printf 'header = \"%s: %s%%s\"\\n' \"$SK\" | curl -s -m 10 -o /dev/null -w '%%{http_code}' -K - \"$SU%s\" 2>/dev/null); else sc=$(curl -s -m 10 -o /dev/null -w '%%{http_code}' \"$SU%s\" 2>/dev/null); fi\n"
                                 "if [ \"$sc\" = 200 ]; then ok %s \"%s answers and takes the key\"; else bad %s \"%s answered $sc: check the address and the key\"; fi\n",
                    hp->auth[0] ? hp->auth : "Authorization", hp->auth[0] ? "" : "Bearer ", hp->test, hp->test, s[0], hp->label, s[0], hp->label);
        } else if (api_on(c, k)) {
            sb_add(&t->script, "SU=");
            shq(&t->script, cfg_get(c, F_AU_CHAT + k));
            sb_addf(&t->script, "\nif curl -fsS -m 10 \"$SU/health\" >/dev/null 2>&1; then ok %s \"answers on $SU\"; else bad %s \"$SU is not answering: is the service running on that machine and reachable from here?\"; fi\n", s[0], s[0]);
        } else
            sb_addf(&t->script, "if curl -fsS -m 10 http://127.0.0.1:%s/health >/dev/null 2>&1; then ok %s \"answers on :%s\"; else bad %s \"not answering: $J -u %s -n 50\"; fi\n", s[1], s[0], s[1], s[0], s[2]);
    }
    if (cfg_on(c, F_BOT) && cfg_on(c, F_AUTO_UPDATE))
        sb_add(&t->script, "if $SC is-active --quiet cinder-update.timer; then ok auto-update \"the timer is on\"; else bad auto-update \"cinder-update.timer is not active: $SC status cinder-update.timer\"; fi\n"
                           "if CINDER_UPDATE_ENV=\"$P/auto-update.env\" sh \"$P/updater/cinder-update.sh\" --status >/dev/null 2>&1; then ok updater \"the updater can read its channel\"; else bad updater \"the updater cannot read its releases: sh $P/updater/cinder-update.sh --status\"; fi\n");
    access_verify(c, &t->script);
    does(t, "check every service, the Discord login, Ollama models, the HTTP services and that the dashboard turns strangers away%s", "");
}

int verify_parse(const char *text, sbuf *summary)
{
    int fails = 0, oks = 0;
    const char *p = text;
    sbuf bad = {0}, good = {0};
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[1024];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        char *s = strstr(line, "CHECK|");
        if (s) {
            char *name = s + 6, *st = strchr(name, '|'), *msg = st ? strchr(st + 1, '|') : NULL;
            if (st && msg) {
                *st++ = 0;
                *msg++ = 0;
                if (!strcmp(st, "note")) sb_addf(!strcmp(name, "fix") ? &bad : &good, "  %-5s %s\n", name, msg);
                else if (!strcmp(st, "ok")) oks++, sb_addf(&good, "  ok    %-14s %s\n", name, msg);
                else fails++, sb_addf(&bad, "  FAIL  %-14s %s\n", name, msg);
            }
        }
        p = nl ? nl + 1 : NULL;
    }
    if (!oks && !fails) sb_add(summary, "No checks ran.\n");
    else if (!fails) sb_addf(summary, "All good: %d of %d checks passed.\n", oks, oks);
    else sb_addf(summary, "%d of %d checks failed. Here is how to fix them:\n", fails, oks + fails);
    if (bad.s) sb_add(summary, bad.s);
    if (good.s) sb_add(summary, good.s);
    sb_free(&bad);
    sb_free(&good);
    return fails + (!oks && !fails);
}
