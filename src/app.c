#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core.h"

static void state_dir(char *out, size_t cap)
{
    const char *x = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    if (x && *x) snprintf(out, cap, "%s/cinder-installer", x);
    else snprintf(out, cap, "%s/.local/state/cinder-installer", home && *home ? home : ".");
}

int app_init(app *a, int mode, const char *models_path)
{
    memset(a, 0, sizeof(*a));
    a->mode = mode;
    a->channel_arg = a->installer_arg = -1;
    cfg_test_mode = mode != EX_REAL;
    cfg_defaults(&a->c);
    if (mode == EX_TEST) {
        const char *t = getenv("TMPDIR");
        snprintf(a->test_dir, sizeof(a->test_dir), "%s/cinder-installer-test-XXXXXX", t && *t ? t : "/tmp");
        if (!mkdtemp(a->test_dir)) {
            fprintf(stderr, "cant make a temp folder for test mode\n");
            return -1;
        }
        snprintf(a->state_dir, sizeof(a->state_dir), "%s", a->test_dir);
        cfg_set(&a->c, F_USER, "example");
        a->fake_gpu = 1;
    } else {
        state_dir(a->state_dir, sizeof(a->state_dir));
        if (mkdirs(a->state_dir, 0700)) {
            fprintf(stderr, "cant make %s\n", a->state_dir);
            return -1;
        }
        chmod(a->state_dir, 0700);
    }
    snprintf(a->state_file, sizeof(a->state_file), "%s/state.env", a->state_dir);
    snprintf(a->models_path, sizeof(a->models_path), "%s", models_path);
    char err[300];
    if (models_load(models_path, &a->models, err, sizeof(err))) {
        fprintf(stderr, "%s\n", err);
        return -1;
    }
    char pp[600];
    snprintf(pp, sizeof(pp), "%s", models_path);
    char *sl = strrchr(pp, '/');
    if (sl) snprintf(sl + 1, sizeof(pp) - (size_t)(sl + 1 - pp), "providers.json");
    else snprintf(pp, sizeof(pp), "providers.json");
    if (providers_load(pp, &a->providers, err, sizeof(err))) {
        fprintf(stderr, "%s\n", err);
        return -1;
    }
    cfg_providers = &a->providers;
    static char shims[600];
    snprintf(shims, sizeof(shims), "%s", pp);
    char *sl2 = strrchr(shims, '/');
    if (sl2) snprintf(sl2 + 1, sizeof(shims) - (size_t)(sl2 + 1 - shims), "shims");
    else snprintf(shims, sizeof(shims), "shims");
    shim_dir = shims;
    ex_init(&a->ex, mode, a->state_dir);
    ex_log(&a->ex, "==== cinder-installer %s started (%s mode) ====", APP_VERSION, mode == EX_TEST ? "test" : mode == EX_DRY ? "dry-run" : "real");
    return 0;
}

void app_save(app *a)
{
    if (a->mode != EX_REAL && a->mode != EX_TEST) return;
    cfg_save(&a->c, a->state_file, a->step, a->done);
}

int app_resume(app *a)
{
    if (a->mode == EX_TEST || access(a->state_file, R_OK)) return 0;
    int r = cfg_load(&a->c, a->state_file, &a->step, a->done, sizeof(a->done)) == 0;
    app_channel_args(a);
    return r;
}

void app_channel_args(app *a)
{
    if (a->channel_arg >= 0) channel_set_global(&a->c, a->channel_arg);
    if (a->installer_arg >= 0) channel_set_installer(&a->c, a->installer_arg);
}

int app_has_state(const app *a) { return a->mode != EX_TEST && access(a->state_file, R_OK) == 0; }

static void fake_probe(app *a, sbuf *txt)
{
    const char *f = hw_fake(a->fake_gpu);
    if (!a->fake_xfce) {
        sb_add(txt, f);
        return;
    }
    const char *p = f;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) + 1 : strlen(p);
        if (!strncmp(p, "xfce=", 5)) sb_add(txt, "xfce=1\n");
        else sb_addn(txt, p, n);
        p += n;
    }
}

int app_probe(app *a, sbuf *out)
{
    ex_target(&a->ex, &a->c);
    ex_secrets_from(&a->ex, &a->c);
    a->have_hw = 0;
    sbuf txt = {0};
    if (a->mode == EX_TEST) {
        if (cfg_remote(&a->c)) ex_connect(&a->ex, NULL, out);
        sb_add(out, "[test] hardware below is made up, nothing was checked\n");
        fake_probe(a, &txt);
    } else {
        if (cfg_remote(&a->c) && !a->host_ok) {
            sb_add(out, "the host key of the other machine is not confirmed yet\n");
            sb_free(&txt);
            return -1;
        }
        if (cfg_remote(&a->c) && !a->ex.connected) {
            const char *pw = cfg_int(&a->c, F_AUTH) == 1 ? cfg_get(&a->c, F_SSH_PASS) : NULL;
            if (ex_connect(&a->ex, pw, out)) {
                sb_free(&txt);
                return -1;
            }
        }
        sbuf script = {0};
        char qp[VAL_CAP * 4];
        sb_addf(&script, "CINDER_PREFIX=%s\n", sh_quote(cfg_get(&a->c, F_PREFIX), qp, sizeof(qp)) ? qp : "''");
        sb_add(&script, hw_probe_script());
        int code = ex_run(&a->ex, script.s, 0, 1, NULL, &txt);
        sb_free(&script);
        if (code) {
            sb_addf(out, "the hardware check failed (exit %d)\n%s", code, txt.s ? txt.s : "");
            sb_free(&txt);
            return -1;
        }
    }
    int r = hw_parse(txt.s ? txt.s : "", &a->h);
    sb_free(&txt);
    if (r) {
        sb_add(out, "could not read the hardware check output\n");
        return -1;
    }
    char num[24];
    snprintf(num, sizeof(num), "%d", hw_profile(&a->h));
    cfg_set(&a->c, F_PROFILE, num);
    snprintf(num, sizeof(num), "%d", a->h.ram_mb);
    cfg_set(&a->c, F_RAM, num);
    if (!cfg_get(&a->c, F_LAN_IP)[0] && a->h.lan_ip[0]) cfg_set(&a->c, F_LAN_IP, a->h.lan_ip);
    snprintf(num, sizeof(num), "%d", a->h.vram_mb);
    cfg_set(&a->c, F_VRAM, num);
    cfg_set(&a->c, F_ROCM, a->h.rocm ? "1" : "0");
    cfg_set(&a->c, F_VULKAN, a->h.vulkan ? "1" : "0");
    cfg_set(&a->c, F_ROCM_INSTALL, hw_profile(&a->h) == P_AMD && !a->h.rocm && a->h.rocm_card && rocm_distro(&a->h, num, sizeof(num)) ? "1" : "0");
    a->ex.sudo = !strcmp(a->h.sudo, "root") ? SUDO_ROOT : !strcmp(a->h.sudo, "nopass") ? SUDO_NOPASS : !strcmp(a->h.sudo, "pass") ? SUDO_PASS : SUDO_NONE;
    a->have_hw = 1;
    return 0;
}

void app_after_switch(app *a, int code, sbuf *out)
{
    if (a->mode == EX_TEST) {
        if (a->fake_switch_fail) sb_add(out, "[test] simulated failure: the package install did not finish, XFCE is still missing\n");
        else a->fake_xfce = 1, sb_add(out, "[test] simulated success\n");
    } else if (code)
        sb_addf(out, "installing XFCE failed (exit %d), see the log above\n", code);
    if (a->mode == EX_DRY) {
        a->h.xfce = 1;
        sb_add(out, "[dry-run] nothing was installed, carrying on as if XFCE were there so you can see the rest of the plan\n");
    } else
        app_probe(a, out);
    char d[300];
    sb_addf(out, "%s\n", desk_text(&a->h, d, sizeof(d)));
    if (!desk_blocked(&a->c, &a->h)) sb_addf(out, "%s\n", login_hint(&a->h));
    else sb_add(out, "XFCE is still not there. Install the xfce4 packages for your system by hand, then press Check again.\n");
}

int app_switch_xfce(app *a, sbuf *out)
{
    task t;
    xfce_task(&a->c, &a->h, &t);
    ex_secrets_from(&a->ex, &a->c);
    int code = ex_run(&a->ex, t.script.s, 1, 0, cfg_get(&a->c, F_SUDO_PASS), out);
    sb_free(&t.script);
    sb_free(&t.does);
    app_after_switch(a, code, out);
    return desk_blocked(&a->c, &a->h) ? -1 : 0;
}

int app_test_token(app *a, char *msg, size_t cap)
{
    const char *tok = cfg_get(&a->c, F_DISCORD_TOKEN);
    char id[48];
    if (!token_check(tok, id, sizeof(id))) return snprintf(msg, cap, "that is not a bot token"), -1;
    if (a->mode == EX_TEST) return snprintf(msg, cap, "[test] would ask Discord who this token belongs to. Pretending it is a bot with id %s.", id), 0;
    ex_secret(&a->ex, tok);
    const char *argv[] = {"curl", "-sS", "-m", "15", "-H", "@-", "https://discord.com/api/v10/users/@me", NULL};
    sbuf hdr = {0};
    sb_addf(&hdr, "Authorization: Bot %s\n", tok);
    int fd = -1;
    int pid = ex_spawn(&a->ex, argv, hdr.s, hdr.len, 1, NULL, &fd);
    memset(hdr.s, 0, hdr.len);
    sb_free(&hdr);
    if (pid < 0) return snprintf(msg, cap, "could not run curl"), -1;
    job j = {0};
    j.pid = pid, j.out = fd;
    sbuf o = {0};
    while (!ex_poll(&a->ex, &j, &o)) usleep(20000);
    sb_free(&j.buf);
    const char *s = o.s ? o.s : "";
    const char *u = strstr(s, "\"username\"");
    if (j.code == 0 && u && (strstr(s, "\"bot\": true") || strstr(s, "\"bot\":true"))) {
        char name[64] = "";
        const char *q1 = strchr(u + 10, '"');
        const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
        if (q1 && q2 && q2 - q1 - 1 < (long)sizeof(name)) memcpy(name, q1 + 1, (size_t)(q2 - q1 - 1)), name[q2 - q1 - 1] = 0;
        snprintf(msg, cap, "works: the token belongs to the bot \"%s\"", name);
        sb_free(&o);
        return 0;
    }
    if (strstr(s, "401")) snprintf(msg, cap, "Discord says the token is wrong (401). Reset it in the developer portal.");
    else if (u) snprintf(msg, cap, "that token belongs to a user account, not a bot");
    else snprintf(msg, cap, "could not reach Discord (no internet?)");
    sb_free(&o);
    return -1;
}

int app_test_api(app *a, int kind, char *msg, size_t cap)
{
    const provider *p = provider_by_id(&a->providers, cfg_get(&a->c, F_AP_CHAT + kind));
    if (!p) return snprintf(msg, cap, "pick a provider first"), -1;
    const char *url = cfg_get(&a->c, F_AU_CHAT + kind);
    int kf = api_key_field(kind);
    const char *key = kf >= 0 && field_shown(&a->c, kf) ? cfg_get(&a->c, kf) : kind == PK_VISION && api_key_shown(&a->c, PK_CHAT) ? cfg_get(&a->c, F_AK_CHAT) : "";
    if (a->mode == EX_TEST) return snprintf(msg, cap, "[test] would ask %s%s from the target. Pretending it answered.", url, p->test), 0;
    ex_target(&a->ex, &a->c);
    ex_secret(&a->ex, key);
    sbuf s = {0}, out = {0};
    sb_add(&s, "U=");
    shq(&s, url);
    sb_add(&s, "\nK=");
    shq(&s, key);
    sbuf hdr = {0};
    api_curl_headers(p, &hdr);
    sb_addf(&s, "\nif [ -n \"$K\" ]; then printf '%s' \"$K\" | curl -s -m 10 -o /dev/null -w '%%{http_code}' -K - \"$U%s\"; else curl -s -m 10 -o /dev/null -w '%%{http_code}' \"$U%s\"; fi\n", hdr.s, p->test, p->test);
    sb_free(&hdr);
    int code = ex_run(&a->ex, s.s, 0, 1, NULL, &out);
    sb_free(&s);
    char got[8] = "000";
    if (out.s) {
        size_t n = strlen(out.s);
        while (n && (out.s[n - 1] == '\n' || out.s[n - 1] == ' ')) out.s[--n] = 0;
        if (n >= 3) snprintf(got, sizeof(got), "%s", out.s + n - 3);
    }
    sb_free(&out);
    if (code == 0 && !strcmp(got, "200")) return snprintf(msg, cap, "works: %s answered from the target", url), 0;
    if (!strcmp(got, "401") || !strcmp(got, "403")) return snprintf(msg, cap, "%s says the key is wrong (%s)", p->label, got), -1;
    if (!strcmp(got, "000")) return snprintf(msg, cap, "could not reach %s from the target", url), -1;
    return snprintf(msg, cap, "%s answered %s", url, got), -1;
}

void app_test_preview(app *a, sbuf *out)
{
    char prefix[VAL_CAP];
    resolve_prefix(&a->c, a->h.home, prefix, sizeof(prefix));
    sbuf env = {0}, red = {0};
    render_env(&a->c, prefix, &a->models, &env);
    ex_secrets_from(&a->ex, &a->c);
    redact(&a->ex, env.s, &red);
    if (a->mode == EX_TEST && a->test_dir[0]) {
        char path[700];
        snprintf(path, sizeof(path), "%s/cinder.env", a->test_dir);
        write_file(path, red.s, 0600);
        sb_addf(out, "Test mode wrote the config only here: %s (secrets shown as ****)\n\n", path);
    }
    sb_add(out, red.s);
    if (cfg_on(&a->c, F_BOT)) {
        sb_clear(&env);
        render_autoupdate(&a->c, prefix, &env);
        sb_addf(out, "\nauto-update.env:\n%s", env.s);
    }
    sb_free(&env);
    sb_free(&red);
}

int task_done(const app *a, const char *id)
{
    size_t n = strlen(id);
    const char *p = a->done;
    while ((p = strstr(p, id))) {
        if ((p == a->done || p[-1] == ',') && (p[n] == ',' || p[n] == 0)) return 1;
        p += n;
    }
    return 0;
}

void task_mark(app *a, const char *id)
{
    if (task_done(a, id)) return;
    size_t l = strlen(a->done);
    snprintf(a->done + l, sizeof(a->done) - l, "%s%s", l ? "," : "", id);
    app_save(a);
}

void app_free(app *a)
{
    ex_disconnect(&a->ex);
    ex_close(&a->ex);
    models_free(&a->models);
    cfg_providers = NULL;
    providers_free(&a->providers);
    memset(&a->c, 0, sizeof(a->c));
}

static int always_run(const char *id) { return !strcmp(id, "config") || !strcmp(id, "proxy") || !strcmp(id, "services") || !strcmp(id, "cleanup"); }

static void host_pattern(app *a, char *out, size_t cap)
{
    int port = cfg_int(&a->c, F_PORT);
    if (port && port != 22) snprintf(out, cap, "[%s]:%d", cfg_get(&a->c, F_HOST), port);
    else snprintf(out, cap, "%s", cfg_get(&a->c, F_HOST));
}

int app_hostkey(app *a, sbuf *fp)
{
    if (!cfg_remote(&a->c) || a->host_ok) return 0;
    if (a->mode == EX_TEST) {
        sb_addf(fp, "[test] made up keys for %s:\n256 SHA256:EXAMPLEexampleEXAMPLEexampleEXAMPLEexample00 %s (ED25519)\n", cfg_get(&a->c, F_HOST), cfg_get(&a->c, F_HOST));
        return 1;
    }
    ex_target(&a->ex, &a->c);
    char pat[400], home_kh[600], port[16];
    host_pattern(a, pat, sizeof(pat));
    const char *home = getenv("HOME");
    snprintf(home_kh, sizeof(home_kh), "%s/.ssh/known_hosts", home ? home : ".");
    const char *k1[] = {"ssh-keygen", "-F", pat, "-f", home_kh, NULL};
    const char *k2[] = {"ssh-keygen", "-F", pat, "-f", a->ex.known, NULL};
    sbuf o = {0};
    if (ex_local(&a->ex, k1, &o) == 0 || ex_local(&a->ex, k2, &o) == 0) {
        sb_free(&o);
        a->host_ok = 1;
        return 0;
    }
    sb_free(&o);
    snprintf(port, sizeof(port), "%d", cfg_int(&a->c, F_PORT) > 0 ? cfg_int(&a->c, F_PORT) : 22);
    const char *scan[] = {"ssh-keyscan", "-T", "10", "-p", port, cfg_get(&a->c, F_HOST), NULL};
    sbuf keys = {0};
    ex_local(&a->ex, scan, &keys);
    sbuf clean = {0};
    const char *p = keys.s ? keys.s : "";
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n && *p != '#') sb_addn(&clean, p, n), sb_add(&clean, "\n");
        p += n + (nl ? 1 : 0);
    }
    sb_free(&keys);
    if (!clean.s) {
        sb_addf(fp, "could not read the host keys of %s (is ssh running there on port %s?)\n", cfg_get(&a->c, F_HOST), port);
        return -1;
    }
    char scanf_path[700];
    snprintf(scanf_path, sizeof(scanf_path), "%s/scan", a->state_dir);
    write_file(scanf_path, clean.s, 0600);
    sb_free(&clean);
    const char *lf[] = {"ssh-keygen", "-lf", scanf_path, NULL};
    sb_addf(fp, "First time connecting to %s. Check these fingerprints with the machine's owner (ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub on it):\n", cfg_get(&a->c, F_HOST));
    ex_local(&a->ex, lf, fp);
    return 1;
}

int app_trust_host(app *a)
{
    if (a->mode == EX_TEST) return a->host_ok = 1, 0;
    char scanf_path[700];
    snprintf(scanf_path, sizeof(scanf_path), "%s/scan", a->state_dir);
    sbuf s = {0}, k = {0};
    if (read_file(scanf_path, &s)) return -1;
    read_file(a->ex.known, &k);
    if (k.s) sb_add(&k, "");
    sb_add(&k, s.s);
    int r = write_file(a->ex.known, k.s, 0600);
    unlink(scanf_path);
    sb_free(&s);
    sb_free(&k);
    if (!r) a->host_ok = 1;
    return r;
}

int app_check_sudo(app *a, char *msg, size_t cap)
{
    msg[0] = 0;
    if (a->mode != EX_REAL || a->ex.sudo != SUDO_PASS) return 0;
    const char *pw = cfg_get(&a->c, F_SUDO_PASS);
    if (!*pw) return snprintf(msg, cap, "sudo there wants a password"), -1;
    ex_secret(&a->ex, pw);
    sbuf o = {0};
    int code = ex_run(&a->ex, "true\n", 1, 1, pw, &o);
    sb_free(&o);
    if (code) return snprintf(msg, cap, "sudo did not take that password"), -1;
    return 0;
}

void runner_begin(app *a, runner *r, int verify)
{
    runner_free(r);
    memset(r, 0, sizeof(*r));
    r->verify = verify;
    ex_secrets_from(&a->ex, &a->c);
    if (verify) verify_build(&a->c, &a->models, &r->tl);
    else tasks_build(&a->c, &a->h, &a->models, &r->tl);
}

int runner_step(app *a, runner *r, sbuf *lines)
{
    if (r->finished || r->failed) return 1;
    if (!r->running) {
        while (r->cur < r->tl.n && !r->verify && a->mode == EX_REAL && task_done(a, r->tl.t[r->cur].id) && !always_run(r->tl.t[r->cur].id)) {
            sb_addf(lines, "== %s: already done, skipping\n", r->tl.t[r->cur].title);
            r->cur++;
        }
        if (r->cur >= r->tl.n) {
            r->finished = 1;
            if (!r->verify && a->mode == EX_REAL) {
                a->done[0] = 0;
                app_save(a);
            }
            if (r->verify) {
                sb_clear(&r->summary);
                if (a->mode == EX_REAL) r->fails = verify_parse(r->out.s ? r->out.s : "", &r->summary);
                else sb_add(&r->summary, a->mode == EX_TEST ? "Test mode: no checks ran. A real run checks every service, her Discord login, the Ollama models and the speech and picture services.\n" : "Dry run: no checks ran.\n"), r->fails = 0;
            }
            return 1;
        }
        task *t = &r->tl.t[r->cur];
        sb_addf(lines, "== %s\n", t->title);
        if (t->upload_src[0] && !r->verify) {
            sbuf o = {0};
            int u = ex_upload(&a->ex, t->upload_src, t->upload_dst, &o);
            if (o.s) sb_add(lines, o.s);
            sb_free(&o);
            if (u) {
                r->failed = 1;
                return 1;
            }
        }
        ex_start(&a->ex, &r->j, t->script.s, t->root, (t->readonly || r->verify) && a->mode == EX_REAL, cfg_get(&a->c, F_SUDO_PASS));
        r->running = 1;
    }
    size_t before = lines->len;
    int done = ex_poll(&a->ex, &r->j, lines);
    if (r->verify && lines->len > before) sb_addn(&r->out, lines->s + before, lines->len - before);
    if (!done) return 0;
    r->running = 0;
    if (r->j.code == 0) {
        if (!r->verify && a->mode == EX_REAL) task_mark(a, r->tl.t[r->cur].id);
        r->cur++;
    } else {
        sb_addf(lines, "!! %s failed (exit %d)\n", r->tl.t[r->cur].title, r->j.code);
        r->failed = 1;
    }
    sb_free(&r->j.buf);
    return 0;
}

void runner_retry(runner *r) { r->failed = 0; }

void runner_skip(runner *r)
{
    if (r->failed) r->failed = 0, r->cur++;
}

void runner_free(runner *r)
{
    tasks_free(&r->tl);
    sb_free(&r->j.buf);
    sb_free(&r->j.fake);
    sb_free(&r->out);
    sb_free(&r->summary);
}
