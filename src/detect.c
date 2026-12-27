#define _DEFAULT_SOURCE
#include <ctype.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core.h"

static const char SCAN_PY[] =
    "import http.client, json, re, socket, sys, time\n"
    "from concurrent.futures import ThreadPoolExecutor\n"
    "NET, SKIP, EXTRA = (sys.argv[1:] + ['', '', ''])[:3]\n"
    "PORTS = {11434: 'ollama', 7871: 'health', 7872: 'health', 7870: 'health', 8088: 'cinder', 8090: 'cinder', 1234: 'openai', 8000: 'openai', 8080: 'openai', 7860: 'a1111', 8188: 'comfy'}\n"
    "def clean(s, n=120):\n"
    "    return re.sub(r'[^A-Za-z0-9._:/@+ -]', '', str(s))[:n]\n"
    "def get(host, port, path, wait):\n"
    "    c = http.client.HTTPConnection(host, port, timeout=wait)\n"
    "    try:\n"
    "        c.request('GET', path, headers={'User-Agent': 'cinder-installer'})\n"
    "        r = c.getresponse()\n"
    "        return r.status, r.read(400000), dict((k.lower(), v) for k, v in r.getheaders())\n"
    "    finally:\n"
    "        c.close()\n"
    "def body(raw):\n"
    "    try:\n"
    "        return json.loads(raw.decode('utf-8', 'replace'))\n"
    "    except ValueError:\n"
    "        return None\n"
    "def names(rows, key):\n"
    "    if not isinstance(rows, list): return []\n"
    "    return [clean(r[key]) for r in rows if isinstance(r, dict) and isinstance(r.get(key), str)][:16]\n"
    "def tell(host, port, wait):\n"
    "    kind = PORTS.get(port, 'any')\n"
    "    if kind in ('ollama', 'any'):\n"
    "        st, raw, _ = get(host, port, '/api/tags', wait)\n"
    "        d = body(raw)\n"
    "        if st == 200 and isinstance(d, dict) and 'models' in d:\n"
    "            return 'ollama', 'ready', 'Ollama', names(d['models'], 'name')\n"
    "    if kind in ('health', 'any'):\n"
    "        st, raw, _ = get(host, port, '/health', wait)\n"
    "        d = body(raw)\n"
    "        if st == 200 and isinstance(d, dict) and d.get('ok') is True:\n"
    "            if 'voice' in d: return 'tts', 'ready', 'Voice', [clean(d['voice'])]\n"
    "            if 'tier' in d: return 'image', 'ready', 'Pictures', []\n"
    "            if 'loaded' in d: return 'whisper', 'ready', 'Speech to text', []\n"
    "    if kind in ('cinder', 'any'):\n"
    "        st, raw, head = get(host, port, '/cinder/health', wait)\n"
    "        d = body(raw)\n"
    "        if st == 401 and isinstance(d, dict) and d.get('error') == 'unauthorized': return 'cinder', 'login', 'Cinder', []\n"
    "        if st == 401 and port == 8090 and 'caddy' in head.get('server', '').lower(): return 'cinder', 'login', 'Cinder dashboard login', []\n"
    "    if kind in ('openai', 'any'):\n"
    "        st, raw, _ = get(host, port, '/v1/models', wait)\n"
    "        d = body(raw)\n"
    "        if st == 200 and isinstance(d, dict) and isinstance(d.get('data'), list): return 'openai', 'ready', 'OpenAI-compatible', names(d['data'], 'id')\n"
    "        if st == 401: return 'openai', 'login', 'OpenAI-compatible, wants a key', []\n"
    "    if kind == 'a1111':\n"
    "        st, raw, _ = get(host, port, '/sdapi/v1/samplers', wait)\n"
    "        if st == 200 and isinstance(body(raw), list): return 'other', 'unusable', 'Stable Diffusion WebUI', []\n"
    "    if kind == 'comfy':\n"
    "        st, raw, _ = get(host, port, '/system_stats', wait)\n"
    "        d = body(raw)\n"
    "        if st == 200 and isinstance(d, dict) and 'system' in d: return 'other', 'unusable', 'ComfyUI', []\n"
    "    return None\n"
    "def look(job):\n"
    "    host, port, near = job\n"
    "    t = time.monotonic()\n"
    "    try:\n"
    "        socket.create_connection((host, port), 0.8 if near else 0.35).close()\n"
    "        ms = max(1, round((time.monotonic() - t) * 1000))\n"
    "        hit = tell(host, port, 2.5)\n"
    "    except (OSError, http.client.HTTPException, ValueError):\n"
    "        return None\n"
    "    if not hit: return None\n"
    "    kind, state, label, models = hit\n"
    "    return '@@SRV|%s|%s|http://%s:%d|%d|%d|%s|%s' % (kind, state, host, port, ms, near, label, '\\t'.join(models))\n"
    "jobs = []\n"
    "if EXTRA:\n"
    "    host, _, port = EXTRA.rpartition(':')\n"
    "    jobs = [(host, int(port), 1)]\n"
    "elif NET:\n"
    "    jobs = [('%s.%d' % (NET, i), p, 0) for p in PORTS for i in range(1, 255) if '%s.%d' % (NET, i) != SKIP]\n"
    "else:\n"
    "    jobs = [('127.0.0.1', p, 1) for p in PORTS]\n"
    "if EXTRA: PORTS.clear()\n"
    "with ThreadPoolExecutor(160) as pool:\n"
    "    for line in pool.map(look, jobs):\n"
    "        if line: print(line)\n"
    "print('@@DONE')\n";

static const char FAKE_LOCAL[] =
    "@@SRV|ollama|ready|http://127.0.0.1:11434|1|1|Ollama|qwen3:8b\tqwen2.5vl:3b\n@@DONE\n";

static const char FAKE_LAN[] =
    "@@SRV|ollama|ready|http://192.0.2.30:11434|3|0|Ollama|huihui_ai/qwen3-abliterated:8b\tqwen2.5vl:7b\tnomic-embed-text:latest\n"
    "@@SRV|whisper|ready|http://192.0.2.30:7871|2|0|Speech to text|\n"
    "@@SRV|tts|ready|http://192.0.2.30:7872|2|0|Voice|en_GB-jenny_dioco-medium\n"
    "@@SRV|image|ready|http://192.0.2.31:7870|6|0|Pictures|\n"
    "@@SRV|cinder|login|http://192.0.2.40:8090|4|0|Cinder dashboard login|\n"
    "@@SRV|other|unusable|http://192.0.2.31:8188|7|0|ComfyUI|\n@@DONE\n";

const char *detect_fake(int lan) { return lan ? FAKE_LAN : FAKE_LOCAL; }

int net_prefix(const char *ip, char *out, size_t cap)
{
    unsigned a, b, c, d = 0;
    int used = 0;
    out[0] = 0;
    if (sscanf(ip, "%3u.%3u.%3u%n", &a, &b, &c, &used) != 3) return -1;
    const char *rest = ip + used;
    if (*rest == '.') {
        int more = 0;
        if (sscanf(rest, ".%3u%n", &d, &more) != 1) return -1;
        rest += more;
    }
    if (*rest && strcmp(rest, "/24")) return -1;
    if (a > 255 || b > 255 || c > 255 || d > 255) return -1;
    int home = a == 10 || a == 127 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168);
    if (!home && !(cfg_test_mode && a == 192 && b == 0 && c == 2)) return -1;
    snprintf(out, cap, "%u.%u.%u", a, b, c);
    return 0;
}

void detect_script(const char *net, const char *skip, const char *extra, sbuf *out)
{
    sb_add(out, "if ! command -v python3 >/dev/null 2>&1; then\n"
                "  if command -v curl >/dev/null 2>&1 && curl -fsS -m 2 http://127.0.0.1:11434/api/version >/dev/null 2>&1; then echo '@@SRV|ollama|ready|http://127.0.0.1:11434|1|1|Ollama|'; fi\n"
                "  echo '@@NOPY'; echo '@@DONE'; exit 0\nfi\npython3 - ");
    shq(out, net);
    sb_add(out, " ");
    shq(out, skip);
    sb_add(out, " ");
    shq(out, extra);
    sb_addf(out, " <<'CINDER_SCAN_END'\n%sCINDER_SCAN_END\n", SCAN_PY);
}

static char *cut(char **p, char at)
{
    char *s = *p, *e = s ? strchr(s, at) : NULL;
    if (e) *e = 0;
    *p = e ? e + 1 : NULL;
    return s ? s : "";
}

static int url_safe(const char *u)
{
    if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) return 0;
    for (; *u; u++)
        if (!isalnum((unsigned char)*u) && !strchr(":/.-_[]", *u)) return 0;
    return 1;
}

int detect_parse(const char *text, server_list *out)
{
    static const char *kinds[] = {"ollama", "openai", "whisper", "tts", "image", "cinder", "other"}, *states[] = {"ready", "login", "unusable"};
    int done = 0;
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        char line[2400], *q = line;
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = nl ? nl + 1 : NULL;
        if (!strcmp(line, "@@DONE")) done = 1;
        if (strncmp(line, "@@SRV|", 6)) continue;
        q += 6;
        server s;
        memset(&s, 0, sizeof(s));
        s.kind = s.state = -1;
        const char *k = cut(&q, '|'), *st = cut(&q, '|');
        for (int i = 0; i < SV_COUNT; i++)
            if (!strcmp(k, kinds[i])) s.kind = i;
        for (int i = 0; i < 3; i++)
            if (!strcmp(st, states[i])) s.state = i;
        snprintf(s.url, sizeof(s.url), "%s", cut(&q, '|'));
        s.ms = atoi(cut(&q, '|'));
        s.local = atoi(cut(&q, '|'));
        snprintf(s.name, sizeof(s.name), "%s", cut(&q, '|'));
        snprintf(s.models, sizeof(s.models), "%s", q ? q : "");
        if (s.kind < 0 || s.state < 0 || !url_safe(s.url)) continue;
        for (char *m = s.models; *m; m++)
            if (*m != '\t' && (*m < 32 || *m > 126)) *m = '?';
        for (char *m = s.name; *m; m++)
            if (*m < 32 || *m > 126) *m = '?';
        int dup = 0;
        for (int i = 0; i < out->n; i++)
            if (!strcmp(out->s[i].url, s.url)) out->s[i] = s, dup = 1;
        if (dup) continue;
        server *ns = realloc(out->s, sizeof(server) * (size_t)(out->n + 1));
        if (!ns) return done;
        out->s = ns;
        out->s[out->n++] = s;
    }
    return done;
}

void detect_free(server_list *l)
{
    free(l->s);
    l->s = NULL, l->n = 0;
}

int server_fits(const server *s, int kind)
{
    if (s->state != ST_READY) return 0;
    switch (kind) {
    case PK_CHAT:
    case PK_VISION: return s->kind == SV_OLLAMA || s->kind == SV_OPENAI;
    case PK_STT: return s->kind == SV_WHISPER;
    case PK_TTS: return s->kind == SV_TTS;
    case PK_IMAGE: return s->kind == SV_IMAGE;
    }
    return 0;
}

static int nth(const char *list, char sep, int i, char *out, size_t cap)
{
    while (list && i-- > 0) list = strchr(list, sep), list = list ? list + 1 : NULL;
    out[0] = 0;
    if (!list || !*list) return 0;
    size_t n = strcspn(list, (char[]){sep, 0});
    if (n >= cap) n = cap - 1;
    memcpy(out, list, n);
    out[n] = 0;
    return n > 0;
}

int server_has_model(const server *s, const char *model)
{
    char m[160];
    size_t l = strlen(model);
    for (int i = 0; nth(s->models, '\t', i, m, sizeof(m)); i++)
        if (!strcmp(m, model) || (!strncmp(m, model, l) && !strcmp(m + l, ":latest"))) return 1;
    return 0;
}

static int has_any(const char *name, const char *const *words)
{
    for (; *words; words++)
        if (strcasestr(name, *words)) return 1;
    return 0;
}

int server_model(const server *s, const provider_list *pl, int kind, char *out, size_t cap)
{
    static const char *sees[] = {"vl", "vision", "llava", "moondream", "minicpm-v", "gemma3", NULL}, *skip[] = {"embed", "bge-", "rerank", "whisper", "tts", NULL};
    char m[160];
    const provider *p = provider_by_id(pl, "ollama-remote");
    if (p && s->kind == SV_OLLAMA)
        for (int i = 0; nth(p->models[kind], '|', i, m, sizeof(m)); i++)
            if (server_has_model(s, m)) return snprintf(out, cap, "%s", m), 1;
    for (int i = 0; nth(s->models, '\t', i, m, sizeof(m)); i++) {
        if (has_any(m, skip) || has_any(m, sees) != (kind == PK_VISION)) continue;
        return snprintf(out, cap, "%s", m), 1;
    }
    out[0] = 0;
    return 0;
}

const char *server_badge(const server *s) { return s->state == ST_READY ? "ready" : s->state == ST_LOGIN ? "asks for a login" : "not something Cinder can use"; }

const char *server_text(const server *s, char *out, size_t cap)
{
    int n = 0;
    for (const char *p = s->models; *p; p++) n += *p == '\t';
    n += s->models[0] != 0;
    const char *at = strstr(s->url, "//");
    at = at ? at + 2 : s->url;
    if (s->kind == SV_OLLAMA || s->kind == SV_OPENAI) snprintf(out, cap, "%s at %s, %d ms, %d model%s", s->name, at, s->ms, n, n == 1 ? "" : "s");
    else snprintf(out, cap, "%s at %s, %d ms", s->name, at, s->ms);
    return out;
}

int url_fix(int kind, const char *in, char *out, size_t cap)
{
    static const int ports[] = {11434, 11434, 7871, 7872, 7870, 0};
    while (*in == ' ') in++;
    if (strncmp(in, "http://", 7) && strncmp(in, "https://", 8)) snprintf(out, cap, "http://%s", in);
    else snprintf(out, cap, "%s", in);
    size_t n = strlen(out);
    while (n && (out[n - 1] == '/' || out[n - 1] == ' ')) out[--n] = 0;
    if (!url_safe(out)) return -1;
    char *host = strstr(out, "//") + 2;
    if (!*host || *host == ':' || *host == '/') return -1;
    if (!strncmp(out, "http://", 7) && kind < PK_HELPER && !strchr(host, ':') && !strchr(host, '/')) snprintf(out + n, cap - n, ":%d", ports[kind]);
    return 0;
}

static int host_add(ssh_host *out, int n, int cap, const char *name)
{
    if (strpbrk(name, "*?!") || *name == '-' || strlen(name) >= sizeof(out->name)) return n;
    for (const char *p = name; *p; p++)
        if (!isalnum((unsigned char)*p) && !strchr("._-@", *p)) return n;
    for (int i = 0; i < n; i++)
        if (!strcmp(out[i].name, name)) return n;
    if (n >= cap) return n;
    snprintf(out[n].name, sizeof(out[n].name), "%s", name);
    return n + 1;
}

int ssh_hosts_parse(const char *path, ssh_host *out, int cap, int depth)
{
    sbuf f = {0};
    int n = 0;
    if (depth > 4 || read_file(path, &f)) return 0;
    char *save = NULL;
    for (char *line = strtok_r(f.s, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *w = NULL, *key = strtok_r(line, " \t\r=", &w), *v;
        if (!key || *key == '#') continue;
        if (!strcasecmp(key, "Host"))
            while ((v = strtok_r(NULL, " \t\r\"", &w))) n = host_add(out, n, cap, v);
        else if (!strcasecmp(key, "Include"))
            while ((v = strtok_r(NULL, " \t\r\"", &w))) {
                char full[700];
                const char *home = getenv("HOME");
                const char *slash = strrchr(path, '/');
                if (*v == '/') snprintf(full, sizeof(full), "%s", v);
                else if (!strncmp(v, "~/", 2)) snprintf(full, sizeof(full), "%s/%s", home ? home : "", v + 2);
                else snprintf(full, sizeof(full), "%.*s/%s", slash ? (int)(slash - path) : 1, slash ? path : ".", v);
                glob_t g;
                if (glob(full, 0, NULL, &g)) continue;
                for (size_t i = 0; i < g.gl_pathc; i++) {
                    ssh_host more[64];
                    int m = ssh_hosts_parse(g.gl_pathv[i], more, 64, depth + 1);
                    for (int k = 0; k < m; k++) n = host_add(out, n, cap, more[k].name);
                }
                globfree(&g);
            }
    }
    sb_free(&f);
    return n;
}

int ssh_g_parse(const char *text, char *host, size_t hcap, char *user, size_t ucap, int *port, char *key, size_t kcap)
{
    int jump = 0;
    host[0] = user[0] = key[0] = 0, *port = 22;
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        char line[600], v[500];
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = nl ? nl + 1 : NULL;
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        snprintf(v, sizeof(v), "%s", sp + 1);
        if (!strcmp(line, "hostname")) snprintf(host, hcap, "%s", v);
        else if (!strcmp(line, "user")) snprintf(user, ucap, "%s", v);
        else if (!strcmp(line, "port")) *port = atoi(v);
        else if (!strcmp(line, "identityfile") && !key[0]) {
            const char *home = getenv("HOME");
            if (!strncmp(v, "~/", 2)) snprintf(key, kcap, "%s/%s", home ? home : "", v + 2);
            else snprintf(key, kcap, "%s", v);
        } else if ((!strcmp(line, "proxyjump") || !strcmp(line, "proxycommand")) && strcmp(v, "none")) jump = 1;
    }
    return !host[0] ? -1 : jump;
}
