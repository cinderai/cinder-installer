#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core.h"

static int fails, checks;

#define CHECK(cond)                                                    \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) fails++, printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } while (0)

static const char *TOKEN = "MTIzNDU2Nzg5MDEyMzQ1Njc4OQ.Gexamp.le0000000000000000000000000000000000000";
static char scratch[600];

static int has(const char *hay, const char *needle) { return hay && strstr(hay, needle) != NULL; }

static void test_argv(void)
{
    executor e;
    ex_init(&e, EX_REAL, scratch);
    const char *argv[32];
    char store[4096];
    e.sudo = SUDO_NONE;
    CHECK(ex_argv(&e, 0, argv, 32, store, sizeof(store)) == 2);
    CHECK(!strcmp(argv[0], "sh") && !strcmp(argv[1], "-s") && argv[2] == NULL);
    e.sudo = SUDO_PASS;
    int n = ex_argv(&e, 1, argv, 32, store, sizeof(store));
    CHECK(n == 7 && !strcmp(argv[0], "sudo") && !strcmp(argv[1], "-k") && !strcmp(argv[2], "-S") && !strcmp(argv[4], "") && !strcmp(argv[6], "-s"));
    e.sudo = SUDO_NOPASS;
    n = ex_argv(&e, 1, argv, 32, store, sizeof(store));
    CHECK(n == 4 && !strcmp(argv[1], "-n"));
    e.sudo = SUDO_ROOT;
    CHECK(ex_argv(&e, 1, argv, 32, store, sizeof(store)) == 2);
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_TARGET, "1");
    cfg_set(&c, F_HOST, "cinder-host.example");
    cfg_set(&c, F_USER, "example");
    cfg_set(&c, F_PORT, "2222");
    ex_target(&e, &c);
    e.sudo = SUDO_NOPASS;
    n = ex_argv(&e, 1, argv, 32, store, sizeof(store));
    CHECK(n > 8 && !strcmp(argv[0], "ssh") && !strcmp(argv[1], "-S"));
    CHECK(!strcmp(argv[n - 1], "sudo -n sh -s") && !strcmp(argv[n - 2], "--") && !strcmp(argv[n - 3], "example@cinder-host.example"));
    int saw_port = 0, saw_batch = 0;
    for (int i = 0; i < n; i++) saw_port |= !strcmp(argv[i], "2222"), saw_batch |= !strcmp(argv[i], "BatchMode=yes");
    CHECK(saw_port && saw_batch);
    CHECK(ex_argv(&e, 1, argv, 4, store, sizeof(store)) < 0);
    ex_close(&e);
}

static void test_quote_redact(void)
{
    char q[64];
    CHECK(!strcmp(sh_quote("it's", q, sizeof(q)), "'it'\\''s'"));
    CHECK(sh_quote("abc", q, 3) == NULL);
    executor e;
    memset(&e, 0, sizeof(e));
    ex_secret(&e, "hunter22");
    ex_secret(&e, "abc");
    ex_secret(&e, "hunter22x");
    sbuf out = {0};
    redact(&e, "pw=hunter22 and hunter22x, abc", &out);
    CHECK(!strcmp(out.s, "pw=**** and ****, abc"));
    sb_free(&out);
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_DASH_PASS, "correct horse");
    ex_secrets_from(&e, &c);
    redact(&e, TOKEN, &out);
    CHECK(!strcmp(out.s, "****"));
    sb_free(&out);
}

static void test_config(void)
{
    char id[48];
    CHECK(token_check(TOKEN, id, sizeof(id)));
    CHECK(!strcmp(id, "1234567890123456789"));
    CHECK(!token_check("not.a.token", id, sizeof(id)));
    CHECK(!token_check("MTIzNDU2Nzg5MDEyMzQ1Njc4OQ.Gexamp", id, sizeof(id)));
    CHECK(!token_check("aGVsbG8gd29ybGQgaGVsbG8.Gexamp.le0000000000000000000000000000000000000", id, sizeof(id)));
    CHECK(snowflake_ok("123456789012345678"));
    CHECK(!snowflake_ok("12345"));
    CHECK(!snowflake_ok("12345678901234567a"));
    CHECK(envval_ok("plain value"));
    CHECK(!envval_ok("a\nb") && !envval_ok("$(x)") && !envval_ok("a\"b") && !envval_ok(" lead"));
    char inv[300];
    invite_url("1234567890123456789", inv, sizeof(inv));
    CHECK(has(inv, "client_id=1234567890123456789") && has(inv, "scope=bot%20applications.commands"));

    cfg c;
    char err[200];
    cfg_test_mode = 0;
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, "nope");
    CHECK(!cfg_check(&c, F_DISCORD_TOKEN, err, sizeof(err)));
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    CHECK(cfg_check(&c, F_DISCORD_TOKEN, err, sizeof(err)));
    cfg_set(&c, F_PREFIX, "/");
    CHECK(!cfg_check(&c, F_PREFIX, err, sizeof(err)));
    cfg_set(&c, F_PREFIX, "/srv/my cinder");
    CHECK(!cfg_check(&c, F_PREFIX, err, sizeof(err)));
    cfg_set(&c, F_PREFIX, "~/cinder");
    CHECK(cfg_check(&c, F_PREFIX, err, sizeof(err)));
    char p[VAL_CAP];
    CHECK(!strcmp(resolve_prefix(&c, "/home/example", p, sizeof(p)), "/home/example/cinder"));
    cfg_set(&c, F_TARGET, "1");
    cfg_set(&c, F_HOST, "-oProxyCommand=x");
    CHECK(!cfg_check(&c, F_HOST, err, sizeof(err)));
    cfg_set(&c, F_GUILD_ID, "");
    CHECK(!cfg_check(&c, F_GUILD_ID, err, sizeof(err)));
    cfg_test_mode = 1;
    CHECK(cfg_check(&c, F_GUILD_ID, err, sizeof(err)));
    cfg_test_mode = 0;
    cfg_set(&c, F_WEB_PORT, "8090");
    cfg_set(&c, F_PROXY_PORT, "8090");
    cfg_set(&c, F_GUILD_ID, "123456789012345678");
    cfg_set(&c, F_DASH_PASS, "longenough");
    int bad = -1;
    CHECK(!cfg_check_step(&c, S_ACCESS, err, sizeof(err), &bad) && bad == F_PROXY_PORT);

    model_list ml;
    CHECK(models_load("models.json", &ml, err, sizeof(err)) == 0);
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_GUILD_ID, "123456789012345678");
    cfg_set(&c, F_BOT_NAME, "Ember");
    cfg_set(&c, F_BROWSER, "1");
    cfg_set(&c, F_BRIDGE_TOKEN, "bridgetok");
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nDISCORD_TOKEN=" "MTIzNDU2Nzg5MDEyMzQ1Njc4OQ"));
    CHECK(has(env.s, "\nLOCAL_MODEL=huihui_ai/qwen3-abliterated:8b\n"));
    CHECK(has(env.s, "\nWHISPER_HOTWORDS=Ember\n"));
    CHECK(has(env.s, "\nCINDER_ROOT=/srv/cinder/app\n"));
    CHECK(has(env.s, "\nCINDER_BRIDGE=1\n") && has(env.s, "\nCINDER_BRIDGE_TOKEN=bridgetok\n"));
    CHECK(!has(env.s, "HUB"));
    CHECK(has(env.s, "\nWEB_KEY=@AUTO@\n") && has(env.s, "\nWHISPER_DEVICE=cuda\n") && !has(env.s, "LLM_TIMEOUT"));
    CHECK(has(env.s, "\nIMAGE_CHECKPOINT=/srv/cinder/checkpoints/animagine-xl-4.0.safetensors\n"));
    sb_clear(&env);
    cfg_set(&c, F_IMAGE, "1");
    cfg_set(&c, F_M_TTS_MODE, "1");
    cfg_set(&c, F_M_TTS, "/opt/voices/my-voice.onnx");
    cfg_set(&c, F_M_CHAT_MODE, "2");
    cfg_set(&c, F_M_CHAT, "qwen3-4b");
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nPIPER_DIR=/opt/voices\nTTS_VOICE=my-voice\n"));
    CHECK(has(env.s, "\nLOCAL_MODEL=qwen3:4b\n"));
    CHECK(has(env.s, "\nIMAGE_CHECKPOINT=/srv/cinder/checkpoints/animagine-xl-4.0.safetensors\n"));
    sb_free(&env);

    char path[700];
    snprintf(path, sizeof(path), "%s/state.env", scratch);
    cfg_set(&c, F_DASH_PASS, "supersecret1");
    CHECK(cfg_save(&c, path, 3, "packages,folders") == 0);
    sbuf raw = {0};
    read_file(path, &raw);
    CHECK(!has(raw.s, "supersecret1") && !has(raw.s, "MTIzNDU2") && !has(raw.s, "bridgetok"));
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    sb_free(&raw);
    cfg d;
    cfg_defaults(&d);
    int step = 0;
    char done[200] = "";
    CHECK(cfg_load(&d, path, &step, done, sizeof(done)) == 0);
    CHECK(step == 3 && !strcmp(done, "packages,folders") && !strcmp(cfg_get(&d, F_BOT_NAME), "Ember") && !cfg_get(&d, F_DASH_PASS)[0]);
    models_free(&ml);
}

static void test_models(void)
{
    model_list ml;
    char err[300];
    CHECK(models_load("models.json", &ml, err, sizeof(err)) == 0);
    for (int k = 0; k < MK_COUNT; k++) CHECK(model_default(&ml, k) != NULL && model_count(&ml, k) >= 2);
    CHECK(!strcmp(model_default(&ml, MK_CHAT)->name, "huihui_ai/qwen3-abliterated:8b"));
    CHECK(!strcmp(model_default(&ml, MK_STT)->name, "small"));
    CHECK(!strcmp(model_default(&ml, MK_TTS)->name, "en_GB-jenny_dioco-medium"));
    for (int i = 0; i < ml.n; i++) CHECK(ml.m[i].size_mb > 0);
    for (int i = 0; i < ml.n; i++)
        if (!strcmp(ml.m[i].source, "ollama")) CHECK(strchr(ml.m[i].name, ':') != NULL);
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_M_STT_MODE, "2");
    cfg_set(&c, F_M_STT, "whisper-medium");
    CHECK(!strcmp(model_pick(&ml, &c, MK_STT)->name, "medium"));
    cfg_set(&c, F_M_STT, "qwen3-4b");
    CHECK(!strcmp(model_pick(&ml, &c, MK_STT)->name, "small"));
    cfg_set(&c, F_M_STT_MODE, "1");
    CHECK(model_pick(&ml, &c, MK_STT) == NULL);
    models_free(&ml);

    const char *good = "{\"version\": 1, \"models\": [{\"id\": \"a\", \"kind\": \"chat\", \"source\": \"ollama\", \"name\": \"x:1b\", \"size_mb\": 10, \"default\": true, \"tags\": [1, {\"z\": 2}]}]}";
    CHECK(models_parse(good, &ml, err, sizeof(err)) == 0 && ml.n == 1 && ml.m[0].def && !strcmp(ml.m[0].label, "x:1b"));
    models_free(&ml);
    CHECK(models_parse("{\"models\": [{\"id\": \"a\"", &ml, err, sizeof(err)) < 0);
    CHECK(models_parse("{\"models\": [{\"id\": \"a\", \"kind\": \"chat\", \"source\": \"ollama\", \"name\": \"x; rm -rf /\", \"default\": true}]}", &ml, err, sizeof(err)) < 0);
    CHECK(models_parse("{\"models\": [{\"id\": \"a\", \"kind\": \"tts\", \"source\": \"piper\", \"name\": \"v\", \"url\": \"http://x/v.onnx\", \"default\": true}]}", &ml, err, sizeof(err)) < 0);
    CHECK(models_parse("{\"models\": [{\"id\": \"a\", \"kind\": \"tts\", \"source\": \"piper\", \"name\": \"v\", \"url\": \"https://x/$(id).onnx\", \"default\": true}]}", &ml, err, sizeof(err)) < 0);
    CHECK(models_parse("{\"models\": [{\"id\": \"a\", \"kind\": \"chat\", \"source\": \"ollama\", \"name\": \"q\"}]}", &ml, err, sizeof(err)) == 0);
    models_free(&ml);
    CHECK(models_parse("{\"other\": []}", &ml, err, sizeof(err)) < 0);
}

static void test_hw(void)
{
    hw h;
    CHECK(hw_parse(hw_fake(1), &h) == 0);
    CHECK(hw_profile(&h) == P_NVIDIA && !strcmp(h.lan_ip, "192.0.2.10"));
    CHECK(h.ram_mb == 32000 && h.vram_mb == 12288 && h.nvidia == 1 && !strcmp(h.pm, "apt-get") && !strcmp(h.home, "/home/example"));
    CHECK(desk_state(&h) == DESK_OTHER && !strcmp(h.de, "GNOME") && !strcmp(h.display, "wayland"));
    CHECK(hw_parse("os=Debian\r\npm=dnf\r\nram_mb=4000\r\nnvidia=0\r\nsudo=pass\r\nde=XFCE\r\ndisplay=x11\r\n", &h) == 0);
    CHECK(h.ram_mb == 4000 && !strcmp(h.pm, "dnf") && desk_state(&h) == DESK_XFCE);
    CHECK(hw_parse("os=x\npm=apt-get\nxfce_running=1\nde=\ndisplay=x11\nsudo=root\n", &h) == 0 && desk_state(&h) == DESK_XFCE);
    CHECK(hw_parse("os=x\npm=apt-get\nxfce=1\nde=KDE\ndisplay=wayland\nsudo=root\n", &h) == 0 && desk_state(&h) == DESK_XFCE_INSTALLED);
    CHECK(hw_parse("os=x\npm=apt-get\nxfce=0\nde=installed:plasma\ndisplay=none\nsudo=root\n", &h) == 0 && desk_state(&h) == DESK_OTHER);
    CHECK(hw_parse("garbage", &h) < 0);
    CHECK(hw_parse("os=x\npm=pacman\nxfce=0\nde=\ndisplay=none\ndm=0\nsudo=nopass\n", &h) == 0 && desk_state(&h) == DESK_HEADLESS && h.headless);
    cfg c;
    cfg_defaults(&c);
    CHECK(!desk_blocked(&c, &h));
    cfg_set(&c, F_DESKTOP, "1");
    CHECK(desk_blocked(&c, &h));
    hw_parse("os=x\npm=apt-get\nxfce=0\nde=GNOME\ndisplay=wayland\nsudo=root\n", &h);
    CHECK(desk_blocked(&c, &h));
    cfg_set(&c, F_DESKTOP, "0");
    CHECK(!desk_blocked(&c, &h));
    hw_parse("os=x\npm=apt-get\nxfce=1\nde=GNOME\nsudo=root\n", &h);
    cfg_set(&c, F_DESKTOP, "1");
    CHECK(!desk_blocked(&c, &h));
    model_list ml;
    char err[200], w[2000];
    models_load("models.json", &ml, err, sizeof(err));
    cfg_defaults(&c);
    hw_parse("os=x\npm=apt-get\nram_mb=4000\ndisk_mb=3000\nnvidia=0\nsudo=none\nsystemd=0\narch=aarch64\n", &h);
    int n = hw_warnings(&h, &c, &ml, w, sizeof(w));
    CHECK(n >= 6 && has(w, "NVIDIA") && has(w, "RAM") && has(w, "x86_64") && has(w, "systemd") && has(w, "sudo"));
    int vram, disk;
    fit_need(&c, &ml, &vram, &disk);
    CHECK(vram == 5500 + 7700 && disk > 8000);
    models_free(&ml);
    CHECK(has(hw_probe_script(), "nvidia-smi") && has(hw_probe_script(), "xfce4-session") && has(hw_probe_script(), "XDG_CURRENT_DESKTOP"));
}

static void test_pkgs(void)
{
    const char *pms[] = {"apt-get", "dnf", "pacman", "zypper", "apk", "xbps-install"};
    char out[1024];
    for (int i = 0; i < 6; i++) {
        CHECK(pm_install_cmd(pms[i]) != NULL);
        xfce_pkgs(pms[i], 0, 0, out, sizeof(out));
        CHECK(has(out, "xfce4") && has(out, "xdotool") && has(out, "wmctrl"));
        CHECK(!has(out, "lightdm"));
        xfce_pkgs(pms[i], 1, 1, out, sizeof(out));
        CHECK(has(out, "lightdm") && (has(out, "vnc") || has(out, "Xvnc")));
    }
    CHECK(pm_install_cmd("brew") == NULL);
    xfce_pkgs("brew", 1, 1, out, sizeof(out));
    CHECK(out[0] == 0);
    CHECK(has(pm_install_cmd("pacman"), "-Syu"));
    xfce_pkgs("apt-get", 0, 0, out, sizeof(out));
    CHECK(has(out, "xfce4-session") && has(out, "xfwm4") && has(out, "xfce4-panel"));
    xfce_pkgs("dnf", 0, 1, out, sizeof(out));
    CHECK(has(out, "xorg-x11-server-Xvfb") && has(out, "tigervnc"));
    cfg c;
    cfg_defaults(&c);
    pkg_list(&c, "apt-get", out, sizeof(out));
    CHECK(has(out, "caddy") && has(out, "libopus0") && has(out, "python3-venv") && !has(out, "xvfb"));
    cfg_set(&c, F_DESKTOP, "1");
    cfg_set(&c, F_BOT, "0");
    cfg_set(&c, F_STT, "0");
    cfg_set(&c, F_TTS, "0");
    cfg_set(&c, F_IMAGE, "0");
    pkg_list(&c, "pacman", out, sizeof(out));
    CHECK(has(out, "xorg-server-xvfb") && !has(out, "caddy") && !has(out, "python-pip"));

    hw h;
    task t;
    hw_parse("os=x\npm=zypper\nxfce=0\nde=GNOME\ndisplay=x11\ndm=1\nsudo=root\nhome=/root\n", &h);
    xfce_task(&c, &h, &t);
    CHECK(t.root && has(t.script.s, "zypper --non-interactive install") && has(t.script.s, "xfce4-session") && has(t.script.s, "display-manager.service"));
    CHECK(!has(t.script.s, "remove") && !has(t.script.s, "purge") && !has(t.script.s, " -R"));
    sb_free(&t.script), sb_free(&t.does);
    hw_parse("os=x\npm=apk\nxfce=0\nde=\ndisplay=none\ndm=0\nsudo=root\nhome=/root\n", &h);
    xfce_task(&c, &h, &t);
    CHECK(has(t.script.s, "apk add") && has(t.script.s, "tigervnc") && !has(t.script.s, "lightdm"));
    sb_free(&t.script), sb_free(&t.does);
    hw_parse("os=x\npm=none\nsudo=root\n", &h);
    xfce_task(&c, &h, &t);
    CHECK(has(t.script.s, "exit 1"));
    sb_free(&t.script), sb_free(&t.does);
}

static int write_and_check_sh(const char *name, const char *script)
{
    char path[800], cmd[1000];
    snprintf(path, sizeof(path), "%s/%s.sh", scratch, name);
    if (write_file(path, script, 0600)) return 0;
    snprintf(cmd, sizeof(cmd), "sh -n '%s' 2>&1", path);
    return system(cmd) == 0;
}

static void test_tasks(void)
{
    model_list ml;
    char err[200];
    models_load("models.json", &ml, err, sizeof(err));
    hw h;
    hw_parse(hw_fake(1), &h);
    for (int variant = 0; variant < 4; variant++) {
        cfg c;
        cfg_defaults(&c);
        cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
        cfg_set(&c, F_GH_TOKEN, "github_pat_example1234");
        cfg_set(&c, F_DASH_PASS, "example-password");
        if (variant == 1) {
            cfg_set(&c, F_UNITS, "1");
            cfg_set(&c, F_PREFIX, "~/cinder");
            cfg_set(&c, F_BOT_SRC, "1");
            cfg_set(&c, F_DESKTOP, "1");
            cfg_set(&c, F_VNC, "1");
        }
        if (variant == 2) {
            cfg_set(&c, F_TARGET, "1");
            cfg_set(&c, F_HOST, "cinder-host.example");
            cfg_set(&c, F_BOT_SRC, "2");
            cfg_set(&c, F_BOT_PATH, "/home/example/cinder-publish");
            cfg_set(&c, F_UI_SRC, "1");
            cfg_set(&c, F_UI_PATH, "/home/example/cinder-ui.tar.gz");
            cfg_set(&c, F_IMAGE, "1");
            cfg_set(&c, F_BROWSER, "1");
            cfg_set(&c, F_DAVE, "1");
            cfg_set(&c, F_DAVE_PATH, "/usr/local/lib/libdave.so");
            cfg_set(&c, F_M_CHAT_MODE, "1");
            cfg_set(&c, F_M_CHAT, "/models/chat.gguf");
            cfg_set(&c, F_PERSONA, "/home/example/persona.md");
        }
        if (variant == 3) cfg_set(&c, F_BOT, "0"), cfg_set(&c, F_STT, "0");
        task_list tl;
        tasks_build(&c, &h, &ml, &tl);
        CHECK(tl.n >= 3);
        int saw_env = 0, saw_units = 0, saw_upload = 0;
        for (int i = 0; i < tl.n; i++) {
            char nm[64];
            snprintf(nm, sizeof(nm), "v%d-%s", variant, tl.t[i].id);
            CHECK(write_and_check_sh(nm, tl.t[i].script.s));
            CHECK(tl.t[i].does.s && tl.t[i].does.len > 5);
            if (!strcmp(tl.t[i].id, "config")) {
                saw_env = 1;
                CHECK(has(tl.t[i].script.s, "umask 077") && has(tl.t[i].script.s, "chmod 600") && has(tl.t[i].script.s, "cinder.env.bak-"));
            }
            if (!strcmp(tl.t[i].id, "services")) saw_units = 1;
            if (!strcmp(tl.t[i].id, "services")) CHECK(has(tl.t[i].script.s, variant == 1 ? "systemctl --user" : "UD=/etc/systemd/system"));
            if (tl.t[i].upload_src[0]) saw_upload = 1;
            if (tl.t[i].upload_src[0]) CHECK(has(tl.t[i].upload_dst, "/home/example/.cinder-installer/"));
            CHECK(!has(tl.t[i].script.s, "rm -rf \"$P\"\n") && !has(tl.t[i].script.s, "rm -rf /\n"));
            if (has(tl.t[i].script.s, "gh_get https://api") || has(tl.t[i].script.s, "gh_release cinderai")) CHECK(has(tl.t[i].script.s, "GH_TOKEN="));
        }
        CHECK(saw_env == (variant != 3));
        CHECK(saw_units);
        CHECK(saw_upload == (variant == 2));
        tasks_free(&tl);
        verify_build(&c, &ml, &tl);
        CHECK(tl.n == 1 && tl.t[0].readonly);
        CHECK(write_and_check_sh("verify", tl.t[0].script.s));
        tasks_free(&tl);
    }
    sbuf s = {0};
    CHECK(verify_parse("CHECK|a|ok|fine\nnoise\nCHECK|b|fail|run x\n", &s) == 1);
    CHECK(has(s.s, "1 of 2 checks failed") && has(s.s, "FAIL  b") && has(s.s, "run x"));
    sb_clear(&s);
    CHECK(verify_parse("CHECK|a|ok|fine\n", &s) == 0 && has(s.s, "All good"));
    sb_clear(&s);
    CHECK(verify_parse("", &s) == 1);
    sb_free(&s);
    models_free(&ml);
}


static const char *task_script(const task_list *tl, const char *id)
{
    for (int i = 0; i < tl->n; i++)
        if (!strcmp(tl->t[i].id, id)) return tl->t[i].script.s;
    return NULL;
}

static const char *task_does(const task_list *tl, const char *id)
{
    for (int i = 0; i < tl->n; i++)
        if (!strcmp(tl->t[i].id, id)) return tl->t[i].does.s;
    return NULL;
}

static void test_channels(void)
{
    CHECK(channel_parse("stable") == CH_STABLE && channel_parse("main") == CH_STABLE);
    CHECK(channel_parse("beta") == CH_BETA && channel_parse("dev") == CH_DEV);
    CHECK(channel_parse("nightly") < 0 && channel_parse("") < 0 && channel_parse(NULL) < 0 && channel_parse("Dev") < 0);
    CHECK(!strcmp(channel_branch(CH_STABLE), "main") && !strcmp(channel_branch(CH_BETA), "beta") && !strcmp(channel_branch(CH_DEV), "dev"));
    CHECK(!strcmp(channel_name(CH_STABLE), "stable") && !strcmp(channel_name(7), "stable") && !strcmp(channel_branch(-1), "main"));

    char url[300];
    CHECK(!strcmp(channel_tarball_url("cinderai/cinder-ui", CH_DEV, url, sizeof(url)), "https://github.com/cinderai/cinder-ui/archive/refs/heads/dev.tar.gz"));
    CHECK(!strcmp(channel_tarball_url("cinderai/cinder-ui", CH_STABLE, url, sizeof(url)), "https://github.com/cinderai/cinder-ui/archive/refs/heads/main.tar.gz"));
    CHECK(!strcmp(channel_release_url("cinderai/cinder", "cinder-linux-x64.tar.gz", CH_STABLE, url, sizeof(url)), "https://github.com/cinderai/cinder/releases/latest/download/cinder-linux-x64.tar.gz"));
    CHECK(!strcmp(channel_release_url("cinderai/cinder", "cinder-linux-x64.tar.gz", CH_BETA, url, sizeof(url)), "https://api.github.com/repos/cinderai/cinder/releases?per_page=50"));

    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_BROWSER, "1");
    for (int p = 0; p < CP_COUNT; p++) CHECK(channel_of(&c, p) == CH_STABLE && channel_used(&c, p));
    char w[600], err[300];
    int bad = -1;
    CHECK(!channel_warning(&c, w, sizeof(w)) && !w[0]);
    CHECK(cfg_check_step(&c, S_CHANNEL, err, sizeof(err), &bad));
    CHECK(!field_shown(&c, F_CH_BOT) && !field_shown(&c, F_CH_INSTALLER));

    channel_set_global(&c, CH_DEV);
    for (int p = 0; p < CP_COUNT; p++) CHECK(channel_of(&c, p) == CH_DEV);
    CHECK(channel_warning(&c, w, sizeof(w)) && has(w, "Dev builds are not the stable release"));
    cfg_set(&c, F_CH_BOT, "2");
    CHECK(channel_of(&c, CP_BOT) == CH_DEV);
    cfg_set(&c, F_CH_SAME, "0");
    CHECK(field_shown(&c, F_CH_BOT) && field_shown(&c, F_CH_UI) && field_shown(&c, F_CH_BROWSER) && field_shown(&c, F_CH_INSTALLER));
    CHECK(channel_of(&c, CP_BOT) == CH_BETA && channel_of(&c, CP_UI) == CH_DEV);
    CHECK(channel_warning(&c, w, sizeof(w)) && has(w, "Beta and dev builds"));
    cfg_set(&c, F_CH_BOT, "9");
    CHECK(!cfg_check_step(&c, S_CHANNEL, err, sizeof(err), &bad) && bad == F_CH_BOT);
    CHECK(channel_of(&c, CP_BOT) == CH_DEV);
    cfg_set(&c, F_CH_BOT, "1");
    CHECK(cfg_check_step(&c, S_CHANNEL, err, sizeof(err), &bad));
    CHECK(channel_of(&c, CP_BOT) == CH_STABLE);

    sbuf b = {0};
    channel_summary(&c, &b);
    CHECK(has(b.s, "cinder: Stable (main) (latest release)") && has(b.s, "cinder-ui: Dev (branch dev)") && has(b.s, "cinder-browser: Dev (newest dev prerelease, or the dev branch if there is none)") && has(b.s, "installer prebuilt: Dev"));
    sb_clear(&b);
    render_autoupdate(&c, "/srv/cinder", &b);
    CHECK(has(b.s, "AUTO_UPDATE_ENABLED=0\n") && has(b.s, "REPO=cinderai/cinder\n") && has(b.s, "CHANNEL=stable\n") && has(b.s, "TARGET_DIR=/srv/cinder/cs\n") && has(b.s, "SERVICE=cinder-bot\n"));
    CHECK(has(b.s, "EXCLUDES=\"data/ ui/ logs/") && has(b.s, " libdave.so libopus.so libsodium.so\"\n"));
    cfg_set(&c, F_CH_BOT, "0");
    sb_clear(&b);
    render_autoupdate(&c, "/srv/cinder", &b);
    CHECK(has(b.s, "CHANNEL=dev\n"));

    cfg_defaults(&c);
    cfg_set(&c, F_BOT_SRC, "2");
    cfg_set(&c, F_UI_SRC, "1");
    channel_set_global(&c, CH_BETA);
    CHECK(!channel_used(&c, CP_BOT) && !channel_used(&c, CP_UI) && !channel_used(&c, CP_BROWSER) && channel_used(&c, CP_INSTALLER));
    sb_clear(&b);
    channel_summary(&c, &b);
    CHECK(!has(b.s, "cinder:") && has(b.s, "installer prebuilt: Beta"));

    cfg_defaults(&c);
    channel_set_installer(&c, CH_STABLE);
    CHECK(cfg_on(&c, F_CH_SAME));
    channel_set_installer(&c, CH_DEV);
    CHECK(!cfg_on(&c, F_CH_SAME) && channel_of(&c, CP_INSTALLER) == CH_DEV && channel_of(&c, CP_BOT) == CH_STABLE && channel_of(&c, CP_UI) == CH_STABLE);
    CHECK(channel_warning(&c, w, sizeof(w)));
    sb_free(&b);

    model_list ml;
    models_load("models.json", &ml, err, sizeof(err));
    hw h;
    hw_parse(hw_fake(1), &h);
    for (int ch = 0; ch < CH_COUNT; ch++) {
        for (int src = 0; src < 2; src++) {
            cfg_defaults(&c);
            cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
            cfg_set(&c, F_DASH_PASS, "example-password");
            cfg_set(&c, F_BROWSER, "1");
            cfg_set(&c, F_BOT_SRC, src ? "1" : "0");
            channel_set_global(&c, ch);
            const char *br = channel_branch(ch);
            char want[300];
            task_list tl;
            tasks_build(&c, &h, &ml, &tl);
            const char *ui = task_script(&tl, "cinder-ui"), *bot = task_script(&tl, "bot"), *web = task_script(&tl, "browser"), *conf = task_script(&tl, "config");
            CHECK(ui && bot && web && conf);
            snprintf(want, sizeof(want), "gh_tarball cinderai/cinder-ui \"$S/cinder-ui.tar.gz\" %s\n", br);
            CHECK(has(ui, want));
            snprintf(want, sizeof(want), "download cinder-ui %s from GitHub (https://github.com/cinderai/cinder-ui/archive/refs/heads/%s.tar.gz)", br, br);
            CHECK(has(task_does(&tl, "cinder-ui"), want));
            snprintf(want, sizeof(want), "CHANNEL=%s\n", channel_name(ch));
            CHECK(has(conf, "\"$P/auto-update.env\" <<'CINDER_AU_END'") && has(conf, want) && has(conf, "chmod 600 \"$P/auto-update.env\""));
            snprintf(want, sizeof(want), "gh_tarball cinderai/cinder \"$S/cinder-src.tar.gz\" %s\n", br);
            if (src) CHECK(has(bot, want) && !has(bot, "channel_tag cinderai/cinder "));
            else if (ch == CH_STABLE) CHECK(has(bot, "gh_release cinderai/cinder cinder-linux-x64.tar.gz \"$S/cinder-linux-x64.tar.gz\"\n") && !has(bot, "channel_tag cinderai/cinder ") && !has(bot, want));
            else {
                char tag[100];
                snprintf(tag, sizeof(tag), "T=$(channel_tag cinderai/cinder %s)", br);
                CHECK(has(bot, tag) && has(bot, "\"$S/cinder-linux-x64.tar.gz\" \"$T\"") && has(bot, want) && has(bot, "dotnet\" publish"));
            }
            if (ch == CH_STABLE) CHECK(!has(web, "channel_tag cinderai/cinder-browser") && has(web, "T=\ngh_release cinderai/cinder-browser"));
            else {
                snprintf(want, sizeof(want), "gh_tarball cinderai/cinder-browser \"$S/cinder-browser.tar.gz\" %s\n", br);
                CHECK(has(web, "channel_tag cinderai/cinder-browser") && has(web, want));
            }
            for (int i = 0; i < tl.n; i++) {
                char nm[64];
                snprintf(nm, sizeof(nm), "ch%d-%d-%s", ch, src, tl.t[i].id);
                CHECK(write_and_check_sh(nm, tl.t[i].script.s));
            }
            tasks_free(&tl);
        }
    }
    models_free(&ml);

    char fix[700], path[800], cmd[2000];
    snprintf(fix, sizeof(fix), "%s/rels.json", scratch);
    CHECK(!write_file(fix, "[{\"tag_name\":\"dev-3333333\",\"prerelease\":true,\"draft\":false,\"created_at\":\"2026-12-04T00:00:00Z\"},"
                           "{\"tag_name\":\"beta-9999999\",\"prerelease\":true,\"draft\":true,\"created_at\":\"2026-12-05T00:00:00Z\"},"
                           "{\"tag_name\":\"beta-2222222\",\"prerelease\":true,\"draft\":false,\"created_at\":\"2026-12-03T00:00:00Z\"},"
                           "{\"tag_name\":\"main-eeeeeee\",\"prerelease\":false,\"draft\":false,\"created_at\":\"2026-12-06T00:00:00Z\"},"
                           "{\"tag_name\":\"beta-1111111\",\"prerelease\":true,\"draft\":false,\"created_at\":\"2026-12-01T00:00:00Z\"},"
                           "{\"tag_name\":\"betax-4444444\",\"prerelease\":true,\"draft\":false,\"created_at\":\"2026-12-07T00:00:00Z\"}]", 0600));
    sbuf sh = {0};
    cfg_defaults(&c);
    task_header(&sh, &c, scratch, "");
    sb_addf(&sh, "mkdir -p \"$S\"\ncurl() { cp '%s.src' \"$S/rels.json\"; }\necho \"beta=$(channel_tag cinderai/cinder beta)\"\necho \"dev=$(channel_tag cinderai/cinder dev)\"\necho \"stable=$(channel_tag cinderai/cinder main)\"\n", fix);
    snprintf(path, sizeof(path), "%s/chtag.sh", scratch);
    CHECK(!write_file(path, sh.s, 0600));
    sb_free(&sh);
    snprintf(cmd, sizeof(cmd), "mv '%s' '%s.src' && sh '%s' 2>&1", fix, fix, path);
    FILE *f = popen(cmd, "r");
    char out[400] = "";
    size_t n = f ? fread(out, 1, sizeof(out) - 1, f) : 0;
    out[n] = 0;
    if (f) pclose(f);
    CHECK(has(out, "beta=beta-2222222\n") && has(out, "dev=dev-3333333\n") && has(out, "stable=\n"));
}

static void test_profiles(void)
{
    hw h;
    CHECK(hw_parse(hw_fake(0), &h) == 0 && hw_profile(&h) == P_CPU && h.ram_mb == 16000 && !h.nvidia);
    CHECK(hw_parse("os=x\npm=apt-get\nnvidia=0\nvendor=amd\nsudo=root\n", &h) == 0 && hw_profile(&h) == P_AMD);
    CHECK(hw_parse("os=x\npm=apt-get\nnvidia=0\nvendor=intel\nsudo=root\n", &h) == 0 && hw_profile(&h) == P_INTEL);
    model_list ml;
    char err[200];
    CHECK(models_load("models.json", &ml, err, sizeof(err)) == 0);
    for (int i = 0; i < ml.n; i++) CHECK(ml.m[i].ram_mb > 0);
    CHECK(!strcmp(model_default_for(&ml, MK_CHAT, 0, 0)->name, "huihui_ai/qwen3-abliterated:8b"));
    CHECK(!strcmp(model_default_for(&ml, MK_CHAT, 1, 16000)->name, "qwen3:4b"));
    CHECK(!strcmp(model_default_for(&ml, MK_CHAT, 1, 4000)->name, "qwen3:1.7b"));
    CHECK(!strcmp(model_default_for(&ml, MK_VISION, 1, 16000)->name, "moondream:latest"));
    CHECK(!strcmp(model_default_for(&ml, MK_STT, 1, 16000)->name, "base"));
    CHECK(model_default_for(&ml, MK_TTS, 1, 16000)->cpu_ok);
    CHECK(!strcmp(model_default_for(&ml, MK_IMAGE, 1, 64000)->id, "sd-turbo"));
    int lvl;
    CHECK(!strcmp(model_fit(model_by_id(&ml, "qwen3-14b"), MK_CHAT, B_CPU, 32000, 0, &lvl), "too slow without a GPU") && lvl == 2);
    CHECK(!strcmp(model_fit(model_by_id(&ml, "chat-default"), MK_CHAT, B_CPU, 32000, 0, &lvl), "slow on a CPU") && lvl == 1);
    CHECK(!strcmp(model_fit(model_by_id(&ml, "chat-default"), MK_CHAT, B_CPU, 6000, 0, &lvl), "not enough RAM") && lvl == 2);
    CHECK(!strcmp(model_fit(model_by_id(&ml, "qwen3-4b"), MK_CHAT, B_CPU, 16000, 0, &lvl), "fits") && lvl == 0);
    CHECK(!strcmp(model_fit(model_by_id(&ml, "qwen3-14b"), MK_CHAT, B_CUDA, 32000, 8000, &lvl), "too big for the GPU"));
    CHECK(!strcmp(model_fit(model_by_id(&ml, "qwen3-14b"), MK_CHAT, B_VULKAN, 32000, 8000, &lvl), "bigger than the GPU, partly on the CPU") && lvl == 1);
    CHECK(model_fit(model_by_id(&ml, "sd-turbo"), MK_IMAGE, B_CUDA, 32000, 12000, &lvl) && lvl == 2);
    CHECK(!strcmp(model_fit(model_by_id(&ml, "whisper-distil-large-v3"), MK_STT, B_VULKAN, 32000, 12000, &lvl), "not available for whisper.cpp"));
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_PROFILE, "1");
    cfg_set(&c, F_RAM, "16000");
    CHECK(cfg_cpu(&c));
    cfg_set(&c, F_M_CHAT_MODE, "2");
    cfg_set(&c, F_M_CHAT, "qwen3-14b");
    CHECK(!strcmp(model_pick(&ml, &c, MK_CHAT)->name, "qwen3:4b"));
    cfg_set(&c, F_M_CHAT, "chat-default");
    CHECK(!strcmp(model_pick(&ml, &c, MK_CHAT)->name, "huihui_ai/qwen3-abliterated:8b"));
    cfg_set(&c, F_M_CHAT_MODE, "0");
    cfg_set(&c, F_IMAGE, "1");
    CHECK(model_enabled(&c, MK_IMAGE) && local_on(&c, MK_IMAGE) && be_img(&c) == B_CPU);
    char e2[400];
    int bad;
    CHECK(cfg_check_step(&c, S_WHAT, e2, sizeof(e2), &bad));
    cfg_set(&c, F_IMAGE, "0");
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nLOCAL_MODEL=qwen3:4b\n") && has(env.s, "\nVISION_MODEL=moondream:latest\n") && has(env.s, "\nWHISPER_MODEL=base\n"));
    CHECK(has(env.s, "\nWHISPER_DEVICE=cpu\n") && has(env.s, "\nWHISPER_COMPUTE=int8\n") && has(env.s, "\nLLM_TIMEOUT=300\n") && has(env.s, "\nKEEP_WARM=1\n"));
    CHECK(!has(env.s, "IMAGE_CHECKPOINT") && !has(env.s, "cuda"));
    sb_clear(&env);
    cfg_set(&c, F_RAM, "8000");
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nKEEP_WARM=0\n"));
    sb_free(&env);
    hw_parse(hw_fake(0), &h);
    cfg_set(&c, F_DASH_PASS, "example-password");
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    int saw_venv = 0, saw_whisper = 0;
    for (int i = 0; i < tl.n; i++) {
        const char *s = tl.t[i].script.s;
        CHECK(!has(s, "cu126") && !has(s, "nvidia/cublas") && !has(s, "nvidia-smi") && !has(s, "image_server"));
        if (!strcmp(tl.t[i].id, "venv")) saw_venv = 1;
        if (!strcmp(tl.t[i].id, "venv")) CHECK(has(s, "whl/cpu"));
        if (!strcmp(tl.t[i].id, "services")) saw_whisper = 1;
        if (!strcmp(tl.t[i].id, "services")) CHECK(has(s, "cinder_whisper_cpu:app") && has(s, "PYTHONPATH=@P@/shim") && has(s, "WHISPER_DEVICE"));
    }
    CHECK(saw_venv && saw_whisper);
    tasks_free(&tl);
    verify_build(&c, &ml, &tl);
    CHECK(!has(tl.t[0].script.s, "nvidia") && has(tl.t[0].script.s, "7871/health"));
    tasks_free(&tl);
    models_free(&ml);
}

static int task_has(task_list *tl, const char *id)
{
    for (int i = 0; i < tl->n; i++)
        if (!strcmp(tl->t[i].id, id)) return i;
    return -1;
}

static void test_access(void)
{
    cfg c;
    char err[200], w[400], url[700];
    cfg_defaults(&c);
    cfg_test_mode = 0;
    CHECK(cfg_int(&c, F_ACCESS) == A_LOCAL && cfg_int(&c, F_LOGIN) == L_PASSWORD);
    cfg_set(&c, F_LOGIN, "3");
    CHECK(!exposure_check(&c, err, sizeof(err)) && exposure_warning(&c, w, sizeof(w)));
    cfg_set(&c, F_ACCESS, "1");
    CHECK(exposure_check(&c, err, sizeof(err)));
    cfg_set(&c, F_ACCESS, "0");
    CHECK(exposure_check(&c, err, sizeof(err)));
    CHECK(!cfg_check(&c, F_LOGIN, err, sizeof(err)));
    cfg_set(&c, F_LOGIN, "2");
    CHECK(!exposure_check(&c, err, sizeof(err)));
    cfg_set(&c, F_ACCESS, "1");
    CHECK(exposure_check(&c, err, sizeof(err)));
    cfg_set(&c, F_ACCESS, "2");
    CHECK(exposure_check(&c, err, sizeof(err)));

    model_list ml;
    models_load("models.json", &ml, err, sizeof(err));
    hw h;
    hw_parse(hw_fake(1), &h);
    cfg_set(&c, F_ACCESS, "0");
    cfg_set(&c, F_LOGIN, "3");
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    int r = task_has(&tl, "refused");
    CHECK(r >= 0 && task_has(&tl, "proxy") < 0 && task_has(&tl, "tunnel") < 0);
    if (r >= 0) CHECK(has(tl.t[r].script.s, "exit 1"));
    tasks_free(&tl);

    sbuf o = {0};
    cfg_defaults(&c);
    render_caddyfile(&c, "HASHVALUE", &o);
    CHECK(has(o.s, "http://127.0.0.1:8090 {") && has(o.s, "bind 127.0.0.1") && has(o.s, "basicauth") && has(o.s, "owner HASHVALUE") && has(o.s, "{env.WEB_KEY}") && has(o.s, "{http.auth.user.id}"));
    sb_clear(&o);
    cfg_set(&c, F_ACCESS, "1");
    cfg_set(&c, F_LAN_IP, "192.0.2.10");
    render_caddyfile(&c, "H", &o);
    CHECK(has(o.s, "https://192.0.2.10:8090 {") && has(o.s, "tls internal") && has(o.s, "disable_redirects"));
    CHECK(!strcmp(public_url(&c, url, sizeof(url)), "https://192.0.2.10:8090/cinder/"));
    sb_clear(&o);
    cfg_set(&c, F_HTTPS, "2");
    cfg_set(&c, F_CERT, "/etc/ssl/cinder.pem");
    cfg_set(&c, F_CERT_KEY, "/etc/ssl/cinder.key");
    render_caddyfile(&c, "H", &o);
    CHECK(has(o.s, "https://:8090 {") && has(o.s, "tls /etc/ssl/cinder.pem /etc/ssl/cinder.key"));
    sb_clear(&o);
    cfg_set(&c, F_HTTPS, "0");
    cfg_set(&c, F_LOGIN, "1");
    render_caddyfile(&c, "H", &o);
    CHECK(has(o.s, "http://:8090 {") && has(o.s, "handle /oauth2/*") && has(o.s, "forward_auth 127.0.0.1:4180") && has(o.s, "Remote-User owner") && !has(o.s, "basicauth"));
    const char *fa = strstr(o.s, "forward_auth"), *hd = strstr(o.s, "\thandle {");
    CHECK(fa && hd && hd < fa);
    sb_clear(&o);
    cfg_set(&c, F_ACCESS, "0");
    cfg_set(&c, F_CF_HOST, "cinder.example.com");
    cfg_set(&c, F_SSO, "0");
    cfg_set(&c, F_SSO_ID, "client-id-example");
    cfg_set(&c, F_SSO_SECRET, "client-secret-example");
    render_oauth2(&c, "COOKIE", &o);
    CHECK(has(o.s, "provider = \"google\"") && has(o.s, "redirect_url = \"https://cinder.example.com/oauth2/callback\"") && has(o.s, "cookie_secure = true") && has(o.s, "cookie_secret = \"COOKIE\"") && has(o.s, "http_address = \"127.0.0.1:4180\""));
    sb_clear(&o);
    cfg_set(&c, F_SSO, "2");
    cfg_set(&c, F_SSO_ISSUER, "https://auth.example.com");
    render_oauth2(&c, "C", &o);
    CHECK(has(o.s, "provider = \"oidc\"") && has(o.s, "oidc_issuer_url = \"https://auth.example.com\""));
    sb_clear(&o);
    cfg_set(&c, F_LOGIN, "2");
    render_caddyfile(&c, "H", &o);
    CHECK(has(o.s, "Cf-Access-Jwt-Assertion") && has(o.s, "403") && has(o.s, "bind 127.0.0.1"));
    sb_clear(&o);
    render_cf_ingress(&c, &o);
    CHECK(has(o.s, "hostname: cinder.example.com") && has(o.s, "service: http://127.0.0.1:8090") && has(o.s, "http_status:404"));
    sb_free(&o);
    CHECK(!strcmp(public_url(&c, url, sizeof(url)), "https://cinder.example.com/cinder/"));

    const char *secrets[] = {"cf-api-token-example-123", "cf-tunnel-token-example-456", "client-secret-example", "example-password", "github_pat_example1234"};
    for (int m = 0; m < 3; m++)
        for (int l = 0; l < 3; l++) {
            cfg d;
            cfg_defaults(&d);
            cfg_set(&d, F_DISCORD_TOKEN, TOKEN);
            cfg_set(&d, F_ACCESS, "0");
            char b[4];
            snprintf(b, sizeof(b), "%d", m);
            cfg_set(&d, F_CF_METHOD, b);
            snprintf(b, sizeof(b), "%d", l);
            cfg_set(&d, F_LOGIN, b);
            cfg_set(&d, F_CF_HOST, "cinder.example.com");
            cfg_set(&d, F_CF_API, secrets[0]);
            cfg_set(&d, F_CF_TUNNEL_TOKEN, secrets[1]);
            cfg_set(&d, F_SSO_SECRET, secrets[2]);
            cfg_set(&d, F_SSO_ID, "client-id-example");
            cfg_set(&d, F_DASH_PASS, secrets[3]);
            cfg_set(&d, F_GH_TOKEN, secrets[4]);
            cfg_set(&d, F_EMAILS, "owner@example.com, friend@example.com");
            tasks_build(&d, &h, &ml, &tl);
            int ti = task_has(&tl, "tunnel"), pi = task_has(&tl, "proxy"), oi = task_has(&tl, "oauth2-proxy");
            CHECK(ti >= 0 && pi >= 0);
            CHECK((oi >= 0) == (l == L_SSO));
            for (int i = 0; i < tl.n; i++) {
                char nm[64];
                snprintf(nm, sizeof(nm), "acc%d%d-%s", m, l, tl.t[i].id);
                CHECK(write_and_check_sh(nm, tl.t[i].script.s));
                for (int k = 0; k < 5; k++) CHECK(!has(tl.t[i].does.s, secrets[k]));
            }
            if (ti >= 0) {
                const char *s = tl.t[ti].script.s;
                CHECK(has(s, "cloudflared") && has(s, "pkg.cloudflare.com") && has(s, "cinder-tunnel") && has(s, "chmod 700"));
                if (m == CF_TOKEN) CHECK(has(s, "tunnel.env") && has(s, "TUNNEL_TOKEN="));
                if (m == CF_API || l == L_CF_ACCESS) CHECK(has(s, "CF_API_TOKEN=") && has(s, "api.cloudflare.com"));
                if (m == CF_LOGIN) CHECK(has(s, "cloudflared tunnel login") && has(s, "route dns"));
                if (l == L_CF_ACCESS) CHECK(has(s, "access/apps") && has(s, "owner@example.com"));
            }
            if (oi >= 0) CHECK(has(tl.t[oi].script.s, "sha256sum") && has(tl.t[oi].script.s, oauth2_version()) && has(tl.t[oi].script.s, "emails.txt"));
            tasks_free(&tl);
            verify_build(&d, &ml, &tl);
            CHECK(has(tl.t[0].script.s, "cinder-tunnel") && has(tl.t[0].script.s, "https://cinder.example.com/cinder/"));
            tasks_free(&tl);
        }
    hw ha;
    hw_parse("os=x\npm=zypper\nsudo=root\nhome=/root\nnvidia=0\n", &ha);
    cfg_defaults(&c);
    cfg_set(&c, F_ACCESS, "0");
    cfg_set(&c, F_CF_HOST, "cinder.example.com");
    tasks_build(&c, &ha, &ml, &tl);
    int ti = task_has(&tl, "tunnel");
    CHECK(ti >= 0 && has(tl.t[ti].script.s, "releases/latest/download/cloudflared-linux-") && has(tl.t[ti].script.s, "checksum does not match"));
    tasks_free(&tl);

    cfg_defaults(&c);
    cfg_set(&c, F_DESKTOP, "1");
    tasks_build(&c, &h, &ml, &tl);
    int si = task_has(&tl, "sudoers"), pf = task_has(&tl, "preflight");
    CHECK(si >= 0 && has(tl.t[si].script.s, "visudo -cf") && has(tl.t[si].script.s, "systemd-run"));
    CHECK(pf == 0 && tl.t[0].readonly && has(tl.t[0].script.s, "DISCORD_TOKEN=$T"));
    int ci = task_has(&tl, "config");
    CHECK(ci >= 0 && has(tl.t[ci].script.s, "keep WEB_KEY 24"));
    tasks_free(&tl);
    cfg_set(&c, F_SUDOERS, "0");
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "sudoers") < 0);
    tasks_free(&tl);
    cfg_set(&c, F_DESKTOP, "0");
    cfg_set(&c, F_SUDOERS, "1");
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "sudoers") < 0);
    tasks_free(&tl);
    models_free(&ml);
}


static void test_providers(void)
{
    provider_list pl;
    char err[300];
    CHECK(providers_load("providers.json", &pl, err, sizeof(err)) == 0);
    cfg_providers = &pl;
    const provider *o = provider_by_id(&pl, "ollama-remote"), *cs = provider_by_id(&pl, "cinder-services"), *ds = provider_by_id(&pl, "deepseek"), *oa = provider_by_id(&pl, "openai"), *an = provider_by_id(&pl, "anthropic");
    CHECK(o && cs && ds && oa && an && provider_by_id(&pl, "custom") && provider_by_id(&pl, "openrouter") && provider_by_id(&pl, "groq"));
    CHECK(o->cap[PK_CHAT] == CAP_OK && o->cap[PK_VISION] == CAP_OK && o->cap[PK_STT] == CAP_NO);
    CHECK(cs->cap[PK_STT] == CAP_OK && cs->cap[PK_TTS] == CAP_OK && cs->cap[PK_IMAGE] == CAP_OK && cs->port[PK_STT] == 7871 && cs->port[PK_IMAGE] == 7870);
    CHECK(ds->cap[PK_HELPER] == CAP_OK && ds->cap[PK_CHAT] == CAP_OK && ds->cap[PK_VISION] == CAP_NO && !strcmp(ds->key, "required"));
    CHECK(oa->cap[PK_CHAT] == CAP_OK && an->cap[PK_STT] == CAP_NO && an->cap[PK_IMAGE] == CAP_NO);
    CHECK(oa->cap[PK_STT] == CAP_OK && oa->cap[PK_TTS] == CAP_OK && oa->cap[PK_IMAGE] == CAP_OK && !oa->auth[0]);
    CHECK(has(o->models[PK_CHAT], "qwen3:8b|") && has(pl.hosted_loses, "leaves your machine"));
    for (int k = 0; k < PK_COUNT; k++) CHECK(provider_first(&pl, k) == NULL || provider_first(&pl, k)->cap[k] == CAP_OK);
    for (int i = 0; i < pl.n; i++)
        for (int k = 0; k < PK_COUNT; k++)
            if (pl.p[i].cap[k] == CAP_OK && (k == PK_CHAT || k == PK_VISION || k == PK_HELPER))
                CHECK(strstr("|ollama-remote|deepseek|openai|anthropic|openrouter|groq|together|mistral|gemini|custom|", pl.p[i].id) != NULL);
    for (int i = 0; i < pl.n; i++)
        for (int k = 0; k < PK_COUNT; k++) CHECK(pl.p[i].cap[k] != CAP_SOON);
    provider_list bad;
    CHECK(providers_parse("{\"providers\": [{\"id\": \"x\", \"base_url\": \"ftp://x\"}]}", &bad, err, sizeof(err)) < 0);
    CHECK(providers_parse("{\"providers\": [{\"id\": \"x\", \"base_url\": \"https://x/$(id)\"}]}", &bad, err, sizeof(err)) < 0);
    CHECK(providers_parse("{\"nope\": 1}", &bad, err, sizeof(err)) < 0);

    cfg c;
    cfg_test_mode = 0;
    cfg_defaults(&c);
    cfg_set(&c, F_M_CHAT_MODE, "3");
    api_pick(&c, &pl, PK_CHAT, "openai");
    CHECK(!api_check(&c, &pl, PK_CHAT, err, sizeof(err)) && has(err, "API key"));
    api_pick(&c, &pl, PK_CHAT, "ollama-remote");
    CHECK(!strcmp(cfg_get(&c, F_AU_CHAT), "http://192.0.2.30:11434") && !strcmp(cfg_get(&c, F_AM_CHAT), "huihui_ai/qwen3-abliterated:8b"));
    CHECK(api_check(&c, &pl, PK_CHAT, err, sizeof(err)));
    int b2;
    CHECK(!cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2) && has(err, "one Ollama server"));
    cfg_set(&c, F_M_VISION_MODE, "3");
    api_pick(&c, &pl, PK_VISION, "ollama-remote");
    CHECK(!strcmp(cfg_get(&c, F_AU_VISION), "http://192.0.2.30:11434"));
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    cfg_set(&c, F_AU_VISION, "http://192.0.2.31:11434");
    CHECK(!cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    cfg_set(&c, F_AU_VISION, "http://192.0.2.30:11434");
    cfg_set(&c, F_AU_CHAT + PK_CHAT, "http://bad host");
    CHECK(!api_check(&c, &pl, PK_CHAT, err, sizeof(err)));
    cfg_set(&c, F_AU_CHAT, "http://192.0.2.30:11434");
    cfg_set(&c, F_M_STT_MODE, "3");
    api_pick(&c, &pl, PK_STT, "cinder-services");
    CHECK(!strcmp(cfg_get(&c, F_AU_STT), "http://192.0.2.30:7871"));
    api_pick(&c, &pl, PK_HELPER, "deepseek");
    CHECK(api_on(&c, PK_HELPER) && !api_check(&c, &pl, PK_HELPER, err, sizeof(err)) && has(err, "key"));
    cfg_set(&c, F_DEEPSEEK, "sk-example-helper-key-123");
    CHECK(api_check(&c, &pl, PK_HELPER, err, sizeof(err)));
    CHECK(field_shown(&c, F_DEEPSEEK));
    cfg_set(&c, F_PROFILE, "1");
    cfg_set(&c, F_IMAGE, "1");
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    cfg_set(&c, F_M_IMAGE_MODE, "3");
    api_pick(&c, &pl, PK_IMAGE, "cinder-services");
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    CHECK(api_on(&c, MK_IMAGE) && !local_on(&c, MK_IMAGE) && local_on(&c, MK_TTS) && !local_on(&c, MK_CHAT));

    model_list ml;
    models_load("models.json", &ml, err, sizeof(err));
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_DASH_PASS, "example-password");
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nOLLAMA_URL=http://192.0.2.30:11434\n") && has(env.s, "\nLOCAL_MODEL=huihui_ai/qwen3-abliterated:8b\n") && has(env.s, "\nVISION_MODEL=qwen2.5vl:3b\n"));
    CHECK(has(env.s, "\nWHISPER_URL=http://192.0.2.30:7871\n") && has(env.s, "\nIMAGE_URL=http://192.0.2.30:7870\n") && has(env.s, "\nTTS_URL=http://127.0.0.1:7872\n"));
    CHECK(has(env.s, "\nDEEPSEEK_API_KEY=sk-example-helper-key-123\n") && !has(env.s, "WHISPER_MODEL") && !has(env.s, "IMAGE_CHECKPOINT") && has(env.s, "PIPER_DIR") && !has(env.s, "LLM_TIMEOUT"));
    sb_free(&env);
    hw h;
    hw_parse(hw_fake(0), &h);
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "ollama") < 0 && task_has(&tl, "llm-models") < 0 && task_has(&tl, "stt-model") < 0 && task_has(&tl, "image-model") < 0);
    CHECK(task_has(&tl, "venv") >= 0 && task_has(&tl, "tts-model") >= 0);
    int si = task_has(&tl, "services");
    CHECK(si >= 0 && !has(tl.t[si].script.s, "cinder-whisper") && !has(tl.t[si].script.s, "cinder-image") && has(tl.t[si].script.s, "cinder-tts") && !has(tl.t[si].script.s, "ollama.service"));
    for (int i = 0; i < tl.n; i++) CHECK(!has(tl.t[i].does.s, "sk-example-helper-key-123"));
    tasks_free(&tl);
    verify_build(&c, &ml, &tl);
    CHECK(has(tl.t[0].script.s, "192.0.2.30:11434") && has(tl.t[0].script.s, "192.0.2.30:7871") && has(tl.t[0].script.s, "helper") && has(tl.t[0].script.s, "7872/health"));
    tasks_free(&tl);

    cfg_set(&c, F_M_TTS_MODE, "3");
    api_pick(&c, &pl, PK_TTS, "cinder-services");
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "venv") < 0 && task_has(&tl, "tts-model") < 0 && task_has(&tl, "ollama") < 0);
    char pk[2048];
    pkg_list(&c, "apt-get", pk, sizeof(pk));
    CHECK(!has(pk, "python3-venv"));
    int vram, disk;
    fit_need(&c, &ml, &vram, &disk);
    CHECK(vram == 0 && disk < 1000);
    tasks_free(&tl);
    sbuf sum = {0};
    api_summary(&c, &pl, &sum);
    CHECK(has(sum.s, "API: Ollama on another machine") && has(sum.s, "API: DeepSeek") && has(sum.s, "What changes") && has(sum.s, "What you gain"));
    sb_free(&sum);
    executor e;
    memset(&e, 0, sizeof(e));
    ex_secrets_from(&e, &c);
    sbuf red = {0};
    redact(&e, "key=sk-example-helper-key-123 ok", &red);
    CHECK(!strcmp(red.s, "key=**** ok"));
    sb_free(&red);
    char sp[700];
    snprintf(sp, sizeof(sp), "%s/state-api.env", scratch);
    cfg_save(&c, sp, 3, "");
    sbuf raw = {0};
    read_file(sp, &raw);
    CHECK(!has(raw.s, "sk-example-helper-key-123") && has(raw.s, "ap_helper=deepseek"));
    sb_free(&raw);
    models_free(&ml);
    providers_free(&pl);
    cfg_providers = NULL;
}


static void test_gpu_backends(void)
{
    char v[32];
    CHECK(parse_lspci("01:00.0 VGA compatible controller: NVIDIA Corporation AD104 [GeForce RTX 4070] (rev a1)\n00:02.0 VGA compatible controller: Intel Corporation UHD Graphics 770\n", v, sizeof(v)) == 3 && !strcmp(v, "nvidia"));
    CHECK(parse_lspci("03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 31 [Radeon RX 7900 XTX] (rev c8)\n", v, sizeof(v)) == 2 && !strcmp(v, "amd"));
    CHECK(parse_lspci("00:02.0 VGA compatible controller: Intel Corporation Alder Lake-P GT2 [Iris Xe Graphics] (rev 0c)\n", v, sizeof(v)) == 1 && !strcmp(v, "intel"));
    CHECK(parse_lspci("00:01.0 VGA compatible controller: Red Hat, Inc. Virtio 1.0 GPU (rev 01)\n", v, sizeof(v)) == 0 && !v[0]);
    CHECK(parse_lspci("", v, sizeof(v)) == 0);
    char gfx[32];
    CHECK(parse_rocminfo("  Name:                    AMD Ryzen 9 7950X\n  Name:                    gfx1100\n  Marketing Name:          Radeon RX 7900 XTX\n", gfx, sizeof(gfx)) && !strcmp(gfx, "gfx1100"));
    CHECK(!parse_rocminfo("ROCk module is NOT loaded, possibly no GPU devices\n", gfx, sizeof(gfx)) && !gfx[0]);
    char vk[128];
    CHECK(parse_vulkan("\tdeviceName         = llvmpipe (LLVM 19.1.7, 256 bits)\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_CPU\n", vk, sizeof(vk)) == 0);
    CHECK(parse_vulkan("GPU0:\n\tvendorID           = 0x1002\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_DISCRETE_GPU\n\tdeviceName         = AMD Radeon RX 6800 (RADV NAVI21)\n", vk, sizeof(vk)) == 1 && has(vk, "RX 6800"));
    CHECK(parse_vulkan("\tdeviceType         = PHYSICAL_DEVICE_TYPE_CPU\n\tdeviceName         = llvmpipe (LLVM 19.1.7, 256 bits)\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU\n\tdeviceName         = Intel(R) Graphics (ADL GT2)\n", vk, sizeof(vk)) == 1 && has(vk, "ADL"));
    CHECK(parse_vulkan("\tdeviceName         = Intel(R) Arc(tm) Graphics (MTL)\n\tdeviceType         = PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU\n", vk, sizeof(vk)) == 1 && has(vk, "Arc"));

    hw h;
    CHECK(hw_parse(hw_fake(2), &h) == 0 && hw_profile(&h) == P_AMD && h.rocm && h.vulkan && h.vram_mb == 16368 && !strcmp(h.gfx, "gfx1030"));
    CHECK(hw_parse(hw_fake(3), &h) == 0 && hw_profile(&h) == P_INTEL && !h.rocm && h.vulkan && h.vram_mb == 0 && has(h.vk_name, "Arc"));
    CHECK(hw_parse(hw_fake(1), &h) == 0 && hw_profile(&h) == P_NVIDIA);
    CHECK(hw_parse(hw_fake(0), &h) == 0 && hw_profile(&h) == P_CPU);

    cfg c;
    cfg_defaults(&c);
    CHECK(cfg_on(&c, F_IMAGE) && cfg_on(&c, F_STT) && cfg_on(&c, F_TTS) && cfg_on(&c, F_OLLAMA));
    struct {
        int profile, rocm, llm, stt, img;
    } cases[] = {
        {P_NVIDIA, 0, B_CUDA, B_CUDA, B_CUDA},
        {P_CPU, 0, B_CPU, B_CPU, B_CPU},
        {P_AMD, 1, B_ROCM, B_VULKAN, B_ROCM},
        {P_AMD, 0, B_VULKAN, B_VULKAN, B_VULKAN},
        {P_INTEL, 0, B_VULKAN, B_VULKAN, B_VULKAN},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char b[8];
        snprintf(b, sizeof(b), "%d", cases[i].profile);
        cfg_set(&c, F_PROFILE, b);
        cfg_set(&c, F_ROCM, cases[i].rocm ? "1" : "0");
        CHECK(be_llm(&c) == cases[i].llm && be_stt(&c) == cases[i].stt && be_img(&c) == cases[i].img);
        for (int k = 0; k < MK_COUNT; k++) CHECK(local_on(&c, k));
    }
    cfg_set(&c, F_PROFILE, "2");
    cfg_set(&c, F_LLM_BE, "4");
    cfg_set(&c, F_STT_BE, "2");
    cfg_set(&c, F_IMG_BE, "2");
    CHECK(be_llm(&c) == B_CPU && be_stt(&c) == B_CPU && be_img(&c) == B_CPU);
    cfg_set(&c, F_PROFILE, "1");
    cfg_set(&c, F_STT_BE, "1");
    CHECK(be_stt(&c) == B_CPU);
    cfg_set(&c, F_LLM_BE, "3");
    CHECK(be_llm(&c) == B_VULKAN);
    char note[300];
    cfg_defaults(&c);
    cfg_set(&c, F_PROFILE, "3");
    CHECK(has(backend_note(&c, MK_STT, note, sizeof(note)), "whisper.cpp on Vulkan") && has(backend_note(&c, MK_IMAGE, note, sizeof(note)), "stable-diffusion.cpp on Vulkan") && has(backend_note(&c, MK_TTS, note, sizeof(note)), "Piper"));

    model_list ml;
    char err[200];
    models_load("models.json", &ml, err, sizeof(err));
    CHECK(!strcmp(model_default_be(&ml, MK_IMAGE, B_CUDA, 32000, 12000)->id, "image-default"));
    CHECK(!strcmp(model_default_be(&ml, MK_IMAGE, B_CPU, 16000, 0)->id, "sd-turbo"));
    CHECK(!strcmp(model_default_be(&ml, MK_IMAGE, B_VULKAN, 32000, 16000)->id, "image-default"));
    CHECK(!strcmp(model_default_be(&ml, MK_IMAGE, B_VULKAN, 32000, 6000)->id, "sdxl-turbo"));
    CHECK(!strcmp(model_default_be(&ml, MK_IMAGE, B_VULKAN, 16000, 0)->id, "sd-turbo"));
    CHECK(!strcmp(model_default_be(&ml, MK_CHAT, B_VULKAN, 32000, 16000)->name, "huihui_ai/qwen3-abliterated:8b"));
    CHECK(!strcmp(model_default_be(&ml, MK_CHAT, B_VULKAN, 16000, 4000)->name, "qwen3:4b"));
    CHECK(!strcmp(model_default_be(&ml, MK_CHAT, B_ROCM, 32000, 0)->name, "qwen3:4b"));
    CHECK(!strcmp(model_default_be(&ml, MK_STT, B_VULKAN, 16000, 8000)->name, "small"));
    for (int i = 0; i < ml.n; i++)
        if (!strcmp(ml.m[i].kind, "image")) CHECK(ml.m[i].steps > 0 && ml.m[i].cfg_scale > 0);

    static const int gpus[] = {0, 1, 2, 3};
    for (int gi = 0; gi < 4; gi++) {
        hw_parse(hw_fake(gpus[gi]), &h);
        cfg_defaults(&c);
        char b[8];
        snprintf(b, sizeof(b), "%d", hw_profile(&h));
        cfg_set(&c, F_PROFILE, b);
        cfg_set(&c, F_ROCM, h.rocm ? "1" : "0");
        snprintf(b, sizeof(b), "%d", h.ram_mb);
        cfg_set(&c, F_RAM, b);
        snprintf(b, sizeof(b), "%d", h.vram_mb);
        cfg_set(&c, F_VRAM, b);
        cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
        cfg_set(&c, F_DASH_PASS, "example-password");
        sbuf env = {0};
        render_env(&c, "/srv/cinder", &ml, &env);
        task_list tl;
        tasks_build(&c, &h, &ml, &tl);
        int oi = task_has(&tl, "ollama"), wi = task_has(&tl, "whisper-cpp"), si = task_has(&tl, "sd-cpp"), sv = task_has(&tl, "services"), vi = task_has(&tl, "venv"), pi = task_has(&tl, "packages");
        CHECK(oi >= 0 && sv >= 0 && vi >= 0 && pi >= 0);
        for (int i = 0; i < tl.n; i++) {
            char nm[64];
            snprintf(nm, sizeof(nm), "gpu%d-%s", gi, tl.t[i].id);
            CHECK(write_and_check_sh(nm, tl.t[i].script.s));
        }
        const char *o = oi >= 0 ? tl.t[oi].script.s : "", *s = sv >= 0 ? tl.t[sv].script.s : "", *p = pi >= 0 ? tl.t[pi].script.s : "";
        if (gi == 0) {
            CHECK(has(o, "CUDA_VISIBLE_DEVICES=-1") && wi < 0 && si >= 0 && has(tl.t[si].script.s, "x86_64.zip") && has(tl.t[si].script.s, "e5e609cb3c"));
            CHECK(has(s, "cinder_whisper_cpu:app") && has(s, "cinder_image_sdcpp.py") && has(s, "SD_STEPS=4") && has(s, "stable-diffusion-v2-1-turbo-Q4_0.gguf"));
            CHECK(has(env.s, "WHISPER_DEVICE=cpu") && has(env.s, "LLM_TIMEOUT=300") && !has(env.s, "IMAGE_CHECKPOINT"));
            CHECK(has(tl.t[vi].script.s, "whl/cpu"));
        }
        if (gi == 1) {
            CHECK(has(o, "OLLAMA_VULKAN=0") && wi < 0 && si < 0 && has(s, "whisper_server:app") && has(s, "image_server:app") && has(tl.t[vi].script.s, "cu126"));
            CHECK(has(env.s, "WHISPER_DEVICE=cuda") && has(env.s, "IMAGE_CHECKPOINT"));
        }
        if (gi == 2) {
            CHECK(has(o, "OLLAMA_VULKAN=0") && has(o, "usermod -aG") && has(o, "rocminfo"));
            CHECK(wi >= 0 && has(tl.t[wi].script.s, "-DGGML_VULKAN=ON") && has(tl.t[wi].script.s, "ggml-small.bin"));
            CHECK(si >= 0 && has(tl.t[si].script.s, "rocm-10.1.0.zip") && has(tl.t[si].script.s, "380d7421cd"));
            CHECK(has(s, "cinder-whispercpp") && has(s, "cinder_whisper_cpp.py") && has(s, "SupplementaryGroups=render video") && has(s, "animagine-xl-4.0.safetensors") && has(s, "SD_STEPS=28"));
            CHECK(has(p, "libvulkan-dev") && has(p, "glslc") && has(p, "mesa-vulkan-drivers"));
            CHECK(!has(env.s, "WHISPER_DEVICE") && !has(env.s, "IMAGE_CHECKPOINT") && !has(env.s, "LLM_TIMEOUT"));
            CHECK(has(tl.t[vi].script.s, "whl/cpu"));
        }
        if (gi == 3) {
            CHECK(has(o, "OLLAMA_VULKAN=1") && has(o, "HIP_VISIBLE_DEVICES=-1"));
            CHECK(wi >= 0 && si >= 0 && has(tl.t[si].script.s, "-vulkan.zip") && has(tl.t[si].script.s, "4eeca7c5e0"));
            CHECK(has(p, "vulkan-loader-devel") && has(p, "mesa-vulkan-drivers") && has(env.s, "LLM_TIMEOUT=180"));
            CHECK(has(s, "stable-diffusion-v2-1-turbo-Q4_0.gguf"));
        }
        tasks_free(&tl);
        verify_build(&c, &ml, &tl);
        CHECK(has(tl.t[0].script.s, "ollama-backend") && has(tl.t[0].script.s, "7870/health") && !has(tl.t[0].script.s, "nvidia-smi"));
        if (gi >= 2) CHECK(has(tl.t[0].script.s, "7881"));
        tasks_free(&tl);
        sb_free(&env);
    }
    models_free(&ml);
}

static void test_brain_providers(void)
{
    provider_list pl;
    char err[300];
    CHECK(providers_load("providers.json", &pl, err, sizeof(err)) == 0);
    cfg_providers = &pl;
    const provider *an = provider_by_id(&pl, "anthropic");
    CHECK(an && !strcmp(an->auth, "x-api-key") && !strcmp(an->extra, "anthropic-version: 2023-06-01") && an->cap[PK_CHAT] == CAP_OK && an->cap[PK_HELPER] == CAP_OK);
    provider_list bad;
    CHECK(providers_parse("{\"providers\": [{\"id\": \"x\", \"base_url\": \"https://x\", \"extra_header\": \"v: 1%s\"}]}", &bad, err, sizeof(err)) < 0);
    CHECK(providers_parse("{\"providers\": [{\"id\": \"x\", \"base_url\": \"https://x\", \"extra_header\": \"novalue\"}]}", &bad, err, sizeof(err)) < 0);

    cfg c;
    cfg_test_mode = 0;
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_DASH_PASS, "example-password");
    CHECK(!api_hosted(&c, PK_CHAT) && !field_shown(&c, F_AK_CHAT) && !field_shown(&c, F_AK_VISION) && !field_shown(&c, F_DEEPSEEK));
    cfg_set(&c, F_M_CHAT_MODE, "3");
    api_pick(&c, &pl, PK_CHAT, "openai");
    CHECK(api_hosted(&c, PK_CHAT) && field_shown(&c, F_AK_CHAT) && !strcmp(cfg_get(&c, F_AM_CHAT), "gpt-4.1-mini"));
    CHECK(!api_check(&c, &pl, PK_CHAT, err, sizeof(err)) && has(err, "API key"));
    cfg_set(&c, F_AK_CHAT, "bad key");
    CHECK(!cfg_check(&c, F_AK_CHAT, err, sizeof(err)));
    cfg_set(&c, F_AK_CHAT, "sk-example-chat-key-333");
    CHECK(api_check(&c, &pl, PK_CHAT, err, sizeof(err)));
    int b2;
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    cfg_set(&c, F_M_VISION_MODE, "3");
    api_pick(&c, &pl, PK_VISION, "openai");
    CHECK(api_hosted(&c, PK_VISION) && !field_shown(&c, F_AK_VISION) && api_check(&c, &pl, PK_VISION, err, sizeof(err)));
    api_pick(&c, &pl, PK_VISION, "ollama-remote");
    CHECK(!api_hosted(&c, PK_VISION) && cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));

    model_list ml;
    models_load("models.json", &ml, err, sizeof(err));
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nLLM_PROVIDER=openai\n") && has(env.s, "\nLLM_BASE_URL=https://api.openai.com/v1\n") && has(env.s, "\nLLM_API_KEY=sk-example-chat-key-333\n") && has(env.s, "\nLLM_MODEL=gpt-4.1-mini\n"));
    CHECK(has(env.s, "\nOLLAMA_URL=http://192.0.2.30:11434\n") && has(env.s, "\nVISION_MODEL=qwen2.5vl:3b\n") && !has(env.s, "LOCAL_MODEL") && !has(env.s, "VISION_PROVIDER") && !has(env.s, "HELPER_"));
    sb_free(&env);

    api_pick(&c, &pl, PK_VISION, "openai");
    cfg_set(&c, F_AM_VISION, "gpt-4.1");
    api_pick(&c, &pl, PK_HELPER, "anthropic");
    CHECK(api_hosted(&c, PK_HELPER) && field_shown(&c, F_DEEPSEEK) && !strcmp(cfg_get(&c, F_AM_HELPER), "claude-sonnet-4-5"));
    CHECK(!api_check(&c, &pl, PK_HELPER, err, sizeof(err)) && has(err, "API key"));
    cfg_set(&c, F_DEEPSEEK, "sk-ant-example-helper-444");
    CHECK(api_check(&c, &pl, PK_HELPER, err, sizeof(err)));
    cfg_set(&c, F_AM_HELPER, "");
    CHECK(!api_check(&c, &pl, PK_HELPER, err, sizeof(err)) && has(err, "model name"));
    cfg_set(&c, F_AM_HELPER, "claude-haiku-4-5");
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));
    sbuf env2 = {0};
    render_env(&c, "/srv/cinder", &ml, &env2);
    CHECK(has(env2.s, "\nVISION_PROVIDER=openai\n") && has(env2.s, "\nVISION_API_KEY=sk-example-chat-key-333\n") && has(env2.s, "\nVISION_MODEL=gpt-4.1\n") && has(env2.s, "\nOLLAMA_URL=http://127.0.0.1:11434\n"));
    CHECK(has(env2.s, "\nHELPER_PROVIDER=anthropic\n") && has(env2.s, "\nHELPER_BASE_URL=https://api.anthropic.com\n") && has(env2.s, "\nHELPER_API_KEY=sk-ant-example-helper-444\n") && has(env2.s, "\nHELPER_MODEL=claude-haiku-4-5\n") && has(env2.s, "\nDEEPSEEK_API_KEY=\n"));
    sb_free(&env2);

    hw h;
    hw_parse(hw_fake(1), &h);
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "ollama") < 0 && task_has(&tl, "llm-models") < 0);
    for (int i = 0; i < tl.n; i++) CHECK(!has(tl.t[i].does.s, "sk-example-chat-key-333") && !has(tl.t[i].does.s, "sk-ant-example-helper-444"));
    tasks_free(&tl);
    verify_build(&c, &ml, &tl);
    CHECK(has(tl.t[0].script.s, "header = \"x-api-key: %s\"") && has(tl.t[0].script.s, "header = \"anthropic-version: 2023-06-01\"") && has(tl.t[0].script.s, "$AU/v1/models"));
    CHECK(has(tl.t[0].script.s, "ok chat ") && has(tl.t[0].script.s, "ok vision ") && has(tl.t[0].script.s, "ok helper ") && !has(tl.t[0].script.s, "/api/tags"));
    CHECK(!has(tl.t[0].does.s, "sk-example-chat-key-333"));
    tasks_free(&tl);

    executor e;
    memset(&e, 0, sizeof(e));
    ex_secrets_from(&e, &c);
    sbuf red = {0};
    redact(&e, "a=sk-example-chat-key-333 b=sk-ant-example-helper-444", &red);
    CHECK(!strcmp(red.s, "a=**** b=****"));
    sb_free(&red);
    char sp[700];
    snprintf(sp, sizeof(sp), "%s/state-brain.env", scratch);
    cfg_save(&c, sp, 3, "");
    sbuf raw = {0};
    read_file(sp, &raw);
    CHECK(!has(raw.s, "sk-example-chat-key-333") && !has(raw.s, "sk-ant-example-helper-444") && has(raw.s, "ap_chat=openai") && has(raw.s, "ap_helper=anthropic"));
    sb_free(&raw);
    models_free(&ml);
    providers_free(&pl);
    cfg_providers = NULL;
}

static void test_media_providers(void)
{
    provider_list pl;
    char err[300];
    CHECK(providers_load("providers.json", &pl, err, sizeof(err)) == 0);
    cfg_providers = &pl;
    const provider *el = provider_by_id(&pl, "elevenlabs"), *gq = provider_by_id(&pl, "groq"), *tg = provider_by_id(&pl, "together"), *cu = provider_by_id(&pl, "custom");
    CHECK(el && el->cap[PK_TTS] == CAP_OK && el->cap[PK_STT] == CAP_NO && el->cap[PK_CHAT] == CAP_NO && !strcmp(el->auth, "xi-api-key") && has(el->models[PK_TTS], "eleven_flash_v2_5"));
    CHECK(gq->cap[PK_STT] == CAP_OK && gq->cap[PK_TTS] == CAP_OK && gq->cap[PK_IMAGE] == CAP_NO);
    CHECK(tg->cap[PK_STT] == CAP_OK && tg->cap[PK_TTS] == CAP_OK && tg->cap[PK_IMAGE] == CAP_OK);
    CHECK(cu->cap[PK_STT] == CAP_OK && cu->cap[PK_TTS] == CAP_OK && cu->cap[PK_IMAGE] == CAP_OK && cu->cap[PK_CHAT] == CAP_OK);
    provider_list bad;
    CHECK(providers_parse("{\"providers\": [{\"id\": \"x\", \"base_url\": \"https://x\", \"auth\": \"a b\"}]}", &bad, err, sizeof(err)) < 0);

    cfg c;
    cfg_test_mode = 0;
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_BOT_NAME, "Ember");
    CHECK(!api_hosted(&c, PK_STT) && !field_shown(&c, F_AK_STT) && !field_shown(&c, F_AV_TTS));
    cfg_set(&c, F_M_STT_MODE, "3");
    api_pick(&c, &pl, PK_STT, "openai");
    CHECK(api_hosted(&c, PK_STT) && field_shown(&c, F_AK_STT) && !strcmp(cfg_get(&c, F_AM_STT), "gpt-4o-mini-transcribe"));
    CHECK(!api_check(&c, &pl, PK_STT, err, sizeof(err)) && has(err, "API key"));
    cfg_set(&c, F_AK_STT, "sk-example-stt-key-111");
    CHECK(api_check(&c, &pl, PK_STT, err, sizeof(err)));
    cfg_set(&c, F_AM_STT, "");
    CHECK(!api_check(&c, &pl, PK_STT, err, sizeof(err)) && has(err, "model name"));
    cfg_set(&c, F_AM_STT, "whisper-1");

    cfg_set(&c, F_M_TTS_MODE, "3");
    api_pick(&c, &pl, PK_TTS, "elevenlabs");
    cfg_set(&c, F_AK_TTS, "xi-example-tts-key-222");
    CHECK(field_shown(&c, F_AV_TTS) && !api_check(&c, &pl, PK_TTS, err, sizeof(err)) && has(err, "voice"));
    cfg_set(&c, F_AV_TTS, "voice$(id)");
    CHECK(!cfg_check(&c, F_AV_TTS, err, sizeof(err)));
    cfg_set(&c, F_AV_TTS, "EXAMPLEvoiceId01");
    CHECK(cfg_check(&c, F_AV_TTS, err, sizeof(err)) && api_check(&c, &pl, PK_TTS, err, sizeof(err)));
    cfg_set(&c, F_AK_TTS, "bad key");
    CHECK(!cfg_check(&c, F_AK_TTS, err, sizeof(err)));
    cfg_set(&c, F_AK_TTS, "xi-example-tts-key-222");

    cfg_set(&c, F_IMAGE, "1");
    cfg_set(&c, F_M_IMAGE_MODE, "3");
    api_pick(&c, &pl, PK_IMAGE, "custom");
    cfg_set(&c, F_AU_IMAGE, "http://192.0.2.40:8000/v1");
    CHECK(!api_check(&c, &pl, PK_IMAGE, err, sizeof(err)) && has(err, "model name"));
    cfg_set(&c, F_AM_IMAGE, "sdxl-turbo");
    CHECK(api_check(&c, &pl, PK_IMAGE, err, sizeof(err)) && field_shown(&c, F_AK_IMAGE));
    int b2;
    cfg_set(&c, F_PROFILE, "1");
    CHECK(cfg_check_step(&c, S_MODELS, err, sizeof(err), &b2));

    model_list ml;
    models_load("models.json", &ml, err, sizeof(err));
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nWHISPER_PROVIDER=openai\n") && has(env.s, "\nWHISPER_BASE_URL=https://api.openai.com/v1\n") && has(env.s, "\nWHISPER_API_KEY=sk-example-stt-key-111\n") && has(env.s, "\nWHISPER_MODEL=whisper-1\n") && has(env.s, "\nWHISPER_HOTWORDS=Ember\n"));
    CHECK(has(env.s, "\nTTS_PROVIDER=elevenlabs\n") && has(env.s, "\nTTS_BASE_URL=https://api.elevenlabs.io/v1\n") && has(env.s, "\nTTS_API_KEY=xi-example-tts-key-222\n") && has(env.s, "\nTTS_MODEL=eleven_flash_v2_5\n") && has(env.s, "\nTTS_VOICE=EXAMPLEvoiceId01\n"));
    CHECK(has(env.s, "\nIMAGE_PROVIDER=custom\n") && has(env.s, "\nIMAGE_BASE_URL=http://192.0.2.40:8000/v1\n") && has(env.s, "\nIMAGE_API_KEY=\n") && has(env.s, "\nIMAGE_MODEL=sdxl-turbo\n"));
    CHECK(has(env.s, "\nWHISPER_URL=http://127.0.0.1:7871\n") && has(env.s, "\nTTS_URL=http://127.0.0.1:7872\n") && has(env.s, "\nIMAGE_URL=http://127.0.0.1:7870\n"));
    CHECK(!has(env.s, "PIPER_DIR") && !has(env.s, "IMAGE_CHECKPOINT") && !has(env.s, "WHISPER_DEVICE"));
    sb_free(&env);

    hw h;
    hw_parse(hw_fake(0), &h);
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "venv") < 0 && task_has(&tl, "stt-model") < 0 && task_has(&tl, "tts-model") < 0 && task_has(&tl, "image-model") < 0);
    for (int i = 0; i < tl.n; i++) CHECK(!has(tl.t[i].does.s, "sk-example-stt-key-111") && !has(tl.t[i].does.s, "xi-example-tts-key-222"));
    tasks_free(&tl);
    verify_build(&c, &ml, &tl);
    CHECK(has(tl.t[0].script.s, "header = \"Authorization: Bearer %s\"") && has(tl.t[0].script.s, "header = \"xi-api-key: %s\""));
    CHECK(has(tl.t[0].script.s, "$SU/models") && has(tl.t[0].script.s, "ElevenLabs answers and takes the key") && !has(tl.t[0].script.s, "7871/health") && !has(tl.t[0].script.s, "7872/health"));
    CHECK(!has(tl.t[0].does.s, "sk-example-stt-key-111"));
    tasks_free(&tl);

    executor e;
    memset(&e, 0, sizeof(e));
    ex_secrets_from(&e, &c);
    sbuf red = {0};
    redact(&e, "a=sk-example-stt-key-111 b=xi-example-tts-key-222", &red);
    CHECK(!strcmp(red.s, "a=**** b=****"));
    sb_free(&red);
    char sp[700];
    snprintf(sp, sizeof(sp), "%s/state-media.env", scratch);
    cfg_save(&c, sp, 3, "");
    sbuf raw = {0};
    read_file(sp, &raw);
    CHECK(!has(raw.s, "sk-example-stt-key-111") && !has(raw.s, "xi-example-tts-key-222") && has(raw.s, "ap_tts=elevenlabs") && has(raw.s, "av_tts=EXAMPLEvoiceId01"));
    sb_free(&raw);

    cfg_set(&c, F_M_TTS_MODE, "3");
    api_pick(&c, &pl, PK_TTS, "openai");
    cfg_set(&c, F_AV_TTS, "");
    CHECK(api_check(&c, &pl, PK_TTS, err, sizeof(err)));
    sbuf env2 = {0};
    render_env(&c, "/srv/cinder", &ml, &env2);
    CHECK(has(env2.s, "\nTTS_PROVIDER=openai\n") && has(env2.s, "\nTTS_MODEL=gpt-4o-mini-tts\n") && !has(env2.s, "TTS_VOICE"));
    sb_free(&env2);
    api_pick(&c, &pl, PK_TTS, "cinder-services");
    CHECK(!api_hosted(&c, PK_TTS) && !field_shown(&c, F_AK_TTS) && !field_shown(&c, F_AV_TTS));
    sbuf env3 = {0};
    render_env(&c, "/srv/cinder", &ml, &env3);
    CHECK(has(env3.s, "\nTTS_URL=http://192.0.2.30:7872\n") && !has(env3.s, "TTS_PROVIDER"));
    sb_free(&env3);
    models_free(&ml);
    providers_free(&pl);
    cfg_providers = NULL;
}

static void test_auto_update(void)
{
    model_list ml;
    char err[200];
    models_load("models.json", &ml, err, sizeof(err));
    hw h;
    hw_parse(hw_fake(1), &h);
    static const char *names[] = {"stable", "beta", "dev"};
    static const int every[] = {15, 30, 60, 180};
    for (int ch = 0; ch < 3; ch++)
        for (int on = 0; on < 2; on++)
            for (int user = 0; user < 2; user++) {
                cfg c;
                cfg_defaults(&c);
                CHECK(!cfg_on(&c, F_AUTO_UPDATE) && au_minutes(&c) == 30);
                channel_set_global(&c, ch);
                cfg_set(&c, F_AUTO_UPDATE, on ? "1" : "0");
                char b[8];
                snprintf(b, sizeof(b), "%d", (ch + on + user) % 4);
                cfg_set(&c, F_AU_EVERY, b);
                if (user) cfg_set(&c, F_UNITS, "1"), cfg_set(&c, F_PREFIX, "~/cinder");
                cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
                cfg_set(&c, F_DASH_PASS, "example-password");
                sbuf env = {0}, svc = {0}, tim = {0};
                render_autoupdate(&c, "/srv/cinder", &env);
                CHECK(has(env.s, on ? "AUTO_UPDATE_ENABLED=1\n" : "AUTO_UPDATE_ENABLED=0\n"));
                char want[64];
                snprintf(want, sizeof(want), "\nCHANNEL=%s\n", names[ch]);
                CHECK(has(env.s, want));
                CHECK(has(env.s, user ? "SERVICE_SCOPE=user" : "SERVICE_SCOPE=system") && has(env.s, "TARGET_DIR=/srv/cinder/cs") && has(env.s, "CINDER_ENV=/srv/cinder/cinder.env") && has(env.s, "STATE_DIR=/srv/cinder/update-state"));
                CHECK(has(env.s, "data/") && has(env.s, "cinder.env*") && has(env.s, "persona.md") && has(env.s, "libdave.so") && has(env.s, "libopus.so") && has(env.s, "libsodium.so"));
                render_update_units(&c, "/srv/cinder", &svc, &tim);
                snprintf(want, sizeof(want), "OnUnitActiveSec=%dmin", every[(ch + on + user) % 4]);
                CHECK(has(tim.s, want) && has(tim.s, "WantedBy=timers.target") && has(svc.s, "Type=oneshot") && has(svc.s, "CINDER_UPDATE_ENV=/srv/cinder/auto-update.env") && has(svc.s, "/srv/cinder/updater/cinder-update.sh") && !has(svc.s, "User="));
                task_list tl;
                tasks_build(&c, &h, &ml, &tl);
                int ai = task_has(&tl, "auto-update");
                CHECK(ai >= 0);
                if (ai >= 0) {
                    const char *s = tl.t[ai].script.s;
                    CHECK(tl.t[ai].root == !user);
                    CHECK(has(s, "cinder-update.timer") && has(s, "AUTO_UPDATE_ENABLED") && has(s, "--status"));
                    CHECK(has(s, on ? "enable --now cinder-update.timer" : "disable --now cinder-update.timer"));
                    CHECK(has(s, user ? "systemctl --user" : "UD=/etc/systemd/system"));
                    char nm[64];
                    snprintf(nm, sizeof(nm), "au%d%d%d", ch, on, user);
                    CHECK(write_and_check_sh(nm, s));
                }
                int ci = task_has(&tl, "config");
                CHECK(ci >= 0 && has(tl.t[ci].script.s, on ? "AUTO_UPDATE_ENABLED=1" : "AUTO_UPDATE_ENABLED=0"));
                tasks_free(&tl);
                verify_build(&c, &ml, &tl);
                CHECK(has(tl.t[0].script.s, "cinder-update.timer") == on);
                tasks_free(&tl);
                sb_free(&env), sb_free(&svc), sb_free(&tim);
            }
    {
        cfg c;
        cfg_defaults(&c);
        sbuf env = {0};
        render_autoupdate(&c, "/srv/cinder", &env);
        CHECK(has(env.s, "PARTS=\"bot ui\"\n") && has(env.s, "UI_DIR=/srv/cinder/app\n") && has(env.s, "UI_KEEP_FILE=/srv/cinder/update-ui-keep.txt\n") && has(env.s, "SHIM_SERVICES=\"\"\n"));
        sb_clear(&env);
        cfg_set(&c, F_BROWSER, "1");
        cfg_set(&c, F_PROFILE, "2");
        cfg_set(&c, F_CH_SAME, "0");
        channel_set_global(&c, CH_BETA);
        cfg_set(&c, F_CH_UI, "1");
        cfg_set(&c, F_CH_BROWSER, "3");
        render_autoupdate(&c, "/srv/cinder", &env);
        CHECK(has(env.s, "PARTS=\"bot ui browser shims\"\n") && has(env.s, "SHIM_SERVICES=\"cinder-whispercpp cinder-whisper cinder-image\"\n"));
        CHECK(has(env.s, "\nCHANNEL=beta\n") && has(env.s, "UI_CHANNEL=stable\n") && has(env.s, "BROWSER_CHANNEL=dev\n") && has(env.s, "BROWSER_DIR=/srv/cinder/browser\n") && has(env.s, "SHIMS_DIR=/srv/cinder/shims\n"));
        sb_free(&env);
        hw ha;
        hw_parse(hw_fake(2), &ha);
        cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
        task_list tl;
        tasks_build(&c, &ha, &ml, &tl);
        int ci = task_has(&tl, "config");
        CHECK(ci >= 0 && has(tl.t[ci].script.s, "update-ui-keep.txt") && has(tl.t[ci].script.s, "persona.md.orig") && has(tl.t[ci].script.s, "PARTS=\"bot ui browser shims\""));
        tasks_free(&tl);
    }
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_BOT, "0");
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "auto-update") < 0);
    tasks_free(&tl);
    CHECK(!field_shown(&c, F_AUTO_UPDATE) && !field_shown(&c, F_AU_EVERY));
    cfg_set(&c, F_BOT, "1");
    CHECK(field_shown(&c, F_AUTO_UPDATE) && !field_shown(&c, F_AU_EVERY));
    cfg_set(&c, F_AUTO_UPDATE, "1");
    CHECK(field_shown(&c, F_AU_EVERY));
    models_free(&ml);
}

static void test_rocm(void)
{
    CHECK(!strcmp(amd_gfx_from_name("03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 31 [Radeon RX 7900 XT/7900 XTX/7900 GRE/7900M] (rev c8)"), "gfx1100"));
    CHECK(!strcmp(amd_gfx_from_name("Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]"), "gfx1201"));
    CHECK(!strcmp(amd_gfx_from_name("Navi 23 [Radeon RX 6600/6600 XT/6600M]"), "gfx1032"));
    CHECK(!strcmp(amd_gfx_from_name("Phoenix1 [Radeon 740M / 760M / 780M]"), "gfx1103"));
    CHECK(!strcmp(amd_gfx_from_name("Strix Halo [Radeon Graphics / Radeon 8050S / 8060S]"), "gfx1151"));
    CHECK(!strcmp(amd_gfx_from_name("Aqua Vanjaram [Instinct MI300X]"), "gfx942"));
    CHECK(!amd_gfx_from_name("Virtio 1.0 GPU")[0]);
    CHECK(rocm_supported("gfx1100") && rocm_supported("gfx1201") && rocm_supported("gfx1030") && rocm_supported("gfx942") && rocm_supported("gfx1151"));
    CHECK(!rocm_supported("gfx1032") && !rocm_supported("gfx1103") && !rocm_supported("gfx900") && !rocm_supported(""));

    hw h;
    CHECK(hw_parse(hw_fake(4), &h) == 0 && hw_profile(&h) == P_AMD && !h.rocm && !strcmp(h.gfx, "gfx1101") && h.gfx_guessed && h.rocm_card && has(h.amd_name, "Navi 32") && !strcmp(h.codename, "noble"));
    CHECK(hw_parse(hw_fake(2), &h) == 0 && h.rocm && !strcmp(h.gfx, "gfx1030") && !h.gfx_guessed && h.rocm_card);
    CHECK(hw_parse("os=x\npm=apt-get\nid=ubuntu debian\nnvidia=0\nsudo=root\n@@lspci\n03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 23 [Radeon RX 6600] (rev c7)\n@@rocminfo\n@@vulkan\n@@end\n", &h) == 0 && !strcmp(h.gfx, "gfx1032") && !h.rocm_card);

    struct {
        const char *probe, *kind, *repo;
    } distros[] = {
        {"id=ubuntu debian\nversion_id=24.04\ncodename=noble\n", "deb", "ubuntu/noble"},
        {"id=ubuntu debian\nversion_id=22.04\ncodename=jammy\n", "deb", "ubuntu/jammy"},
        {"id=ubuntu debian\nversion_id=20.04\ncodename=focal\n", NULL, ""},
        {"id=debian \nversion_id=12\ncodename=bookworm\n", "deb", "ubuntu/jammy"},
        {"id=debian \nversion_id=13\ncodename=trixie\n", "deb", "ubuntu/noble"},
        {"id=rocky rhel centos fedora\nversion_id=9.6\n", "rpm", "el/9"},
        {"id=almalinux rhel centos fedora\nversion_id=10.0\n", "rpm", "el/10"},
        {"id=rhel fedora\nversion_id=8.10\n", "rpm", "el/8"},
        {"id=sles \nversion_id=15.7\n", "suse", "sle/15"},
        {"id=opensuse-leap suse opensuse\nversion_id=16.0\n", "suse", "sle/16"},
        {"id=fedora \nversion_id=43\n", "fedora", ""},
        {"id=arch \nversion_id=\n", "arch", ""},
        {"id=alpine \nversion_id=3.22\n", NULL, ""},
        {"id=void \nversion_id=\n", NULL, ""},
    };
    model_list ml;
    char err[200];
    models_load("models.json", &ml, err, sizeof(err));
    for (size_t i = 0; i < sizeof(distros) / sizeof(distros[0]); i++) {
        char text[600], repo[64];
        snprintf(text, sizeof(text), "os=x\npm=apt-get\nnvidia=0\nsudo=root\n%s@@lspci\n03:00.0 VGA compatible controller: Advanced Micro Devices, Inc. [AMD/ATI] Navi 31 [Radeon RX 7900 XTX] (rev c8)\n@@rocminfo\n@@vulkan\n@@end\n", distros[i].probe);
        CHECK(hw_parse(text, &h) == 0);
        const char *kind = rocm_distro(&h, repo, sizeof(repo));
        CHECK((kind == NULL) == (distros[i].kind == NULL));
        if (kind && distros[i].kind) CHECK(!strcmp(kind, distros[i].kind) && !strcmp(repo, distros[i].repo));
        cfg c;
        cfg_defaults(&c);
        cfg_set(&c, F_PROFILE, "2");
        cfg_set(&c, F_ROCM_INSTALL, "1");
        cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
        CHECK(be_llm(&c) == B_ROCM && be_img(&c) == B_ROCM);
        task_list tl;
        tasks_build(&c, &h, &ml, &tl);
        int ri = task_has(&tl, "rocm"), fi = task_has(&tl, "folders");
        CHECK(ri >= 0 && ri < fi && tl.t[ri].root);
        if (ri >= 0) {
            const char *s = tl.t[ri].script.s;
            char nm[32];
            snprintf(nm, sizeof(nm), "rocm%zu", i);
            CHECK(write_and_check_sh(nm, s));
            CHECK(has(s, "rocm_ok") && has(s, "fallback") && has(s, "rocm-failed") && has(s, "set +e"));
            if (!kind) CHECK(has(s, "has no install route") && !has(s, "amdgpu-install -y"));
            else CHECK(has(s, "usermod -aG render,video"));
            if (kind && !strcmp(kind, "deb")) CHECK(has(s, "repo.radeon.com/amdgpu-install/latest/ubuntu/") && has(s, "apt-get install -y -q \"$S/$F\"") && has(s, "--usecase=rocm --no-dkms"));
            if (kind && !strcmp(kind, "rpm")) CHECK(has(s, "latest/el/") && has(s, "dnf install -y \"$S/$F\"") && has(s, "noarch"));
            if (kind && !strcmp(kind, "suse")) CHECK(has(s, "latest/sle/") && has(s, "zypper --non-interactive install"));
            if (kind && !strcmp(kind, "fedora")) CHECK(has(s, "dnf install -y rocminfo rocm-hip") && !has(s, "repo.radeon.com"));
            if (kind && !strcmp(kind, "arch")) CHECK(has(s, "pacman -Syu --needed --noconfirm rocm-hip-runtime rocminfo"));
        }
        int oi = task_has(&tl, "ollama"), si = task_has(&tl, "sd-cpp");
        CHECK(oi >= 0 && has(tl.t[oi].script.s, "ROCM_OK") && has(tl.t[oi].script.s, "OLLAMA_VULKAN=1") && has(tl.t[oi].script.s, "Ollama uses Vulkan instead"));
        CHECK(si >= 0 && has(tl.t[si].script.s, "rocm-10.1.0.zip") && has(tl.t[si].script.s, "x86_64-vulkan.zip") && has(tl.t[si].script.s, "using the Vulkan build"));
        if (oi >= 0) CHECK(write_and_check_sh("rocm-ollama", tl.t[oi].script.s));
        if (si >= 0) CHECK(write_and_check_sh("rocm-sd", tl.t[si].script.s));
        tasks_free(&tl);
    }
    cfg c;
    cfg_defaults(&c);
    cfg_set(&c, F_PROFILE, "2");
    hw_parse(hw_fake(4), &h);
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "rocm") < 0 && be_llm(&c) == B_VULKAN);
    tasks_free(&tl);
    CHECK(field_shown(&c, F_ROCM_INSTALL));
    cfg_set(&c, F_ROCM, "1");
    CHECK(!field_shown(&c, F_ROCM_INSTALL));
    cfg_set(&c, F_ROCM, "0");
    cfg_set(&c, F_PROFILE, "3");
    cfg_set(&c, F_ROCM_INSTALL, "1");
    CHECK(!field_shown(&c, F_ROCM_INSTALL) && be_llm(&c) == B_VULKAN);
    tasks_build(&c, &h, &ml, &tl);
    CHECK(task_has(&tl, "rocm") < 0);
    tasks_free(&tl);
    models_free(&ml);
}

static int tripped(const char *dir)
{
    char p[800];
    snprintf(p, sizeof(p), "%s/TRIPPED", dir);
    return access(p, F_OK) == 0;
}

static void test_mode_guard(void)
{
    char trap[700], oldpath[4096];
    snprintf(trap, sizeof(trap), "%s/trap", scratch);
    mkdirs(trap, 0700);
    const char *names[] = {"sh", "bash", "dash", "sudo", "ssh", "scp", "ssh-keyscan", "ssh-keygen", "curl", "apt-get", "dnf", "pacman", "tar", "cp", "systemctl", "ollama", "cloudflared", "caddy", "python3"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char p[800], body[900];
        snprintf(p, sizeof(p), "%s/%s", trap, names[i]);
        snprintf(body, sizeof(body), "#!/bin/sh\necho %s >> '%s/TRIPPED'\n", names[i], trap);
        write_file(p, body, 0755);
    }
    const char *op = getenv("PATH");
    snprintf(oldpath, sizeof(oldpath), "%s", op ? op : "/usr/bin:/bin");
    char np[5000];
    snprintf(np, sizeof(np), "%s:%s", trap, oldpath);
    setenv("PATH", np, 1);

    app a;
    CHECK(app_init(&a, EX_TEST, "models.json") == 0);
    CHECK(has(a.state_dir, "cinder-installer-test-"));
    cfg_set(&a.c, F_TARGET, "1");
    cfg_set(&a.c, F_HOST, "cinder-host.example");
    cfg_set(&a.c, F_AUTH, "1");
    cfg_set(&a.c, F_SSH_PASS, "sshpassword1");
    cfg_set(&a.c, F_SUDO_PASS, "sudopassword1");
    cfg_set(&a.c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&a.c, F_GH_TOKEN, "github_pat_example1234");
    cfg_set(&a.c, F_DASH_PASS, "example-password");
    cfg_set(&a.c, F_DESKTOP, "1");
    cfg_set(&a.c, F_IMAGE, "1");
    cfg_set(&a.c, F_BROWSER, "1");
    cfg_set(&a.c, F_BOT_SRC, "2");
    cfg_set(&a.c, F_BOT_PATH, "/home/example/cinder-publish");
    sbuf out = {0};
    CHECK(app_probe(&a, &out) == 0);
    CHECK(a.have_hw && desk_blocked(&a.c, &a.h));
    a.fake_switch_fail = 1;
    CHECK(app_switch_xfce(&a, &out) < 0);
    CHECK(desk_blocked(&a.c, &a.h));
    a.fake_switch_fail = 0;
    CHECK(app_switch_xfce(&a, &out) == 0);
    CHECK(!desk_blocked(&a.c, &a.h));
    char msg[300];
    CHECK(app_test_token(&a, msg, sizeof(msg)) == 0 && has(msg, "[test]"));
    for (int verify = 0; verify < 2; verify++) {
        runner r = {0};
        runner_begin(&a, &r, verify);
        sbuf lines = {0};
        int guard = 0;
        a.ex.mode = EX_TEST;
        for (int i = 0; i < r.tl.n; i++) r.tl.t[i].root = 1;
        while (!r.finished && guard++ < 100000) {
            runner_step(&a, &r, &lines);
            if (r.j.fake.s) r.j.fake_ms = 0;
            CHECK(!r.failed);
            if (r.failed) break;
        }
        CHECK(r.finished);
        CHECK(has(lines.s, "[test]"));
        CHECK(!has(lines.s, "sudopassword1") && !has(lines.s, "example-password") && !has(lines.s, "github_pat_example1234") && !has(lines.s, "le0000000000000000"));
        runner_free(&r);
        sb_free(&lines);
    }
    sbuf fp = {0};
    a.host_ok = 0;
    CHECK(app_hostkey(&a, &fp) == 1 && has(fp.s, "[test]") && has(fp.s, "SHA256:"));
    CHECK(app_trust_host(&a) == 0 && a.host_ok && app_hostkey(&a, &fp) == 0);
    sb_free(&fp);
    a.fake_gpu = 0;
    cfg_set(&a.c, F_IMAGE, "1");
    CHECK(app_probe(&a, &out) == 0 && cfg_cpu(&a.c) && cfg_on(&a.c, F_IMAGE) && !strcmp(cfg_get(&a.c, F_LAN_IP), "192.0.2.10"));
    cfg_set(&a.c, F_ACCESS, "0");
    cfg_set(&a.c, F_LOGIN, "1");
    cfg_set(&a.c, F_CF_HOST, "cinder.example.com");
    cfg_set(&a.c, F_CF_API, "cf-api-token-example-123");
    ex_secrets_from(&a.ex, &a.c);
    {
        runner r = {0};
        runner_begin(&a, &r, 0);
        sbuf lines = {0};
        int guard = 0;
        while (!r.finished && guard++ < 100000) {
            runner_step(&a, &r, &lines);
            if (r.j.fake.s) r.j.fake_ms = 0;
            if (r.failed) break;
        }
        CHECK(r.finished && !r.failed && has(lines.s, "whl/cpu") && has(lines.s, "cloudflared") && !has(lines.s, "cf-api-token-example-123"));
        runner_free(&r);
        sb_free(&lines);
    }
    cfg_set(&a.c, F_M_CHAT_MODE, "3");
    api_pick(&a.c, &a.providers, PK_CHAT, "ollama-remote");
    api_pick(&a.c, &a.providers, PK_HELPER, "deepseek");
    cfg_set(&a.c, F_DEEPSEEK, "sk-example-helper-key-123");
    CHECK(app_test_api(&a, PK_CHAT, msg, sizeof(msg)) == 0 && has(msg, "[test]"));
    CHECK(app_test_api(&a, PK_HELPER, msg, sizeof(msg)) == 0 && has(msg, "[test]") && !has(msg, "sk-example"));
    for (int g = 2; g <= 3; g++) {
        a.fake_gpu = g;
        cfg_set(&a.c, F_M_CHAT_MODE, "0");
        cfg_set(&a.c, F_AP_HELPER, "");
        CHECK(app_probe(&a, &out) == 0 && cfg_int(&a.c, F_PROFILE) == (g == 2 ? P_AMD : P_INTEL));
        runner r = {0};
        runner_begin(&a, &r, 0);
        sbuf lines = {0};
        int guard = 0;
        while (!r.finished && guard++ < 100000) {
            runner_step(&a, &r, &lines);
            if (r.j.fake.s) r.j.fake_ms = 0;
            if (r.failed) break;
        }
        CHECK(r.finished && has(lines.s, "whisper.cpp") && has(lines.s, "stable-diffusion.cpp"));
        runner_free(&r);
        sb_free(&lines);
    }
    cfg_set(&a.c, F_AUTO_UPDATE, "1");
    channel_set_global(&a.c, CH_DEV);
    {
        runner r = {0};
        runner_begin(&a, &r, 0);
        sbuf lines = {0};
        int guard = 0;
        while (!r.finished && guard++ < 100000) {
            runner_step(&a, &r, &lines);
            if (r.j.fake.s) r.j.fake_ms = 0;
            if (r.failed) break;
        }
        CHECK(r.finished && has(lines.s, "enable --now cinder-update.timer") && has(lines.s, "CHANNEL=dev"));
        runner_free(&r);
        sb_free(&lines);
    }
    a.fake_gpu = 4;
    CHECK(app_probe(&a, &out) == 0 && cfg_int(&a.c, F_PROFILE) == P_AMD && cfg_on(&a.c, F_ROCM_INSTALL) && be_llm(&a.c) == B_ROCM);
    {
        runner r = {0};
        runner_begin(&a, &r, 0);
        sbuf lines = {0};
        int guard = 0;
        while (!r.finished && guard++ < 100000) {
            runner_step(&a, &r, &lines);
            if (r.j.fake.s) r.j.fake_ms = 0;
            if (r.failed) break;
        }
        CHECK(r.finished && has(lines.s, "amdgpu-install") && has(lines.s, "ROCM_OK"));
        runner_free(&r);
        sb_free(&lines);
    }
    sbuf up = {0};
    CHECK(ex_upload(&a.ex, "/etc/hostname", "/tmp/x", &up) == 0 && has(up.s, "[test]"));
    sb_free(&up);
    const char *argv[] = {"sh", "-c", "true", NULL};
    int before = a.ex.refused;
    CHECK(ex_spawn(&a.ex, argv, "", 0, 1, NULL, NULL) < 0);
    CHECK(ex_spawn(&a.ex, argv, "", 0, 0, NULL, NULL) < 0);
    CHECK(a.ex.refused == before + 2);
    CHECK(a.ex.spawned == 0);
    sbuf pv = {0};
    app_test_preview(&a, &pv);
    char envp[800];
    snprintf(envp, sizeof(envp), "%s/cinder.env", a.test_dir);
    CHECK(access(envp, F_OK) == 0 && has(pv.s, a.test_dir) && !has(pv.s, "example-password"));
    sb_free(&pv);
    sbuf logtxt = {0};
    char logp[800];
    snprintf(logp, sizeof(logp), "%s/install.log", a.state_dir);
    read_file(logp, &logtxt);
    CHECK(logtxt.len > 100 && !has(logtxt.s, "sudopassword1") && !has(logtxt.s, "github_pat_example1234") && !has(logtxt.s, "sshpassword1"));
    sb_free(&logtxt);
    sb_free(&out);
    char td[600];
    snprintf(td, sizeof(td), "%s", a.test_dir);
    app_free(&a);
    char rm[800];
    snprintf(rm, sizeof(rm), "rm -rf '%s'", td);
    setenv("PATH", oldpath, 1);
    CHECK(!tripped(trap));
    if (system(rm)) printf("note: could not remove %s\n", td);

    executor e;
    ex_init(&e, EX_DRY, scratch);
    CHECK(ex_spawn(&e, argv, "", 0, 0, NULL, NULL) < 0 && e.spawned == 0);
    job j = {0};
    sbuf l = {0};
    ex_start(&e, &j, "echo hi\n", 1, 0, "x");
    while (!ex_poll(&e, &j, &l)) {
    }
    CHECK(has(l.s, "[dry-run]") && e.spawned == 0);
    sb_free(&l);
    ex_close(&e);

    ex_init(&e, EX_REAL, scratch);
    e.sudo = SUDO_NONE;
    sbuf o2 = {0};
    CHECK(ex_run(&e, "echo real-$((1+1))\n", 0, 0, NULL, &o2) == 0 && has(o2.s, "real-2") && e.spawned == 1);
    sb_clear(&o2);
    ex_secret(&e, "topsecret");
    CHECK(ex_run(&e, "echo topsecret; exit 3\n", 0, 0, NULL, &o2) == 3 && has(o2.s, "****") && !has(o2.s, "topsecret"));
    sb_free(&o2);
    ex_close(&e);
}

static void test_detect(void)
{
    char out[600], host[256], user[64], key[512];
    int port;
    CHECK(net_prefix("10." "1.2.3", out, sizeof(out)) == 0 && !strcmp(out, "10.1.2"));
    CHECK(net_prefix("10." "1.2.0/24", out, sizeof(out)) == 0 && net_prefix("172.20.1", out, sizeof(out)) == 0);
    CHECK(net_prefix("172.40" ".1.2", out, sizeof(out)) && net_prefix("203.0.113.9", out, sizeof(out)) && net_prefix("", out, sizeof(out)) && net_prefix("10." "1.2.3; id", out, sizeof(out)));
    cfg_test_mode = 0;
    CHECK(net_prefix("192.0.2.10", out, sizeof(out)));
    CHECK(url_fix(PK_CHAT, " 192.0.2.30 ", out, sizeof(out)) == 0 && !strcmp(out, "http://192.0.2.30:11434"));
    CHECK(url_fix(PK_TTS, "http://voice.example/", out, sizeof(out)) == 0 && !strcmp(out, "http://voice.example:7872"));
    CHECK(url_fix(PK_CHAT, "https://llm.example/v1", out, sizeof(out)) == 0 && !strcmp(out, "https://llm.example/v1"));
    CHECK(url_fix(PK_CHAT, "a b", out, sizeof(out)) && url_fix(PK_CHAT, "$(id)", out, sizeof(out)) && url_fix(PK_CHAT, "", out, sizeof(out)));

    server_list l = {0};
    CHECK(detect_parse(detect_fake(0), &l) == 1 && l.n == 1 && l.s[0].local);
    CHECK(detect_parse(detect_fake(1), &l) == 1 && l.n == 7);
    CHECK(detect_parse(detect_fake(1), &l) == 1 && l.n == 7);
    int n = l.n;
    CHECK(detect_parse("@@SRV|ollama|ready|http://x'$(id)|1|0|Ollama|\n@@SRV|what|ready|http://192.0.2.1:1|1|0|x|\n@@SRV|\nnoise\n", &l) == 0 && l.n == n);
    provider_list pl;
    char err[300];
    CHECK(providers_load("providers.json", &pl, err, sizeof(err)) == 0);
    const server *big = NULL;
    for (int i = 0; i < l.n; i++)
        if (!strcmp(l.s[i].url, "http://192.0.2.30:11434")) big = &l.s[i];
    CHECK(big && server_fits(big, PK_CHAT) && server_fits(big, PK_VISION) && !server_fits(big, PK_TTS));
    CHECK(server_model(big, &pl, PK_CHAT, out, sizeof(out)) && has(out, "abliterated"));
    CHECK(server_model(big, &pl, PK_VISION, out, sizeof(out)) && !strcmp(out, "qwen2.5vl:7b"));
    CHECK(server_has_model(big, "nomic-embed-text"));
    detect_free(&l);
    providers_free(&pl);

    sbuf s = {0};
    detect_script("127.0.77", "", "", &s);
    CHECK(write_and_check_sh("detect", s.s) && s.len < 60000);
    sb_free(&s);

    char path[700];
    ssh_host hs[8];
    snprintf(path, sizeof(path), "%s/more.conf", scratch);
    write_file(path, "Host gpu-box\n  User example\n", 0600);
    snprintf(path, sizeof(path), "%s/config", scratch);
    write_file(path, "# mine\nHost one two *.example !no\n  HostName 192.0.2.4\nInclude more.conf\nHost *\n  User x\nhost=one\nHost -oProxyCommand=x\n", 0600);
    n = ssh_hosts_parse(path, hs, 8, 0);
    CHECK(n == 3 && !strcmp(hs[0].name, "one") && !strcmp(hs[1].name, "two") && !strcmp(hs[2].name, "gpu-box"));
    CHECK(ssh_hosts_parse("/does/not/exist", hs, 8, 0) == 0);
    CHECK(ssh_g_parse("host one\nuser example\nhostname 192.0.2.4\nport 2200\nidentityfile /k/one\nidentityfile /k/two\nproxyjump none\n", host, sizeof(host), user, sizeof(user), &port, key, sizeof(key)) == 0);
    CHECK(!strcmp(host, "192.0.2.4") && !strcmp(user, "example") && port == 2200 && !strcmp(key, "/k/one"));
    CHECK(ssh_g_parse("hostname a\nproxyjump bastion\n", host, sizeof(host), user, sizeof(user), &port, key, sizeof(key)) == 1);
    CHECK(ssh_g_parse("", host, sizeof(host), user, sizeof(user), &port, key, sizeof(key)) == -1);
}

static void test_reinstall(void)
{
    cfg c;
    hw h;
    model_list ml;
    char err[300], cmd[3000];
    models_load("models.json", &ml, err, sizeof(err));
    CHECK(choice_parse("Stable (main)|Beta|Dev", "beta") == 1 && choice_parse("Stable (main)|Beta|Dev", "3") == 2 && choice_parse("Stable (main)|Beta|Dev", "stab") == 0);
    CHECK(choice_parse("One a|One b", "one") == -1 && choice_parse("A|B", "0") == -1 && choice_parse("A|B", "") == -1);
    CHECK(hw_parse("os=x\npm=apt-get\nsudo=root\nhome=/root\nfound=/srv/cinder\nfound_user=cinder-bot\nvirt=kvm\nuser_bus=0\ndisplay=none\n"
                   "@@lspci\n00:01.0 VGA compatible controller: Red Hat, Inc. Virtio 1.0 GPU (rev 01)\n@@rocminfo\n@@vulkan\n@@end\n", &h) == 0);
    CHECK(!strcmp(h.found, "/srv/cinder") && !strcmp(h.virt, "kvm") && hw_profile(&h) == P_CPU && h.headless);
    cfg_defaults(&c);
    CHECK(step_from(&c, S_TARGET, 1) == S_WHAT);
    cfg_set(&c, F_FOUND, "/srv/cinder");
    CHECK(cfg_updating(&c) && step_from(&c, S_TARGET, 1) == S_REVIEW && step_from(&c, S_REVIEW, -1) == S_TARGET);
    task_list tl;
    tasks_build(&c, &h, &ml, &tl);
    CHECK(tl.n == 1 && !strcmp(tl.t[0].id, "update") && tl.t[0].root && has(tl.t[0].script.s, "--now") && !has(tl.t[0].script.s, "cinder.env.new"));
    CHECK(write_and_check_sh("update", tl.t[0].script.s));
    tasks_free(&tl);
    verify_build(&c, &ml, &tl);
    CHECK(tl.n == 1 && write_and_check_sh("verify-update", tl.t[0].script.s));
    tasks_free(&tl);
    cfg_set(&c, F_EXISTING, "1");
    cfg_test_mode = 0;
    CHECK(cfg_check(&c, F_DISCORD_TOKEN, err, sizeof(err)) && cfg_check(&c, F_GUILD_ID, err, sizeof(err)) && cfg_check(&c, F_DASH_PASS, err, sizeof(err)));
    cfg_set(&c, F_FOUND, "");
    CHECK(!cfg_check(&c, F_DISCORD_TOKEN, err, sizeof(err)));
    cfg_set(&c, F_TARGET, "2");
    tasks_build(&c, &h, &ml, &tl);
    CHECK(tl.n == 3 && write_and_check_sh("box1", tl.t[0].script.s) && write_and_check_sh("box2", tl.t[1].script.s) && write_and_check_sh("box3", tl.t[2].script.s));
    tasks_free(&tl);

    cfg_defaults(&c);
    char pre[800], old[900];
    snprintf(pre, sizeof(pre), "%s/again", scratch);
    snprintf(cmd, sizeof(cmd), "%s/app", pre);
    mkdirs(cmd, 0700);
    cfg_set(&c, F_PREFIX, pre);
    cfg_set(&c, F_UNITS, "1");
    snprintf(old, sizeof(old), "%s/cinder.env", pre);
    write_file(old, "# hello\nDISCORD_TOKEN=old-token\nALLOWED_GUILD_ID=123456789012345678\nWEB_KEY=old-key\nWEB_PORT=9000\nLLM_PROVIDER=openai\nPING_HOURS=5\nODD=a=b $c\nTOOLS_OFF=web\nCHANNELS_ONLY=100000000000000009\nCINDER_SHELL=on\n", 0600);
    tasks_build(&c, &h, &ml, &tl);
    for (int i = 0; i < tl.n; i++)
        if (!strcmp(tl.t[i].id, "config")) {
            CHECK(write_and_check_sh("config", tl.t[i].script.s));
            snprintf(cmd, sizeof(cmd), "sh '%s/config.sh' >/dev/null 2>&1", scratch);
            CHECK(system(cmd) == 0);
        }
    char bin[900];
    snprintf(bin, sizeof(bin), "%s/cs", pre);
    mkdirs(bin, 0700);
    snprintf(bin, sizeof(bin), "%s/cs/cinder.env.example", pre);
    write_file(bin, "CINDER_DESKTOP=off\n", 0600);
    snprintf(bin, sizeof(bin), "%s/app/persona.md", pre);
    write_file(bin, "hi\n", 0600);
    snprintf(bin, sizeof(bin), "%s/cs/cinder", pre);
    write_file(bin, "#!/bin/sh\n[ \"$1 $2 $3\" = 'config check --env' ] || exit 1\necho '  fix   the token is wrong'\nexit 78\n", 0700);
    snprintf(cmd, sizeof(cmd), "sh '%s/config.sh' > '%s/out' 2>&1", scratch, scratch);
    CHECK(system(cmd) != 0);
    sbuf said = {0};
    snprintf(cmd, sizeof(cmd), "%s/out", scratch);
    read_file(cmd, &said);
    CHECK(has(said.s, "the token is wrong") && has(said.s, "config check found something to fix"));
    sb_free(&said);
    CHECK(verify_parse("CHECK|settings|fail|her config check says:\nCHECK|fix|note|the token is wrong\nCHECK|a|ok|b\n", &said) == 1 && has(said.s, "1 of 2 checks failed") && has(said.s, "fix   the token is wrong"));
    sb_free(&said);
    tasks_free(&tl);
    sbuf env = {0};
    char *got = realpath(old, NULL);
    CHECK(got && read_file(got, &env) == 0);
    free(got);
    CHECK(has(env.s, "\nDISCORD_TOKEN=old-token\n") && has(env.s, "\nALLOWED_GUILD_ID=123456789012345678\n") && has(env.s, "\nWEB_KEY=old-key\n"));
    CHECK(has(env.s, "\nWEB_PORT=8088\n") && !has(env.s, "LLM_PROVIDER") && has(env.s, "\nPING_HOURS=5\n") && has(env.s, "\nODD=a=b $c\n") && has(env.s, "\nCINDER_DESKTOP=off\n"));
    CHECK(has(env.s, "\nTOOLS_OFF=web\n") && has(env.s, "\nCHANNELS_ONLY=100000000000000009\n") && has(env.s, "\nCINDER_SHELL=off\n") && !has(env.s, "CINDER_SHELL=on"));
    sb_free(&env);
    snprintf(cmd, sizeof(cmd), "ls '%s'/cinder.env.bak-* >/dev/null 2>&1", pre);
    CHECK(system(cmd) == 0);

    static app a;
    CHECK(app_init(&a, EX_TEST, "models.json") == 0);
    prefill_parse(&a, "@@ENV|WEB_PORT=9000\n@@ENV|OLLAMA_URL=http://192.0.2.30:11434\n@@ENV|LOCAL_MODEL=qwen3:14b\n@@ENV|VISION_MODEL=qwen2.5vl:3b\n@@ENV|TTS_URL=http://192.0.2.30:7872\n@@ENV|WHISPER_URL=http://127.0.0.1:7871\n"
                      "@@UNIT|cinder-bot\n@@UNIT|cinder-whisper\n@@SITE|https://192.0.2.7:9443\n@@LOGIN|password\n");
    CHECK(!strcmp(cfg_get(&a.c, F_WEB_PORT), "9000") && !strcmp(cfg_get(&a.c, F_AM_CHAT), "qwen3:14b") && api_on(&a.c, PK_VISION));
    CHECK(cfg_on(&a.c, F_TTS) && api_on(&a.c, PK_TTS) && cfg_on(&a.c, F_STT) && !api_on(&a.c, PK_STT) && !cfg_on(&a.c, F_IMAGE));
    CHECK(cfg_int(&a.c, F_ACCESS) == A_LAN && cfg_int(&a.c, F_HTTPS) == H_SELF && !strcmp(cfg_get(&a.c, F_PROXY_PORT), "9443"));
    app_free(&a);
    models_free(&ml);
}

static void test_her_settings(void)
{
    char err[300], ids[VAL_CAP];
    model_list ml;
    CHECK(models_load("models.json", &ml, err, sizeof(err)) == 0);
    cfg c;
    cfg_defaults(&c);
    sbuf env = {0};
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nCINDER_DESKTOP=off\nCINDER_SHELL=off\n"));
    CHECK(!has(env.s, "BOT_NAME=") && !has(env.s, "OWNER_NAME=") && !has(env.s, "BOT_TIMEZONE=") && !has(env.s, "CHANNELS_ONLY") && !has(env.s, "TOOLS_OFF"));
    sb_clear(&env);
    cfg_set(&c, F_DESKTOP, "1");
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nCINDER_DESKTOP=on\nCINDER_SHELL=on\n"));
    sb_clear(&env);
    cfg_set(&c, F_DESKTOP, "0");
    cfg_set(&c, F_BOT_NAME, "Luna");
    cfg_set(&c, F_OWNER_NAME, "Alex");
    cfg_set(&c, F_TIMEZONE, "Europe/Berlin");
    cfg_set(&c, F_TALK_WHERE, "1");
    cfg_set(&c, F_TALK_CHANNELS, "100000000000000005, 100000000000000006");
    cfg_set(&c, F_TOOLS, "1");
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nBOT_NAME=Luna\n") && has(env.s, "\nOWNER_NAME=Alex\n") && has(env.s, "\nBOT_TIMEZONE=Europe/Berlin\n"));
    CHECK(has(env.s, "\nCHANNELS_ONLY=100000000000000005,100000000000000006\n"));
    CHECK(has(env.s, "\nTOOLS_OFF=shell,desktop,games,messaging,profile\n"));
    sb_clear(&env);
    cfg_set(&c, F_TOOLS, "2");
    render_env(&c, "/srv/cinder", &ml, &env);
    CHECK(has(env.s, "\nTOOLS_OFF=web,pictures,voice,memory,shell,desktop,games,messaging,profile,avatar,watch,moods,helper,reactions,context\n"));
    sb_clear(&env);
    render_container_env(&c, &ml, &env);
    CHECK(!has(env.s, "CINDER_SHELL") && !has(env.s, "CINDER_DESKTOP") && has(env.s, "\nBOT_NAME=Luna\n"));
    sb_free(&env);
    CHECK(channel_ids_ok("100000000000000005") && channel_ids_ok("100000000000000005,100000000000000006"));
    CHECK(!channel_ids_ok("") && !channel_ids_ok("general") && !channel_ids_ok("1234"));
    CHECK(!strcmp(channel_ids_join(" 100000000000000005 ,  100000000000000006 ", ids, sizeof(ids)), "100000000000000005,100000000000000006"));
    CHECK(tools_off_preset(tools_off_list(1)) == 1 && tools_off_preset(tools_off_list(2)) == 2 && tools_off_preset("web") == 0);
    int bad = -1;
    cfg_defaults(&c);
    cfg_set(&c, F_DISCORD_TOKEN, TOKEN);
    cfg_set(&c, F_GUILD_ID, "123456789012345678");
    CHECK(cfg_check_step(&c, S_CONFIG, err, sizeof(err), &bad));
    cfg_set(&c, F_OWNER_NAME, "Al$ex");
    CHECK(!cfg_check_step(&c, S_CONFIG, err, sizeof(err), &bad) && bad == F_OWNER_NAME);
    cfg_set(&c, F_OWNER_NAME, "Alex");
    cfg_set(&c, F_TIMEZONE, "Europe Berlin");
    CHECK(!cfg_check_step(&c, S_CONFIG, err, sizeof(err), &bad) && bad == F_TIMEZONE);
    cfg_set(&c, F_TIMEZONE, "Europe/Berlin");
    cfg_set(&c, F_TALK_WHERE, "1");
    CHECK(!cfg_check_step(&c, S_CONFIG, err, sizeof(err), &bad) && bad == F_TALK_CHANNELS);
    cfg_set(&c, F_TALK_CHANNELS, "100000000000000005");
    CHECK(cfg_check_step(&c, S_CONFIG, err, sizeof(err), &bad));
    hw h;
    CHECK(hw_parse("os=x\npm=apt-get\nxfce_running=1\nde=\ndisplay=x11\nsudo=root\ntz=Europe/Berlin\n", &h) == 0 && !strcmp(h.tz, "Europe/Berlin"));

    static app a;
    CHECK(app_init(&a, EX_TEST, "models.json") == 0);
    prefill_parse(&a, "@@ENV|BOT_NAME=Luna\n@@ENV|OWNER_NAME=Alex\n@@ENV|BOT_TIMEZONE=Asia/Tokyo\n@@ENV|CHANNELS_ONLY=100000000000000005\n@@ENV|TOOLS_OFF=shell,desktop,games,messaging,profile\n");
    CHECK(!strcmp(cfg_get(&a.c, F_BOT_NAME), "Luna") && !strcmp(cfg_get(&a.c, F_OWNER_NAME), "Alex") && !strcmp(cfg_get(&a.c, F_TIMEZONE), "Asia/Tokyo"));
    CHECK(cfg_int(&a.c, F_TALK_WHERE) == 1 && !strcmp(cfg_get(&a.c, F_TALK_CHANNELS), "100000000000000005") && cfg_int(&a.c, F_TOOLS) == 1);
    app_free(&a);
    models_free(&ml);
}

int main(void)
{
    snprintf(scratch, sizeof(scratch), "%s/core-test-%d", getenv("TEST_TMP") ? getenv("TEST_TMP") : "build", (int)getpid());
    mkdirs(scratch, 0700);
    test_argv();
    test_quote_redact();
    test_config();
    test_models();
    test_hw();
    test_pkgs();
    test_tasks();
    test_channels();
    test_profiles();
    test_access();
    test_providers();
    test_gpu_backends();
    test_media_providers();
    test_brain_providers();
    test_auto_update();
    test_rocm();
    test_mode_guard();
    test_detect();
    test_reinstall();
    test_her_settings();
    char rm[800];
    snprintf(rm, sizeof(rm), "rm -rf '%s'", scratch);
    if (system(rm)) printf("note: could not remove %s\n", scratch);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
