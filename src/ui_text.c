#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "core.h"

#define BACK (-2)
#define QUIT (-3)

static int eof_seen, color;

static const char *RED = "", *AMBER = "", *ERRC = "", *DIM = "", *OFF = "";

static void colors_init(void)
{
    const char *nc = getenv("NO_COLOR"), *term = getenv("TERM");
    color = isatty(1) && !(nc && *nc) && !(term && !strcmp(term, "dumb"));
    if (!color) return;
    RED = "\033[1;31m", AMBER = "\033[33m", ERRC = "\033[1;37;41m", DIM = "\033[2m", OFF = "\033[0m";
}

static void warn(const char *fmt, const char *s) { printf("%s", AMBER), printf(fmt, s), printf("%s", OFF); }
static void errline(const char *s) { printf("  %s ERROR %s %s\n", ERRC, OFF, s); }

static int ask_line(const char *prompt, char *buf, size_t cap, int hidden)
{
    printf("%s", prompt);
    fflush(stdout);
    struct termios old, quiet;
    int tty = hidden && isatty(0) && tcgetattr(0, &old) == 0;
    if (tty) {
        quiet = old;
        quiet.c_lflag &= (tcflag_t)~ECHO;
        tcsetattr(0, TCSANOW, &quiet);
    }
    char *r = fgets(buf, (int)cap, stdin);
    if (tty) {
        tcsetattr(0, TCSANOW, &old);
        printf("\n");
    }
    if (!r) {
        eof_seen = 1;
        buf[0] = 0;
        return QUIT;
    }
    buf[strcspn(buf, "\r\n")] = 0;
    if (!strcmp(buf, "<")) return BACK;
    if (!strcmp(buf, "q") || !strcmp(buf, "quit")) return QUIT;
    return 0;
}

static int yes(const char *prompt, int def)
{
    char b[16];
    char p[600];
    snprintf(p, sizeof(p), "%s [%s] ", prompt, def ? "Y/n" : "y/N");
    for (;;) {
        int r = ask_line(p, b, sizeof(b), 0);
        if (r == QUIT) return eof_seen ? 0 : -1;
        if (!b[0]) return def;
        if (b[0] == 'y' || b[0] == 'Y') return 1;
        if (b[0] == 'n' || b[0] == 'N') return 0;
    }
}

static void banner(app *a)
{
    if (a->mode == EX_TEST) printf("\n%s=========== TEST MODE: nothing is installed, changed or downloaded ===========%s\n", AMBER, OFF);
    else if (a->mode == EX_DRY) printf("\n%s=========== DRY RUN: commands are printed, not run ===========%s\n", AMBER, OFF);
}

static void bullets(const char *p, const char *lead)
{
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        printf("%s%.*s\n", lead, (int)(nl ? nl - p : (long)strlen(p)), p);
        p = nl ? nl + 1 : p + strlen(p);
    }
}

static int ask_field(app *a, int f)
{
    const field *d = &FIELDS[f];
    char buf[VAL_CAP], prompt[700], err[200], item[160];
    for (;;) {
        const char *cur = cfg_get(&a->c, f);
        if (d->kind == K_CHOICE) {
            printf("\n%s%s%s\n", RED, d->label, OFF);
            for (int i = 0; i < choice_count(d->choices); i++) printf("  %d) %s%s\n", i + 1, choice_at(d->choices, i, item, sizeof(item)), i == cfg_int(&a->c, f) ? "  <" : "");
            snprintf(prompt, sizeof(prompt), "pick 1-%d [%d]: ", choice_count(d->choices), cfg_int(&a->c, f) + 1);
        } else if (d->kind == K_BOOL)
            snprintf(prompt, sizeof(prompt), "%s? [%s]: ", d->label, cfg_on(&a->c, f) ? "Y/n" : "y/N");
        else if (d->kind == K_SECRET)
            snprintf(prompt, sizeof(prompt), "%s [%s]: ", d->label, cur[0] ? "set, Enter keeps it" : "empty");
        else
            snprintf(prompt, sizeof(prompt), "%s [%s]: ", d->label, cur);
        int r = ask_line(prompt, buf, sizeof(buf), d->kind == K_SECRET);
        if (r) return r;
        if (!strcmp(buf, "?")) {
            printf("  %s%s%s\n", DIM, d->help, OFF);
            continue;
        }
        if (buf[0]) {
            if (d->kind == K_CHOICE) {
                int n = atoi(buf);
                if (n < 1 || n > choice_count(d->choices)) {
                    printf("  pick a number from the list\n");
                    continue;
                }
                snprintf(buf, sizeof(buf), "%d", n - 1);
            } else if (d->kind == K_BOOL)
                snprintf(buf, sizeof(buf), "%d", buf[0] == 'y' || buf[0] == 'Y' || buf[0] == '1');
            cfg_set(&a->c, f, buf);
        }
        if (!cfg_check(&a->c, f, err, sizeof(err))) {
            errline(err);
            continue;
        }
        return 0;
    }
}

static int ask_step_fields(app *a, int step)
{
    printf("\n%sType ? for help on a question, < to go back a step, q to quit.%s\n", DIM, OFF);
    for (int f = 0; f < F_COUNT; f++) {
        if (FIELDS[f].step != step || !field_shown(&a->c, f)) continue;
        if (step == S_TARGET && (f == F_SUDO_PASS || f == F_EXISTING || f == F_PROFILE || f == F_LLM_BE || f == F_STT_BE || f == F_IMG_BE || f == F_ROCM_INSTALL)) continue;
        if (FIELDS[f].help[0] == 0) continue;
        int r = ask_field(a, f);
        if (r) return r;
        if (f == F_SUDOERS && cfg_on(&a->c, F_SUDOERS)) {
            printf("  %s%s%s\n", AMBER, FIELDS[F_SUDOERS].help, OFF);
            int y = yes("  Add that sudo rule?", 0);
            if (y < 0) return QUIT;
            cfg_set(&a->c, F_SUDOERS, y ? "1" : "0");
            a->ack_sudoers = y;
        }
    }
    char err[300];
    int bad = -1;
    if (!cfg_check_step(&a->c, step, err, sizeof(err), &bad)) {
        errline(err);
        return ask_step_fields(a, step);
    }
    return 0;
}

static void print_hw(app *a)
{
    hw *h = &a->h;
    char warnbuf[2000], d[400], item[120];
    printf("\n  System   %s (%s)\n  CPU      %s, %d cores\n  RAM      %d MB\n  Free     %d MB where Cinder goes\n  GPU      %s%s\n", h->os, h->arch, h->cpu, h->cores, h->ram_mb, h->disk_mb, h->gpu[0] ? h->gpu : "none found",
           h->nvidia ? "" : (h->gpu[0] ? " (no NVIDIA driver)" : ""));
    if (h->nvidia) printf("  VRAM     %d MB\n", h->vram_mb);
    printf("  LAN      %s\n  sudo     %s\n  Desktop  %s\n", h->lan_ip[0] ? h->lan_ip : "-", h->sudo, desk_text(h, d, sizeof(d)));
    printf("  Profile  %s%s%s (picked from the check)\n", RED, choice_at(FIELDS[F_PROFILE].choices, cfg_int(&a->c, F_PROFILE), item, sizeof(item)), OFF);
    if (hw_warnings(h, &a->c, &a->models, warnbuf, sizeof(warnbuf))) warn("\nHeads up:\n%s", warnbuf);
}

static void print_backends(app *a)
{
    static const char *names[MK_COUNT] = {"Chat", "Vision", "Speech to text", "Voice", "Pictures"};
    char note[300];
    printf("\n%sWhere each part runs:%s\n", RED, OFF);
    for (int k = 0; k < MK_COUNT; k++) printf("  %-15s %s\n", names[k], backend_note(&a->c, k, note, sizeof(note)));
    if (cfg_cpu(&a->c)) printf("  %s%-15s her weekly LoRA training needs an NVIDIA GPU, so it stays off here. Train on an NVIDIA machine, or skip it.%s\n", DIM, "Training", OFF);
}

static int desktop_gate(app *a)
{
    while (desk_blocked(&a->c, &a->h)) {
        int headless = desk_state(&a->h) == DESK_HEADLESS;
        char d[400];
        printf("\n%s\n", desk_text(&a->h, d, sizeof(d)));
        printf("Her desktop features need XFCE, so the install waits until XFCE is there or the desktop is off.\n");
        printf("  1) Try to switch this machine to XFCE\n  2) Turn her desktop features off and carry on\n  3) Quit\n");
        if (a->mode == EX_TEST) printf("  t) [test] simulate the switch failing next time: %s\n", a->fake_switch_fail ? "on" : "off");
        char b[16];
        int r = ask_line("pick: ", b, sizeof(b), 0);
        if (r) return r;
        if (b[0] == 't' && a->mode == EX_TEST) {
            a->fake_switch_fail = !a->fake_switch_fail;
            continue;
        }
        int n = atoi(b);
        if (n == 1) {
            if (headless) cfg_set(&a->c, F_VNC, yes("Also add a VNC server so you can look at her desktop through an ssh tunnel?", 0) == 1 ? "1" : "0");
            task t;
            xfce_task(&a->c, &a->h, &t);
            printf("\nThis will:\n");
            bullets(t.does.s, "  - ");
            printf("\nCommands:\n%s\n", t.script.s);
            sb_free(&t.script);
            sb_free(&t.does);
            if (yes("This installs packages as root on the target. Go ahead?", 0) != 1) continue;
            sbuf out = {0};
            app_switch_xfce(a, &out);
            printf("%s", out.s ? out.s : "");
            sb_free(&out);
        } else if (n == 2) {
            cfg_set(&a->c, F_DESKTOP, "0");
            printf("OK, her desktop features are off.\n");
        } else if (n == 3)
            return QUIT;
    }
    return 0;
}

static int step_target(app *a);

static int sudo_password(app *a)
{
    if (a->ex.sudo != SUDO_PASS || a->mode != EX_REAL) return 0;
    printf("\nsudo there wants a password. It is kept in memory only.\n");
    for (int tries = 0;; tries++) {
        int r = ask_field(a, F_SUDO_PASS);
        if (r) return r;
        ex_secrets_from(&a->ex, &a->c);
        char msg[200];
        if (!app_check_sudo(a, msg, sizeof(msg))) return 0;
        errline(msg);
        if (tries >= 2) return QUIT;
    }
}

static void find_servers(app *a);

static int container_target(app *a)
{
    char why[300];
    if (app_gate(a, S_TARGET, why, sizeof(why), NULL)) {
        int r = ask_field(a, F_PREFIX);
        if (!r) find_servers(a);
        return r;
    }
    errline(why);
    return eof_seen ? QUIT : step_target(a);
}

static void print_servers(app *a, int from)
{
    char line[300];
    for (int i = from; i < a->found.n; i++) printf("  %-14s %s\n", server_badge(&a->found.s[i]), server_text(&a->found.s[i], line, sizeof(line)));
}

static void find_servers(app *a)
{
    sbuf o = {0};
    char net[32], q[200];
    if (a->scanned) return;
    printf("\nLooking for servers on that machine...\n");
    app_scan(a, 0, NULL, &o);
    print_servers(a, 0);
    if (!a->found.n) printf("  nothing that Cinder knows\n");
    if (!eof_seen && !app_scan_net(a, net, sizeof(net))) {
        snprintf(q, sizeof(q), "Look on the local network (%s.0/24) too?", net);
        int n = a->found.n;
        if (yes(q, 0) == 1) {
            app_scan(a, 1, NULL, &o);
            print_servers(a, n);
        }
    }
    if (o.s) warn("%s", o.s);
    sb_free(&o);
}

static int step_target(app *a)
{
    char was[3][VAL_CAP];
    static const int host[] = {F_TARGET, F_HOST, F_PORT};
    for (int i = 0; i < 3; i++) snprintf(was[i], VAL_CAP, "%s", cfg_get(&a->c, host[i]));
    int r = ask_step_fields(a, S_TARGET);
    if (r) return r;
    for (int i = 0; i < 3; i++)
        if (strcmp(was[i], cfg_get(&a->c, host[i]))) app_target_changed(a);
    if (cfg_remote(&a->c)) {
        sbuf fp = {0};
        int k = app_hostkey(a, &fp);
        if (k < 0) {
            errline(fp.s ? fp.s : "could not read the host key");
            sb_free(&fp);
            return step_target(a);
        }
        if (k == 1) {
            printf("\n%s", fp.s);
            int y = yes("Trust this machine and connect?", 0);
            sb_free(&fp);
            if (y != 1) return step_target(a);
            app_trust_host(a);
        }
        sb_free(&fp);
    }
    printf("\nChecking the %s...\n", cfg_remote(&a->c) ? "other machine" : "machine");
    sbuf out = {0};
    int p = app_probe(a, &out);
    if (out.s) printf("%s", out.s);
    sb_free(&out);
    if (p) {
        errline("that did not work, fix the details and try again");
        return step_target(a);
    }
    print_hw(a);
    if (cfg_container(&a->c)) return container_target(a);
    if (cfg_found(&a->c)) {
        printf("\n%sCinder already lives in %s%s\n", AMBER, cfg_get(&a->c, F_FOUND), OFF);
        if ((r = ask_field(a, F_EXISTING))) return r;
        if (cfg_updating(&a->c)) return sudo_password(a);
    }
    find_servers(a);
    r = ask_field(a, F_PROFILE);
    if (r) return r;
    if (field_shown(&a->c, F_ROCM_INSTALL)) {
        hw *h = &a->h;
        printf("\n%sAMD card:%s %s, chip %s%s. %s\n", RED, OFF, h->amd_name[0] ? h->amd_name : "unknown", h->gfx[0] ? h->gfx : "unknown", h->gfx_guessed ? " (from its name)" : "", h->rocm_card ? "It is on ROCm's supported list." : "It is not on ROCm's supported list, Vulkan is the safe choice.");
        if ((r = ask_field(a, F_ROCM_INSTALL))) return r;
        if (cfg_on(&a->c, F_ROCM_INSTALL)) {
            printf("  %s%s%s\n", DIM, FIELDS[F_ROCM_INSTALL].help, OFF);
            int y2 = yes("  Install ROCm (several GB, needs sudo, falls back to Vulkan if it fails)?", 0);
            if (y2 < 0) return QUIT;
            if (!y2) cfg_set(&a->c, F_ROCM_INSTALL, "0");
            a->ack_rocm = y2;
        }
    }
    print_backends(a);
    int y = yes("Change where the parts run?", 0);
    if (y < 0) return QUIT;
    if (y) {
        int fs[] = {F_LLM_BE, F_STT_BE, F_IMG_BE};
        for (int i = 0; i < 3; i++)
            if ((r = ask_field(a, fs[i]))) return r;
        print_backends(a);
    }
    return sudo_password(a);
}

static void impact(app *a)
{
    char w[600];
    app_impact(a, w, sizeof(w));
    printf("\n%s\n", w);
}

static void marked(const char *p)
{
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        int n = (int)(nl ? nl - p : (long)strlen(p));
        if (*p == '#' && n > 1 && p[1] != ' ') printf("%s%.*s%s\n", RED, n - 1, p + 1, OFF);
        else if (*p == '!') printf("%s%.*s%s\n", AMBER, n - 1, p + 1, OFF);
        else printf("%.*s\n", n, p);
        p = nl ? nl + 1 : NULL;
    }
}

static void api_info(app *a, const provider *p, int kind)
{
    if (p->loses[0]) {
        printf("  %sWhat changes:%s\n", AMBER, OFF);
        bullets(p->loses, "    - ");
    }
    if (p->cap[kind] != CAP_OK && a->providers.hosted_loses[0]) {
        printf("  %sWith a hosted API:%s\n", AMBER, OFF);
        bullets(a->providers.hosted_loses, "    - ");
    }
    if (p->gains[0]) {
        printf("  What you gain:\n");
        bullets(p->gains, "    - ");
    }
}

static int ask_api(app *a, int kind)
{
    char b[VAL_CAP], item[200];
    int idx[64], n = 0;
    printf("\n  Providers:\n");
    for (int i = 0; i < a->providers.n && n < 64; i++) {
        const provider *p = &a->providers.p[i];
        if (p->cap[kind] == CAP_NO) continue;
        idx[n++] = i;
        printf("  %d) %s%s%s%s\n", n, p->cap[kind] == CAP_OK ? "" : DIM, p->label, p->cap[kind] == CAP_OK ? "" : "  (coming soon, Cinder cannot use it yet)", OFF);
    }
    int r = ask_line("  pick: ", b, sizeof(b), 0);
    if (r) return r;
    int i = atoi(b) - 1;
    if (i < 0 || i >= n) return 1;
    const provider *p = &a->providers.p[idx[i]];
    if (p->cap[kind] != CAP_OK) {
        errline("coming soon: Cinder can't talk to that provider for this yet. docs/provider-support.md lists what the bot needs.");
        api_info(a, p, kind);
        return 1;
    }
    if (kind < MK_COUNT) cfg_set(&a->c, model_mode_field(kind), "3");
    api_pick(&a->c, &a->providers, kind, p->id);
    snprintf(item, sizeof(item), "  Address [%s]: ", cfg_get(&a->c, F_AU_CHAT + kind));
    r = ask_line(item, b, sizeof(b), 0);
    if (r) return r;
    if (b[0]) cfg_set(&a->c, F_AU_CHAT + kind, b);
    if (p->models[kind][0]) printf("  %sSuggestions: %s%s\n", DIM, p->models[kind], OFF);
    if (kind == PK_CHAT || kind == PK_VISION || kind == PK_HELPER || !p->port[kind]) {
        snprintf(item, sizeof(item), "  Model name [%s]: ", cfg_get(&a->c, F_AM_CHAT + kind));
        r = ask_line(item, b, sizeof(b), 0);
        if (r) return r;
        if (b[0]) cfg_set(&a->c, F_AM_CHAT + kind, b);
    }
    if (api_key_field(kind) >= 0 && field_shown(&a->c, api_key_field(kind))) {
        r = ask_field(a, api_key_field(kind));
        if (r) return r;
        ex_secrets_from(&a->ex, &a->c);
    }
    if (kind == PK_TTS && field_shown(&a->c, F_AV_TTS)) {
        r = ask_field(a, F_AV_TTS);
        if (r) return r;
    }
    api_info(a, p, kind);
    int y = yes("  Test it now (one tiny request from the target)?", 0);
    if (y < 0) return QUIT;
    if (y) {
        char msg[300];
        if (app_test_api(a, kind, msg, sizeof(msg))) errline(msg);
        else printf("  %s\n", msg);
    }
    if (kind == PK_CHAT && model_enabled(&a->c, MK_VISION) && !api_on(&a->c, MK_VISION)) {
        cfg_set(&a->c, F_M_VISION_MODE, "3");
        api_pick(&a->c, &a->providers, MK_VISION, p->id);
        cfg_set(&a->c, F_AU_VISION, cfg_get(&a->c, F_AU_CHAT));
        printf("  Vision now uses the same server (Cinder has one Ollama address for both).\n");
    }
    return 0;
}

static int step_models(app *a)
{
    static const char *names[MK_COUNT] = {"Chat model", "Vision model", "Speech to text", "Voice", "Picture model"};
    static const char *path_hint[MK_COUNT] = {"a .gguf file on the target", "a .gguf file on the target", "a faster-whisper (CTranslate2) model folder on the target", "a Piper .onnx voice on the target (with its .onnx.json next to it)",
                                              "an SDXL .safetensors checkpoint on the target"};
    int ram = a->have_hw ? a->h.ram_mb : 0, vram = a->have_hw ? a->h.vram_mb : 0;
    printf("\n%sDefaults are sized for this machine and for where each part runs. Presets that can't run here are marked.%s\n", DIM, OFF);
    for (int k = 0; k < MK_COUNT; k++) {
        if (!model_enabled(&a->c, k)) continue;
        int mf = model_mode_field(k), vf = model_value_field(k);
        int be = kind_be(&a->c, k), cpu = be == B_CPU;
        char note[300];
        printf("\n%s%s%s", DIM, backend_note(&a->c, k, note, sizeof(note)), OFF);
        const model *def = model_default_be(&a->models, k, be, ram, vram);
        for (;;) {
            const model *cur = model_pick(&a->models, &a->c, k);
            printf("\n%s%s%s: now %s\n", RED, names[k], OFF, cfg_int(&a->c, mf) == MM_PATH ? cfg_get(&a->c, vf) : cur ? cur->label : "?");
            if (cfg_int(&a->c, mf) == MM_API) printf("  (now: API, %s, %s)\n", cfg_get(&a->c, F_AP_CHAT + k), cfg_get(&a->c, F_AU_CHAT + k));
            if (def) printf("  1) Download our default: %s (%d MB)\n", def->label, def->size_mb);
            else printf("  1) %sDownload our default: none for this hardware%s\n", DIM, OFF);
            printf("  2) Point to a path\n  3) Choose from the preset list\n  4) Use an API provider\n");
            int pick[40], np = 0;
            for (int i = 0; i < a->found.n && np < 40; i++)
                if (server_fits(&a->found.s[i], k)) pick[np++] = i, printf("  %d) Use %s\n", np + 4, server_text(&a->found.s[i], note, sizeof(note)));
            char b[VAL_CAP];
            char q[64];
            snprintf(q, sizeof(q), "pick 1-%d [Enter keeps it]: ", np + 4);
            int r = ask_line(q, b, sizeof(b), 0);
            if (r) return r;
            if (!b[0]) break;
            int n = atoi(b);
            if (n > 4 && n <= np + 4) {
                char m[400];
                int bad = app_use_server(a, k, pick[n - 5], m, sizeof(m));
                if (m[0]) warn("  %s\n", m);
                if (bad) continue;
                break;
            }
            if (n == 1) {
                if (!def) {
                    errline("no local default here, pick an API provider or turn this part off");
                    continue;
                }
                app_use_local(a, k);
                break;
            }
            if (n == 4) {
                r = ask_api(a, k);
                if (r == 1) continue;
                if (r) return r;
                break;
            }
            if (n == 2) {
                printf("  Path to %s\n", path_hint[k]);
                r = ask_line("  path: ", b, sizeof(b), 0);
                if (r) return r;
                if (b[0] != '/' || !envval_ok(b) || strchr(b, ' ')) {
                    errline("needs an absolute path with no spaces");
                    continue;
                }
                cfg_set(&a->c, mf, "1");
                cfg_set(&a->c, vf, b);
                break;
            }
            if (n == 3) {
                int cnt = model_count(&a->models, k);
                for (int i = 0; i < cnt; i++) {
                    const model *m = model_nth(&a->models, k, i);
                    int lvl;
                    const char *fw = model_fit(m, k, be, ram, vram, &lvl);
                    printf("  %d) %-36s %6d MB  %s %5d MB  %s[%s]%s\n     %s%s%s\n", i + 1, m->label, m->size_mb, cpu ? "RAM " : "VRAM", cpu ? m->ram_mb : m->vram_mb, lvl == 2 ? ERRC : lvl ? AMBER : "", fw, OFF, DIM, m->note, OFF);
                }
                r = ask_line("  pick: ", b, sizeof(b), 0);
                if (r) return r;
                int i = atoi(b) - 1;
                if (i < 0 || i >= cnt) continue;
                const model *m = model_nth(&a->models, k, i);
                if (!model_usable(m, k, be)) {
                    errline("that one can't run with this backend");
                    continue;
                }
                cfg_set(&a->c, mf, "2");
                cfg_set(&a->c, vf, m->id);
                break;
            }
        }
    }
    if (cfg_on(&a->c, F_BOT)) {
        for (;;) {
            printf("\n%sHelper for hard questions%s: now %s\n  1) Off\n  2) Use an API provider\n", RED, OFF, api_on(&a->c, PK_HELPER) ? cfg_get(&a->c, F_AP_HELPER) : "off");
            char b[16];
            int r = ask_line("pick 1-2 [Enter keeps it]: ", b, sizeof(b), 0);
            if (r) return r;
            if (!b[0]) break;
            if (b[0] == '1') {
                cfg_set(&a->c, F_AP_HELPER, "");
                break;
            }
            if (b[0] == '2') {
                r = ask_api(a, PK_HELPER);
                if (r == 1) continue;
                if (r) return r;
                break;
            }
        }
    }
    char e[400];
    int bad;
    if (!cfg_check_step(&a->c, S_MODELS, e, sizeof(e), &bad)) {
        errline(e);
        return step_models(a);
    }
    impact(a);
    char w[2000];
    if (a->have_hw && hw_warnings(&a->h, &a->c, &a->models, w, sizeof(w))) warn("Heads up:\n%s", w);
    return 0;
}

static int step_config(app *a)
{
    int r = ask_step_fields(a, S_CONFIG);
    if (r) return r;
    if (cfg_on(&a->c, F_BOT) && cfg_get(&a->c, F_DISCORD_TOKEN)[0]) {
        int y = yes("Test the bot token with Discord now?", 0);
        if (y < 0) return QUIT;
        if (y) {
            char msg[300];
            app_test_token(a, msg, sizeof(msg));
            printf("  %s\n", msg);
        }
    }
    return 0;
}

static int step_access(app *a)
{
    if (!cfg_on(&a->c, F_BOT)) return 0;
    if (!cfg_get(&a->c, F_LAN_IP)[0] && a->h.lan_ip[0]) cfg_set(&a->c, F_LAN_IP, a->h.lan_ip);
    printf("\n%sHow should you reach her dashboard?%s\n", RED, OFF);
    printf("%s  Cloudflare Tunnel: an https address from anywhere, a login in front.\n  Local network: only machines on your LAN, a login in front.\n  Only this machine: nothing leaves the box.%s\n", DIM, OFF);
    int r = ask_step_fields(a, S_ACCESS);
    if (r) return r;
    char w[400], url[VAL_CAP + 64];
    if (exposure_warning(&a->c, w, sizeof(w))) warn("\n%s\n", w);
    printf("\nThe dashboard will be at %s\n", public_url(&a->c, url, sizeof(url)));
    if (cfg_int(&a->c, F_LOGIN) == L_SSO) {
        char *p = strstr(url, "/cinder/");
        if (p) *p = 0;
        printf("Register this redirect URL in your OAuth app: %s/oauth2/callback\n", url);
    }
    return 0;
}

static int step_channel(app *a)
{
    printf("\n%sWhich release channel?%s\n", RED, OFF);
    printf("%s  Stable (main): the build to run.\n  Beta: testing, should work.\n  Dev: the newest code, may break.%s\n", DIM, OFF);
    int r = ask_step_fields(a, S_CHANNEL);
    if (r) return r;
    char w[600];
    if (channel_warning(&a->c, w, sizeof(w))) warn("\n%s\n", w);
    if (cfg_on(&a->c, F_BOT) && cfg_on(&a->c, F_AUTO_UPDATE)) {
        int ch = channel_of(&a->c, CP_BOT);
        if (ch != CH_STABLE) {
            printf("\n");
            warn("%s\n", "Auto-update on a beta or dev channel installs every new prerelease by itself, and those can break. It rolls back when she does not come up, but a build that starts and then misbehaves stays until the next one.");
            int y = yes("Keep auto-update on for this channel?", 0);
            if (y < 0) return QUIT;
            if (!y) cfg_set(&a->c, F_AUTO_UPDATE, "0");
            a->ack_update = y;
        }
        if (cfg_on(&a->c, F_AUTO_UPDATE)) printf("Auto-update: on, every %d minutes, follows %s. Every installed part is updated together.\n", au_minutes(&a->c), channel_name(channel_of(&a->c, CP_BOT)));
    }
    return 0;
}

static int step_review(app *a)
{
    sbuf o = {0};
    app_review_text(a, &o);
    marked(o.s);
    sb_free(&o);
    int y = yes(a->mode == EX_REAL ? "Start the install?" : "Walk through the install now (nothing runs)?", a->mode != EX_REAL);
    if (y < 0) return QUIT;
    return y ? 0 : BACK;
}

static void print_line(const char *s) { printf("  %s\n", s); }

static int run_runner(app *a, int verify)
{
    runner r = {0};
    runner_begin(a, &r, verify);
    ex_line_hook = print_line;
    sbuf lines = {0};
    for (;;) {
        sb_clear(&lines);
        int idle = runner_step(a, &r, &lines);
        char *p = lines.s;
        while (p && *p) {
            char *nl = strchr(p, '\n');
            if (nl) *nl = 0;
            if (!strncmp(p, "== ", 3)) printf("\n%s%s%s\n", RED, p, OFF);
            else if (!strncmp(p, "!! ", 3)) errline(p + 3);
            p = nl ? nl + 1 : NULL;
        }
        if (r.finished) break;
        if (r.failed) {
            ex_line_hook = NULL;
            printf("\nThat step failed. The full log is in %s/install.log\n", a->state_dir);
            char b[16];
            int k = ask_line("r = retry this step, s = skip it, q = stop here: ", b, sizeof(b), 0);
            ex_line_hook = print_line;
            if (k == QUIT || b[0] == 'q') {
                runner_free(&r);
                sb_free(&lines);
                ex_line_hook = NULL;
                return QUIT;
            }
            if (b[0] == 's') runner_skip(&r);
            else runner_retry(&r);
            continue;
        }
        if (!idle) usleep(30000);
    }
    ex_line_hook = NULL;
    if (verify) printf("\n%s", r.summary.s ? r.summary.s : "");
    int fails = r.fails;
    runner_free(&r);
    sb_free(&lines);
    return fails;
}

static void done_screen(app *a)
{
    sbuf o = {0};
    printf("\n%s================ Done ================%s\n", RED, OFF);
    app_done_text(a, &o);
    marked(o.s);
    sb_free(&o);
}

int run_text(app *a)
{
    colors_init();
    banner(a);
    printf("\n%sCinder installer %s%s\nThis walks you through putting Cinder on a Linux machine, this one or another one over SSH.\n", RED, APP_VERSION, OFF);
    if (app_has_state(a)) {
        int y = yes("You have an earlier run saved. Pick up where you left off?", 1);
        if (y < 0) return 1;
        if (y) app_resume(a);
        else a->done[0] = 0;
    }
    int step = S_TARGET, fails = 0;
    while (step < S_DONE) {
        a->step = step;
        app_save(a);
        banner(a);
        printf("\n%s--- Step %d of %d: %s ---%s\n", RED, step, S_DONE - 1, STEP_NAMES[step], OFF);
        int r = 0;
        switch (step) {
        case S_TARGET: r = step_target(a); break;
        case S_WHAT:
            r = ask_step_fields(a, S_WHAT);
            if (!r) r = desktop_gate(a);
            break;
        case S_MODELS: r = step_models(a); break;
        case S_CONFIG: r = step_config(a); break;
        case S_ACCESS: r = step_access(a); break;
        case S_CHANNEL: r = step_channel(a); break;
        case S_REVIEW: r = step_review(a); break;
        case S_INSTALL:
            r = run_runner(a, 0);
            if (r == QUIT) return 1;
            r = 0;
            break;
        case S_VERIFY: fails = run_runner(a, 1); break;
        }
        if (r == QUIT) {
            app_save(a);
            printf("\nStopped. Your answers (not the passwords or tokens) are saved, run it again to pick up.\n");
            return 1;
        }
        if (r == BACK) step = step > S_TARGET ? step_from(&a->c, step, -1) : S_TARGET;
        else {
            if (step == S_TARGET) app_prefill(a);
            step = step_from(&a->c, step, 1);
        }
        if (step < S_TARGET) step = S_TARGET;
    }
    a->step = S_DONE;
    app_save(a);
    done_screen(a);
    return fails ? 1 : 0;
}

static int refuse(const char *step, const char *why)
{
    fprintf(stderr, "%s%s\n", step, why);
    return 2;
}

int run_unattended(app *a)
{
    char why[400], line[300];
    sbuf o = {0};
    cfg *c = &a->c;
    colors_init();
    banner(a);
    if (!cfg_check_step(c, S_TARGET, why, sizeof(why), NULL)) return refuse("Target: ", why);
    if (cfg_remote(c)) {
        int k = app_hostkey(a, &o);
        if (k < 0) return refuse("Target: ", o.s);
        if (k == 1 && a->mode == EX_REAL && (strncmp(a->trust, "SHA256:", 7) || strlen(a->trust) < 50 || !strstr(o.s, a->trust))) {
            fprintf(stderr, "%s", o.s);
            return refuse("", "The host key is new. If one of these is right, add it to the answers as trust_host=SHA256:... and run this again.");
        }
        if (k == 1) app_trust_host(a);
        sb_clear(&o);
    }
    printf("Checking the machine...\n");
    if (a->mode == EX_REAL) {
        cfg *old = calloc(1, sizeof(*old));
        if (old) cfg_load(old, a->state_file, NULL, a->done, sizeof(a->done));
        free(old);
    }
    if (app_probe(a, &o)) return refuse("", o.s ? o.s : "the machine check did not work");
    sb_free(&o);
    a->done[0] = 0;
    print_hw(a);
    if (cfg_found(c)) printf("\nCinder already lives in %s: %s\n", cfg_get(c, F_FOUND), choice_at(FIELDS[F_EXISTING].choices, cfg_int(c, F_EXISTING), line, sizeof(line)));
    if (!cfg_get(c, F_LAN_IP)[0]) cfg_set(c, F_LAN_IP, a->h.lan_ip);
    for (int s = S_TARGET; s < S_REVIEW; s++)
        if (!app_gate(a, s, why, sizeof(why), NULL)) {
            snprintf(line, sizeof(line), "%s: ", STEP_NAMES[s]);
            return refuse(line, why);
        }
    if (app_check_sudo(a, why, sizeof(why))) return refuse("Target: ", why);
    a->step = S_REVIEW;
    app_save(a);
    app_review_text(a, &o);
    marked(o.s);
    sb_free(&o);
    int fails = 0;
    for (int verify = 0; verify < 2; verify++) {
        runner r = {0};
        a->step = verify ? S_VERIFY : S_INSTALL;
        runner_begin(a, &r, verify);
        ex_line_hook = print_line;
        while (!r.finished && !r.failed) {
            sb_clear(&o);
            int quiet = runner_step(a, &r, &o);
            for (char *p = o.s; p && *p;) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = 0;
                if (!strncmp(p, "== ", 3)) printf("\n%s%s%s\n", RED, p, OFF);
                else if (!strncmp(p, "!! ", 3)) errline(p + 3);
                p = nl ? nl + 1 : NULL;
            }
            fflush(stdout);
            if (!quiet) usleep(30000);
        }
        ex_line_hook = NULL;
        if (r.failed) {
            printf("\nStopped there. The full log is in %s/install.log\n", a->state_dir);
            runner_free(&r);
            return 1;
        }
        if (verify) printf("\n%s", r.summary.s ? r.summary.s : "");
        fails = r.fails;
        runner_free(&r);
    }
    sb_free(&o);
    a->step = S_DONE;
    app_save(a);
    done_screen(a);
    return fails ? 1 : 0;
}
