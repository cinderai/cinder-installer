#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
    char err[300];
    if (a->answers_out[0] && a->step >= S_REVIEW && answers_save(a, a->answers_out, err, sizeof(err))) ex_log(&a->ex, "%s", err);
    if (a->mode != EX_REAL && a->mode != EX_TEST) return;
    cfg_save(&a->c, a->state_file, a->step, a->done);
}

int app_resume(app *a)
{
    if (a->mode == EX_TEST || access(a->state_file, R_OK)) return 0;
    int r = cfg_load(&a->c, a->state_file, &a->step, a->done, sizeof(a->done)) == 0;
    if (!a->done[0]) cfg_set(&a->c, F_EXISTING, "0");
    app_channel_args(a);
    return r;
}

void app_channel_args(app *a)
{
    if (a->channel_arg >= 0) channel_set_global(&a->c, a->channel_arg);
    if (a->installer_arg >= 0) channel_set_installer(&a->c, a->installer_arg);
}

int app_has_state(const app *a) { return !a->answers[0] && a->mode != EX_TEST && access(a->state_file, R_OK) == 0; }

static void fake_probe(app *a, sbuf *txt)
{
    const char *f = hw_fake(a->fake_gpu), *old = getenv("CINDER_TEST_FOUND");
    sb_add(txt, "docker=1\ncompose=1\nuser_bus=1\n");
    if (old && *old) sb_addf(txt, "found=%s\nfound_user=cinder-bot\n", old);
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
    if (cfg_container(&a->c) && strcmp(a->h.sudo, "root") && !a->given[F_PREFIX] && !strcmp(cfg_get(&a->c, F_PREFIX), FIELDS[F_PREFIX].def)) cfg_set(&a->c, F_PREFIX, "~/cinder");
    snprintf(num, sizeof(num), "%d", hw_profile(&a->h));
    if (!a->given[F_PROFILE]) cfg_set(&a->c, F_PROFILE, num);
    int had = cfg_found(&a->c);
    cfg_set(&a->c, F_FOUND, a->h.found);
    if (a->h.found[0] && !cfg_container(&a->c)) {
        cfg_set(&a->c, F_PREFIX, a->h.found);
        cfg_set(&a->c, F_UNITS, a->h.old_user ? "1" : "0");
        if (a->h.found_user[0]) cfg_set(&a->c, F_SVC_USER, a->h.found_user);
        if (!had && a->done[0] && !a->given[F_EXISTING]) cfg_set(&a->c, F_EXISTING, "1");
    }
    if (cfg_container(&a->c)) {
        if (!a->h.nvidia && !a->given[F_PROFILE]) cfg_set(&a->c, F_PROFILE, "1");
        if (local_on(&a->c, MK_TTS) && !a->given[F_TTS]) cfg_set(&a->c, F_TTS, "0");
        if (local_on(&a->c, MK_IMAGE) && !a->given[F_IMAGE]) cfg_set(&a->c, F_IMAGE, "0");
    }
    snprintf(num, sizeof(num), "%d", a->h.ram_mb);
    cfg_set(&a->c, F_RAM, num);
    if (!cfg_get(&a->c, F_LAN_IP)[0] && a->h.lan_ip[0]) cfg_set(&a->c, F_LAN_IP, a->h.lan_ip);
    if (!cfg_get(&a->c, F_TIMEZONE)[0] && !a->given[F_TIMEZONE] && a->h.tz[0]) cfg_set(&a->c, F_TIMEZONE, a->h.tz);
    snprintf(num, sizeof(num), "%d", a->h.vram_mb);
    cfg_set(&a->c, F_VRAM, num);
    cfg_set(&a->c, F_ROCM, a->h.rocm ? "1" : "0");
    cfg_set(&a->c, F_VULKAN, a->h.vulkan ? "1" : "0");
    if (!a->given[F_ROCM_INSTALL]) cfg_set(&a->c, F_ROCM_INSTALL, hw_profile(&a->h) == P_AMD && !a->h.rocm && a->h.rocm_card && rocm_distro(&a->h, num, sizeof(num)) ? "1" : "0");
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
    if (cfg_container(&a->c)) render_container_env(&a->c, &a->models, &env);
    else render_env(&a->c, prefix, &a->models, &env);
    ex_secrets_from(&a->ex, &a->c);
    redact(&a->ex, env.s, &red);
    if (a->mode == EX_TEST && a->test_dir[0]) {
        char path[700];
        snprintf(path, sizeof(path), "%s/cinder.env", a->test_dir);
        write_file(path, red.s, 0600);
        sb_addf(out, "Test mode wrote the config only here: %s (secrets shown as ****)\n\n", path);
    }
    sb_add(out, red.s);
    if (cfg_on(&a->c, F_BOT) && !cfg_container(&a->c)) {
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
    detect_free(&a->found);
    memset(&a->c, 0, sizeof(a->c));
}

static int always_run(const char *id) { return !strcmp(id, "update") || !strncmp(id, "container", 9) || !strcmp(id, "config") || !strcmp(id, "proxy") || !strcmp(id, "services") || !strcmp(id, "cleanup"); }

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
        if (!r->verify && a->mode == EX_REAL) {
            if (!strcmp(r->tl.t[r->cur].id, "config") && !cfg_container(&a->c)) cfg_set(&a->c, F_FOUND, cfg_get(&a->c, F_PREFIX)), cfg_set(&a->c, F_EXISTING, "1");
            task_mark(a, r->tl.t[r->cur].id);
        }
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

void app_target_changed(app *a)
{
    ex_disconnect(&a->ex);
    a->have_hw = a->host_ok = a->scanned = a->lan_scanned = a->prefilled = 0;
    a->ex.connected = 0;
    cfg_set(&a->c, F_FOUND, "");
    detect_free(&a->found);
}

int app_scan_net(const app *a, char *out, size_t cap)
{
    const char *over = getenv("CINDER_SCAN_NET");
    return net_prefix(over && *over ? over : a->h.lan_ip, out, cap);
}

int app_scan(app *a, int lan, const char *extra, sbuf *out)
{
    char net[32] = "";
    int before = a->found.n;
    if (lan && app_scan_net(a, net, sizeof(net))) {
        sb_add(out, "that machine has no private /24 network to look at, so only the machine itself was checked\n");
        return -1;
    }
    sbuf txt = {0};
    int code = 0;
    if (a->mode == EX_TEST) {
        if (!extra || !*extra) sb_add(&txt, detect_fake(lan));
        else sb_add(&txt, "@@DONE\n");
    } else {
        sbuf script = {0};
        detect_script(net, a->h.lan_ip, extra ? extra : "", &script);
        void (*hook)(const char *) = ex_line_hook;
        ex_line_hook = NULL;
        code = ex_run(&a->ex, script.s, 0, 1, NULL, &txt);
        ex_line_hook = hook;
        sb_free(&script);
    }
    int ok = detect_parse(txt.s ? txt.s : "", &a->found) && code == 0;
    if (txt.s && strstr(txt.s, "@@NOPY")) sb_add(out, "python3 is not on that machine yet, so only a local Ollama was checked\n");
    else if (!ok) sb_add(out, "the search stopped early\n");
    sb_free(&txt);
    if (!extra || !*extra) {
        a->scanned = 1;
        if (lan) a->lan_scanned = 1;
    }
    return ok ? a->found.n - before : -1;
}

static void use_api(app *a, int kind, const char *provider_id, const char *url, const char *name)
{
    cfg_set(&a->c, model_mode_field(kind), "3");
    api_pick(&a->c, &a->providers, kind, provider_id);
    cfg_set(&a->c, F_AU_CHAT + kind, url);
    if (name && *name) cfg_set(&a->c, F_AM_CHAT + kind, name);
}

static void match_brain(app *a, int kind, const server *s, char *msg, size_t cap)
{
    int other = kind == PK_CHAT ? PK_VISION : PK_CHAT;
    char name[160] = "";
    if (!model_enabled(&a->c, other) || api_hosted(&a->c, other)) return;
    if (api_on(&a->c, other) && !strcmp(cfg_get(&a->c, F_AU_CHAT + other), cfg_get(&a->c, F_AU_CHAT + kind))) return;
    int have = s && server_model(s, &a->providers, other, name, sizeof(name));
    use_api(a, other, "ollama-remote", cfg_get(&a->c, F_AU_CHAT + kind), name);
    size_t n = strlen(msg);
    if (s && !have) snprintf(msg + n, cap - n, "%s%s uses the same Ollama. It has no fitting model yet, run there: ollama pull %s", n ? ". " : "", other == PK_VISION ? "Vision" : "Chat", cfg_get(&a->c, F_AM_CHAT + other));
    else snprintf(msg + n, cap - n, "%s%s uses the same Ollama", n ? ". " : "", other == PK_VISION ? "Vision" : "Chat");
}

int app_use_server(app *a, int kind, int idx, char *msg, size_t cap)
{
    msg[0] = 0;
    if (idx < 0 || idx >= a->found.n || !server_fits(&a->found.s[idx], kind)) return snprintf(msg, cap, "Cinder can't use that one here"), -1;
    const server *s = &a->found.s[idx];
    char name[160] = "", url[260];
    int brain = kind == PK_CHAT || kind == PK_VISION, have = brain && server_model(s, &a->providers, kind, name, sizeof(name));
    if (s->kind == SV_OPENAI) {
        if (!have) return snprintf(msg, cap, "that server lists no model that fits"), -1;
        snprintf(url, sizeof(url), "%s/v1", s->url);
        use_api(a, kind, "custom", url, name);
        return 0;
    }
    use_api(a, kind, brain ? "ollama-remote" : "cinder-services", s->url, name);
    if (brain && !have) snprintf(msg, cap, "It has no fitting model yet, run there: ollama pull %s", cfg_get(&a->c, F_AM_CHAT + kind));
    if (brain) match_brain(a, kind, s, msg, cap);
    return 0;
}

void app_use_local(app *a, int kind)
{
    int other = kind == PK_CHAT ? PK_VISION : PK_CHAT;
    cfg_set(&a->c, model_mode_field(kind), "0");
    if (kind > PK_VISION || !api_on(&a->c, other) || api_hosted(&a->c, other)) return;
    cfg_set(&a->c, model_mode_field(other), "0");
}

int app_use_url(app *a, int kind, const char *in, char *msg, size_t cap)
{
    char url[VAL_CAP];
    msg[0] = 0;
    if (url_fix(kind, in, url, sizeof(url))) return snprintf(msg, cap, "type an address like 192.0.2.30:11434 or http://ollama.example:11434"), -1;
    const char *host = strstr(url, "//") + 2;
    if (!strchr(host, '/') && !strncmp(url, "http://", 7)) {
        sbuf o = {0};
        app_scan(a, 0, host, &o);
        sb_free(&o);
        for (int i = 0; i < a->found.n; i++)
            if (!strcmp(a->found.s[i].url, url)) {
                if (server_fits(&a->found.s[i], kind)) return app_use_server(a, kind, i, msg, cap);
                return snprintf(msg, cap, "%s is %s, that does not fit this part", url, a->found.s[i].name), -1;
            }
    }
    int brain = kind == PK_CHAT || kind == PK_VISION;
    size_t n = strlen(url);
    if (brain && n > 3 && !strcmp(url + n - 3, "/v1")) {
        use_api(a, kind, "custom", url, "");
        snprintf(msg, cap, "Saved. Fill in the model name and the key if it needs one");
        return 0;
    }
    use_api(a, kind, brain ? "ollama-remote" : "cinder-services", url, "");
    if (a->mode != EX_TEST) snprintf(msg, cap, "Saved, but nothing answered there just now");
    if (brain) match_brain(a, kind, NULL, msg, cap);
    return 0;
}

int app_ssh_hosts(app *a, ssh_host *out, int cap)
{
    if (a->mode == EX_TEST) {
        if (cap < 2) return 0;
        snprintf(out[0].name, sizeof(out[0].name), "cinder-host.example");
        snprintf(out[1].name, sizeof(out[1].name), "gpu-box.example");
        return 2;
    }
    const char *home = getenv("HOME");
    char path[600];
    snprintf(path, sizeof(path), "%s/.ssh/config", home ? home : "");
    return ssh_hosts_parse(path, out, cap, 0);
}

int app_use_ssh(app *a, const char *name, char *msg, size_t cap)
{
    char host[256], user[64], key[512], num[16];
    int port = 22, jump = 0;
    msg[0] = 0;
    if (a->mode == EX_TEST) snprintf(host, sizeof(host), "%s", name), snprintf(user, sizeof(user), "example"), key[0] = 0;
    else {
        const char *argv[] = {"ssh", "-G", "--", name, NULL};
        sbuf o = {0};
        int code = ex_local(&a->ex, argv, &o);
        jump = code ? -1 : ssh_g_parse(o.s ? o.s : "", host, sizeof(host), user, sizeof(user), &port, key, sizeof(key));
        sb_free(&o);
    }
    if (jump < 0) return snprintf(msg, cap, "ssh could not read the settings for %s", name), -1;
    if (jump) return snprintf(msg, cap, "%s goes through a jump host, and the installer can't do that yet. Run it on that machine instead", name), -1;
    cfg_set(&a->c, F_TARGET, "1");
    cfg_set(&a->c, F_HOST, host);
    cfg_set(&a->c, F_USER, user);
    snprintf(num, sizeof(num), "%d", port);
    cfg_set(&a->c, F_PORT, num);
    cfg_set(&a->c, F_AUTH, "0");
    cfg_set(&a->c, F_KEY, key[0] && access(key, R_OK) == 0 ? key : "");
    app_target_changed(a);
    return 0;
}

int app_gate(app *a, int step, char *why, size_t cap, int *bad)
{
    const cfg *c = &a->c;
    int b = -1;
    if (!bad) bad = &b;
    *bad = -1;
    why[0] = 0;
    if (!step_used(c, step)) return 1;
    if (!cfg_check_step(c, step, why, cap, bad)) return 0;
    switch (step) {
    case S_TARGET:
        if (!a->have_hw) return snprintf(why, cap, "press Check the machine first"), 0;
        if (cfg_container(c)) {
            int e = cfg_int(c, F_ENGINE);
            if ((e == 1 && !a->h.docker) || (e == 2 && !a->h.podman) || (!a->h.docker && !a->h.podman)) return *bad = F_ENGINE, snprintf(why, cap, "%s is not installed here, install it first or pick another target", e == 1 ? "Docker" : e == 2 ? "Podman" : "neither Docker nor Podman"), 0;
            return 1;
        }
        if (a->ex.sudo == SUDO_PASS && !cfg_get(c, F_SUDO_PASS)[0] && a->mode == EX_REAL) return *bad = F_SUDO_PASS, snprintf(why, cap, "sudo there wants a password, fill it in"), 0;
        if (!cfg_updating(c) && field_shown(c, F_ROCM_INSTALL) && cfg_on(c, F_ROCM_INSTALL) && !a->ack_rocm) return *bad = F_ROCM_INSTALL, snprintf(why, cap, "confirm the ROCm install, or untick it to stay on Vulkan"), 0;
        break;
    case S_WHAT:
        if (desk_blocked(c, &a->h)) return *bad = F_DESKTOP, snprintf(why, cap, "her desktop needs XFCE: switch to XFCE or turn her desktop features off"), 0;
        if (field_shown(c, F_SUDOERS) && cfg_on(c, F_SUDOERS) && !a->ack_sudoers) return *bad = F_SUDOERS, snprintf(why, cap, "confirm the sudo rule (or turn it off)"), 0;
        break;
    case S_MODELS:
        for (int k = 0; k < MK_COUNT; k++) {
            int mode = cfg_int(c, model_mode_field(k));
            const char *v = cfg_get(c, model_value_field(k));
            if (!model_enabled(c, k)) continue;
            if (cfg_container(c) && (mode == MM_PATH || ((k == MK_TTS || k == MK_IMAGE) && local_on(c, k)))) return *bad = model_mode_field(k), snprintf(why, cap, "%s can't run inside the container, point it at a server or turn it off", k == MK_TTS ? "her voice" : k == MK_IMAGE ? "the picture model" : "a model file"), 0;
            if (mode == MM_PATH && (v[0] != '/' || !envval_ok(v) || strchr(v, ' '))) return *bad = model_mode_field(k), snprintf(why, cap, "a model path needs to be an absolute path with no spaces"), 0;
            if ((mode == MM_DEFAULT || mode == MM_PRESET) && !model_pick(&a->models, c, k)) return *bad = model_mode_field(k), snprintf(why, cap, "pick something for every part"), 0;
        }
        break;
    case S_CHANNEL:
        if (cfg_on(c, F_BOT) && cfg_on(c, F_AUTO_UPDATE) && channel_of(c, CP_BOT) != CH_STABLE && !a->ack_update) return *bad = F_AUTO_UPDATE, snprintf(why, cap, "confirm auto-update on a %s channel, or turn it off", channel_name(channel_of(c, CP_BOT))), 0;
        break;
    }
    return 1;
}

const char *app_part_text(app *a, int kind, char *out, size_t cap)
{
    const cfg *c = &a->c;
    out[0] = 0;
    if (kind == PK_HELPER ? !api_on(c, kind) : !model_enabled(c, kind)) return snprintf(out, cap, "off"), out;
    if (api_on(c, kind)) {
        const provider *p = provider_by_id(&a->providers, cfg_get(c, F_AP_CHAT + kind));
        const char *u = cfg_get(c, F_AU_CHAT + kind), *at = strstr(u, "//"), *m = cfg_get(c, F_AM_CHAT + kind);
        int own = p && (!strcmp(p->id, "ollama-remote") || !strcmp(p->id, "cinder-services"));
        if (own) snprintf(out, cap, "%s%s%s", at ? at + 2 : u, m[0] ? ", " : "", m);
        else snprintf(out, cap, "%s%s%s", p ? p->label : "?", m[0] ? ", " : "", m);
        return out;
    }
    if (cfg_int(c, model_mode_field(kind)) == MM_PATH) return snprintf(out, cap, "%s", cfg_get(c, model_value_field(kind))), out;
    const model *m = model_pick(&a->models, c, kind);
    if (m) snprintf(out, cap, "install %s, %d MB", m->label, m->size_mb);
    else snprintf(out, cap, "nothing fits here, pick a server or turn it off");
    return out;
}

void app_impact(app *a, char *out, size_t cap)
{
    int need = 0, disk = 0, on_cpu = be_llm(&a->c) == B_CPU;
    fit_need(&a->c, &a->models, &need, &disk);
    int n = snprintf(out, cap, "With these picks: about %d MB of downloads and installs, about %d MB of %s at the busiest moment", disk, need, on_cpu ? "RAM" : "VRAM");
    if (a->have_hw) n += snprintf(out + n, cap - (size_t)n, " (this machine: %d MB free, %d MB %s)", a->h.disk_mb, on_cpu ? a->h.ram_mb : a->h.vram_mb, on_cpu ? "RAM" : "VRAM");
    snprintf(out + n, cap - (size_t)n, ".");
}

static void lines_with(sbuf *out, const char *p, const char *lead)
{
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        sb_addf(out, "%s%.*s\n", lead, (int)(nl ? nl - p : (long)strlen(p)), p);
        p = nl ? nl + 1 : p + strlen(p);
    }
}

void app_review_text(app *a, sbuf *out)
{
    runner r = {0};
    runner_begin(a, &r, 0);
    sb_addf(out, "\nHere is what %s will do on %s:\n", cfg_updating(&a->c) ? "the update" : "the install", cfg_remote(&a->c) ? cfg_get(&a->c, F_HOST) : "this machine");
    for (int i = 0; i < r.tl.n; i++) {
        sb_addf(out, "\n#%d. %s%s\n", i + 1, r.tl.t[i].title, r.tl.t[i].root ? " (as root)" : "");
        lines_with(out, r.tl.t[i].does.s, "   - ");
    }
    runner_free(&r);
    if (cfg_updating(&a->c)) {
        sb_add(out, "\nYour cinder.env, logins, keys, models and her memories are not touched.\n");
        return;
    }
    sbuf sum = {0};
    api_summary(&a->c, &a->providers, &sum);
    sb_addf(out, "\n#Local or API:\n%s", sum.s);
    sb_clear(&sum);
    channel_summary(&a->c, &sum);
    sb_addf(out, "\n#Channels:\n%s", sum.s);
    sb_free(&sum);
    char w[600];
    if (channel_warning(&a->c, w, sizeof(w))) sb_addf(out, "!%s\n", w);
    if (a->mode != EX_REAL) {
        sb_add(out, "\nThe config it would write:\n");
        app_test_preview(a, out);
    }
    sb_add(out, "\nNothing is removed. An existing cinder.env is backed up before it is replaced.\n");
}

void app_done_text(app *a, sbuf *out)
{
    const cfg *c = &a->c;
    char url[VAL_CAP + 64], id[48] = "", inv[300];
    if (cfg_updating(c)) {
        sb_add(out, a->mode == EX_REAL ? "Cinder is up to date. Her dashboard address, logins and settings are the same as before.\n" : "A real run would have updated Cinder and kept every setting.\n");
    } else if (cfg_container(c)) {
        sb_addf(out, "She runs in a container. From %s/cinder:\n"
                     "  sh container/run.sh logs      follow her log\n  sh container/run.sh update    get the newest version\n  sh container/run.sh stop      stop her, she keeps her memory\n"
                     "Her settings are in %s/cinder/container/cinder.env. Run sh container/run.sh after a change.\n"
                     "The dashboard is on 127.0.0.1:8088 and wants a login proxy in front, cinder/docs/DEPLOY-NOTES.md shows one.\n"
                     "To change her name, channels and tools from a file, make a cinder.toml in her data volume: docker exec cinder entrypoint.sh config init (write podman for Podman), then see cinder/docs/CUSTOMIZE.md.\n", cfg_get(c, F_PREFIX), cfg_get(c, F_PREFIX));
    } else if (cfg_on(c, F_BOT)) {
        sb_addf(out, "Dashboard: %s\n", public_url(c, url, sizeof(url)));
        int l = cfg_int(c, F_LOGIN);
        if (l == L_PASSWORD) sb_addf(out, "  log in as %s with the dashboard password\n", cfg_get(c, F_DASH_USER));
        else if (l == L_SSO) sb_add(out, "  sign in with your provider, only the listed emails get in\n");
        else if (l == L_CF_ACCESS) sb_add(out, "  Cloudflare Access asks for your email first\n");
        if (cfg_int(c, F_ACCESS) == A_LOCAL) {
            if (cfg_remote(c)) sb_addf(out, "  it only listens on the target itself, from here use: ssh -L %s:127.0.0.1:%s %s@%s\n", cfg_get(c, F_PROXY_PORT), cfg_get(c, F_PROXY_PORT), cfg_get(c, F_USER), cfg_get(c, F_HOST));
            else if (!strcmp(a->h.display, "none")) sb_addf(out, "  it only listens on this machine, from your own computer use: ssh -L %s:127.0.0.1:%s %s@%s\n", cfg_get(c, F_PROXY_PORT), cfg_get(c, F_PROXY_PORT), a->h.user, a->h.lan_ip[0] ? a->h.lan_ip : "<this server>");
        }
        if (token_check(cfg_get(c, F_DISCORD_TOKEN), id, sizeof(id))) {
            invite_url(id, inv, sizeof(inv));
            sb_addf(out, "Invite her to your server: %s\n", inv);
        } else
            sb_add(out, "Invite her: Discord developer portal > your app > OAuth2 > URL generator (scopes bot + applications.commands)\n");
        sb_add(out, "Next steps:\n  - in the developer portal turn on the Message Content and Server Members intents\n  - say hi to her in your server\n");
        if (cfg_on(c, F_BROWSER)) sb_add(out, "  - Brave: brave://extensions > Developer mode > Load unpacked > the browser folder in the install folder, the bridge token is CINDER_BRIDGE_TOKEN in cinder.env\n");
        if (cfg_cpu(c) && local_on(c, MK_CHAT)) sb_add(out, "  - CPU only: her first reply after a while takes longer while the model loads\n");
        if (cfg_on(c, F_AUTO_UPDATE)) sb_addf(out, "  - auto-update is on: every %d minutes it looks for new versions of every part, the bot on %s (sh <install folder>/updater/cinder-update.sh --status shows what it sees)\n", au_minutes(c), channel_name(channel_of(c, CP_BOT)));
        else sb_add(out, "  - auto-update is off. To update her, run the installer again and pick Update\n");
        {
            const char *p = cfg_get(c, F_PREFIX), *who = cfg_user_units(c) ? "" : cfg_run_user(c);
            char sudo[100] = "";
            if (who[0]) snprintf(sudo, sizeof(sudo), "sudo -u %s ", who);
            sb_addf(out, "  - to keep her name, channels and tools in a file you can edit, make a cinder.toml: %ssh -c 'cd %s/cs && CINDER_ROOT=%s/app CINDER_UI=%s/cs/ui LD_LIBRARY_PATH=%s/cs ./cinder config init --env %s/cinder.env'. A setting in cinder.env wins over that file. Ideas are in cinder/docs/CUSTOMIZE.md\n",
                    sudo, p, p, p, p, p);
        }
    }
    if (channel_of(c, CP_INSTALLER) != CH_STABLE) sb_addf(out, "Installer channel: %s, sh install.sh --prebuilt --channel %s fetches that build next time.\n", channel_label(channel_of(c, CP_INSTALLER)), channel_name(channel_of(c, CP_INSTALLER)));
    if (a->mode == EX_TEST) {
        runner r = {0};
        runner_begin(a, &r, 0);
        sb_add(out, "\n!TEST MODE: nothing was changed. A real run would have:\n");
        for (int i = 0; i < r.tl.n; i++) {
            sb_addf(out, "  %d. %s\n", i + 1, r.tl.t[i].title);
            lines_with(out, r.tl.t[i].does.s, "     - ");
        }
        runner_free(&r);
        sb_addf(out, "Test files are in %s (delete it whenever you like).\n", a->test_dir);
    } else
        sb_addf(out, "Log: %s/install.log\n", a->state_dir);
}

static void prefill_server(app *a, int kind, const char *url)
{
    int here = !strncmp(url, "http://127.0.0.1", 16) || !strncmp(url, "http://localhost", 16);
    cfg_set(&a->c, model_mode_field(kind), here || !*url ? "0" : "3");
    if (here || !*url) return;
    api_pick(&a->c, &a->providers, kind, kind <= PK_VISION ? "ollama-remote" : "cinder-services");
    cfg_set(&a->c, F_AU_CHAT + kind, url);
}

static void prefill_model(app *a, int kind, const char *name)
{
    if (api_on(&a->c, kind)) {
        cfg_set(&a->c, F_AM_CHAT + kind, name);
        return;
    }
    for (int i = 0; i < a->models.n; i++)
        if (model_kind(a->models.m[i].kind) == kind && !strcmp(a->models.m[i].name, name)) {
            cfg_set(&a->c, model_mode_field(kind), "2");
            cfg_set(&a->c, model_value_field(kind), a->models.m[i].id);
        }
}

static void prefill_env(app *a, const char *k, const char *v)
{
    static const struct {
        const char *k;
        int f;
    } same[] = {{"WEB_PORT", F_WEB_PORT}, {"WEB_OWNER_USER", F_DASH_USER}, {"ALLOWED_GUILD_ID", F_GUILD_ID}, {"OWNER_ID", F_OWNER_ID}, {"CINDER_BRIDGE_PORT", F_BRIDGE_PORT}, {"WHISPER_HOTWORDS", F_BOT_NAME}, {"BOT_NAME", F_BOT_NAME}, {"OWNER_NAME", F_OWNER_NAME}, {"BOT_TIMEZONE", F_TIMEZONE}};
    static const char *brains[] = {"LLM", "VISION", "WHISPER", "TTS", "IMAGE", "HELPER"};
    if (!*v) return;
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++)
        if (!strcmp(k, same[i].k)) cfg_set(&a->c, same[i].f, v);
    if (!strcmp(k, "CHANNELS_ONLY")) cfg_set(&a->c, F_TALK_WHERE, "1"), cfg_set(&a->c, F_TALK_CHANNELS, v);
    if (!strcmp(k, "TOOLS_OFF")) {
        char num[8];
        snprintf(num, sizeof(num), "%d", tools_off_preset(v));
        cfg_set(&a->c, F_TOOLS, num);
    }
    if (!strcmp(k, "OLLAMA_URL")) prefill_server(a, PK_CHAT, v), prefill_server(a, PK_VISION, v);
    if (!strcmp(k, "WHISPER_URL")) prefill_server(a, PK_STT, v);
    if (!strcmp(k, "TTS_URL")) prefill_server(a, PK_TTS, v);
    if (!strcmp(k, "IMAGE_URL")) prefill_server(a, PK_IMAGE, v);
    if (!strcmp(k, "LOCAL_MODEL")) prefill_model(a, PK_CHAT, v);
    if (!strcmp(k, "VISION_MODEL")) prefill_model(a, PK_VISION, v);
    int off = !strcasecmp(v, "off") || !strcmp(v, "0") || !strcasecmp(v, "no") || !strcasecmp(v, "false");
    if (!strcmp(k, "CINDER_BRIDGE")) cfg_set(&a->c, F_BROWSER, off ? "0" : "1");
    if (!strcmp(k, "CINDER_AVATAR")) cfg_set(&a->c, F_AVATAR, off ? "0" : "1");
    for (int i = 0; i < PK_COUNT; i++) {
        size_t n = strlen(brains[i]);
        if (strncmp(k, brains[i], n) || k[n] != '_') continue;
        if (!strcmp(k + n, "_PROVIDER") && provider_by_id(&a->providers, v)) {
            if (i < MK_COUNT) cfg_set(&a->c, model_mode_field(i), "3");
            api_pick(&a->c, &a->providers, i, v);
        } else if (!api_hosted(&a->c, i)) continue;
        else if (!strcmp(k + n, "_BASE_URL")) cfg_set(&a->c, F_AU_CHAT + i, v);
        else if (!strcmp(k + n, "_MODEL")) cfg_set(&a->c, F_AM_CHAT + i, v);
        else if (!strcmp(k, "TTS_VOICE")) cfg_set(&a->c, F_AV_TTS, v);
    }
}

void prefill_parse(app *a, const char *text)
{
    static const struct {
        const char *unit;
        int f;
    } units[] = {{"cinder-whisper", F_STT}, {"cinder-tts", F_TTS}, {"cinder-image", F_IMAGE}, {"cinder-desktop", F_DESKTOP}};
    int saw = 0;
    for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); i++) {
        char want[64];
        snprintf(want, sizeof(want), "@@UNIT|%s\n", units[i].unit);
        if (strstr(text, want)) cfg_set(&a->c, units[i].f, "1");
        else if (strstr(text, "@@UNIT|cinder-bot\n")) cfg_set(&a->c, units[i].f, "0");
    }
    if (strstr(text, "@@UNIT|cinder-tunnel\n")) cfg_set(&a->c, F_ACCESS, "0"), saw = 1;
    if (strstr(text, "@@UNIT|cinder-oauth2\n")) cfg_set(&a->c, F_LOGIN, "1");
    else if (strstr(text, "@@LOGIN|password\n")) cfg_set(&a->c, F_LOGIN, "0");
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        char line[700];
        snprintf(line, sizeof(line), "%.*s", (int)(nl ? nl - p : (long)strlen(p)), p);
        p = nl ? nl + 1 : NULL;
        char *eq = strchr(line, '=');
        if (!strncmp(line, "@@ENV|", 6) && eq) {
            *eq = 0;
            int kind = !strcmp(line + 6, "WHISPER_URL") ? F_STT : !strcmp(line + 6, "TTS_URL") ? F_TTS : !strcmp(line + 6, "IMAGE_URL") ? F_IMAGE : -1;
            if (kind >= 0 && strncmp(eq + 1, "http://127.0.0.1", 16)) cfg_set(&a->c, kind, "1");
            prefill_env(a, line + 6, eq + 1);
        } else if (!strncmp(line, "@@SITE|", 7)) {
            char *at = strstr(line, "//"), *colon = at ? strrchr(at, ':') : NULL;
            if (!colon) continue;
            int port = atoi(colon + 1), here = !strncmp(at, "//127.0.0.1", 11);
            char num[16];
            snprintf(num, sizeof(num), "%d", port);
            if (port > 0) cfg_set(&a->c, F_PROXY_PORT, num);
            if (!saw) cfg_set(&a->c, F_ACCESS, here ? "2" : "1");
            if (!here) cfg_set(&a->c, F_HTTPS, !strncmp(line + 7, "https", 5) ? "1" : "0");
        }
    }
}

int app_prefill(app *a)
{
    if (a->prefilled || a->mode == EX_TEST || !cfg_found(&a->c) || cfg_updating(&a->c) || a->answers[0] || a->done[0]) return 0;
    sbuf s = {0}, out = {0};
    sb_add(&s, "P=");
    shq(&s, a->h.found);
    sb_add(&s, "\n[ -r \"$P/cinder.env\" ] || exit 5\n"
               "sed -n -e '/_API_KEY=/d' -e 's/^\\(WEB_PORT\\|WEB_OWNER_USER\\|ALLOWED_GUILD_ID\\|OWNER_ID\\|OLLAMA_URL\\|LOCAL_MODEL\\|VISION_MODEL\\|WHISPER_URL\\|TTS_URL\\|IMAGE_URL\\|CINDER_BRIDGE\\|CINDER_AVATAR\\|CINDER_BRIDGE_PORT\\|WHISPER_HOTWORDS\\|BOT_NAME\\|OWNER_NAME\\|BOT_TIMEZONE\\|CHANNELS_ONLY\\|TOOLS_OFF\\|TTS_VOICE\\)=/@@ENV|&/p' "
               "-e 's/^\\(LLM\\|VISION\\|WHISPER\\|TTS\\|IMAGE\\|HELPER\\)_\\(PROVIDER\\|BASE_URL\\|MODEL\\)=/@@ENV|&/p' \"$P/cinder.env\"\n"
               "for u in /etc/systemd/system/cinder-*.service \"$HOME\"/.config/systemd/user/cinder-*.service; do [ -f \"$u\" ] && echo \"@@UNIT|$(basename \"$u\" .service)\"; done\n"
               "sed -n 's/^\\(https\\{0,1\\}:.*\\) {$/@@SITE|\\1/p' \"$P/proxy/Caddyfile\" 2>/dev/null | head -n1\n"
               "if grep -q 'basic_\\{0,1\\}auth' \"$P/proxy/Caddyfile\" 2>/dev/null; then echo '@@LOGIN|password'; fi\nexit 0\n");
    void (*hook)(const char *) = ex_line_hook;
    ex_line_hook = NULL;
    int code = ex_run(&a->ex, s.s, 1, 1, cfg_get(&a->c, F_SUDO_PASS), &out);
    ex_line_hook = hook;
    if (!code) prefill_parse(a, out.s ? out.s : ""), a->prefilled = 1;
    sb_free(&s);
    sb_free(&out);
    return code ? -1 : 0;
}
