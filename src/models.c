#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"

const char *MK_NAMES[MK_COUNT] = {"chat", "vision", "stt", "tts", "image"};

typedef struct {
    const char *p, *err;
} jp;

static void ws(jp *j)
{
    while (*j->p && isspace((unsigned char)*j->p)) j->p++;
}

static int jstr(jp *j, char *out, size_t cap)
{
    ws(j);
    if (*j->p != '"') return j->err = "expected a string", 0;
    j->p++;
    size_t o = 0;
    while (*j->p && *j->p != '"') {
        char ch = *j->p++;
        if (ch == '\\') {
            char e = *j->p++;
            if (e == 'n') ch = '\n';
            else if (e == 't') ch = '\t';
            else if (e == 'u') {
                unsigned v = 0;
                for (int i = 0; i < 4; i++) {
                    char h = *j->p++;
                    if (!isxdigit((unsigned char)h)) return j->err = "bad \\u escape", 0;
                    v = v * 16 + (unsigned)(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
                }
                ch = v < 128 ? (char)v : '?';
            } else if (e) ch = e;
            else return j->err = "string ends early", 0;
        }
        if (out && o + 1 < cap) out[o++] = ch;
    }
    if (*j->p != '"') return j->err = "string never ends", 0;
    j->p++;
    if (out) out[o < cap ? o : cap - 1] = 0;
    return 1;
}

static int jskip(jp *j, int depth);

static int jscalar(jp *j, char *out, size_t cap)
{
    ws(j);
    if (*j->p == '"') return jstr(j, out, cap);
    const char *s = j->p;
    while (*j->p && (isalnum((unsigned char)*j->p) || *j->p == '-' || *j->p == '.' || *j->p == '+')) j->p++;
    if (j->p == s) return j->err = "expected a value", 0;
    size_t n = (size_t)(j->p - s);
    if (out) {
        if (n >= cap) n = cap - 1;
        memcpy(out, s, n);
        out[n] = 0;
    }
    return 1;
}

static int jskip(jp *j, int depth)
{
    if (depth > 32) return j->err = "nested too deep", 0;
    ws(j);
    char open = *j->p;
    if (open != '{' && open != '[') return jscalar(j, NULL, 0);
    char close = open == '{' ? '}' : ']';
    j->p++;
    ws(j);
    if (*j->p == close) return j->p++, 1;
    for (;;) {
        if (open == '{') {
            if (!jstr(j, NULL, 0)) return 0;
            ws(j);
            if (*j->p++ != ':') return j->err = "expected :", 0;
        }
        if (!jskip(j, depth + 1)) return 0;
        ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == close) return j->p++, 1;
        return j->err = "expected , or end", 0;
    }
}

static int truthy(const char *v) { return !strcmp(v, "true") || !strcmp(v, "1"); }

static int jmodel(jp *j, model *m)
{
    memset(m, 0, sizeof(*m));
    ws(j);
    if (*j->p != '{') return j->err = "each model must be an object", 0;
    j->p++;
    ws(j);
    if (*j->p == '}') return j->p++, 1;
    for (;;) {
        char key[32], val[400];
        if (!jstr(j, key, sizeof(key))) return 0;
        ws(j);
        if (*j->p++ != ':') return j->err = "expected :", 0;
        ws(j);
        if (*j->p == '{' || *j->p == '[') {
            if (!jskip(j, 1)) return 0;
            val[0] = 0;
        } else if (!jscalar(j, val, sizeof(val)))
            return 0;
        if (!strcmp(key, "id")) snprintf(m->id, sizeof(m->id), "%s", val);
        else if (!strcmp(key, "kind")) snprintf(m->kind, sizeof(m->kind), "%s", val);
        else if (!strcmp(key, "source")) snprintf(m->source, sizeof(m->source), "%s", val);
        else if (!strcmp(key, "name")) snprintf(m->name, sizeof(m->name), "%s", val);
        else if (!strcmp(key, "label")) snprintf(m->label, sizeof(m->label), "%s", val);
        else if (!strcmp(key, "url")) snprintf(m->url, sizeof(m->url), "%s", val);
        else if (!strcmp(key, "note")) snprintf(m->note, sizeof(m->note), "%s", val);
        else if (!strcmp(key, "size_mb")) m->size_mb = atoi(val);
        else if (!strcmp(key, "vram_mb")) m->vram_mb = atoi(val);
        else if (!strcmp(key, "ram_mb")) m->ram_mb = atoi(val);
        else if (!strcmp(key, "default")) m->def = truthy(val);
        else if (!strcmp(key, "cpu_ok")) m->cpu_ok = truthy(val);
        else if (!strcmp(key, "cpu_default")) m->cpu_def = truthy(val);
        else if (!strcmp(key, "gguf")) m->gguf = truthy(val);
        else if (!strcmp(key, "steps")) m->steps = atoi(val);
        else if (!strcmp(key, "cfg_scale")) m->cfg_scale = atof(val);
        ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == '}') return j->p++, 1;
        return j->err = "expected , or }", 0;
    }
}

static int safe_name(const char *s)
{
    if (!*s) return 0;
    for (; *s; s++)
        if (!(isalnum((unsigned char)*s) || strchr("._-:/+", *s))) return 0;
    return 1;
}

static int header_ok(const char *s)
{
    const char *colon = strchr(s, ':');
    if (!colon || colon == s || strlen(s) > 60) return 0;
    for (; *s; s++)
        if (!(isalnum((unsigned char)*s) || strchr(" ._-:", *s))) return 0;
    return 1;
}

static int safe_url(const char *s)
{
    if (strncmp(s, "https://", 8)) return 0;
    for (; *s; s++)
        if ((unsigned char)*s <= 32 || strchr("'\"`$\\;&|<>(){}", *s)) return 0;
    return 1;
}

int models_parse(const char *json, model_list *out, char *err, size_t cap)
{
    memset(out, 0, sizeof(*out));
    jp j = {json, NULL};
    ws(&j);
    if (*j.p != '{') return snprintf(err, cap, "models.json must be an object"), -1;
    j.p++;
    int cap_m = 0, found = 0;
    for (;;) {
        ws(&j);
        if (*j.p == '}') {
            j.p++;
            break;
        }
        char key[32];
        if (!jstr(&j, key, sizeof(key))) break;
        ws(&j);
        if (*j.p++ != ':') {
            j.err = "expected :";
            break;
        }
        ws(&j);
        if (!strcmp(key, "models") && *j.p == '[') {
            found = 1;
            j.p++;
            ws(&j);
            if (*j.p == ']') j.p++;
            else
                for (;;) {
                    if (out->n == cap_m) {
                        cap_m = cap_m ? cap_m * 2 : 16;
                        model *nm = realloc(out->m, sizeof(model) * (size_t)cap_m);
                        if (!nm) {
                            j.err = "out of memory";
                            break;
                        }
                        out->m = nm;
                    }
                    if (!jmodel(&j, &out->m[out->n])) break;
                    out->n++;
                    ws(&j);
                    if (*j.p == ',') {
                        j.p++;
                        continue;
                    }
                    if (*j.p == ']') {
                        j.p++;
                        break;
                    }
                    j.err = "expected , or ]";
                    break;
                }
            if (j.err) break;
        } else if (!jskip(&j, 1))
            break;
        ws(&j);
        if (*j.p == ',') j.p++;
    }
    if (!j.err && !found) j.err = "no \"models\" list";
    if (j.err) {
        snprintf(err, cap, "models.json: %s near byte %d", j.err, (int)(j.p - json));
        models_free(out);
        return -1;
    }
    for (int i = 0; i < out->n; i++) {
        model *m = &out->m[i];
        const char *why = NULL;
        if (!m->id[0]) why = "missing id";
        else if (model_kind(m->kind) < 0) why = "unknown kind";
        else if (!safe_name(m->name)) why = "name has odd characters";
        else if (m->url[0] && !safe_url(m->url)) why = "url must be plain https";
        else if (strcmp(m->source, "ollama") && strcmp(m->source, "whisper") && strcmp(m->source, "piper") && strcmp(m->source, "file")) why = "source must be ollama, whisper, piper or file";
        else if ((!strcmp(m->source, "piper") || !strcmp(m->source, "file")) && !m->url[0]) why = "needs a url";
        if (why) {
            snprintf(err, cap, "models.json: model %d (%s): %s", i + 1, m->id[0] ? m->id : "?", why);
            models_free(out);
            return -1;
        }
        if (!m->label[0]) snprintf(m->label, sizeof(m->label), "%s", m->name);
    }
    for (int k = 0; k < MK_COUNT; k++)
        if (model_count(out, k) && !model_default(out, k)) {
            snprintf(err, cap, "models.json: no default for %s", MK_NAMES[k]);
            models_free(out);
            return -1;
        }
    err[0] = 0;
    return 0;
}

int models_load(const char *path, model_list *out, char *err, size_t cap)
{
    sbuf b = {0};
    if (read_file(path, &b)) {
        snprintf(err, cap, "cant read %s", path);
        memset(out, 0, sizeof(*out));
        return -1;
    }
    int r = models_parse(b.s, out, err, cap);
    sb_free(&b);
    return r;
}

void models_free(model_list *l)
{
    free(l->m);
    l->m = NULL, l->n = 0;
}

int model_kind(const char *kind)
{
    for (int k = 0; k < MK_COUNT; k++)
        if (!strcmp(kind, MK_NAMES[k])) return k;
    return -1;
}

const model *model_default(const model_list *l, int kind)
{
    const model *first = NULL;
    for (int i = 0; i < l->n; i++) {
        if (model_kind(l->m[i].kind) != kind) continue;
        if (l->m[i].def) return &l->m[i];
        if (!first) first = &l->m[i];
    }
    return first;
}

const model *model_by_id(const model_list *l, const char *id)
{
    for (int i = 0; i < l->n; i++)
        if (!strcmp(l->m[i].id, id)) return &l->m[i];
    return NULL;
}

int model_count(const model_list *l, int kind)
{
    int n = 0;
    for (int i = 0; i < l->n; i++) n += model_kind(l->m[i].kind) == kind;
    return n;
}

const model *model_nth(const model_list *l, int kind, int n)
{
    for (int i = 0; i < l->n; i++)
        if (model_kind(l->m[i].kind) == kind && n-- == 0) return &l->m[i];
    return NULL;
}

int model_mode_field(int kind) { return F_M_CHAT_MODE + kind * 2; }
int model_value_field(int kind) { return F_M_CHAT + kind * 2; }

const model *model_default_for(const model_list *l, int kind, int cpu, int ram_mb)
{
    if (!cpu) return model_default(l, kind);
    const model *pick = NULL, *small = NULL;
    for (int i = 0; i < l->n; i++) {
        const model *m = &l->m[i];
        if (model_kind(m->kind) != kind || !m->cpu_ok) continue;
        if (!small || m->ram_mb < small->ram_mb) small = m;
        if (m->cpu_def && (!ram_mb || m->ram_mb <= ram_mb * 6 / 10)) return m;
        if (ram_mb && m->ram_mb <= ram_mb * 6 / 10 && (!pick || m->ram_mb > pick->ram_mb)) pick = m;
    }
    return pick ? pick : small;
}

int model_usable(const model *m, int kind, int be)
{
    if (kind == MK_IMAGE && be == B_CUDA && m->gguf) return 0;
    if (kind == MK_STT && (be == B_VULKAN || be == B_ROCM) && !strncmp(m->name, "distil", 6)) return 0;
    if (be == B_CPU && !m->cpu_ok) return 0;
    return 1;
}

int kind_be(const cfg *c, int kind)
{
    if (kind == MK_CHAT || kind == MK_VISION) return be_llm(c);
    if (kind == MK_STT) return be_stt(c);
    if (kind == MK_IMAGE) return be_img(c);
    return B_CPU;
}

const model *model_default_be(const model_list *l, int kind, int be, int ram_mb, int vram_mb)
{
    const model *def = model_default(l, kind), *best = NULL;
    if (be == B_CUDA) {
        if (def && model_usable(def, kind, be)) return def;
        for (int i = 0; i < l->n; i++)
            if (model_kind(l->m[i].kind) == kind && model_usable(&l->m[i], kind, be)) return &l->m[i];
        return NULL;
    }
    if (be == B_CPU || vram_mb <= 0) {
        const model *m = model_default_for(l, kind, 1, ram_mb);
        return m && model_usable(m, kind, be == B_CPU ? B_CPU : be) ? m : NULL;
    }
    if (def && model_usable(def, kind, be) && def->vram_mb <= vram_mb) return def;
    for (int i = 0; i < l->n; i++) {
        const model *m = &l->m[i];
        if (model_kind(m->kind) != kind || !model_usable(m, kind, be) || m->vram_mb > vram_mb) continue;
        if (!best || m->vram_mb > best->vram_mb) best = m;
    }
    return best ? best : model_default_for(l, kind, 1, ram_mb);
}

const char *model_fit(const model *m, int kind, int be, int ram_mb, int vram_mb, int *level)
{
    *level = 0;
    if (kind == MK_IMAGE && be == B_CUDA && m->gguf) return *level = 2, "needs stable-diffusion.cpp (AMD, Intel or CPU)";
    if (kind == MK_STT && (be == B_VULKAN || be == B_ROCM) && !strncmp(m->name, "distil", 6)) return *level = 2, "not available for whisper.cpp";
    if (be == B_CPU && !m->cpu_ok) return *level = 2, "too slow without a GPU";
    if (ram_mb && m->ram_mb > ram_mb) return *level = 2, "not enough RAM";
    if (be != B_CPU && vram_mb && m->vram_mb > vram_mb) return *level = be == B_CUDA ? 2 : 1, be == B_CUDA ? "too big for the GPU" : "bigger than the GPU, partly on the CPU";
    if (be == B_CPU && m->vram_mb >= 4500) return *level = 1, "slow on a CPU";
    if (be == B_CPU && ram_mb && m->ram_mb > ram_mb * 6 / 10) return *level = 1, "tight on RAM";
    return "fits";
}

const model *model_pick(const model_list *l, const cfg *c, int kind)
{
    int mode = cfg_int(c, model_mode_field(kind));
    if (mode == MM_PATH) return NULL;
    if (mode == MM_PRESET) {
        const model *m = model_by_id(l, cfg_get(c, model_value_field(kind)));
        if (m && model_kind(m->kind) == kind && model_usable(m, kind, kind_be(c, kind))) return m;
    }
    return model_default_be(l, kind, kind_be(c, kind), cfg_int(c, F_RAM), cfg_int(c, F_VRAM));
}

int model_enabled(const cfg *c, int kind)
{
    switch (kind) {
    case MK_CHAT:
    case MK_VISION: return cfg_on(c, F_OLLAMA);
    case MK_STT: return cfg_on(c, F_STT);
    case MK_TTS: return cfg_on(c, F_TTS);
    case MK_IMAGE: return cfg_on(c, F_IMAGE);
    }
    return 0;
}

const char *PK_NAMES[PK_COUNT] = {"chat", "vision", "stt", "tts", "image", "helper"};
const provider_list *cfg_providers;

static int pk_kind(const char *k)
{
    for (int i = 0; i < PK_COUNT; i++)
        if (!strcmp(k, PK_NAMES[i])) return i;
    return -1;
}

static int jstrlist(jp *j, char *out, size_t cap, const char *sep)
{
    ws(j);
    if (*j->p != '[') return j->err = "expected a list", 0;
    j->p++;
    out[0] = 0;
    ws(j);
    if (*j->p == ']') return j->p++, 1;
    for (;;) {
        char v[300];
        if (!jstr(j, v, sizeof(v))) return 0;
        size_t o = strlen(out);
        snprintf(out + o, cap > o ? cap - o : 0, "%s%s", o ? sep : "", v);
        ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == ']') return j->p++, 1;
        return j->err = "expected , or ]", 0;
    }
}

static int jkindmap(jp *j, provider *p, int lists)
{
    ws(j);
    if (*j->p != '{') return j->err = "expected an object", 0;
    j->p++;
    ws(j);
    if (*j->p == '}') return j->p++, 1;
    for (;;) {
        char k[32];
        if (!jstr(j, k, sizeof(k))) return 0;
        ws(j);
        if (*j->p++ != ':') return j->err = "expected :", 0;
        int kind = pk_kind(k);
        if (lists) {
            char tmp[300];
            if (!jstrlist(j, kind >= 0 ? p->models[kind] : tmp, 300, "|")) return 0;
        } else {
            char v[32];
            if (!jscalar(j, v, sizeof(v))) return 0;
            if (kind >= 0) p->port[kind] = atoi(v);
        }
        ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == '}') return j->p++, 1;
        return j->err = "expected , or }", 0;
    }
}

static int jprovider(jp *j, provider *p)
{
    memset(p, 0, sizeof(*p));
    ws(j);
    if (*j->p != '{') return j->err = "each provider must be an object", 0;
    j->p++;
    for (;;) {
        ws(j);
        if (*j->p == '}') return j->p++, 1;
        char key[32];
        if (!jstr(j, key, sizeof(key))) return 0;
        ws(j);
        if (*j->p++ != ':') return j->err = "expected :", 0;
        int kind = pk_kind(key);
        char v[300];
        if (!strcmp(key, "models")) {
            if (!jkindmap(j, p, 1)) return 0;
        } else if (!strcmp(key, "ports")) {
            if (!jkindmap(j, p, 0)) return 0;
        } else if (!strcmp(key, "loses")) {
            if (!jstrlist(j, p->loses, sizeof(p->loses), "\n")) return 0;
        } else if (!strcmp(key, "gains")) {
            if (!jstrlist(j, p->gains, sizeof(p->gains), "\n")) return 0;
        } else {
            ws(j);
            if (*j->p == '{' || *j->p == '[') {
                if (!jskip(j, 1)) return 0;
            } else if (!jscalar(j, v, sizeof(v)))
                return 0;
            else if (kind >= 0)
                p->cap[kind] = !strcmp(v, "ok") ? CAP_OK : !strcmp(v, "soon") ? CAP_SOON : CAP_NO;
            else if (!strcmp(key, "id")) snprintf(p->id, sizeof(p->id), "%s", v);
            else if (!strcmp(key, "label")) snprintf(p->label, sizeof(p->label), "%s", v);
            else if (!strcmp(key, "base_url")) snprintf(p->base, sizeof(p->base), "%s", v);
            else if (!strcmp(key, "key")) snprintf(p->key, sizeof(p->key), "%s", v);
            else if (!strcmp(key, "test_path")) snprintf(p->test, sizeof(p->test), "%s", v);
            else if (!strcmp(key, "auth")) snprintf(p->auth, sizeof(p->auth), "%s", v);
            else if (!strcmp(key, "extra_header")) snprintf(p->extra, sizeof(p->extra), "%s", v);
        }
        ws(j);
        if (*j->p == ',') j->p++;
    }
}

int providers_parse(const char *json, provider_list *out, char *err, size_t cap)
{
    memset(out, 0, sizeof(*out));
    jp j = {json, NULL};
    ws(&j);
    if (*j.p != '{') return snprintf(err, cap, "providers.json must be an object"), -1;
    j.p++;
    int capn = 0, found = 0;
    while (!j.err) {
        ws(&j);
        if (*j.p == '}') break;
        char key[32];
        if (!jstr(&j, key, sizeof(key))) break;
        ws(&j);
        if (*j.p++ != ':') {
            j.err = "expected :";
            break;
        }
        ws(&j);
        if (!strcmp(key, "providers") && *j.p == '[') {
            found = 1;
            j.p++;
            for (;;) {
                ws(&j);
                if (*j.p == ']') {
                    j.p++;
                    break;
                }
                if (out->n == capn) {
                    capn = capn ? capn * 2 : 16;
                    provider *np = realloc(out->p, sizeof(provider) * (size_t)capn);
                    if (!np) {
                        j.err = "out of memory";
                        break;
                    }
                    out->p = np;
                }
                if (!jprovider(&j, &out->p[out->n])) break;
                out->n++;
                ws(&j);
                if (*j.p == ',') j.p++;
            }
        } else if (!strcmp(key, "hosted_loses")) {
            if (!jstrlist(&j, out->hosted_loses, sizeof(out->hosted_loses), "\n")) break;
        } else if (!jskip(&j, 1))
            break;
        ws(&j);
        if (*j.p == ',') j.p++;
    }
    if (!j.err && !found) j.err = "no \"providers\" list";
    for (int i = 0; !j.err && i < out->n; i++) {
        provider *p = &out->p[i];
        if (!p->id[0] || !safe_name(p->id)) j.err = "a provider has a missing or odd id";
        else if (p->auth[0] && !safe_name(p->auth)) j.err = "a provider has an odd auth header";
        else if (p->extra[0] && !header_ok(p->extra)) j.err = "a provider has an odd extra header";
        else if (strncmp(p->base, "http://", 7) && strncmp(p->base, "https://", 8)) j.err = "base_url must be http or https";
        else
            for (const char *q = p->base; *q; q++)
                if ((unsigned char)*q <= 32 || strchr("'\"`$\\;&|<>(){}", *q)) j.err = "base_url has odd characters";
    }
    if (j.err) {
        snprintf(err, cap, "providers.json: %s", j.err);
        providers_free(out);
        return -1;
    }
    err[0] = 0;
    return 0;
}

int providers_load(const char *path, provider_list *out, char *err, size_t cap)
{
    sbuf b = {0};
    if (read_file(path, &b)) {
        snprintf(err, cap, "cant read %s", path);
        memset(out, 0, sizeof(*out));
        return -1;
    }
    int r = providers_parse(b.s, out, err, cap);
    sb_free(&b);
    return r;
}

void providers_free(provider_list *l)
{
    free(l->p);
    l->p = NULL, l->n = 0;
}

const provider *provider_by_id(const provider_list *l, const char *id)
{
    for (int i = 0; l && i < l->n; i++)
        if (!strcmp(l->p[i].id, id)) return &l->p[i];
    return NULL;
}

const provider *provider_first(const provider_list *l, int kind)
{
    for (int i = 0; l && i < l->n; i++)
        if (l->p[i].cap[kind] == CAP_OK) return &l->p[i];
    return NULL;
}

int api_on(const cfg *c, int kind)
{
    if (kind == PK_HELPER) return cfg_get(c, F_AP_HELPER)[0] != 0;
    return model_enabled(c, kind) && cfg_int(c, model_mode_field(kind)) == MM_API;
}

int local_on(const cfg *c, int kind)
{
    if (!model_enabled(c, kind) || api_on(c, kind)) return 0;
    return 1;
}

int api_hosted(const cfg *c, int kind)
{
    if (kind < 0 || kind >= PK_COUNT || !api_on(c, kind)) return 0;
    const provider *p = provider_by_id(cfg_providers, cfg_get(c, F_AP_CHAT + kind));
    if (!p) return 0;
    if (kind >= PK_STT && kind <= PK_IMAGE) return !p->port[kind];
    return strcmp(p->id, "ollama-remote") != 0;
}

int api_key_shown(const cfg *c, int kind)
{
    if (!cfg_on(c, F_BOT) || !api_hosted(c, kind)) return 0;
    const provider *p = provider_by_id(cfg_providers, cfg_get(c, F_AP_CHAT + kind));
    if (!p || !strcmp(p->key, "none")) return 0;
    return kind != PK_VISION || !api_hosted(c, PK_CHAT) || strcmp(cfg_get(c, F_AP_CHAT), cfg_get(c, F_AP_VISION)) || strcmp(cfg_get(c, F_AU_CHAT), cfg_get(c, F_AU_VISION));
}

void api_curl_headers(const provider *p, sbuf *out)
{
    sb_addf(out, "header = \"%s: %s%%s\"\\n", p->auth[0] ? p->auth : "Authorization", p->auth[0] ? "" : "Bearer ");
    if (p->extra[0]) sb_addf(out, "header = \"%s\"\\n", p->extra);
}

int api_key_field(int kind)
{
    if (kind == PK_HELPER) return F_DEEPSEEK;
    if (kind == PK_CHAT) return F_AK_CHAT;
    if (kind == PK_VISION) return F_AK_VISION;
    if (kind >= PK_STT && kind <= PK_IMAGE) return F_AK_STT + kind - PK_STT;
    return -1;
}

void api_pick(cfg *c, const provider_list *l, int kind, const char *id)
{
    const provider *p = provider_by_id(l, id);
    cfg_set(c, F_AP_CHAT + kind, p ? p->id : "");
    if (!p) return;
    char url[400], first[160] = "";
    if (p->port[kind]) snprintf(url, sizeof(url), "%s:%d", p->base, p->port[kind]);
    else snprintf(url, sizeof(url), "%s", p->base);
    if ((kind == PK_CHAT || kind == PK_VISION) && api_on(c, kind == PK_CHAT ? PK_VISION : PK_CHAT) && !strcmp(cfg_get(c, F_AP_CHAT + (kind == PK_CHAT ? PK_VISION : PK_CHAT)), p->id))
        snprintf(url, sizeof(url), "%s", cfg_get(c, F_AU_CHAT + (kind == PK_CHAT ? PK_VISION : PK_CHAT)));
    cfg_set(c, F_AU_CHAT + kind, url);
    const char *m = !p->models[kind][0] && kind == PK_HELPER ? p->models[PK_CHAT] : p->models[kind], *bar = strchr(m, '|');
    size_t n = bar ? (size_t)(bar - m) : strlen(m);
    if (n >= sizeof(first)) n = sizeof(first) - 1;
    memcpy(first, m, n);
    first[n] = 0;
    cfg_set(c, F_AM_CHAT + kind, first);
}

static int url_ok(const char *u)
{
    if (strncmp(u, "http://", 7) && strncmp(u, "https://", 8)) return 0;
    for (; *u; u++)
        if ((unsigned char)*u <= 32 || strchr("'\"`$\\;&|<>(){}", *u)) return 0;
    return 1;
}

int api_check(const cfg *c, const provider_list *l, int kind, char *err, size_t cap)
{
    err[0] = 0;
    if (!api_on(c, kind)) return 1;
    const provider *p = provider_by_id(l, cfg_get(c, F_AP_CHAT + kind));
    if (!p) return snprintf(err, cap, "pick a provider"), 0;
    if (p->cap[kind] == CAP_SOON) return snprintf(err, cap, "%s for %s is coming soon, Cinder cannot use it yet (see docs/provider-support.md)", p->label, PK_NAMES[kind]), 0;
    if (p->cap[kind] != CAP_OK) return snprintf(err, cap, "%s has no API for %s", p->label, PK_NAMES[kind]), 0;
    if (!url_ok(cfg_get(c, F_AU_CHAT + kind))) return snprintf(err, cap, "the address needs to start with http:// or https:// and have no spaces"), 0;
    const char *m = cfg_get(c, F_AM_CHAT + kind);
    if ((kind == PK_CHAT || kind == PK_VISION) && !*m) return snprintf(err, cap, "needs a model name"), 0;
    if (*m && !safe_name(m)) return snprintf(err, cap, "the model name has odd characters"), 0;
    if (kind >= PK_STT && kind <= PK_IMAGE && !p->port[kind] && !*m) return snprintf(err, cap, "needs a model name"), 0;
    if (kind == PK_HELPER && strcmp(p->id, "deepseek") && !*m) return snprintf(err, cap, "needs a model name"), 0;
    int kf = api_key_field(kind);
    if (!strcmp(p->key, "required") && kf >= 0 && !cfg_get(c, kf)[0] && !cfg_test_mode && !cfg_found(c) && (kind != PK_VISION || api_key_shown(c, kind))) return snprintf(err, cap, "needs the %s API key", p->label), 0;
    if (kind == PK_TTS && !p->port[kind] && strcmp(p->id, "openai") && !cfg_get(c, F_AV_TTS)[0]) return snprintf(err, cap, "needs a voice name"), 0;
    return 1;
}

void api_summary(const cfg *c, const provider_list *l, sbuf *out)
{
    static const char *names[PK_COUNT] = {"Chat", "Vision", "Speech to text", "Voice", "Pictures", "Helper for hard questions"};
    int any_api = 0;
    sbuf loses = {0}, gains = {0};
    for (int k = 0; k < PK_COUNT; k++) {
        int on = k == PK_HELPER ? api_on(c, k) : model_enabled(c, k);
        const provider *p = api_on(c, k) ? provider_by_id(l, cfg_get(c, F_AP_CHAT + k)) : NULL;
        if (!on) sb_addf(out, "  %-26s off\n", names[k]);
        else if (p) {
            any_api = 1;
            sb_addf(out, "  %-26s API: %s (%s)\n", names[k], p->label, cfg_get(c, F_AU_CHAT + k));
            if (p->loses[0] && (!loses.s || !strstr(loses.s, p->loses))) sb_addf(&loses, "%s\n", p->loses);
            if (p->gains[0] && (!gains.s || !strstr(gains.s, p->gains))) sb_addf(&gains, "%s\n", p->gains);
        } else
            sb_addf(out, "  %-26s local\n", names[k]);
    }
    if (any_api) {
        if (loses.s) sb_addf(out, "What changes:\n%s", loses.s);
        if (gains.s) sb_addf(out, "What you gain:\n%s", gains.s);
    } else
        sb_add(out, "Everything runs on the target, nothing leaves it except Discord itself.\n");
    sb_free(&loses);
    sb_free(&gains);
}
