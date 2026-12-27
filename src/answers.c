#define _DEFAULT_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "core.h"

static const char *SERVER_KEYS[] = {"chat_server", "vision_server", "stt_server", "tts_server", "image_server"};

static int from_probe(int f) { return f == F_RAM || f == F_VRAM || f == F_ROCM || f == F_VULKAN || f == F_FOUND; }

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    if (n > 1 && (*s == '"' || *s == '\'') && s[n - 1] == *s) s[n - 1] = 0, s++;
    return s;
}

static int put_answer(app *a, int f, const char *v, char *err, size_t cap)
{
    const field *d = &FIELDS[f];
    char num[16];
    if (from_probe(f)) return snprintf(err, cap, "%s comes from the machine check, leave it out", d->key), -1;
    if (strlen(v) >= VAL_CAP) return snprintf(err, cap, "%s is too long", d->key), -1;
    if (d->kind == K_BOOL) {
        int on = !strcasecmp(v, "yes") || !strcasecmp(v, "on") || !strcasecmp(v, "true") || !strcmp(v, "1");
        if (!on && strcasecmp(v, "no") && strcasecmp(v, "off") && strcasecmp(v, "false") && strcmp(v, "0")) return snprintf(err, cap, "%s takes yes or no, not %s", d->key, v), -1;
        cfg_set(&a->c, f, on ? "1" : "0");
    } else if (d->kind == K_CHOICE) {
        int i = choice_parse(d->choices, v);
        if (i < 0) return snprintf(err, cap, "%s takes one of: %s", d->key, d->choices), -1;
        snprintf(num, sizeof(num), "%d", i);
        cfg_set(&a->c, f, num);
    } else
        cfg_set(&a->c, f, v);
    a->given[f] = 1;
    if (f == F_ROCM_INSTALL) a->ack_rocm = 1;
    if (f == F_SUDOERS) a->ack_sudoers = 1;
    if (f == F_AUTO_UPDATE) a->ack_update = 1;
    return 0;
}

static int from_file(app *a, int f, const char *path, char *err, size_t cap)
{
    sbuf b = {0};
    if (read_file(path, &b)) return snprintf(err, cap, "cant read %s for %s", path, FIELDS[f].key), -1;
    b.s[strcspn(b.s, "\r\n")] = 0;
    int r = put_answer(a, f, b.s, err, cap);
    memset(b.s, 0, b.len);
    sb_free(&b);
    return r;
}

static int one_line(app *a, const char *key, const char *v, char *err, size_t cap)
{
    if (!strcmp(key, "trust_host")) return snprintf(a->trust, sizeof(a->trust), "%s", v), 0;
    for (int k = 0; k < MK_COUNT; k++)
        if (!strcmp(key, SERVER_KEYS[k])) {
            char url[VAL_CAP];
            if (url_fix(k, v, url, sizeof(url))) return snprintf(err, cap, "%s needs an address like http://192.0.2.30:11434", key), -1;
            cfg_set(&a->c, model_mode_field(k), "3");
            api_pick(&a->c, &a->providers, k, k <= PK_VISION ? "ollama-remote" : "cinder-services");
            cfg_set(&a->c, F_AU_CHAT + k, url);
            return 0;
        }
    int f = cfg_find(key);
    if (f >= 0) return put_answer(a, f, v, err, cap);
    size_t n = strlen(key);
    char base[64];
    if (n > 5 && n < sizeof(base) && !strcmp(key + n - 5, "_file")) {
        snprintf(base, sizeof(base), "%.*s", (int)(n - 5), key);
        f = cfg_find(base);
        if (f >= 0 && FIELDS[f].kind == K_SECRET) return from_file(a, f, v, err, cap);
    }
    return snprintf(err, cap, "there is no setting called %s", key), -1;
}

int answers_load(app *a, const char *path, char *err, size_t cap)
{
    err[0] = 0;
    if (path && *path) {
        sbuf b = {0};
        struct stat st;
        if (read_file(path, &b)) return snprintf(err, cap, "cant read %s", path), -1;
        int bad = 0, no = 0, secrets = 0;
        for (char *line = b.s; line && !bad;) {
            char *nl = strchr(line, '\n'), why[300] = "";
            if (nl) *nl = 0;
            char *s = trim(line);
            no++;
            if (*s && *s != '#') {
                char *eq = strchr(s, '=');
                if (!eq) snprintf(why, sizeof(why), "expected key=value"), bad = 1;
                else {
                    *eq = 0;
                    char *key = trim(s), *v = trim(eq + 1);
                    int f = cfg_find(key);
                    if (f >= 0 && FIELDS[f].kind == K_SECRET && *v) secrets = 1;
                    bad = one_line(a, key, v, why, sizeof(why)) != 0;
                }
                if (bad) snprintf(err, cap, "%s line %d: %s", path, no, why);
            }
            line = nl ? nl + 1 : NULL;
        }
        memset(b.s, 0, b.len);
        sb_free(&b);
        if (bad) return -1;
        if (secrets && !stat(path, &st) && (st.st_mode & 077)) fprintf(stderr, "note: %s holds secrets and other accounts can read it, run: chmod 600 %s\n", path, path);
    }
    for (int f = 0; f < F_COUNT; f++) {
        char name[80] = "CINDER_ANSWER_";
        size_t o = strlen(name);
        for (const char *p = FIELDS[f].key; *p && o < sizeof(name) - 1; p++) name[o++] = (char)toupper((unsigned char)*p);
        name[o] = 0;
        const char *v = getenv(name);
        if (!v || !*v) continue;
        char why[300];
        if (put_answer(a, f, v, why, sizeof(why))) return snprintf(err, cap, "%s: %s", name, why), -1;
        if (FIELDS[f].kind == K_SECRET) unsetenv(name);
    }
    ex_secrets_from(&a->ex, &a->c);
    return 0;
}

int answers_save(app *a, const char *path, char *err, size_t cap)
{
    const cfg *c = &a->c;
    sbuf b = {0};
    char item[200];
    int step = -1;
    sb_add(&b, "# Answers for cinder-installer. Use them with: sh install.sh --answers this-file --yes\n"
               "# Passwords and tokens are left empty on purpose. Fill them in here (then chmod 600 this file),\n"
               "# point to a file with name_file=/path, or set CINDER_ANSWER_NAME in the environment.\n");
    for (int f = 0; f < F_COUNT; f++) {
        const field *d = &FIELDS[f];
        int shown = field_shown(c, f) && d->help[0];
        if (from_probe(f) || !step_used(c, d->step)) continue;
        if (!shown && (d->help[0] || !strcmp(cfg_get(c, f), d->def))) continue;
        if (d->step != step) sb_addf(&b, "\n# %s\n", STEP_NAMES[d->step]), step = d->step;
        if (d->kind == K_SECRET) sb_addf(&b, "#%s=\n", d->key);
        else if (d->kind == K_CHOICE) sb_addf(&b, "%s=%s\n", d->key, choice_at(d->choices, cfg_int(c, f), item, sizeof(item)));
        else if (d->kind == K_BOOL) sb_addf(&b, "%s=%s\n", d->key, cfg_on(c, f) ? "yes" : "no");
        else sb_addf(&b, "%s=%s\n", d->key, cfg_get(c, f));
    }
    int r = write_file(path, b.s, 0600);
    sb_free(&b);
    if (r) snprintf(err, cap, "cant write %s", path);
    return r;
}
