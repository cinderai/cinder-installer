#define _GNU_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core.h"

static const char PROBE[] =
    "p=\"$CINDER_PREFIX\"\n"
    "case \"$p\" in \"~/\"*) p=\"$HOME/${p#\\~/}\" ;; esac\n"
    "if [ -r /etc/os-release ]; then . /etc/os-release; fi\n"
    "echo \"os=${PRETTY_NAME:-unknown}\"\n"
    "echo \"id=${ID:-unknown} ${ID_LIKE:-}\"\n"
    "echo \"version_id=${VERSION_ID:-}\"\n"
    "echo \"codename=${VERSION_CODENAME:-${UBUNTU_CODENAME:-}}\"\n"
    "pm=none\n"
    "for x in apt-get dnf pacman zypper apk xbps-install; do if command -v \"$x\" >/dev/null 2>&1; then pm=$x; break; fi; done\n"
    "echo \"pm=$pm\"\n"
    "echo \"arch=$(uname -m)\"\n"
    "echo \"cpu=$(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ *//')\"\n"
    "echo \"cores=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)\"\n"
    "echo \"ram_mb=$(awk '/MemTotal/{print int($2/1024)}' /proc/meminfo 2>/dev/null)\"\n"
    "d=\"$p\"\n"
    "while [ -n \"$d\" ] && [ ! -d \"$d\" ]; do d=$(dirname \"$d\"); done\n"
    "echo \"disk_mb=$(df -Pm \"${d:-/}\" 2>/dev/null | awk 'NR==2{print $4}')\"\n"
    "if command -v nvidia-smi >/dev/null 2>&1 && g=$(nvidia-smi --query-gpu=name,memory.total --format=csv,noheader,nounits 2>/dev/null | head -n1) && [ -n \"$g\" ]; then\n"
    "  echo \"gpu=${g%%,*}\"; echo \"vram_mb=$(echo \"${g##*,}\" | tr -dc 0-9)\"; echo nvidia=1\n"
    "else\n"
    "  echo \"gpu=$(lspci 2>/dev/null | grep -Ei 'vga|3d|display' | head -n1 | cut -d: -f3- | sed 's/^ *//')\"; echo vram_mb=0; echo nvidia=0\n"
    "fi\n"
    "echo \"python=$(python3 -c 'import sys; print(\"%d.%d\" % sys.version_info[:2])' 2>/dev/null)\"\n"
    "echo \"user=$(id -un)\"\n"
    "echo \"home=$HOME\"\n"
    "if [ \"$(id -u)\" = 0 ]; then s=root; elif ! command -v sudo >/dev/null 2>&1; then s=none; elif sudo -n -k true 2>/dev/null; then s=nopass; else s=pass; fi\n"
    "echo \"sudo=$s\"\n"
    "if [ -d /run/systemd/system ]; then echo systemd=1; else echo systemd=0; fi\n"
    "running() { pgrep -x \"$1\" >/dev/null 2>&1; }\n"
    "if running xfce4-session; then echo xfce_running=1; else echo xfce_running=0; fi\n"
    "if command -v xfce4-session >/dev/null 2>&1; then echo xfce=1; else echo xfce=0; fi\n"
    "de=\"${XDG_CURRENT_DESKTOP:-}\"\n"
    "if [ -z \"$de\" ]; then\n"
    "  for s in xfce4-session:XFCE gnome-shell:GNOME plasmashell:KDE cinnamon:Cinnamon mate-session:MATE lxqt-session:LXQt lxsession:LXDE budgie-wm:Budgie sway:sway Hyprland:Hyprland; do\n"
    "    if running \"${s%%:*}\"; then de=\"${s#*:}\"; break; fi\n"
    "  done\n"
    "fi\n"
    "if [ -z \"$de\" ]; then\n"
    "  for f in /usr/share/xsessions/*.desktop /usr/share/wayland-sessions/*.desktop; do\n"
    "    if [ -e \"$f\" ]; then de=\"installed:$(basename \"$f\" .desktop)\"; break; fi\n"
    "  done\n"
    "fi\n"
    "echo \"de=$de\"\n"
    "if [ -n \"${WAYLAND_DISPLAY:-}\" ] || running Xwayland; then echo display=wayland\n"
    "elif [ -n \"${DISPLAY:-}\" ] || running Xorg || running X; then echo display=x11\n"
    "else echo display=none; fi\n"
    "if [ -e /etc/systemd/system/display-manager.service ]; then echo dm=1; else echo dm=0; fi\n"
    "for f in /sys/class/drm/card*/device/mem_info_vram_total; do if [ -r \"$f\" ]; then echo \"amd_vram_mb=$(( $(cat \"$f\") / 1048576 ))\"; break; fi; done\n"
    "echo @@lspci\n"
    "lspci 2>/dev/null | grep -Ei 'vga|3d|display'\n"
    "echo @@rocminfo\n"
    "rocminfo 2>/dev/null | grep -E '^ *(Name|Marketing Name|Device Type):' | head -n 40\n"
    "echo @@vulkan\n"
    "vulkaninfo --summary 2>/dev/null | grep -E 'deviceName|deviceType' | head -n 16\n"
    "echo @@end\n"
    "if command -v docker >/dev/null 2>&1; then echo docker=1; docker compose version >/dev/null 2>&1 && echo compose=1; fi\n"
    "if command -v podman >/dev/null 2>&1; then echo podman=1; if podman compose version >/dev/null 2>&1 || command -v podman-compose >/dev/null 2>&1; then echo compose=1; fi; fi\n"
    "echo \"virt=$(systemd-detect-virt 2>/dev/null || true)\"\n"
    "if [ -S \"/run/user/$(id -u)/bus\" ] || [ -S \"/run/user/$(id -u)/systemd/private\" ]; then echo user_bus=1; else echo user_bus=0; fi\n"
    "old=''; oldu=''\n"
    "for u in \"$HOME/.config/systemd/user/cinder-bot.service\" /etc/systemd/system/cinder-bot.service; do\n"
    "  [ -r \"$u\" ] || continue\n"
    "  e=$(sed -n 's/^EnvironmentFile=-\\{0,1\\}//p' \"$u\" | head -n1)\n"
    "  case \"$e\" in */cinder.env) old=${e%/cinder.env}; oldu=$(sed -n 's/^User=//p' \"$u\" | head -n1); case \"$u\" in \"$HOME\"*) echo old_user=1 ;; esac ;; esac\n"
    "done\n"
    "if [ -z \"$old\" ]; then for d in \"$p\" /srv/cinder /opt/cinder; do\n"
    "  if [ -f \"$d/cinder.env\" ] && [ -d \"$d/cs\" ]; then old=$d; break; fi\n"
    "  if [ -d \"$d\" ] && [ ! -x \"$d\" ]; then old=$d; break; fi\n"
    "done; fi\n"
    "echo \"found=$old\"; echo \"found_user=$oldu\"\n"
    "for n in cinder cinder-cs; do u=/etc/systemd/system/$n.service; if [ -r \"$u\" ]; then echo \"other=$u\"; break; fi; done\n"
    "ip=$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \\([0-9.]*\\).*/\\1/p' | head -n1)\n"
    "[ -n \"$ip\" ] || ip=$(hostname -I 2>/dev/null | cut -d' ' -f1)\n"
    "echo \"lan_ip=$ip\"\n"
    "tz=$(timedatectl show -p Timezone --value 2>/dev/null); [ -n \"$tz\" ] || tz=$(cat /etc/timezone 2>/dev/null); [ -n \"$tz\" ] || tz=$(readlink /etc/localtime 2>/dev/null | sed 's|.*/zoneinfo/||')\n"
    "echo \"tz=$tz\"\n";

const char *hw_probe_script(void) { return PROBE; }

static const char FAKE_GPU[] =
    "os=Ubuntu 24.04 LTS (test mode, made up)\nid=ubuntu debian\npm=apt-get\narch=x86_64\ncpu=Example CPU 8 cores\ncores=8\nram_mb=32000\n"
    "disk_mb=200000\ngpu=Example GPU 12 GB\nvram_mb=12288\nnvidia=1\nvendor=nvidia\npython=3.12\nuser=example\nhome=/home/example\nsudo=pass\nsystemd=1\n"
    "xfce_running=0\nxfce=0\nde=GNOME\ndisplay=wayland\ndm=1\nlan_ip=192.0.2.10\ntz=Europe/Berlin\n";

static const char FAKE_CPU[] =
    "os=Debian 13 (test mode, made up, no GPU)\nid=debian\npm=apt-get\narch=x86_64\ncpu=Example CPU 4 cores\ncores=4\nram_mb=16000\n"
    "disk_mb=120000\ngpu=\nvram_mb=0\nnvidia=0\nvendor=\npython=3.13\nuser=example\nhome=/home/example\nsudo=pass\nsystemd=1\n"
    "xfce_running=0\nxfce=0\nde=\ndisplay=none\ndm=0\nlan_ip=192.0.2.20\ntz=Europe/Berlin\n";

static const char FAKE_AMD[] =
    "os=Ubuntu 24.04 LTS (test mode, made up, AMD GPU)\nid=ubuntu debian\npm=apt-get\narch=x86_64\ncpu=Example CPU 8 cores\ncores=8\nram_mb=32000\n"
    "disk_mb=200000\ngpu=Example Radeon 16 GB\nvram_mb=0\nnvidia=0\npython=3.12\nuser=example\nhome=/home/example\nsudo=pass\nsystemd=1\n"
    "xfce_running=0\nxfce=1\nde=XFCE\ndisplay=x11\ndm=1\nlan_ip=192.0.2.30\ntz=Europe/Berlin\namd_vram_mb=16368\n"
    "@@lspci\n03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 21 [Radeon RX 6800] (rev c1)\n"
    "@@rocminfo\n  Name:                    AMD Example CPU\n  Name:                    gfx1030\n  Marketing Name:          AMD Radeon RX 6800\n"
    "@@vulkan\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_DISCRETE_GPU\n\tdeviceName         = AMD Radeon RX 6800 (RADV NAVI21)\n@@end\n";

static const char FAKE_INTEL[] =
    "os=Fedora Linux 43 (test mode, made up, Intel GPU)\nid=fedora\npm=dnf\narch=x86_64\ncpu=Example CPU 12 cores\ncores=12\nram_mb=16000\n"
    "disk_mb=150000\ngpu=Example Intel graphics\nvram_mb=0\nnvidia=0\npython=3.13\nuser=example\nhome=/home/example\nsudo=pass\nsystemd=1\n"
    "xfce_running=0\nxfce=0\nde=\ndisplay=none\ndm=0\nlan_ip=192.0.2.40\ntz=Europe/Berlin\n"
    "@@lspci\n00:02.0 VGA compatible controller: Intel Corporation Meteor Lake-P [Intel Arc Graphics] (rev 08)\n"
    "@@rocminfo\n@@vulkan\n\tdeviceName         = Intel(R) Arc(tm) Graphics (MTL)\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU\n"
    "\tdeviceName         = llvmpipe (LLVM 19.1.7, 256 bits)\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_CPU\n@@end\n";

static const char FAKE_AMD_NOROCM[] =
    "os=Ubuntu 24.04 LTS (test mode, made up, AMD GPU without ROCm)\nid=ubuntu debian\nversion_id=24.04\ncodename=noble\npm=apt-get\narch=x86_64\ncpu=Example CPU 8 cores\ncores=8\nram_mb=32000\n"
    "disk_mb=200000\ngpu=Example Radeon 16 GB\nvram_mb=0\nnvidia=0\npython=3.12\nuser=example\nhome=/home/example\nsudo=pass\nsystemd=1\n"
    "xfce_running=0\nxfce=1\nde=XFCE\ndisplay=x11\ndm=1\nlan_ip=192.0.2.31\ntz=Europe/Berlin\namd_vram_mb=16368\n"
    "@@lspci\n03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 32 [Radeon RX 7700 XT / 7800 XT] (rev c8)\n"
    "@@rocminfo\n@@vulkan\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_DISCRETE_GPU\n\tdeviceName         = AMD Radeon RX 7800 XT (RADV NAVI32)\n@@end\n";

const char *hw_fake(int gpu) { return gpu == 1 ? FAKE_GPU : gpu == 2 ? FAKE_AMD : gpu == 3 ? FAKE_INTEL : gpu == 4 ? FAKE_AMD_NOROCM : FAKE_CPU; }

int hw_profile(const hw *h)
{
    if (h->nvidia) return P_NVIDIA;
    if (!strcmp(h->vendor, "amd")) return P_AMD;
    if (!strcmp(h->vendor, "intel")) return P_INTEL;
    return P_CPU;
}

static void put(char *dst, size_t cap, const char *v) { snprintf(dst, cap, "%s", v); }

int parse_lspci(const char *text, char *vendor, size_t cap)
{
    vendor[0] = 0;
    int best = 0;
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[400];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        int rank = strcasestr(line, "nvidia") ? 3 : (strcasestr(line, "amd") || strcasestr(line, "ati technologies") || strcasestr(line, "radeon")) ? 2 : strcasestr(line, "intel") ? 1 : 0;
        if (rank > best) {
            best = rank;
            snprintf(vendor, cap, "%s", rank == 3 ? "nvidia" : rank == 2 ? "amd" : "intel");
        }
        p = nl ? nl + 1 : NULL;
    }
    return best;
}

static const struct {
    const char *name, *gfx;
} AMD_CHIPS[] = {
    {"Navi 48", "gfx1201"}, {"Navi 44", "gfx1200"}, {"Navi 31", "gfx1100"}, {"Navi 32", "gfx1101"}, {"Navi 33", "gfx1102"},
    {"Navi 21", "gfx1030"}, {"Navi 22", "gfx1031"}, {"Navi 23", "gfx1032"}, {"Navi 24", "gfx1034"}, {"Navi 10", "gfx1010"}, {"Navi 14", "gfx1012"},
    {"Strix Halo", "gfx1151"}, {"Strix", "gfx1150"}, {"Phoenix", "gfx1103"}, {"Rembrandt", "gfx1035"}, {"Raphael", "gfx1036"},
    {"Aqua Vanjaram", "gfx942"}, {"Aldebaran", "gfx90a"}, {"Arcturus", "gfx908"}, {"Vega 20", "gfx906"}, {"Vega 10", "gfx900"},
};

static const char *ROCM_GFX[] = {"gfx908", "gfx90a", "gfx942", "gfx950", "gfx1030", "gfx1100", "gfx1101", "gfx1102", "gfx1151", "gfx1200", "gfx1201"};

const char *amd_gfx_from_name(const char *name)
{
    for (size_t i = 0; i < sizeof(AMD_CHIPS) / sizeof(AMD_CHIPS[0]); i++)
        if (strcasestr(name, AMD_CHIPS[i].name)) return AMD_CHIPS[i].gfx;
    return "";
}

int rocm_supported(const char *gfx)
{
    for (size_t i = 0; i < sizeof(ROCM_GFX) / sizeof(ROCM_GFX[0]); i++)
        if (!strcmp(gfx, ROCM_GFX[i])) return 1;
    return 0;
}

const char *rocm_distro(const hw *h, char *repo, size_t cap)
{
    const char *id = h->id;
    int major = atoi(h->version_id);
    repo[0] = 0;
    if (strstr(id, "ubuntu") == id && (!strcmp(h->codename, "jammy") || !strcmp(h->codename, "noble"))) {
        snprintf(repo, cap, "ubuntu/%s", h->codename);
        return "deb";
    }
    if (strstr(id, "debian") == id && (major == 12 || major == 13)) {
        snprintf(repo, cap, "ubuntu/%s", major == 12 ? "jammy" : "noble");
        return "deb";
    }
    if ((strstr(id, "rhel") == id || strstr(id, "rocky") == id || strstr(id, "almalinux") == id || strstr(id, "centos") == id || strstr(id, "ol ") == id) && major >= 8 && major <= 10) {
        snprintf(repo, cap, "el/%d", major);
        return "rpm";
    }
    if ((strstr(id, "sles") == id || strstr(id, "opensuse-leap") == id) && (major == 15 || major == 16)) {
        snprintf(repo, cap, "sle/%d", major);
        return "suse";
    }
    if (strstr(id, "fedora") == id) return "fedora";
    if (strstr(id, "arch") == id || strstr(id, "manjaro") == id || strstr(id, "endeavouros") == id) return "arch";
    return NULL;
}

int parse_rocminfo(const char *text, char *gfx, size_t cap)
{
    gfx[0] = 0;
    const char *p = text;
    while ((p = strstr(p, "gfx"))) {
        size_t n = 3;
        while (isalnum((unsigned char)p[n])) n++;
        if (n > 3 && strncmp(p, "gfx000", 6)) {
            if (n >= cap) n = cap - 1;
            memcpy(gfx, p, n);
            gfx[n] = 0;
            return 1;
        }
        p += n;
    }
    return 0;
}

int parse_vulkan(const char *text, char *name, size_t cap)
{
    name[0] = 0;
    char dev[128] = "", type[64] = "";
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[300];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        char *eq = strchr(line, '=');
        if (eq) {
            char *v = eq + 1;
            while (*v == ' ') v++;
            if (strstr(line, "deviceName")) snprintf(dev, sizeof(dev), "%s", v);
            else if (strstr(line, "deviceType")) snprintf(type, sizeof(type), "%s", v);
            if (dev[0] && type[0]) {
                if (!strstr(type, "CPU") && !strcasestr(dev, "llvmpipe")) {
                    snprintf(name, cap, "%s", dev);
                    return 1;
                }
                dev[0] = type[0] = 0;
            }
        }
        p = nl ? nl + 1 : NULL;
    }
    return 0;
}

int hw_parse(const char *text, hw *h)
{
    memset(h, 0, sizeof(*h));
    int got = 0;
    const char *sec = strstr(text, "@@lspci");
    if (sec) {
        const char *r = strstr(sec, "@@rocminfo"), *v = strstr(sec, "@@vulkan"), *e = strstr(sec, "@@end");
        if (r && v && e && r < v && v < e) {
            char *ls = strndup(sec + 7, (size_t)(r - sec - 7)), *ro = strndup(r + 10, (size_t)(v - r - 10)), *vk = strndup(v + 8, (size_t)(e - v - 8));
            if (ls && ro && vk) {
                char vend[16];
                if (parse_lspci(ls, vend, sizeof(vend))) snprintf(h->vendor, sizeof(h->vendor), "%s", vend);
                const char *q = ls;
                while (q && *q) {
                    const char *nl = strchr(q, '\n');
                    size_t n = nl ? (size_t)(nl - q) : strlen(q);
                    char line[300];
                    if (n >= sizeof(line)) n = sizeof(line) - 1;
                    memcpy(line, q, n);
                    line[n] = 0;
                    if (strcasestr(line, "amd") || strcasestr(line, "ati technologies") || strcasestr(line, "radeon")) {
                        const char *colon = strstr(line, ": ");
                        snprintf(h->amd_name, sizeof(h->amd_name), "%s", colon ? colon + 2 : line);
                        if (amd_gfx_from_name(line)[0]) break;
                    }
                    q = nl ? nl + 1 : NULL;
                }
                h->rocm = parse_rocminfo(ro, h->gfx, sizeof(h->gfx));
                h->vulkan = parse_vulkan(vk, h->vk_name, sizeof(h->vk_name));
            }
            free(ls), free(ro), free(vk);
        }
    }
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[600];
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        while (n && (line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = 0;
            const char *k = line, *v = eq + 1;
            got++;
            if (!strcmp(k, "os")) put(h->os, sizeof(h->os), v);
            else if (!strcmp(k, "id")) put(h->id, sizeof(h->id), v);
            else if (!strcmp(k, "pm")) put(h->pm, sizeof(h->pm), v);
            else if (!strcmp(k, "arch")) put(h->arch, sizeof(h->arch), v);
            else if (!strcmp(k, "cpu")) put(h->cpu, sizeof(h->cpu), v);
            else if (!strcmp(k, "gpu")) put(h->gpu, sizeof(h->gpu), v);
            else if (!strcmp(k, "python")) put(h->python, sizeof(h->python), v);
            else if (!strcmp(k, "user")) put(h->user, sizeof(h->user), v);
            else if (!strcmp(k, "home")) put(h->home, sizeof(h->home), v);
            else if (!strcmp(k, "sudo")) put(h->sudo, sizeof(h->sudo), v);
            else if (!strcmp(k, "systemd")) put(h->systemd, sizeof(h->systemd), v);
            else if (!strcmp(k, "de")) put(h->de, sizeof(h->de), v);
            else if (!strcmp(k, "display")) put(h->display, sizeof(h->display), v);
            else if (!strcmp(k, "lan_ip")) put(h->lan_ip, sizeof(h->lan_ip), v);
            else if (!strcmp(k, "tz")) put(h->tz, sizeof(h->tz), v);
            else if (!strcmp(k, "version_id")) put(h->version_id, sizeof(h->version_id), v);
            else if (!strcmp(k, "codename")) put(h->codename, sizeof(h->codename), v);
            else if (!strcmp(k, "vendor")) {
                if (!h->vendor[0]) put(h->vendor, sizeof(h->vendor), v);
            } else if (!strcmp(k, "amd_vram_mb")) {
                if (!h->vram_mb) h->vram_mb = atoi(v);
            } else if (!strcmp(k, "rocm")) h->rocm = atoi(v);
            else if (!strcmp(k, "vulkan")) h->vulkan = atoi(v);
            else if (!strcmp(k, "cores")) h->cores = atoi(v);
            else if (!strcmp(k, "ram_mb")) h->ram_mb = atoi(v);
            else if (!strcmp(k, "disk_mb")) h->disk_mb = atoi(v);
            else if (!strcmp(k, "vram_mb")) {
                if (atoi(v)) h->vram_mb = atoi(v);
            }
            else if (!strcmp(k, "nvidia")) h->nvidia = atoi(v);
            else if (!strcmp(k, "xfce")) h->xfce = atoi(v);
            else if (!strcmp(k, "xfce_running")) h->xfce_running = atoi(v);
            else if (!strcmp(k, "dm")) h->dm = atoi(v);
            else if (!strcmp(k, "docker")) h->docker = atoi(v);
            else if (!strcmp(k, "podman")) h->podman = atoi(v);
            else if (!strcmp(k, "compose")) h->compose = atoi(v);
            else if (!strcmp(k, "user_bus")) h->user_bus = atoi(v);
            else if (!strcmp(k, "old_user")) h->old_user = atoi(v);
            else if (!strcmp(k, "virt")) put(h->virt, sizeof(h->virt), strcmp(v, "none") ? v : "");
            else if (!strcmp(k, "found")) put(h->found, sizeof(h->found), v);
            else if (!strcmp(k, "found_user")) put(h->found_user, sizeof(h->found_user), v);
            else if (!strcmp(k, "other")) put(h->other, sizeof(h->other), v);
            else got--;
        }
        p = nl ? nl + 1 : NULL;
    }
    h->headless = desk_state(h) == DESK_HEADLESS;
    if (!h->gfx[0] && h->amd_name[0]) {
        snprintf(h->gfx, sizeof(h->gfx), "%s", amd_gfx_from_name(h->amd_name));
        h->gfx_guessed = h->gfx[0] != 0;
    }
    h->rocm_card = h->gfx[0] && rocm_supported(h->gfx);
    return got >= 5 && h->pm[0] ? 0 : -1;
}

int desk_state(const hw *h)
{
    if (h->xfce_running || strcasestr(h->de, "xfce")) return DESK_XFCE;
    if (h->xfce) return DESK_XFCE_INSTALLED;
    if (h->de[0] || h->dm || (h->display[0] && strcmp(h->display, "none"))) return DESK_OTHER;
    if (!h->pm[0]) return DESK_UNKNOWN;
    return DESK_HEADLESS;
}

const char *desk_text(const hw *h, char *out, size_t cap)
{
    const char *disp = h->display[0] ? h->display : "none";
    switch (desk_state(h)) {
    case DESK_XFCE: snprintf(out, cap, "XFCE is running (%s). Good to go.", disp); break;
    case DESK_XFCE_INSTALLED: snprintf(out, cap, "XFCE is installed (current desktop: %s, display: %s). Cinder runs her own XFCE session, so this is fine.", h->de[0] ? h->de : "none", disp); break;
    case DESK_OTHER: snprintf(out, cap, "This machine uses %s (display: %s), not XFCE. Cinder's desktop tools are built for XFCE.", h->de[0] ? h->de : "another desktop", disp); break;
    case DESK_HEADLESS: snprintf(out, cap, "No desktop, a plain server. That is fine, only her desktop features need XFCE."); break;
    default: snprintf(out, cap, "Desktop not checked yet."); break;
    }
    return out;
}

int desk_blocked(const cfg *c, const hw *h)
{
    if (!cfg_on(c, F_DESKTOP)) return 0;
    int s = desk_state(h);
    return !(s == DESK_XFCE || s == DESK_XFCE_INSTALLED);
}

const char *login_hint(const hw *h)
{
    if (desk_state(h) == DESK_HEADLESS) return "No login needed: Cinder starts her own XFCE on a virtual display (:2). With the VNC option you can look at it with any VNC viewer through an ssh tunnel.";
    return "Your old desktop stays installed. To use XFCE yourself, log out, pick the session menu on the login screen (usually a gear icon) and choose \"Xfce Session\". Cinder does not need you to switch, she runs her own XFCE on display :2.";
}

int fit_need(const cfg *c, const model_list *ml, int *vram_mb, int *disk_mb)
{
    int pinned = 0, peak = 0, disk = 0;
    for (int k = 0; k < MK_COUNT; k++) {
        if (!local_on(c, k)) continue;
        const model *m = model_pick(ml, c, k);
        if (!m) continue;
        disk += m->size_mb;
        int need = cfg_cpu(c) ? m->ram_mb : m->vram_mb;
        if (k == MK_CHAT) pinned = need;
        else if (need > peak) peak = need;
    }
    if (cfg_on(c, F_BOT)) disk += 400;
    if (cfg_on(c, F_BOT) && cfg_int(c, F_BOT_SRC) == 1) disk += 1500;
    if (local_on(c, MK_STT) || local_on(c, MK_TTS) || local_on(c, MK_IMAGE)) disk += cfg_cpu(c) ? 1500 : 6000;
    if (cfg_on(c, F_DESKTOP)) disk += 1500;
    if (vram_mb) *vram_mb = pinned + peak;
    if (disk_mb) *disk_mb = disk;
    return 0;
}

int hw_warnings(const hw *h, const cfg *c, const model_list *ml, char *out, size_t cap)
{
    int n = 0;
    size_t o = 0;
    out[0] = 0;
#define WARN(...)                                                       \
    do {                                                                \
        if (o < cap) o += (size_t)snprintf(out + o, cap - o, "- " __VA_ARGS__); \
        if (o < cap) o += (size_t)snprintf(out + o, cap - o, "\n");     \
        n++;                                                            \
    } while (0)
    int vram = 0, disk = 0;
    fit_need(c, ml, &vram, &disk);
    if (!strcmp(h->pm, "none")) WARN("no known package manager (apt, dnf, pacman, zypper, apk, xbps), packages must be installed by hand");
    if (strcmp(h->systemd, "1")) WARN("systemd is not running there, services cannot be set up");
    if (h->other[0]) WARN("%s belongs to another Cinder on this machine, give this one its own bot token and ports", h->other);
    if (h->arch[0] && strcmp(h->arch, "x86_64") && cfg_on(c, F_BOT) && cfg_int(c, F_BOT_SRC) == 0) WARN("the release build is x86_64 only, this machine is %s: build from source instead", h->arch);
    if (h->ram_mb && h->ram_mb < 8000) WARN("only %d MB of RAM, 8 GB or more is recommended", h->ram_mb);
    if (h->disk_mb && h->disk_mb < disk + 5000) WARN("%d MB free where Cinder goes, this setup needs about %d MB plus room for her data", h->disk_mb, disk + 5000);
    if (cfg_cpu(c) && h->nvidia) WARN("an NVIDIA GPU was found but the CPU-only profile is picked, everything runs on the CPU");
    if (!cfg_cpu(c) && !h->nvidia && (local_on(c, MK_STT) || local_on(c, MK_IMAGE) || local_on(c, MK_CHAT))) WARN("the NVIDIA profile is picked but no NVIDIA driver answered (nvidia-smi), speech to text and pictures will fail: pick No GPU or install the driver");
    if (!cfg_cpu(c) && h->nvidia && vram > h->vram_mb) WARN("the picked models want about %d MB of VRAM at once, the GPU has %d MB (Cinder swaps models, but it will be slow)", vram, h->vram_mb);
    if (cfg_cpu(c) && local_on(c, MK_CHAT)) WARN("CPU only: replies take longer (seconds to a minute), the installer gives her longer timeouts and a smaller default model");
    if (cfg_cpu(c) && h->ram_mb && vram > h->ram_mb * 7 / 10) WARN("the picked models want about %d MB of RAM at once, this machine has %d MB", vram, h->ram_mb);
    if (!strcmp(h->sudo, "none")) WARN("sudo is not installed and you are not root, system packages and services cannot be installed");
#undef WARN
    return n;
}
