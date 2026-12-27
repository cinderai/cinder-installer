#ifndef CINDER_CORE_H
#define CINDER_CORE_H

#include <stddef.h>
#include <stdio.h>

#define APP_VERSION "0.1.0"
#define VAL_CAP 512

typedef struct {
    char *s;
    size_t len, cap;
} sbuf;

void sb_add(sbuf *b, const char *s);
void sb_addn(sbuf *b, const char *s, size_t n);
void sb_addf(sbuf *b, const char *fmt, ...);
void sb_free(sbuf *b);
void sb_clear(sbuf *b);

char *sh_quote(const char *s, char *out, size_t cap);
int read_file(const char *path, sbuf *out);
int write_file(const char *path, const char *data, int mode);
int mkdirs(const char *path, int mode);
void random_hex(char *out, int nbytes);

enum { K_TEXT, K_SECRET, K_INT, K_BOOL, K_CHOICE };

enum {
    F_TARGET, F_HOST, F_PORT, F_USER, F_KEY, F_AUTH, F_SSH_PASS, F_ENGINE, F_SUDO_PASS, F_FOUND, F_EXISTING,
    F_PREFIX, F_UNITS, F_SVC_USER,
    F_BOT, F_BOT_SRC, F_BOT_PATH, F_UI_SRC, F_UI_PATH, F_GH_TOKEN, F_DAVE, F_DAVE_PATH,
    F_PROFILE, F_RAM, F_VRAM, F_ROCM, F_VULKAN, F_ROCM_INSTALL, F_LLM_BE, F_STT_BE, F_IMG_BE,
    F_OLLAMA, F_STT, F_TTS, F_IMAGE, F_BROWSER, F_DESKTOP, F_AVATAR, F_VNC, F_SUDOERS,
    F_M_CHAT_MODE, F_M_CHAT, F_M_VISION_MODE, F_M_VISION, F_M_STT_MODE, F_M_STT, F_M_TTS_MODE, F_M_TTS, F_M_IMAGE_MODE, F_M_IMAGE,
    F_DISCORD_TOKEN, F_OWNER_ID, F_GUILD_ID, F_BOT_NAME, F_OWNER_NAME, F_TIMEZONE, F_TALK_WHERE, F_TALK_CHANNELS, F_TOOLS, F_PERSONA,
    F_WEB_PORT, F_WEB_KEY, F_DEEPSEEK, F_BRIDGE_PORT, F_BRIDGE_TOKEN, F_REGEN,
    F_AP_CHAT, F_AP_VISION, F_AP_STT, F_AP_TTS, F_AP_IMAGE, F_AP_HELPER,
    F_AU_CHAT, F_AU_VISION, F_AU_STT, F_AU_TTS, F_AU_IMAGE, F_AU_HELPER,
    F_AM_CHAT, F_AM_VISION, F_AM_STT, F_AM_TTS, F_AM_IMAGE, F_AM_HELPER,
    F_AK_STT, F_AK_TTS, F_AK_IMAGE, F_AV_TTS, F_AK_CHAT, F_AK_VISION,
    F_ACCESS, F_LOGIN, F_LAN_IP, F_PROXY_PORT, F_HTTPS, F_CERT, F_CERT_KEY, F_DASH_USER, F_DASH_PASS,
    F_SSO, F_SSO_ISSUER, F_SSO_ID, F_SSO_SECRET, F_EMAILS,
    F_CF_HOST, F_CF_METHOD, F_CF_TUNNEL_TOKEN, F_CF_API, F_CF_ZONE, F_CF_NAME,
    F_CHANNEL, F_CH_SAME, F_CH_BOT, F_CH_UI, F_CH_BROWSER, F_CH_INSTALLER, F_AUTO_UPDATE, F_AU_EVERY,
    F_COUNT
};

enum { S_WELCOME, S_TARGET, S_WHAT, S_MODELS, S_CONFIG, S_ACCESS, S_CHANNEL, S_REVIEW, S_INSTALL, S_VERIFY, S_DONE, S_COUNT };
enum { P_NVIDIA, P_CPU, P_AMD, P_INTEL };
enum { B_CPU, B_CUDA, B_ROCM, B_VULKAN };
enum { A_TUNNEL, A_LAN, A_LOCAL };
enum { L_PASSWORD, L_SSO, L_CF_ACCESS, L_NONE };
enum { SSO_GOOGLE, SSO_GITHUB, SSO_OIDC };
enum { CF_TOKEN, CF_API, CF_LOGIN };
enum { H_PLAIN, H_SELF, H_OWN };
enum { CH_STABLE, CH_BETA, CH_DEV, CH_COUNT };
enum { CP_BOT, CP_UI, CP_BROWSER, CP_INSTALLER, CP_COUNT };

typedef struct cfg cfg;
typedef struct model_list model_list;

typedef struct {
    const char *key, *label, *help, *def;
    int kind, step;
    const char *choices;
    int (*shown)(const cfg *c);
} field;

struct cfg {
    char v[F_COUNT][VAL_CAP];
};

extern const field FIELDS[F_COUNT];
extern const char *STEP_NAMES[S_COUNT];

void cfg_defaults(cfg *c);
const char *cfg_get(const cfg *c, int f);
int cfg_int(const cfg *c, int f);
int cfg_on(const cfg *c, int f);
void cfg_set(cfg *c, int f, const char *v);
int cfg_find(const char *key);
int choice_count(const char *choices);
const char *choice_at(const char *choices, int i, char *out, size_t cap);
int field_shown(const cfg *c, int f);
int cfg_check(const cfg *c, int f, char *err, size_t cap);
int cfg_check_step(const cfg *c, int step, char *err, size_t cap, int *bad);
int cfg_save(const cfg *c, const char *path, int step, const char *done);
int cfg_load(cfg *c, const char *path, int *step, char *done, size_t done_cap);
int cfg_remote(const cfg *c);
int cfg_container(const cfg *c);
int cfg_found(const cfg *c);
int cfg_updating(const cfg *c);
int step_used(const cfg *c, int step);
int step_from(const cfg *c, int step, int dir);
int choice_parse(const char *choices, const char *v);
extern const char *ENV_MANAGED;
extern const char *ENV_CARRY;
int cfg_cpu(const cfg *c);
int be_llm(const cfg *c);
int be_stt(const cfg *c);
int be_img(const cfg *c);
const char *be_name(int be);
const char *backend_note(const cfg *c, int kind, char *out, size_t cap);
int exposure_check(const cfg *c, char *err, size_t cap);
int exposure_warning(const cfg *c, char *out, size_t cap);
int cfg_user_units(const cfg *c);
int channel_parse(const char *s);
const char *channel_name(int ch);
const char *channel_branch(int ch);
const char *channel_label(int ch);
int channel_of(const cfg *c, int part);
int channel_used(const cfg *c, int part);
const char *channel_part_name(int part);
const char *channel_tarball_url(const char *repo, int ch, char *out, size_t cap);
const char *channel_release_url(const char *repo, const char *asset, int ch, char *out, size_t cap);
void channel_set_global(cfg *c, int ch);
void channel_set_installer(cfg *c, int ch);
void channel_summary(const cfg *c, sbuf *out);
int channel_warning(const cfg *c, char *out, size_t cap);
void render_autoupdate(const cfg *c, const char *prefix, sbuf *out);
int uses_shims(const cfg *c);
const char *shim_services(const cfg *c, char *out, size_t cap);
int au_minutes(const cfg *c);
void render_update_units(const cfg *c, const char *prefix, sbuf *service, sbuf *timer);
const char *cfg_run_user(const cfg *c);

const char *tools_off_list(int preset);
int tools_off_preset(const char *list);
int channel_ids_ok(const char *s);
const char *channel_ids_join(const char *s, char *out, size_t cap);
int token_check(const char *tok, char *app_id, size_t cap);
int snowflake_ok(const char *s);
int envval_ok(const char *s);
void render_env(const cfg *c, const char *prefix, const model_list *ml, sbuf *out);
const char *resolve_prefix(const cfg *c, const char *home, char *out, size_t cap);
extern int cfg_test_mode;
void invite_url(const char *app_id, char *out, size_t cap);

enum { MK_CHAT, MK_VISION, MK_STT, MK_TTS, MK_IMAGE, MK_COUNT };
enum { MM_DEFAULT, MM_PATH, MM_PRESET, MM_API };
enum { PK_CHAT, PK_VISION, PK_STT, PK_TTS, PK_IMAGE, PK_HELPER, PK_COUNT };
enum { CAP_NO, CAP_SOON, CAP_OK };

typedef struct {
    char id[32], label[96], base[256], key[16], test[64], auth[32], extra[64];
    int cap[PK_COUNT], port[PK_COUNT];
    char models[PK_COUNT][300], loses[700], gains[500];
} provider;

typedef struct {
    provider *p;
    int n;
    char hosted_loses[900];
} provider_list;

extern const char *PK_NAMES[PK_COUNT];
extern const provider_list *cfg_providers;
int providers_parse(const char *json, provider_list *out, char *err, size_t cap);
int providers_load(const char *path, provider_list *out, char *err, size_t cap);
void providers_free(provider_list *l);
const provider *provider_by_id(const provider_list *l, const char *id);
const provider *provider_first(const provider_list *l, int kind);
int api_on(const cfg *c, int kind);
int local_on(const cfg *c, int kind);
int api_hosted(const cfg *c, int kind);
int api_key_field(int kind);
int api_key_shown(const cfg *c, int kind);
void api_curl_headers(const provider *p, sbuf *out);
void api_pick(cfg *c, const provider_list *l, int kind, const char *id);
int api_check(const cfg *c, const provider_list *l, int kind, char *err, size_t cap);
void api_summary(const cfg *c, const provider_list *l, sbuf *out);

typedef struct {
    char id[64], kind[16], source[16], name[160], label[96], url[320], note[200];
    int size_mb, vram_mb, ram_mb, def, cpu_ok, cpu_def, gguf, steps;
    double cfg_scale;
} model;

struct model_list {
    model *m;
    int n;
};

extern const char *MK_NAMES[MK_COUNT];
int models_parse(const char *json, model_list *out, char *err, size_t cap);
int models_load(const char *path, model_list *out, char *err, size_t cap);
void models_free(model_list *l);
int model_kind(const char *kind);
const model *model_default(const model_list *l, int kind);
const model *model_default_for(const model_list *l, int kind, int cpu, int ram_mb);
const model *model_default_be(const model_list *l, int kind, int be, int ram_mb, int vram_mb);
int model_usable(const model *m, int kind, int be);
int kind_be(const cfg *c, int kind);
const char *model_fit(const model *m, int kind, int be, int ram_mb, int vram_mb, int *level);
const model *model_by_id(const model_list *l, const char *id);
int model_count(const model_list *l, int kind);
const model *model_nth(const model_list *l, int kind, int n);
const model *model_pick(const model_list *l, const cfg *c, int kind);
int model_mode_field(int kind);
int model_value_field(int kind);
int model_enabled(const cfg *c, int kind);

typedef struct {
    char tz[64], os[96], id[32], pm[16], arch[32], cpu[128], gpu[128], python[16], user[64], sudo[16], systemd[8], home[256], de[48], display[16], lan_ip[64], vendor[16];
    int xfce, xfce_running, dm, headless, rocm, vulkan;
    char gfx[32], vk_name[128], version_id[16], codename[32], amd_name[160];
    int gfx_guessed, rocm_card;
    int cores, ram_mb, disk_mb, vram_mb, nvidia, docker, podman, compose, user_bus, old_user;
    char virt[32], found[256], found_user[64], other[256];
} hw;

const char *hw_probe_script(void);
int hw_parse(const char *text, hw *h);
int hw_warnings(const hw *h, const cfg *c, const model_list *ml, char *out, size_t cap);
int fit_need(const cfg *c, const model_list *ml, int *vram_mb, int *disk_mb);
const char *hw_fake(int gpu);
int hw_profile(const hw *h);
int parse_lspci(const char *text, char *vendor, size_t cap);
const char *amd_gfx_from_name(const char *name);
int rocm_supported(const char *gfx);
const char *rocm_distro(const hw *h, char *repo, size_t cap);
int parse_rocminfo(const char *text, char *gfx, size_t cap);
int parse_vulkan(const char *text, char *name, size_t cap);
extern const char *shim_dir;

enum { EX_REAL, EX_DRY, EX_TEST };
enum { SUDO_NONE, SUDO_ROOT, SUDO_NOPASS, SUDO_PASS };

#define MAX_SECRETS 64

typedef struct {
    int mode, remote, sudo, port, connected;
    char host[256], user[64], key[512], dir[512], ctl[600], self[512], known[600];
    char secrets[MAX_SECRETS][VAL_CAP];
    int nsecrets;
    FILE *log;
    int spawned, refused;
} executor;

typedef struct {
    int pid, out, done, code, readonly;
    sbuf buf;
    long started, fake_ms;
    int fake_pos;
    sbuf fake;
} job;

void ex_init(executor *e, int mode, const char *state_dir);
void ex_target(executor *e, const cfg *c);
void ex_secret(executor *e, const char *s);
void ex_secrets_from(executor *e, const cfg *c);
void redact(const executor *e, const char *in, sbuf *out);
void ex_log(executor *e, const char *fmt, ...);
int ex_argv(const executor *e, int root, const char **argv, int cap, char *store, size_t store_cap);
int ex_start(executor *e, job *j, const char *script, int root, int readonly, const char *sudo_pass);
int ex_poll(executor *e, job *j, sbuf *lines);
int ex_run(executor *e, const char *script, int root, int readonly, const char *sudo_pass, sbuf *out);
int ex_connect(executor *e, const char *password, sbuf *out);
void ex_disconnect(executor *e);
int ex_upload(executor *e, const char *local, const char *remote, sbuf *out);
int ex_spawn(executor *e, const char *const *argv, const char *input, size_t input_len, int readonly, const char *stdin_file, int *out_fd);
void ex_close(executor *e);
int ex_local(executor *e, const char *const *argv, sbuf *out);
extern void (*ex_line_hook)(const char *line);
extern int (*ex_tick)(void);
void ex_stop(executor *e, job *j);
long now_ms(void);

typedef struct {
    char id[24], title[96];
    int root, readonly;
    char upload_src[VAL_CAP], upload_dst[VAL_CAP];
    sbuf script, does;
} task;

typedef struct {
    task *t;
    int n;
} task_list;

void tasks_build(const cfg *c, const hw *h, const model_list *ml, task_list *out);
void verify_build(const cfg *c, const model_list *ml, task_list *out);
void tasks_free(task_list *l);
const char *env_path(const cfg *c, char *out, size_t cap);
const char *dash_url(const cfg *c, char *out, size_t cap);
int verify_parse(const char *out, sbuf *summary);
const char *pkg_list(const cfg *c, const char *pm, char *out, size_t cap);
const char *pm_install_cmd(const char *pm);
const char *xfce_pkgs(const char *pm, int with_dm, int virt, char *out, size_t cap);
enum { DESK_XFCE, DESK_XFCE_INSTALLED, DESK_OTHER, DESK_HEADLESS, DESK_UNKNOWN };
int desk_state(const hw *h);
const char *desk_text(const hw *h, char *out, size_t cap);
int desk_blocked(const cfg *c, const hw *h);
void xfce_task(const cfg *c, const hw *h, task *t);
void rocm_task(const cfg *c, const hw *h, const char *prefix, const char *ru, task_list *out);
const char *login_hint(const hw *h);
void access_tasks(const cfg *c, const hw *h, const char *prefix, const char *run_user, task_list *out);
void access_verify(const cfg *c, sbuf *script);
void render_caddyfile(const cfg *c, const char *hash, sbuf *out);
void task_unit(sbuf *b, const cfg *c, const char *name, const char *desc, const char *after, const char *body, int harden);
void units_prelude(sbuf *b, const cfg *c);
const char *oauth2_version(void);
void render_oauth2(const cfg *c, const char *cookie_secret, sbuf *out);
void render_cf_ingress(const cfg *c, sbuf *out);
const char *public_url(const cfg *c, char *out, size_t cap);
task *task_add(task_list *l, const char *id, const char *title, int root);
void task_header(sbuf *b, const cfg *c, const char *prefix, const char *run_user);
void shq(sbuf *b, const char *s);

enum { SV_OLLAMA, SV_OPENAI, SV_WHISPER, SV_TTS, SV_IMAGE, SV_CINDER, SV_OTHER, SV_COUNT };
enum { ST_READY, ST_LOGIN, ST_UNUSABLE };

typedef struct {
    int kind, state, ms, local;
    char url[200], name[80], models[1400];
} server;

typedef struct {
    server *s;
    int n;
} server_list;

typedef struct {
    char name[128];
} ssh_host;

int net_prefix(const char *ip, char *out, size_t cap);
void detect_script(const char *net, const char *skip, const char *extra, sbuf *out);
int detect_parse(const char *text, server_list *out);
void detect_free(server_list *l);
const char *detect_fake(int lan);
int server_fits(const server *s, int kind);
int server_has_model(const server *s, const char *model);
int server_model(const server *s, const provider_list *pl, int kind, char *out, size_t cap);
const char *server_text(const server *s, char *out, size_t cap);
const char *server_badge(const server *s);
int url_fix(int kind, const char *in, char *out, size_t cap);
int ssh_hosts_parse(const char *path, ssh_host *out, int cap, int depth);
int ssh_g_parse(const char *text, char *host, size_t hcap, char *user, size_t ucap, int *port, char *key, size_t kcap);

typedef struct {
    cfg c;
    hw h;
    int have_hw, step, mode, text, goto_step, fake_xfce, fake_switch_fail, fake_gpu, host_ok;
    model_list models;
    provider_list providers;
    executor ex;
    char state_dir[512], state_file[512], done[1024], test_dir[512], models_path[512];
    int channel_arg, installer_arg;
    server_list found;
    int scanned, lan_scanned, prefilled, yes, ack_rocm, ack_sudoers, ack_update;
    char given[F_COUNT], answers[512], answers_out[512], trust[160];
} app;

int app_init(app *a, int mode, const char *models_path);
void app_save(app *a);
int app_probe(app *a, sbuf *out);
int app_resume(app *a);
void app_channel_args(app *a);
int app_check_sudo(app *a, char *msg, size_t cap);
int app_hostkey(app *a, sbuf *fingerprints);
int app_trust_host(app *a);
int app_has_state(const app *a);
void app_after_switch(app *a, int code, sbuf *out);
int app_test_token(app *a, char *msg, size_t cap);
int app_test_api(app *a, int kind, char *msg, size_t cap);
void app_test_preview(app *a, sbuf *out);
int task_done(const app *a, const char *id);
int app_switch_xfce(app *a, sbuf *out);
void task_mark(app *a, const char *id);
void app_free(app *a);

typedef struct {
    task_list tl;
    int cur, running, failed, finished, verify, fails;
    job j;
    sbuf out, summary;
} runner;

void runner_begin(app *a, runner *r, int verify);
int runner_step(app *a, runner *r, sbuf *lines);
void runner_retry(runner *r);
void runner_skip(runner *r);
void runner_free(runner *r);

int app_scan(app *a, int lan, const char *extra, sbuf *out);
int app_scan_net(const app *a, char *out, size_t cap);
int app_use_server(app *a, int kind, int idx, char *msg, size_t cap);
void app_use_local(app *a, int kind);
int app_use_url(app *a, int kind, const char *url, char *msg, size_t cap);
int app_prefill(app *a);
void prefill_parse(app *a, const char *text);
int app_ssh_hosts(app *a, ssh_host *out, int cap);
int app_use_ssh(app *a, const char *name, char *msg, size_t cap);
void app_target_changed(app *a);
void render_container_env(const cfg *c, const model_list *ml, sbuf *out);
int app_gate(app *a, int step, char *why, size_t cap, int *bad);
const char *app_part_text(app *a, int kind, char *out, size_t cap);
void app_impact(app *a, char *out, size_t cap);
void app_review_text(app *a, sbuf *out);
void app_done_text(app *a, sbuf *out);
int answers_load(app *a, const char *path, char *err, size_t cap);
int answers_save(app *a, const char *path, char *err, size_t cap);

int run_text(app *a);
int run_unattended(app *a);
int run_tui(app *a);
int tui_possible(char *why, size_t cap);
int run_gui(app *a);

#endif
