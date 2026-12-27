#define _DEFAULT_SOURCE
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core.h"

static int askpass(void)
{
    const char *f = getenv("CINDER_ASKPASS_FILE");
    sbuf b = {0};
    if (!f || read_file(f, &b)) return 1;
    printf("%s\n", b.s);
    memset(b.s, 0, b.len);
    sb_free(&b);
    return 0;
}

static void usage(void)
{
    printf("cinder-installer %s\n\n"
           "  --test        walk through everything with nothing run, written or downloaded (fake hardware)\n"
           "  --dry-run     check the real machine, then print every command instead of running it\n"
           "  --gui         the window, and an error when it can't open\n"
           "  --tui         the full-screen terminal version, also over ssh\n"
           "  --text        plain questions, one after the other\n"
           "                (with none of these: the window if there is a display, else the terminal version)\n"
           "  --answers F   take the answers from a file (key=value, see the README)\n"
           "  --yes         don't ask anything, install with those answers and the defaults\n"
           "  --write-answers F  save what you picked for next time, without the secrets\n"
           "  --fresh       ignore answers saved from an earlier run\n"
           "  --models F    use another preset file instead of models.json\n"
           "  --gpu none|nvidia|amd|amd-norocm|intel  with --test: pretend the machine has that GPU (or none)\n"
           "  --channel stable|beta|dev  release channel to start with (beta and dev are prereleases)\n"
           "  --installer-channel stable|beta|dev  channel for the prebuilt installer, if it differs\n"
           "  --goto-step N open the window on step N (for screenshots, needs --test)\n",
           APP_VERSION);
}

static void find_models(char *out, size_t cap)
{
    char exe[600] = "";
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = 0;
        char *dir = dirname(exe);
        const char *tries[] = {"%s/../models.json", "%s/models.json"};
        for (int i = 0; i < 2; i++) {
            snprintf(out, cap, tries[i], dir);
            if (access(out, R_OK) == 0) return;
        }
    }
    snprintf(out, cap, "models.json");
}

static int channel_opt(const char *s, const char *name, const char *next, int *i, int *out)
{
    size_t n = strlen(name);
    const char *v = NULL;
    if (!strcmp(s, name)) {
        if (!next) return fprintf(stderr, "%s takes stable, beta or dev\n", name), -1;
        v = next, (*i)++;
    } else if (!strncmp(s, name, n) && s[n] == '=')
        v = s + n + 1;
    else
        return 0;
    *out = channel_parse(v);
    if (*out < 0) return fprintf(stderr, "%s takes stable, beta or dev, not %s\n", name, v), -1;
    return 1;
}

static int pick_ui(app *a, int text, int tui, int gui, int yes)
{
    char why[200] = "";
    int r = 99, display = getenv("DISPLAY") || getenv("WAYLAND_DISPLAY") || getenv("GOOME_BACKEND");
    if (yes) return run_unattended(a);
    if (text) return run_text(a);
    if (!tui && display) r = run_gui(a);
    if (r != 99) return r;
    if (gui) return fprintf(stderr, "--gui: %s\n", display ? "the window could not open on this display" : "there is no display here (DISPLAY and WAYLAND_DISPLAY are empty)"), 1;
    if (!tui && display) fprintf(stderr, "no window could be opened, using the terminal version\n");
    if (tui_possible(why, sizeof(why)) && (r = run_tui(a)) != 99) return r;
    if (tui) return fprintf(stderr, "--tui: %s\n", why[0] ? why : "this terminal does not work for it"), 1;
    if (isatty(0)) return fprintf(stderr, "%s, using plain questions\n", why[0] ? why : "the terminal version did not start"), run_text(a);
    fprintf(stderr, "there is no terminal to ask you anything here. Use --answers FILE --yes, see the README.\n");
    return 2;
}

int main(int argc, char **argv)
{
    int mode = EX_REAL, text = 0, tui = 0, gui = 0, yes = 0, fresh = 0, goto_step = -1, gpu = -1, channel = -1, ichannel = -1, r;
    char models[700] = "", why[400];
    const char *answers = NULL, *answers_out = NULL;
    if (getenv("SSH_ASKPASS_REQUIRE") && getenv("CINDER_ASKPASS_FILE")) return askpass();
    for (int i = 1; i < argc; i++) {
        const char *s = argv[i];
        if (!strcmp(s, "--askpass")) return askpass();
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;
        if ((r = channel_opt(s, "--channel", next, &i, &channel)) || (r = channel_opt(s, "--installer-channel", next, &i, &ichannel))) {
            if (r < 0) return 2;
            continue;
        }
        if (!strcmp(s, "--prebuilt")) continue;
        if (!strcmp(s, "--test")) mode = EX_TEST;
        else if (!strcmp(s, "--dry-run")) mode = mode == EX_TEST ? EX_TEST : EX_DRY;
        else if (!strcmp(s, "--text") || !strcmp(s, "-text")) text = 1, tui = gui = 0;
        else if (!strcmp(s, "--tui") || !strcmp(s, "-tui")) tui = 1, text = gui = 0;
        else if (!strcmp(s, "--gui") || !strcmp(s, "-gui")) gui = 1, text = tui = 0;
        else if (!strcmp(s, "--yes") || !strcmp(s, "-y")) yes = 1;
        else if (!strcmp(s, "--answers") && next) answers = argv[++i];
        else if (!strncmp(s, "--answers=", 10)) answers = s + 10;
        else if (!strcmp(s, "--write-answers") && next) answers_out = argv[++i];
        else if (!strncmp(s, "--write-answers=", 16)) answers_out = s + 16;
        else if (!strcmp(s, "--fresh")) fresh = 1;
        else if (!strcmp(s, "--models") && i + 1 < argc) snprintf(models, sizeof(models), "%s", argv[++i]);
        else if (!strcmp(s, "--goto-step") && i + 1 < argc) goto_step = atoi(argv[++i]);
        else if (!strcmp(s, "--gpu") && i + 1 < argc) {
            const char *g = argv[++i];
            if (!strcmp(g, "none")) gpu = 0;
            else if (!strcmp(g, "nvidia")) gpu = 1;
            else if (!strcmp(g, "amd")) gpu = 2;
            else if (!strcmp(g, "intel")) gpu = 3;
            else if (!strcmp(g, "amd-norocm")) gpu = 4;
            else return fprintf(stderr, "--gpu takes none, nvidia, amd, amd-norocm or intel\n"), 2;
        }
        else if (!strcmp(s, "--version")) return printf("%s\n", APP_VERSION), 0;
        else if (!strcmp(s, "-h") || !strcmp(s, "--help")) return usage(), 0;
        else return fprintf(stderr, "unknown option %s (try --help)\n", s), 2;
    }
    if (!models[0]) find_models(models, sizeof(models));
    app a;
    if (app_init(&a, mode, models)) return 1;
    if (fresh) unlink(a.state_file);
    if (gpu >= 0) {
        if (mode != EX_TEST) return fprintf(stderr, "--gpu only works with --test, a real run checks the hardware\n"), 2;
        a.fake_gpu = gpu;
    }
    a.channel_arg = channel;
    a.installer_arg = ichannel;
    app_channel_args(&a);
    a.text = text;
    a.goto_step = goto_step;
    snprintf(a.answers, sizeof(a.answers), "%s", answers ? answers : "");
    snprintf(a.answers_out, sizeof(a.answers_out), "%s", answers_out ? answers_out : "");
    if (answers_load(&a, answers, why, sizeof(why))) {
        fprintf(stderr, "%s\n", why);
        app_free(&a);
        return 2;
    }
    r = pick_ui(&a, text, tui, gui, yes);
    app_free(&a);
    return r;
}
