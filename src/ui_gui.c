#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"
#include "goome.h"

#define LOG_CAP 200000
#define LOG_LINES 4

typedef struct {
    app *a;
    goome *g;
    goome_ui *u;
    int show_err, probing, resume_asked, checked, quit;
    double side, vsplit;
    char err[300], token_msg[300], probe_msg[2000], switch_msg[2000], hostfp[2000];
    sbuf log, tail;
    runner run;
    int nav, au_ack, rocm_ack, run_on, run_kind, log_open, host_open, sudo_ack, xfce_open, xfce_running, verify_started;
    job xj;
    uint32_t dim, warn, good, bad, accent;
} gui;

enum { RUN_NONE, RUN_INSTALL, RUN_VERIFY, RUN_XFCE };

static void log_add(gui *s, const char *text)
{
    if (!text || !*text) return;
    sb_add(&s->log, text);
    if (s->log.len > LOG_CAP) {
        size_t cut = s->log.len - LOG_CAP / 2;
        char *nl = strchr(s->log.s + cut, '\n');
        if (nl) cut = (size_t)(nl - s->log.s) + 1;
        memmove(s->log.s, s->log.s + cut, s->log.len - cut);
        s->log.len -= cut;
        s->log.s[s->log.len] = 0;
    }
}

static void dimtext(gui *s, const char *t)
{
    goome_ui_push_color(s->u, GOOME_S_TEXT, s->dim);
    goome_ui_wrapped(s->u, t);
    goome_ui_pop(s->u, 1);
}

static void colortext(gui *s, uint32_t col, const char *t)
{
    goome_ui_push_color(s->u, GOOME_S_TEXT_DIM, col);
    goome_ui_wrapped(s->u, t);
    goome_ui_pop(s->u, 1);
}

static void errortext(gui *s, const char *t)
{
    goome_ui_badge(s->u, "error", s->bad);
    goome_ui_same_line(s->u);
    goome_ui_push_color(s->u, GOOME_S_TEXT, 0xFFFFFFFF);
    goome_ui_wrapped(s->u, t);
    goome_ui_pop(s->u, 1);
}

static void draw_field(gui *s, int f)
{
    goome_ui *u = s->u;
    cfg *c = &s->a->c;
    const field *d = &FIELDS[f];
    char *v = c->v[f];
    switch (d->kind) {
    case K_BOOL: {
        int on = cfg_on(c, f);
        if (goome_ui_toggle(u, d->label, &on)) cfg_set(c, f, on ? "1" : "0");
        break;
    }
    case K_CHOICE: {
        const char *items[8];
        static char names[F_COUNT][8][96];
        int n = choice_count(d->choices);
        if (n > 8) n = 8;
        for (int i = 0; i < n; i++) items[i] = choice_at(d->choices, i, names[f][i], sizeof(names[f][i]));
        int sel = cfg_int(c, f);
        if (goome_ui_combo(u, d->label, &sel, items, n)) {
            char b[8];
            snprintf(b, sizeof(b), "%d", sel);
            cfg_set(c, f, b);
        }
        break;
    }
    case K_SECRET:
        goome_ui_input_ex(u, d->label, v, VAL_CAP, GOOME_INPUT_PASSWORD, f == F_WEB_KEY || f == F_BRIDGE_TOKEN ? "empty = make a random one" : "");
        break;
    case K_INT:
        goome_ui_input_ex(u, d->label, v, 8, GOOME_INPUT_NUMBER, d->def);
        break;
    default:
        goome_ui_input_ex(u, d->label, v, VAL_CAP, 0, d->def[0] ? d->def : "");
        break;
    }
    if (d->help[0]) dimtext(s, d->help);
    char e[200];
    if (s->show_err && !cfg_check(c, f, e, sizeof(e))) errortext(s, e);
    goome_ui_space(u, 6);
}

static void draw_fields(gui *s, int step)
{
    for (int f = 0; f < F_COUNT; f++)
        if (FIELDS[f].step == step && field_shown(&s->a->c, f) && FIELDS[f].help[0]) {
            if (step == S_TARGET && f == F_SUDO_PASS && !(s->a->have_hw && s->a->ex.sudo == SUDO_PASS)) continue;
            if (f == F_PROFILE || f == F_LLM_BE || f == F_STT_BE || f == F_IMG_BE || f == F_ROCM_INSTALL) continue;
            draw_field(s, f);
            if (f == F_DISCORD_TOKEN && cfg_get(&s->a->c, F_DISCORD_TOKEN)[0]) {
                if (goome_ui_button(s->u, "Test the token with Discord")) app_test_token(s->a, s->token_msg, sizeof(s->token_msg));
                goome_ui_tooltip(s->u, "asks Discord who the token belongs to, nothing else");
                if (s->token_msg[0]) dimtext(s, s->token_msg);
                goome_ui_space(s->u, 6);
            }
        }
}

static void backends_view(gui *s, int edit)
{
    static const char *names[MK_COUNT] = {"Chat", "Vision", "Speech to text", "Voice", "Pictures"};
    goome_ui *u = s->u;
    cfg *c = &s->a->c;
    char note[300];
    goome_ui_label(u, "Where each part runs");
    for (int k = 0; k < MK_COUNT; k++) {
        goome_ui_badge(u, names[k], s->accent);
        goome_ui_same_line(u);
        dimtext(s, backend_note(c, k, note, sizeof(note)));
    }
    if (cfg_cpu(c)) dimtext(s, "Training: her weekly LoRA training needs an NVIDIA GPU, so it stays off here. Train on an NVIDIA machine, or skip it. The dashboard's GPU tab stays empty.");
    if (edit && field_shown(c, F_ROCM_INSTALL)) {
        hw *h = &s->a->h;
        char line[300];
        snprintf(line, sizeof(line), "AMD card: %s, chip %s%s. %s", h->amd_name[0] ? h->amd_name : "unknown", h->gfx[0] ? h->gfx : "unknown", h->gfx_guessed ? " (from its name)" : "", h->rocm_card ? "It is on ROCm's supported list." : "It is not on ROCm's supported list, Vulkan is the safe choice.");
        dimtext(s, line);
        draw_field(s, F_ROCM_INSTALL);
        if (cfg_on(c, F_ROCM_INSTALL)) {
            goome_ui_push_color(u, GOOME_S_TEXT, s->warn);
            goome_ui_checkbox(u, "Yes, install ROCm (several GB, needs sudo, falls back to Vulkan if it fails)", &s->rocm_ack);
            goome_ui_pop(u, 1);
        }
    }
    if (edit) {
        static int open_be;
        if (goome_ui_collapsing(u, "Change where the parts run", &open_be)) {
            draw_field(s, F_LLM_BE);
            draw_field(s, F_STT_BE);
            draw_field(s, F_IMG_BE);
        }
    }
}

static void desk_panel(gui *s)
{
    app *a = s->a;
    hw *h = &a->h;
    goome_ui *u = s->u;
    char d[400];
    int blocked = desk_blocked(&a->c, h), xfce = desk_state(h) == DESK_XFCE || desk_state(h) == DESK_XFCE_INSTALLED;
    colortext(s, xfce ? s->good : blocked ? s->warn : s->dim, desk_text(h, d, sizeof(d)));
    if (!xfce && !cfg_on(&a->c, F_DESKTOP)) dimtext(s, "That only matters for her desktop features (off right now). Everything else installs without XFCE.");
    if (blocked) {
        dimtext(s, "Her desktop features (her own X session, window tools, screen share) are built for XFCE, so with them on the install waits until XFCE is there.");
        if (!s->xfce_running && goome_ui_button(u, "Try to switch this machine to XFCE")) s->xfce_open = 1;
        goome_ui_same_line(u);
        if (goome_ui_button(u, "Turn her desktop features off")) cfg_set(&a->c, F_DESKTOP, "0");
    } else if (!xfce && !s->xfce_running && goome_ui_button(u, "Install XFCE anyway")) s->xfce_open = 1;
}

static void hw_view(gui *s)
{
    app *a = s->a;
    hw *h = &a->h;
    goome_ui *u = s->u;
    char w[2000];
    goome_ui_separator(u);
    goome_ui_heading(u, cfg_remote(&a->c) ? "The other machine" : "This machine");
    if (goome_ui_table_begin(u, "hw", 2, 0, GOOME_TABLE_STRIPES)) {
        goome_ui_table_column(u, "What", 110);
        goome_ui_table_column(u, "Found", 0);
        const char *k[] = {"System", "CPU", "RAM", "Free disk", "GPU", "VRAM", "sudo", "Display", "LAN address"};
        char v[9][200];
        snprintf(v[0], 200, "%s (%s)", h->os, h->arch);
        snprintf(v[1], 200, "%s, %d cores", h->cpu[0] ? h->cpu : "?", h->cores);
        snprintf(v[2], 200, "%d MB", h->ram_mb);
        snprintf(v[3], 200, "%d MB where Cinder goes", h->disk_mb);
        snprintf(v[4], 200, "%s%s", h->gpu[0] ? h->gpu : "none found", h->nvidia ? "" : " (no NVIDIA driver)");
        snprintf(v[5], 200, h->nvidia ? "%d MB" : "-", h->vram_mb);
        snprintf(v[6], 200, "%s", !strcmp(h->sudo, "pass") ? "asks for a password" : !strcmp(h->sudo, "nopass") ? "no password needed" : !strcmp(h->sudo, "root") ? "logged in as root" : "not available");
        snprintf(v[7], 200, "%s", h->display[0] ? h->display : "none");
        snprintf(v[8], 200, "%s", h->lan_ip[0] ? h->lan_ip : "-");
        for (int i = 0; i < 9; i++) {
            goome_ui_table_row(u);
            goome_ui_label(u, "%s", k[i]);
            goome_ui_table_next(u);
            goome_ui_label(u, "%s", v[i]);
        }
        goome_ui_table_end(u);
    }
    goome_ui_space(u, 6);
    draw_field(s, F_PROFILE);
    backends_view(s, 1);
    if (hw_warnings(h, &a->c, &a->models, w, sizeof(w))) {
        goome_ui_space(u, 4);
        colortext(s, s->warn, w);
    }
    goome_ui_space(u, 6);
    goome_ui_heading(u, "Desktop");
    desk_panel(s);
    if (s->xfce_running) {
        goome_ui_spinner(u, 18);
        goome_ui_same_line(u);
        goome_ui_label(u, "installing XFCE, see the log below");
    }
    if (s->switch_msg[0]) dimtext(s, s->switch_msg);
}

static void xfce_modal(gui *s)
{
    app *a = s->a;
    goome_ui *u = s->u;
    if (!goome_ui_modal_begin(u, "Switch to XFCE", &s->xfce_open)) return;
    task t;
    xfce_task(&a->c, &a->h, &t);
    goome_ui_label(u, "This will:");
    dimtext(s, t.does.s ? t.does.s : "");
    goome_ui_label(u, "Commands (as root on %s):", cfg_remote(&a->c) ? cfg_get(&a->c, F_HOST) : "this machine");
    static char cmdbuf[8192];
    snprintf(cmdbuf, sizeof(cmdbuf), "%s", t.script.s ? t.script.s : "");
    goome_ui_text_edit(u, "xfce-cmds", cmdbuf, sizeof(cmdbuf), 150, GOOME_EDIT_READONLY | GOOME_EDIT_MONO);
    dimtext(s, login_hint(&a->h));
    if (desk_state(&a->h) == DESK_HEADLESS) {
        int on = cfg_on(&a->c, F_VNC);
        if (goome_ui_checkbox(u, "Also add a VNC server to look at her desktop (localhost only, use an ssh tunnel)", &on)) cfg_set(&a->c, F_VNC, on ? "1" : "0");
    }
    if (a->ex.sudo == SUDO_PASS && a->mode != EX_TEST) goome_ui_input_ex(u, "sudo password", a->c.v[F_SUDO_PASS], VAL_CAP, GOOME_INPUT_PASSWORD, "");
    if (a->mode == EX_TEST) goome_ui_checkbox(u, "[test] simulate the install failing", &a->fake_switch_fail);
    goome_ui_space(u, 6);
    if (goome_ui_button(u, a->mode == EX_TEST ? "Simulate the switch" : "Install XFCE")) {
        ex_secrets_from(&a->ex, &a->c);
        log_add(s, "== Install XFCE\n");
        ex_start(&a->ex, &s->xj, t.script.s, 1, 0, cfg_get(&a->c, F_SUDO_PASS));
        s->xfce_running = 1;
        s->switch_msg[0] = 0;
        goome_ui_popup_close(u);
    }
    goome_ui_same_line(u);
    if (goome_ui_button(u, "Cancel")) goome_ui_popup_close(u);
    sb_free(&t.script);
    sb_free(&t.does);
    goome_ui_modal_end(u);
}

static void do_probe(gui *s)
{
    sbuf out = {0};
    int r = app_probe(s->a, &out);
    snprintf(s->probe_msg, sizeof(s->probe_msg), "%s%s", r ? "Could not check it: " : "", out.s ? out.s : "");
    log_add(s, out.s);
    sb_free(&out);
    s->checked = 1;
}

static void step_welcome(gui *s)
{
    goome_ui *u = s->u;
    goome_ui_heading(u, "Let's set up Cinder");
    goome_ui_wrapped(u, "This puts Cinder (the Discord cat-girl bot) on a Linux machine: this one, or another one over SSH. It asks a few questions, shows you everything it is going to do, then installs, starts and checks it.");
    goome_ui_space(u, 8);
    dimtext(s, "Every step has a Back button, your answers are saved as you go (never the passwords or tokens), and running it again picks up where you stopped. Nothing gets removed, and an existing config is backed up before it is replaced.");
    goome_ui_space(u, 8);
    if (s->a->mode == EX_TEST) colortext(s, s->warn, "TEST MODE: you can click through every step. Nothing is installed, downloaded, written or sent anywhere, the hardware is made up, and the config only lands in a temp folder.");
    if (s->a->mode == EX_DRY) colortext(s, s->warn, "DRY RUN: the machine check is real, every install command is printed into the log instead of run.");
    if (app_has_state(s->a) && !s->resume_asked) {
        goome_ui_space(u, 8);
        goome_ui_label(u, "You have an earlier run saved.");
        if (goome_ui_button(u, "Pick up where I left off")) app_resume(s->a), s->a->step = S_WELCOME, s->resume_asked = 1;
        goome_ui_same_line(u);
        if (goome_ui_button(u, "Start fresh")) s->a->done[0] = 0, s->resume_asked = 1;
    }
}

static void step_target(gui *s)
{
    goome_ui_heading(s->u, "Where should Cinder live?");
    draw_fields(s, S_TARGET);
    if (s->probing == 1) {
        goome_ui_spinner(s->u, 18);
        goome_ui_same_line(s->u);
        goome_ui_label(s->u, "checking...");
        s->probing = 2;
        return;
    }
    if (goome_ui_button(s->u, s->a->have_hw ? "Check again" : "Check the machine")) {
        char e[300];
        int bad;
        if (!cfg_check_step(&s->a->c, S_TARGET, e, sizeof(e), &bad)) s->show_err = 1, snprintf(s->err, sizeof(s->err), "%s", e);
        else {
            s->hostfp[0] = 0;
            sbuf fp = {0};
            int k = app_hostkey(s->a, &fp);
            snprintf(s->hostfp, sizeof(s->hostfp), "%s", fp.s ? fp.s : "");
            sb_free(&fp);
            if (k < 0) snprintf(s->probe_msg, sizeof(s->probe_msg), "%s", s->hostfp), s->a->have_hw = 0;
            else if (k == 1) s->host_open = 1;
            else s->probing = 1, s->a->ex.connected = 0;
        }
    }
    if (s->a->have_hw) hw_view(s);
}

static const char *fitword(gui *s, const model *m, uint32_t *col)
{
    hw *h = &s->a->h;
    int lvl;
    int k = model_kind(m->kind);
    const char *w = model_fit(m, k, kind_be(&s->a->c, k), s->a->have_hw ? h->ram_mb : 0, s->a->have_hw ? h->vram_mb : 0, &lvl);
    *col = lvl == 2 ? s->bad : lvl ? s->warn : s->good;
    if (!s->a->have_hw && lvl == 0) return "";
    return w;
}

static void api_panel(gui *s, int kind)
{
    goome_ui *u = s->u;
    app *a = s->a;
    cfg *c = &a->c;
    const provider_list *pl = &a->providers;
    const char *items[32];
    static char names[32][160];
    int map[32], n = 0, sel = 0;
    for (int i = 0; i < pl->n && n < 32; i++) {
        const provider *p = &pl->p[i];
        if (p->cap[kind] == CAP_NO) continue;
        snprintf(names[n], sizeof(names[n]), "%s%s", p->label, p->cap[kind] == CAP_OK ? "" : "  (coming soon)");
        if (!strcmp(cfg_get(c, F_AP_CHAT + kind), p->id)) sel = n;
        items[n] = names[n];
        map[n++] = i;
    }
    if (!n) {
        dimtext(s, "No provider offers this yet.");
        return;
    }
    int was = sel;
    goome_ui_combo(u, "Provider", &sel, items, n);
    const provider *p = &pl->p[map[sel]];
    if (sel != was || strcmp(cfg_get(c, F_AP_CHAT + kind), p->id)) api_pick(c, pl, kind, p->id);
    if (p->cap[kind] != CAP_OK) {
        goome_ui_badge(u, "coming soon", s->warn);
        goome_ui_same_line(u);
        dimtext(s, "Cinder can't talk to this provider for this part yet. docs/provider-support.md lists what the bot needs. With a hosted API:");
        colortext(s, s->warn, pl->hosted_loses);
        return;
    }
    goome_ui_input_ex(u, "Address", c->v[F_AU_CHAT + kind], VAL_CAP, 0, p->base);
    if (kind == PK_CHAT || kind == PK_VISION || kind == PK_HELPER || !p->port[kind]) {
        goome_ui_input_ex(u, "Model name", c->v[F_AM_CHAT + kind], VAL_CAP, 0, "");
        const char *m = p->models[kind];
        while (*m) {
            const char *bar = strchr(m, '|');
            char one[160];
            size_t len = bar ? (size_t)(bar - m) : strlen(m);
            if (len >= sizeof(one)) len = sizeof(one) - 1;
            memcpy(one, m, len);
            one[len] = 0;
            if (goome_ui_link(u, one)) cfg_set(c, F_AM_CHAT + kind, one);
            goome_ui_same_line(u);
            m = bar ? bar + 1 : m + len;
        }
        goome_ui_label(u, "%s", "");
    }
    if (api_key_field(kind) >= 0 && field_shown(c, api_key_field(kind))) draw_field(s, api_key_field(kind));
    if (kind == PK_TTS && field_shown(c, F_AV_TTS)) draw_field(s, F_AV_TTS);
    static char test_msg[PK_COUNT][300];
    if (goome_ui_button(u, "Test it")) {
        ex_secrets_from(&a->ex, c);
        app_test_api(a, kind, test_msg[kind], sizeof(test_msg[kind]));
    }
    goome_ui_tooltip(u, "one tiny request from the target machine");
    if (test_msg[kind][0]) dimtext(s, test_msg[kind]);
    if (p->loses[0]) {
        goome_ui_label(u, "What changes");
        colortext(s, s->warn, p->loses);
    }
    if (p->gains[0]) {
        goome_ui_label(u, "What you gain");
        colortext(s, s->good, p->gains);
    }
    if ((kind == PK_CHAT || kind == PK_VISION) && model_enabled(c, kind == PK_CHAT ? PK_VISION : PK_CHAT)) dimtext(s, "Cinder has one Ollama address for chat and vision, so both have to point at the same server.");
}

static void step_models(gui *s)
{
    static const char *names[MK_COUNT] = {"Chat model", "Vision model", "Speech to text", "Voice", "Picture model"};
    static const char *hints[MK_COUNT] = {"a .gguf file on the target, it gets imported into Ollama", "a .gguf vision model on the target", "a faster-whisper (CTranslate2) model folder on the target", "a Piper .onnx voice on the target, with its .onnx.json next to it",
                                          "an SDXL .safetensors checkpoint on the target"};
    goome_ui *u = s->u;
    cfg *c = &s->a->c;
    goome_ui_heading(u, "Models");
    dimtext(s, "For each one: take our default, point to a file you already have, pick from the preset list (models.json), or use an API provider (providers.json).");
    dimtext(s, "Defaults are sized for this machine and for where each part runs. Presets that can't run here are marked and cannot be picked.");
    int any = 0;
    for (int k = 0; k < MK_COUNT; k++) {
        if (!model_enabled(c, k)) continue;
        any = 1;
        int mf = model_mode_field(k), vf = model_value_field(k), mode = cfg_int(c, mf);
        int be = kind_be(c, k);
        const model *def = model_default_be(&s->a->models, k, be, s->a->have_hw ? s->a->h.ram_mb : 0, s->a->have_hw ? s->a->h.vram_mb : 0);
        goome_ui_push_id(u, MK_NAMES[k]);
        goome_ui_space(u, 6);
        goome_ui_separator(u);
        goome_ui_heading(u, names[k]);
        char bn[300];
        dimtext(s, backend_note(c, k, bn, sizeof(bn)));
        char b1[160];
        snprintf(b1, sizeof(b1), "Download our default%s", mode == MM_DEFAULT ? "  *" : "");
        if (goome_ui_button(u, b1)) cfg_set(c, mf, "0");
        goome_ui_same_line(u);
        if (goome_ui_button(u, mode == MM_PATH ? "Point to a path  *" : "Point to a path")) cfg_set(c, mf, "1"), cfg_set(c, vf, "");
        goome_ui_same_line(u);
        if (goome_ui_button(u, mode == MM_PRESET ? "Choose from the preset list  *" : "Choose from the preset list")) {
            cfg_set(c, mf, "2");
            if (!model_by_id(&s->a->models, cfg_get(c, vf)) && def) cfg_set(c, vf, def->id);
        }
        goome_ui_same_line(u);
        if (goome_ui_button(u, mode == MM_API ? "Use an API provider  *" : "Use an API provider")) {
            cfg_set(c, mf, "3");
            if (!provider_by_id(&s->a->providers, cfg_get(c, F_AP_CHAT + k))) {
                const provider *p = provider_first(&s->a->providers, k);
                if (p) api_pick(c, &s->a->providers, k, p->id);
            }
        }
        mode = cfg_int(c, mf);
        if (mode == MM_API) api_panel(s, k);
        else if (mode == MM_DEFAULT && !def) errortext(s, "no local default for this hardware: use an API provider or turn this part off");
        else if (mode == MM_DEFAULT && def) {
            uint32_t col;
            const char *fw = fitword(s, def, &col);
            goome_ui_label(u, "%s, %d MB download%s", def->label, def->size_mb, def->vram_mb ? "" : ", CPU");
            if (fw[0]) goome_ui_same_line(u), goome_ui_badge(u, fw, col);
            dimtext(s, def->note);
        } else if (mode == MM_PATH) {
            goome_ui_input_ex(u, "Path", c->v[vf], VAL_CAP, 0, hints[k]);
            dimtext(s, hints[k]);
            if (s->show_err && (c->v[vf][0] != '/' || !envval_ok(c->v[vf]) || strchr(c->v[vf], ' '))) errortext(s, "needs an absolute path with no spaces");
        } else if (mode == MM_PRESET) {
            int n = model_count(&s->a->models, k);
            for (int i = 0; i < n; i++) {
                const model *m = model_nth(&s->a->models, k, i);
                char row[260];
                snprintf(row, sizeof(row), "%-34s %6d MB   %s %5d MB##%s", m->label, m->size_mb, be == B_CPU ? "RAM " : "VRAM", be == B_CPU ? m->ram_mb : m->vram_mb, m->id);
                if (goome_ui_selectable(u, row, !strcmp(cfg_get(c, vf), m->id))) {
                    if (!model_usable(m, k, be)) goome_ui_toast(u, "that one can't run with this backend", 2000);
                    else cfg_set(c, vf, m->id);
                }
                goome_ui_tooltip(u, m->note);
                uint32_t col;
                const char *fw = fitword(s, m, &col);
                if (fw[0]) goome_ui_same_line(u), goome_ui_badge(u, fw, col);
            }
        }
        goome_ui_pop_id(u);
    }
    if (!any) dimtext(s, "No models needed with what you picked.");
    if (cfg_on(c, F_BOT)) {
        goome_ui_push_id(u, "helper");
        goome_ui_space(u, 6);
        goome_ui_separator(u);
        goome_ui_heading(u, "Helper for hard questions");
        dimtext(s, "Her ask_deepseek tool sends hard questions to a bigger hosted model. Optional.");
        int on = api_on(c, PK_HELPER);
        if (goome_ui_button(u, on ? "Off" : "Off  *")) cfg_set(c, F_AP_HELPER, "");
        goome_ui_same_line(u);
        if (goome_ui_button(u, on ? "Use an API provider  *" : "Use an API provider")) {
            const provider *p = provider_first(&s->a->providers, PK_HELPER);
            if (!on && p) api_pick(c, &s->a->providers, PK_HELPER, p->id);
        }
        if (api_on(c, PK_HELPER)) api_panel(s, PK_HELPER);
        goome_ui_pop_id(u);
    }
    char me[400];
    int mbad;
    if (s->show_err && !cfg_check_step(c, S_MODELS, me, sizeof(me), &mbad)) errortext(s, me);
    int vram = 0, disk = 0;
    fit_need(c, &s->a->models, &vram, &disk);
    goome_ui_space(u, 8);
    goome_ui_separator(u);
    goome_ui_label(u, "Downloads and installs: about %d MB.  VRAM at the busiest moment: about %d MB.", disk, vram);
    if (s->a->have_hw) goome_ui_label(u, "The machine has %d MB free and %d MB of VRAM.", s->a->h.disk_mb, s->a->h.vram_mb);
    char w[2000];
    if (s->a->have_hw && hw_warnings(&s->a->h, c, &s->a->models, w, sizeof(w))) colortext(s, s->warn, w);
}

static void step_access(gui *s)
{
    goome_ui *u = s->u;
    app *a = s->a;
    goome_ui_heading(u, "How you reach her dashboard");
    if (!cfg_on(&a->c, F_BOT)) {
        dimtext(s, "The bot is off, so there is no dashboard.");
        return;
    }
    dimtext(s, "Cloudflare Tunnel: an https address from anywhere, a login in front. Local network: only your LAN, a login in front. Only this machine: nothing leaves the box.");
    goome_ui_space(u, 6);
    draw_fields(s, S_ACCESS);
    char w[400], url[VAL_CAP + 64], err[200];
    if (exposure_check(&a->c, err, sizeof(err))) errortext(s, err);
    else if (exposure_warning(&a->c, w, sizeof(w))) colortext(s, s->warn, w);
    goome_ui_space(u, 6);
    goome_ui_label(u, "The dashboard will be at %s", public_url(&a->c, url, sizeof(url)));
    if (cfg_int(&a->c, F_LOGIN) == L_SSO) {
        char *p = strstr(url, "/cinder/");
        if (p) *p = 0;
        goome_ui_label(u, "Redirect URL for your OAuth app: %s/oauth2/callback", url);
    }
}

static void step_channel(gui *s)
{
    goome_ui *u = s->u;
    app *a = s->a;
    goome_ui_heading(u, "Which builds to install");
    dimtext(s, "Stable (main) is the build to run. Beta is for testing and should work. Dev is the newest code and may break.");
    goome_ui_space(u, 6);
    draw_fields(s, S_CHANNEL);
    if (cfg_on(&a->c, F_BOT) && cfg_on(&a->c, F_AUTO_UPDATE) && channel_of(&a->c, CP_BOT) != CH_STABLE) {
        colortext(s, s->warn, "Auto-update on a beta or dev channel installs every new prerelease by itself, and those can break. It rolls back when she does not come up, but a build that starts and then misbehaves stays until the next one.");
        goome_ui_push_color(u, GOOME_S_TEXT, s->warn);
        goome_ui_checkbox(u, "I understand, keep auto-update on for this channel", &s->au_ack);
        goome_ui_pop(u, 1);
    }
    char w[600];
    if (channel_warning(&a->c, w, sizeof(w))) {
        goome_ui_space(u, 6);
        colortext(s, s->warn, w);
    }
    goome_ui_space(u, 6);
    sbuf sum = {0};
    channel_summary(&a->c, &sum);
    dimtext(s, sum.s ? sum.s : "");
    sb_free(&sum);
}

static void step_review(gui *s)
{
    goome_ui *u = s->u;
    app *a = s->a;
    goome_ui_heading(u, "Here is the plan");
    goome_ui_label(u, "On %s, into %s:", cfg_remote(&a->c) ? cfg_get(&a->c, F_HOST) : "this machine", cfg_get(&a->c, F_PREFIX));
    runner r = {0};
    runner_begin(a, &r, 0);
    for (int i = 0; i < r.tl.n; i++) {
        goome_ui_space(u, 4);
        goome_ui_label(u, "%d. %s%s", i + 1, r.tl.t[i].title, r.tl.t[i].root ? "   (as root)" : "");
        if (r.tl.t[i].does.s) dimtext(s, r.tl.t[i].does.s);
    }
    runner_free(&r);
    goome_ui_space(u, 6);
    goome_ui_label(u, "Local or API");
    sbuf sum = {0};
    api_summary(&a->c, &a->providers, &sum);
    goome_ui_push_num(u, GOOME_S_FONT_SIZE, 14);
    dimtext(s, sum.s ? sum.s : "");
    goome_ui_pop(u, 1);
    sb_clear(&sum);
    goome_ui_space(u, 6);
    goome_ui_label(u, "Channels");
    channel_summary(&a->c, &sum);
    dimtext(s, sum.s ? sum.s : "");
    char cw[600];
    if (channel_warning(&a->c, cw, sizeof(cw))) colortext(s, s->warn, cw);
    sb_free(&sum);
    goome_ui_space(u, 6);
    dimtext(s, "Nothing is removed. An existing cinder.env is backed up before it is replaced. Re-running is safe: finished steps are skipped.");
    static int open_cfg;
    if (goome_ui_collapsing(u, "The config it writes (secrets hidden)", &open_cfg)) {
        static char prev[16384];
        sbuf o = {0};
        app_test_preview(a, &o);
        snprintf(prev, sizeof(prev), "%s", o.s ? o.s : "");
        sb_free(&o);
        goome_ui_text_edit(u, "cfg-preview", prev, sizeof(prev), 260, GOOME_EDIT_READONLY | GOOME_EDIT_MONO);
    }
}

static void step_install(gui *s, int verify)
{
    goome_ui *u = s->u;
    runner *r = &s->run;
    goome_ui_heading(u, verify ? "Checking that everything works" : "Installing");
    if (!s->run_on || s->run_kind != (verify ? RUN_VERIFY : RUN_INSTALL)) return;
    for (int i = 0; i < r->tl.n; i++) {
        const char *mark = i < r->cur ? "done" : i == r->cur && r->failed ? "FAILED" : i == r->cur && !r->finished ? "working" : "waiting";
        uint32_t col = i < r->cur ? s->good : i == r->cur && r->failed ? s->bad : s->dim;
        goome_ui_badge(u, mark, col);
        goome_ui_same_line(u);
        goome_ui_label(u, "%s", r->tl.t[i].title);
        if (i == r->cur && !r->finished && !r->failed) goome_ui_same_line(u), goome_ui_spinner(u, 16);
    }

    if (verify && r->finished) {
        goome_ui_space(u, 6);
        colortext(s, r->fails ? s->bad : s->good, r->summary.s ? r->summary.s : "");
        if (goome_ui_button(u, "Run the checks again")) runner_begin(s->a, r, 1);
    }
}

static void step_done(gui *s)
{
    goome_ui *u = s->u;
    app *a = s->a;
    char url[400], id[48] = "", inv[300];
    goome_ui_heading(u, a->mode == EX_TEST ? "Done (test mode)" : "Cinder is installed");
    if (cfg_on(&a->c, F_BOT)) {
        goome_ui_label(u, "Dashboard: %s", public_url(&a->c, url, sizeof(url)));
        if (goome_ui_button(u, "Copy dashboard link")) goome_clipboard_set(s->g, url), goome_ui_toast(u, "Copied", 1500);
        int lg = cfg_int(&a->c, F_LOGIN);
        dimtext(s, lg == L_PASSWORD ? "Log in with the dashboard username and password you picked." : lg == L_SSO ? "Sign in with your provider, only the listed emails get in." : lg == L_CF_ACCESS ? "Cloudflare Access asks for your email first." : "No login, it only answers on that machine.");
        if (cfg_remote(&a->c) && cfg_int(&a->c, F_ACCESS) == A_LOCAL) {
            char t[400];
            snprintf(t, sizeof(t), "It only listens on the target itself. From here: ssh -L %s:127.0.0.1:%s %s@%s, then open the link.", cfg_get(&a->c, F_PROXY_PORT), cfg_get(&a->c, F_PROXY_PORT), cfg_get(&a->c, F_USER), cfg_get(&a->c, F_HOST));
            dimtext(s, t);
        }
        goome_ui_space(u, 6);
        if (token_check(cfg_get(&a->c, F_DISCORD_TOKEN), id, sizeof(id))) {
            invite_url(id, inv, sizeof(inv));
            goome_ui_label(u, "Invite her to your server:");
            dimtext(s, inv);
            if (goome_ui_button(u, "Copy invite link")) goome_clipboard_set(s->g, inv), goome_ui_toast(u, "Copied", 1500);
        }
        goome_ui_space(u, 6);
        goome_ui_label(u, "Next steps");
        dimtext(s, "1. In the Discord developer portal, Bot page: turn on the Message Content and Server Members intents.\n2. Invite her with the link above.\n3. Say hi to her in your server.");
        if (cfg_on(&a->c, F_BROWSER)) dimtext(s, "4. Brave: brave://extensions, turn on Developer mode, Load unpacked, pick the browser folder in the install folder. The bridge token is CINDER_BRIDGE_TOKEN in cinder.env.");
        char t[300];
        if (cfg_on(&a->c, F_AUTO_UPDATE)) snprintf(t, sizeof(t), "Auto-update is on: every %d minutes it looks for new versions of every part (bot on %s). sh <install folder>/updater/cinder-update.sh --status shows what it sees.", au_minutes(&a->c), channel_name(channel_of(&a->c, CP_BOT)));
        else snprintf(t, sizeof(t), "Auto-update is off. Run the installer again and tick it on the Channel step to turn it on (channel %s).", channel_name(channel_of(&a->c, CP_BOT)));
        dimtext(s, t);
    }
    if (channel_of(&a->c, CP_INSTALLER) != CH_STABLE) {
        char t[300];
        snprintf(t, sizeof(t), "Installer channel: %s. sh install.sh --prebuilt --channel %s fetches that build next time.", channel_label(channel_of(&a->c, CP_INSTALLER)), channel_name(channel_of(&a->c, CP_INSTALLER)));
        dimtext(s, t);
    }
    if (a->mode == EX_TEST) {
        goome_ui_space(u, 8);
        goome_ui_separator(u);
        colortext(s, s->warn, "TEST MODE: nothing was changed. A real run would have:");
        runner r = {0};
        runner_begin(a, &r, 0);
        for (int i = 0; i < r.tl.n; i++) {
            goome_ui_label(u, "%d. %s", i + 1, r.tl.t[i].title);
            if (r.tl.t[i].does.s) dimtext(s, r.tl.t[i].does.s);
        }
        runner_free(&r);
        char t[700];
        snprintf(t, sizeof(t), "The config preview and log are in %s", a->test_dir);
        dimtext(s, t);
    }
}

static int can_next(gui *s, char *why, size_t cap)
{
    app *a = s->a;
    int bad;
    switch (a->step) {
    case S_TARGET:
        if (!cfg_check_step(&a->c, S_TARGET, why, cap, &bad)) return 0;
        if (!a->have_hw) return snprintf(why, cap, "press Check the machine first"), 0;
        if (s->xfce_running) return snprintf(why, cap, "wait for the XFCE install to finish"), 0;
        if (a->ex.sudo == SUDO_PASS && !cfg_get(&a->c, F_SUDO_PASS)[0] && a->mode == EX_REAL) return snprintf(why, cap, "sudo there wants a password, fill it in"), 0;
        if (field_shown(&a->c, F_ROCM_INSTALL) && cfg_on(&a->c, F_ROCM_INSTALL) && !s->rocm_ack) return snprintf(why, cap, "confirm the ROCm install, or untick it to stay on Vulkan"), 0;
        return 1;
    case S_WHAT:
        if (!cfg_check_step(&a->c, S_WHAT, why, cap, &bad)) return 0;
        if (s->xfce_running) return snprintf(why, cap, "wait for the XFCE install to finish"), 0;
        if (desk_blocked(&a->c, &a->h)) return snprintf(why, cap, "her desktop needs XFCE: switch to XFCE or turn her desktop features off"), 0;
        if (field_shown(&a->c, F_SUDOERS) && cfg_on(&a->c, F_SUDOERS) && !s->sudo_ack) return snprintf(why, cap, "confirm the sudo rule (or turn it off)"), 0;
        return 1;
    case S_CONFIG:
    case S_ACCESS:
    case S_CHANNEL:
        if (!cfg_check_step(&a->c, a->step, why, cap, &bad)) return 0;
        if (cfg_on(&a->c, F_BOT) && cfg_on(&a->c, F_AUTO_UPDATE) && channel_of(&a->c, CP_BOT) != CH_STABLE && !s->au_ack) return snprintf(why, cap, "confirm auto-update on a %s channel, or turn it off", channel_name(channel_of(&a->c, CP_BOT))), 0;
        return 1;
    case S_MODELS:
        for (int k = 0; k < MK_COUNT; k++) {
            int vf = model_value_field(k);
            if (model_enabled(&a->c, k) && cfg_int(&a->c, model_mode_field(k)) == MM_PATH && (a->c.v[vf][0] != '/' || !envval_ok(a->c.v[vf]) || strchr(a->c.v[vf], ' ')))
                return snprintf(why, cap, "a model path needs to be an absolute path with no spaces"), 0;
            if (model_enabled(&a->c, k) && cfg_int(&a->c, model_mode_field(k)) == MM_DEFAULT && !model_default_be(&a->models, k, kind_be(&a->c, k), a->have_hw ? a->h.ram_mb : 0, a->have_hw ? a->h.vram_mb : 0))
                return snprintf(why, cap, "pick something for every part"), 0;
        }
        return cfg_check_step(&a->c, S_MODELS, why, cap, &bad);
    case S_INSTALL:
    case S_VERIFY:
        if (!s->run.finished) return snprintf(why, cap, a->step == S_INSTALL ? "the install is still running" : "the checks are still running"), 0;
        return 1;
    }
    return 1;
}

static void enter_step(gui *s, int step)
{
    app *a = s->a;
    a->step = step;
    s->nav++;
    s->show_err = 0, s->err[0] = 0, s->probe_msg[0] = 0;
    if (step == S_ACCESS && !cfg_get(&a->c, F_LAN_IP)[0] && a->h.lan_ip[0]) cfg_set(&a->c, F_LAN_IP, a->h.lan_ip);
    if (step == S_INSTALL && !(s->run_on && s->run_kind == RUN_INSTALL)) {
        runner_begin(a, &s->run, 0);
        s->run_on = 1, s->run_kind = RUN_INSTALL;
        log_add(s, a->mode == EX_TEST ? "[test] walking through the install, nothing runs\n" : "starting the install\n");
    }
    if (step == S_VERIFY) {
        runner_begin(a, &s->run, 1);
        s->run_on = 1, s->run_kind = RUN_VERIFY;
    }
    app_save(a);
}

static void tick_jobs(gui *s)
{
    sbuf lines = {0};
    if (s->run_on) {
        for (int i = 0; i < 8; i++) {
            int before = s->run.cur;
            runner_step(s->a, &s->run, &lines);
            if (s->run.finished || s->run.failed || (s->run.running && before == s->run.cur)) break;
        }
    }
    if (s->xfce_running && ex_poll(&s->a->ex, &s->xj, &lines)) {
        s->xfce_running = 0;
        sbuf o = {0};
        app_after_switch(s->a, s->xj.code, &o);
        snprintf(s->switch_msg, sizeof(s->switch_msg), "%s", o.s ? o.s : "");
        sb_add(&lines, o.s ? o.s : "");
        sb_free(&o);
        sb_free(&s->xj.buf);
    }
    log_add(s, lines.s);
    sb_free(&lines);
}

static void error_row(gui *s, int failed)
{
    app *a = s->a;
    char msg[600];
    int any = 0;
    if (failed && s->run.cur < s->run.tl.n) {
        snprintf(msg, sizeof(msg), "%s failed (exit %d). The log below says why, the full log is %s/install.log. Retry it or skip it.", s->run.tl.t[s->run.cur].title, s->run.j.code, a->state_dir);
        errortext(s, msg);
        any = 1;
    }
    if (s->err[0]) errortext(s, s->err), any = 1;
    if (s->probe_msg[0] && !a->have_hw && a->step == S_TARGET) errortext(s, s->probe_msg), any = 1;
    if (any) goome_ui_space(s->u, 2);
}

static void log_tail(gui *s, int nlines)
{
    sb_clear(&s->tail);
    if (!s->log.s) {
        sb_add(&s->tail, "");
        return;
    }
    const char *e = s->log.s + s->log.len;
    const char *p = e;
    int n = 0;
    while (p > s->log.s) {
        if (p[-1] == '\n' && p != e && ++n >= nlines) break;
        p--;
    }
    sb_add(&s->tail, p);
}

static void frame(gui *s)
{
    app *a = s->a;
    goome_ui *u = s->u;
    goome_ui_app(u, "Cinder installer", GOOME_APP_STATUSBAR);
    if (a->mode != EX_REAL) {
        goome_ui_push_color(u, GOOME_S_TEXT, s->warn);
        goome_ui_heading(u, a->mode == EX_TEST ? "TEST MODE: nothing is installed, changed or downloaded" : "DRY RUN: commands are printed, not run");
        goome_ui_pop(u, 1);
    }
    goome_ui_split_begin(u, "side", 0, &s->side);
    for (int i = 0; i < S_COUNT; i++) {
        char row[80];
        snprintf(row, sizeof(row), "%s %s##st%d", i < a->step ? "+" : i == a->step ? ">" : " ", STEP_NAMES[i], i);
        if (goome_ui_selectable(u, row, i == a->step) && i < a->step && a->step != S_INSTALL && !(a->step == S_VERIFY && !s->run.finished)) enter_step(s, i);
    }
    goome_ui_split_next(u);
    char nav[32];
    snprintf(nav, sizeof(nav), "nav%d", s->nav);
    goome_ui_push_id(u, nav);
    goome_ui_split_begin(u, "main", 1, &s->vsplit);
    goome_ui_pop_id(u);
    goome_ui_push_id(u, nav);
    switch (a->step) {
    case S_WELCOME: step_welcome(s); break;
    case S_TARGET: step_target(s); break;
    case S_WHAT:
        goome_ui_heading(u, "What to install");
        if (a->have_hw) backends_view(s, 0);
        draw_fields(s, S_WHAT);
        if (field_shown(&a->c, F_SUDOERS) && cfg_on(&a->c, F_SUDOERS)) {
            goome_ui_push_color(u, GOOME_S_TEXT, s->warn);
            goome_ui_checkbox(u, "I understand the bot's account gets root-level systemd-run, add the rule", &s->sudo_ack);
            goome_ui_pop(u, 1);
        }
        if (cfg_on(&a->c, F_DESKTOP) && a->have_hw) {
            goome_ui_separator(u);
            goome_ui_heading(u, "XFCE");
            desk_panel(s);
            if (s->xfce_running) goome_ui_spinner(u, 18);
            if (s->switch_msg[0]) dimtext(s, s->switch_msg);
        }
        break;
    case S_ACCESS: step_access(s); break;
    case S_CHANNEL: step_channel(s); break;
    case S_MODELS: step_models(s); break;
    case S_CONFIG:
        goome_ui_heading(u, "Settings");
        dimtext(s, "Every setting has a default. Secrets are never saved by the installer or written to its log.");
        goome_ui_space(u, 6);
        draw_fields(s, S_CONFIG);
        break;
    case S_REVIEW: step_review(s); break;
    case S_INSTALL: step_install(s, 0); break;
    case S_VERIFY: step_install(s, 1); break;
    case S_DONE: step_done(s); break;
    }
    goome_ui_pop_id(u);
    goome_ui_split_next(u);
    double frac = a->step == S_INSTALL && s->run_on && s->run_kind == RUN_INSTALL ? (s->run.tl.n ? (double)s->run.cur / s->run.tl.n : 0) : (double)a->step / (S_COUNT - 1);
    char ptxt[120];
    if (a->step == S_INSTALL && s->run.tl.n) snprintf(ptxt, sizeof(ptxt), "install %d of %d", s->run.cur < s->run.tl.n ? s->run.cur + 1 : s->run.tl.n, s->run.tl.n);
    else snprintf(ptxt, sizeof(ptxt), "step %d of %d: %s", a->step + 1, S_COUNT, STEP_NAMES[a->step]);
    goome_ui_progress(u, frac, ptxt);
    char why[300] = "";
    int ok = can_next(s, why, sizeof(why));
    int back_ok = a->step > S_WELCOME && a->step != S_INSTALL && !(a->step == S_VERIFY && !s->run.finished) && a->step != S_DONE;
    int failed = s->run_on && s->run.failed && (a->step == S_INSTALL || a->step == S_VERIFY);
    goome_ui_row(u, 3);
    if (failed) {
        if (goome_ui_button(u, "Retry this step")) runner_retry(&s->run), s->err[0] = 0;
    } else if (back_ok) {
        if (goome_ui_button(u, "Back")) enter_step(s, a->step - 1);
    } else
        goome_ui_label(u, "%s", "");
    if (goome_ui_button(u, "Show the full log")) s->log_open = 1;
    const char *next = a->step == S_REVIEW ? (a->mode == EX_REAL ? "Install" : "Walk through the install") : a->step == S_DONE ? "Close" : "Next";
    if (failed) {
        if (goome_ui_button(u, "Skip it")) runner_skip(&s->run), s->err[0] = 0;
    } else if (goome_ui_button(u, next)) {
        if (a->step == S_DONE) s->quit = 1;
        else if (!ok) s->show_err = 1, snprintf(s->err, sizeof(s->err), "%s", why);
        else if (a->step == S_TARGET && app_check_sudo(a, why, sizeof(why))) s->show_err = 1, snprintf(s->err, sizeof(s->err), "%s", why);
        else enter_step(s, a->step + 1);
    }
    error_row(s, failed);
    log_tail(s, LOG_LINES);
    static char view[8192];
    snprintf(view, sizeof(view), "%s", s->tail.s ? s->tail.s : "");
    goome_ui_text_edit(u, "log", view, sizeof(view), LOG_LINES * 24 + 14, GOOME_EDIT_READONLY | GOOME_EDIT_MONO);
    goome_ui_split_end(u);
    goome_ui_split_end(u);
    char st[600];
    snprintf(st, sizeof(st), "%s   target: %s   log: %s/install.log", a->mode == EX_TEST ? "TEST MODE" : a->mode == EX_DRY ? "DRY RUN" : "cinder-installer " APP_VERSION, cfg_remote(&a->c) ? cfg_get(&a->c, F_HOST) : "this machine", a->state_dir);
    goome_ui_statusbar(u, st);
    xfce_modal(s);
    if (goome_ui_modal_begin(u, "Trust this machine?", &s->host_open)) {
        goome_ui_wrapped(u, s->hostfp);
        goome_ui_space(u, 6);
        if (goome_ui_button(u, "Trust it and connect")) {
            app_trust_host(a);
            s->probing = 1, a->ex.connected = 0;
            goome_ui_popup_close(u);
        }
        goome_ui_same_line(u);
        if (goome_ui_button(u, "Cancel")) goome_ui_popup_close(u);
        goome_ui_modal_end(u);
    }
    if (goome_ui_modal_begin(u, "Full log", &s->log_open)) {
        static char full[LOG_CAP + 1];
        snprintf(full, sizeof(full), "%s", s->log.s ? s->log.s : "");
        goome_ui_size(u, 900, 0);
        goome_ui_text_edit(u, "fulllog", full, sizeof(full), 440, GOOME_EDIT_READONLY | GOOME_EDIT_MONO);
        if (goome_ui_button(u, "Close")) goome_ui_popup_close(u);
        goome_ui_modal_end(u);
    }
    goome_ui_app_end(u);
}

int run_gui(app *a)
{
    int err = 0;
    goome *g = goome_open(&(goome_opts){.title = "Cinder installer", .mode = GOOME_MODE_WINDOW, .width = 1060, .height = 740, .min_width = 780, .min_height = 560, .window_flags = GOOME_WINDOW_RESIZABLE | GOOME_WINDOW_CENTER}, &err);
    if (!g) return 99;
    gui s;
    memset(&s, 0, sizeof(s));
    s.a = a, s.g = g, s.side = 0.2, s.vsplit = 0.6;
    s.u = goome_ui_new(g);
    if (!s.u) {
        goome_close(g);
        return 99;
    }
    goome_theme *t = goome_ui_theme(s.u);
    goome_font *f = t->font;
    goome_ui_theme_make(t, 0xFFE5484D, 1, 9);
    t->font = f;
    t->bg = 0xFF141416, t->panel = 0xFF1C1C20, t->input_bg = 0xFF26262B, t->border = 0xFF34343A, t->text = 0xFFF2F2F4, t->accent_text = 0xFFFFFFFF;
    t->focus = 0xFFFF6B70, t->select = 0x66E5484D, t->caret = 0xFFFF6B70, t->link = 0xFFFF8A8E;
    s.accent = 0xFFFF7A7E, s.dim = t->text_dim, s.warn = 0xFFFFB020, s.good = 0xFF5FCF80, s.bad = 0xFF9E1B32;
    int test = !strncmp(goome_backend_name(g), "test", 4);
    if (a->mode == EX_TEST && a->goto_step > 0) {
        cfg_set(&a->c, F_DISCORD_TOKEN, "MTIzNDU2Nzg5MDEyMzQ1Njc4OQ.Gexamp.le0000000000000000000000000000000000000");
        cfg_set(&a->c, F_GUILD_ID, "123456789012345678");
        cfg_set(&a->c, F_OWNER_ID, "234567890123456789");
        cfg_set(&a->c, F_DASH_PASS, "example-password");
        cfg_set(&a->c, F_ACCESS, "0");
        cfg_set(&a->c, F_LOGIN, "2");
        cfg_set(&a->c, F_CF_METHOD, "1");
        cfg_set(&a->c, F_CF_HOST, "cinder.example.com");
        cfg_set(&a->c, F_CF_API, "cf-example-token");
        cfg_set(&a->c, F_EMAILS, "you@example.com");
        a->fake_xfce = a->goto_step > S_TARGET;
        do_probe(&s);
        for (int i = 1; i <= a->goto_step && i < S_COUNT; i++) enter_step(&s, i);
    }
    goome_pacer pace = {0};
    while (!s.quit) {
        goome_event ev;
        int busy = s.probing || s.xfce_running || (s.run_on && !s.run.finished && !s.run.failed);
        int wait = test || busy || goome_ui_animating(s.u) ? goome_pace(&pace, 60) : 250;
        while (goome_poll(g, &ev, wait) > 0) {
            if (ev.type == GOOME_QUIT || ev.type == GOOME_CLOSE) s.quit = 1;
            goome_ui_feed(s.u, &ev);
            wait = 0;
        }
        if (s.quit) break;
        if (s.probing == 2) do_probe(&s), s.probing = 0;
        tick_jobs(&s);
        if (!goome_ui_begin(s.u, 0)) continue;
        frame(&s);
        goome_ui_end(s.u);
    }
    app_save(a);
    runner_free(&s.run);
    sb_free(&s.log);
    sb_free(&s.tail);
    goome_ui_free(s.u);
    goome_close(g);
    return 0;
}
