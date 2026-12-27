#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "core.h"

#define MAX_W 220
#define MAX_H 90
#define MIN_W 40
#define MIN_H 12
#define MAX_ROWS 900

enum { N, DIM, BOLD, RED, SEL, WARN, BAD, GOOD, BAR, EDIT, STYLES };
enum { K_NONE, K_UP = 0x110000, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_DEL, K_BTAB, K_F10, K_ESC, K_PASTE, K_SIZE, K_GONE };
enum { R_TEXT, R_FIELD, R_ACT };
enum { A_NONE, A_SSH, A_CHECK, A_LAN_SCAN, A_PART, A_XFCE, A_TOKEN, A_RESUME, A_FRESH };

typedef struct {
    uint32_t ch;
    uint8_t st;
} cell;

typedef struct {
    int type, f, act, arg, style;
    char a[200], b[160];
} row;

typedef struct {
    app *a;
    int fd, w, h, utf8, sel, top, button, rn, big_redraw, lost, quit, follow, spin, stopped;
    cell now[MAX_H][MAX_W], old[MAX_H][MAX_W];
    row r[MAX_ROWS];
    char msg[400], paste[VAL_CAP], busy[120];
    int msg_style, resume_ask;
    runner run;
    int run_on;
    sbuf log;
} tui;

static struct termios saved;
static volatile sig_atomic_t term_fd = -1, got_size, got_stop, got_cont;
static const char LEAVE[] = "\033[?2004l\033[0m\033[?7h\033[?25h\033[2J\033[H\033[?1049l";
static const char ENTER[] = "\033[?1049h\033[?25l\033[?7l\033[?2004h\033[0m\033[2J";
static const char *const *sgr;
static const char *COLOR[STYLES] = {"0", "0;90", "0;1", "0;1;31", "0;1;37;41", "0;33", "0;1;37;41", "0;32", "0;37;44", "0;30;47"};
static const char *BLUELESS[STYLES] = {"0", "0;2", "0;1", "0;1;31", "0;1;37;41", "0;33", "0;1;37;41", "0;32", "0;7", "0;7"};
static const char *PLAIN[STYLES] = {"0", "0", "0;1", "0;1", "0;7", "0;1", "0;1;7", "0", "0;7", "0;4"};

static void put_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t w = write(fd, s, n);
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno == EAGAIN) {
            struct pollfd p = {fd, POLLOUT, 0};
            if (poll(&p, 1, 2000) > 0) continue;
        }
        if (w <= 0) return;
        s += w, n -= (size_t)w;
    }
}

static void term_restore(void)
{
    int fd = term_fd;
    if (fd < 0) return;
    term_fd = -1;
    put_all(fd, LEAVE, sizeof(LEAVE) - 1);
    tcsetattr(fd, TCSANOW, &saved);
}

static void on_death(int sig)
{
    term_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void on_stop(int sig)
{
    if (got_stop) term_restore(), _exit(128 + sig);
    got_stop = sig;
}

static void on_size(int sig) { got_size = 1; }
static void on_cont(int sig) { got_cont = 1; }

static void on_tstp(int sig)
{
    int fd = term_fd;
    if (fd >= 0) put_all(fd, LEAVE, sizeof(LEAVE) - 1), tcsetattr(fd, TCSANOW, &saved);
    raise(SIGSTOP);
}

static void handle(int sig, void (*fn)(int))
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = fn;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

static void term_raw(int fd)
{
    struct termios t = saved;
    t.c_iflag &= (tcflag_t) ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    t.c_lflag &= (tcflag_t) ~(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cflag |= CS8;
    t.c_cc[VMIN] = 0, t.c_cc[VTIME] = 0;
    tcsetattr(fd, TCSANOW, &t);
    put_all(fd, ENTER, sizeof(ENTER) - 1);
}

int tui_possible(char *why, size_t cap)
{
    const char *t = getenv("TERM");
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY);
    why[0] = 0;
    if (fd >= 0) close(fd);
    else if (!isatty(0) || !isatty(1)) return snprintf(why, cap, "there is no terminal here"), 0;
    if (!t || !*t || !strcmp(t, "dumb") || !strcmp(t, "unknown")) return snprintf(why, cap, "this terminal (TERM=%s) can't move the cursor", t && *t ? t : "not set"), 0;
    return 1;
}

static int locale_utf8(void)
{
    const char *v = getenv("LC_ALL");
    if (!v || !*v) v = getenv("LC_CTYPE");
    if (!v || !*v) v = getenv("LANG");
    return v && (strcasestr(v, "utf-8") || strcasestr(v, "utf8"));
}

static void pick_colors(void)
{
    const char *nc = getenv("NO_COLOR"), *t = getenv("TERM");
    if ((nc && *nc) || !strncmp(t, "vt1", 3) || !strncmp(t, "vt2", 3) || !strncmp(t, "vt3", 3) || !strncmp(t, "vt4", 3) || strstr(t, "mono") || strstr(t, "-m")) sgr = PLAIN;
    else sgr = !strcmp(t, "linux") ? BLUELESS : COLOR;
}

static int byte_in(tui *t, int wait)
{
    unsigned char c;
    struct pollfd p = {t->fd, POLLIN, 0};
    int r = poll(&p, 1, wait);
    if (r <= 0) return -1;
    ssize_t n = read(t->fd, &c, 1);
    if (n == 1) return c;
    if (n == 0 || (errno != EINTR && errno != EAGAIN)) t->lost = 1;
    return -1;
}

static void ask_size(tui *t)
{
    char b[32];
    int n = 0, c, rows, cols;
    put_all(t->fd, "\033[999;999H\033[6n", 14);
    while (n < 31 && (c = byte_in(t, 400)) >= 0) {
        b[n++] = (char)c;
        if (c == 'R') break;
    }
    b[n] = 0;
    char *s = strstr(b, "\033[");
    if (s && sscanf(s + 2, "%d;%dR", &rows, &cols) == 2 && rows > 1 && cols > 1) t->w = cols, t->h = rows;
}

static void size_now(tui *t)
{
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    static int asked;
    if (ioctl(t->fd, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) t->w = ws.ws_col, t->h = ws.ws_row;
    else if (!asked) {
        asked = 1;
        t->w = getenv("COLUMNS") ? atoi(getenv("COLUMNS")) : 0;
        t->h = getenv("LINES") ? atoi(getenv("LINES")) : 0;
        if (t->w < 10 || t->h < 3) t->w = 80, t->h = 24, ask_size(t);
    }
    if (t->w > MAX_W) t->w = MAX_W;
    if (t->h > MAX_H) t->h = MAX_H;
    t->big_redraw = 1;
}

static int read_paste(tui *t)
{
    static const char end[] = "\033[201~";
    size_t n = 0, hit = 0;
    int c;
    while ((c = byte_in(t, 1500)) >= 0) {
        if (c == end[hit]) {
            if (!end[++hit]) break;
            continue;
        }
        hit = 0;
        if (c >= 32 && c != 127 && n + 1 < sizeof(t->paste)) t->paste[n++] = (char)c;
    }
    t->paste[n] = 0;
    return K_PASTE;
}

static int key(tui *t, int wait)
{
    if (got_stop) return K_GONE;
    if (got_cont) got_cont = 0, term_raw(t->fd), got_size = 1;
    if (got_size) return got_size = 0, size_now(t), K_SIZE;
    int c = byte_in(t, wait);
    if (t->lost) return K_GONE;
    if (c < 0) return got_size || got_stop || got_cont ? key(t, 0) : K_NONE;
    if (c == 27) {
        int d = byte_in(t, 60);
        if (d < 0) return K_ESC;
        if (d != '[' && d != 'O') return K_ESC;
        int num = 0, e;
        while ((e = byte_in(t, 100)) >= 0) {
            if (e >= '0' && e <= '9') num = num < 1000 ? num * 10 + e - '0' : num;
            else if (e >= 0x40 && e != '[') break;
        }
        switch (e) {
        case 'A': return K_UP;
        case 'B': return K_DOWN;
        case 'C': return K_RIGHT;
        case 'D': return K_LEFT;
        case 'H': return K_HOME;
        case 'F': return K_END;
        case 'Z': return K_BTAB;
        case 'M': return '\r';
        case '~':
            if (num == 1 || num == 7) return K_HOME;
            if (num == 4 || num == 8) return K_END;
            if (num == 3) return K_DEL;
            if (num == 5) return K_PGUP;
            if (num == 6) return K_PGDN;
            if (num == 21) return K_F10;
            if (num == 200) return read_paste(t);
        }
        return K_NONE;
    }
    if (c == '\n') return '\r';
    if (c < 0x80) return c;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    uint32_t u = (uint32_t)(c & (0x3f >> more));
    while (more-- > 0) {
        int d = byte_in(t, 60);
        if (d < 0) return K_NONE;
        u = (u << 6) | (uint32_t)(d & 0x3f);
    }
    return u < 0x110000 ? (int)u : K_NONE;
}

static uint32_t next_char(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    if (*s == 27) {
        s++;
        if (*s == '[')
            for (s++; *s && !(*s >= 0x40 && *s <= 0x7e); s++) {
            }
        if (*s) s++;
        *p = (const char *)s;
        return 0;
    }
    if (*s < 0x80) return *p += 1, *s < 32 || *s == 127 ? (*s == '\t' ? ' ' : 0) : *s;
    int more = *s >= 0xf0 ? 3 : *s >= 0xe0 ? 2 : *s >= 0xc0 ? 1 : 0;
    uint32_t u = *s & (0x3fu >> more);
    s++;
    for (; more > 0 && (*s & 0xc0) == 0x80; more--) u = (u << 6) | (*s++ & 0x3fu);
    *p = (const char *)s;
    return more || u < 0xa0 ? '?' : u;
}

static int wide(uint32_t c) { return (c >= 0x1100 && c < 0x1160) || (c >= 0x2e80 && c < 0xa4d0) || (c >= 0xac00 && c < 0xd7a4) || (c >= 0xf900 && c < 0xfb00) || (c >= 0xfe30 && c < 0xfe70) || (c >= 0xff00 && c < 0xff61) || c >= 0x1f300; }

static int text(tui *t, int y, int x, int w, int st, const char *s)
{
    int end = x + w > t->w ? t->w : x + w;
    if (y < 0 || y >= t->h) return x;
    while (*s && x < end) {
        uint32_t c = next_char(&s);
        if (!c) continue;
        if (wide(c) && x + 1 >= end) break;
        t->now[y][x].ch = c, t->now[y][x++].st = (uint8_t)st;
        if (wide(c)) t->now[y][x].ch = 0, t->now[y][x++].st = (uint8_t)st;
    }
    return x;
}

static void fill(tui *t, int y, int x, int w, int st, uint32_t c)
{
    for (int i = x; i < x + w && i < t->w && y >= 0 && y < t->h; i++) t->now[y][i].ch = c, t->now[y][i].st = (uint8_t)st;
}

static void clear(tui *t)
{
    for (int y = 0; y < t->h; y++) fill(t, y, 0, t->w, N, ' ');
}

static void add_char(tui *t, sbuf *o, uint32_t c)
{
    char b[4];
    if (c >= 0x80 && !t->utf8) c = c == 0x2500 ? '-' : c == 0x2502 ? '|' : c >= 0x250c && c <= 0x253c ? '+' : c == 0x25b8 ? '>' : c == 0x2713 ? '+' : c == 0x2022 ? '*' : '?';
    if (c < 0x80) b[0] = (char)c, sb_addn(o, b, 1);
    else if (c < 0x800) b[0] = (char)(0xc0 | c >> 6), b[1] = (char)(0x80 | (c & 63)), sb_addn(o, b, 2);
    else if (c < 0x10000) b[0] = (char)(0xe0 | c >> 12), b[1] = (char)(0x80 | (c >> 6 & 63)), b[2] = (char)(0x80 | (c & 63)), sb_addn(o, b, 3);
    else b[0] = (char)(0xf0 | c >> 18), b[1] = (char)(0x80 | (c >> 12 & 63)), b[2] = (char)(0x80 | (c >> 6 & 63)), b[3] = (char)(0x80 | (c & 63)), sb_addn(o, b, 4);
}

static void flush(tui *t)
{
    sbuf o = {0};
    int st = -1;
    if (t->big_redraw) sb_add(&o, "\033[0m\033[2J");
    for (int y = 0; y < t->h; y++) {
        int last = y == t->h - 1 ? t->w - 1 : t->w, from = 0;
        if (!t->big_redraw) {
            while (from < last && t->now[y][from].ch == t->old[y][from].ch && t->now[y][from].st == t->old[y][from].st) from++;
            while (last > from && t->now[y][last - 1].ch == t->old[y][last - 1].ch && t->now[y][last - 1].st == t->old[y][last - 1].st) last--;
        } else
            while (last > 0 && t->now[y][last - 1].ch == ' ' && t->now[y][last - 1].st == N) last--;
        while (from > 0 && t->now[y][from].ch == 0) from--;
        if (from >= last) continue;
        sb_addf(&o, "\033[%d;%dH", y + 1, from + 1);
        for (int x = from; x < last; x++) {
            if (!t->now[y][x].ch) continue;
            if (t->now[y][x].st != st) st = t->now[y][x].st, sb_addf(&o, "\033[%sm", sgr[st]);
            add_char(t, &o, t->now[y][x].ch);
        }
    }
    if (o.s) sb_add(&o, "\033[0m"), put_all(t->fd, o.s, o.len);
    sb_free(&o);
    memcpy(t->old, t->now, sizeof(t->now));
    t->big_redraw = 0;
}

static row *add(tui *t, int type)
{
    if (t->rn >= MAX_ROWS) t->rn = MAX_ROWS - 1;
    row *r = &t->r[t->rn++];
    memset(r, 0, sizeof(*r));
    r->type = type;
    return r;
}

static int wrap(const char *s, int w, char *out, size_t cap)
{
    int n = 0, sp = -1, i = 0;
    for (; s[i] && s[i] != '\n'; i++) {
        if (s[i] == ' ' && n > 0) sp = i;
        if (((unsigned char)s[i] & 0xc0) != 0x80 && ++n > w) break;
    }
    if (s[i] && s[i] != '\n' && sp > 0) i = sp;
    int len = i < (int)cap ? i : (int)cap - 1;
    memcpy(out, s, (size_t)len);
    out[len] = 0;
    if (s[i] == '\n') return i + 1;
    while (s[i] == ' ') i++;
    return i;
}

static void say(tui *t, int style, const char *s)
{
    int w = t->w - 4 > 190 ? 190 : t->w - 4, first = 1;
    const char *line = s;
    while (*s) {
        row *r = add(t, R_TEXT);
        r->style = style;
        if (first && *s == '#') r->style = style = BOLD, s++;
        else if (first && *s == '!') r->style = style = WARN, s++;
        int pad = first ? 0 : (int)strspn(line, " -");
        if (pad > 8) pad = 8;
        memset(r->a, ' ', (size_t)pad);
        s += wrap(s, w - pad, r->a + pad, sizeof(r->a) - (size_t)pad);
        if (s[-1] == '\n') first = 1, line = s, style = N;
        else first = 0;
    }
}

static void gap(tui *t) { add(t, R_TEXT); }

static void field_row(tui *t, int f)
{
    const field *d = &FIELDS[f];
    row *r = add(t, R_FIELD);
    const char *v = cfg_get(&t->a->c, f);
    char e[200];
    r->f = f;
    snprintf(r->a, sizeof(r->a), "%s", d->label);
    if (d->kind == K_BOOL) snprintf(r->b, sizeof(r->b), "%s", cfg_on(&t->a->c, f) ? "[x] yes" : "[ ] no");
    else if (d->kind == K_CHOICE) choice_at(d->choices, cfg_int(&t->a->c, f), r->b, sizeof(r->b));
    else if (d->kind == K_SECRET) snprintf(r->b, sizeof(r->b), "%s", *v ? "********" : cfg_found(&t->a->c) && d->step != S_TARGET ? "(empty keeps the old one)" : "(empty)");
    else snprintf(r->b, sizeof(r->b), "%s", *v ? v : "(empty)");
    r->style = !cfg_check(&t->a->c, f, e, sizeof(e)) ? BAD : *v || d->kind == K_BOOL ? N : DIM;
}

static void act_row(tui *t, int act, int arg, const char *a, const char *b)
{
    row *r = add(t, R_ACT);
    r->act = act, r->arg = arg;
    snprintf(r->a, sizeof(r->a), "%s", a);
    snprintf(r->b, sizeof(r->b), "%s", b ? b : "");
}

static void step_fields(tui *t, int step)
{
    for (int f = 0; f < F_COUNT; f++)
        if (FIELDS[f].step == step && field_shown(&t->a->c, f) && FIELDS[f].help[0]) field_row(t, f);
}

static void servers_view(tui *t)
{
    app *a = t->a;
    char line[300];
    gap(t);
    say(t, BOLD, "Servers found");
    if (!a->found.n) say(t, DIM, a->scanned ? "  nothing that Cinder knows is running on that machine" : "  not checked yet");
    for (int i = 0; i < a->found.n; i++) {
        const server *s = &a->found.s[i];
        row *r = add(t, R_TEXT);
        server_text(s, line, sizeof(line));
        snprintf(r->a, sizeof(r->a), "  %-13s %s", s->state == ST_READY ? "ready" : s->state == ST_LOGIN ? "needs a login" : "can't use it", line);
        r->style = s->state == ST_READY ? GOOD : DIM;
    }
}

static void target_view(tui *t)
{
    app *a = t->a;
    cfg *c = &a->c;
    hw *h = &a->h;
    char line[400], d[400], w[2000], net[32];
    field_row(t, F_TARGET);
    if (cfg_remote(c)) {
        ssh_host hs[2];
        if (app_ssh_hosts(a, hs, 2)) act_row(t, A_SSH, 0, "Pick from your ssh hosts", "~/.ssh/config");
        static const int fs[] = {F_HOST, F_PORT, F_USER, F_AUTH, F_KEY, F_SSH_PASS};
        for (int i = 0; i < 6; i++)
            if (field_shown(c, fs[i])) field_row(t, fs[i]);
    }
    if (cfg_container(c)) {
        field_row(t, F_ENGINE);
        field_row(t, F_PREFIX);
    }
    act_row(t, A_CHECK, 0, a->have_hw ? "Check the machine again" : "Check the machine", a->have_hw ? "" : "nothing is changed");
    if (!a->have_hw) return;
    if (!cfg_updating(c) && !app_scan_net(a, net, sizeof(net))) {
        snprintf(line, sizeof(line), "Look for servers on the local network (%s.0/24)", net);
        act_row(t, A_LAN_SCAN, 0, line, a->lan_scanned ? "done, again?" : "");
    }
    gap(t);
    snprintf(line, sizeof(line), "#%s%s%s", h->os, h->virt[0] ? ", inside " : "", h->virt);
    say(t, N, line);
    snprintf(line, sizeof(line), "  %s, %d cores, %d MB RAM, %d MB free disk", h->cpu[0] ? h->cpu : "CPU", h->cores, h->ram_mb, h->disk_mb);
    say(t, N, line);
    if (h->nvidia) snprintf(line, sizeof(line), "  GPU: %s, %d MB VRAM", h->gpu, h->vram_mb);
    else snprintf(line, sizeof(line), "  GPU: %s", h->gpu[0] ? h->gpu : "none, everything runs on the CPU or on another server");
    say(t, N, line);
    snprintf(line, sizeof(line), "  systemd: %s, sudo: %s, Docker: %s, Podman: %s", !strcmp(h->systemd, "1") ? "yes" : "no", !strcmp(h->sudo, "root") ? "not needed, you are root" : !strcmp(h->sudo, "nopass") ? "yes" : !strcmp(h->sudo, "pass") ? "asks for a password" : "missing", h->docker ? "yes" : "no", h->podman ? "yes" : "no");
    say(t, N, line);
    snprintf(line, sizeof(line), "  Desktop: %s", desk_text(h, d, sizeof(d)));
    say(t, N, line);
    if (cfg_container(c)) {
        servers_view(t);
        return;
    }
    if (cfg_found(c)) {
        gap(t);
        snprintf(line, sizeof(line), "!Cinder already lives in %s", cfg_get(c, F_FOUND));
        say(t, N, line);
        field_row(t, F_EXISTING);
    }
    if (a->ex.sudo == SUDO_PASS && a->mode == EX_REAL) field_row(t, F_SUDO_PASS);
    if (cfg_updating(c)) return;
    if (hw_warnings(h, c, &a->models, w, sizeof(w))) {
        gap(t);
        say(t, WARN, w);
    }
    servers_view(t);
    gap(t);
    static const int fs[] = {F_PROFILE, F_ROCM_INSTALL, F_LLM_BE, F_STT_BE, F_IMG_BE};
    for (int i = 0; i < 5; i++)
        if (field_shown(c, fs[i])) field_row(t, fs[i]);
}

static const char *PARTS[PK_COUNT] = {"Chat", "Vision", "Speech to text", "Voice", "Pictures", "Helper for hard questions"};

static void models_view(tui *t)
{
    app *a = t->a;
    char v[300], w[2000];
    say(t, DIM, "Pick where each part runs: a server you already have, or installed here.");
    gap(t);
    for (int k = 0; k < PK_COUNT; k++) {
        if (k == PK_HELPER && !cfg_on(&a->c, F_BOT)) continue;
        act_row(t, A_PART, k, PARTS[k], app_part_text(a, k, v, sizeof(v)));
        int kf = api_key_field(k);
        if (kf >= 0 && field_shown(&a->c, kf)) field_row(t, kf);
        if (k == PK_TTS && field_shown(&a->c, F_AV_TTS)) field_row(t, F_AV_TTS);
    }
    gap(t);
    app_impact(a, w, sizeof(w));
    say(t, DIM, w);
    if (a->have_hw && hw_warnings(&a->h, &a->c, &a->models, w, sizeof(w))) say(t, WARN, w);
}

static void task_view(tui *t)
{
    for (int i = 0; i < t->run.tl.n; i++) {
        row *r = add(t, R_TEXT);
        int now = i == t->run.cur && !t->run.finished;
        snprintf(r->a, sizeof(r->a), " %s %s", i < t->run.cur ? "ok  " : now && t->run.failed ? "FAIL" : now ? "... " : "    ", t->run.tl.t[i].title);
        r->style = i < t->run.cur ? GOOD : now && t->run.failed ? BAD : now ? BOLD : DIM;
    }
    gap(t);
    if (t->run.verify && t->run.finished) {
        say(t, N, t->run.summary.s ? t->run.summary.s : "");
        return;
    }
    const char *s = t->log.s ? t->log.s : "";
    int keep = 400, n = 0;
    const char *p = s + t->log.len;
    while (p > s && n <= keep) n += *--p == '\n';
    if (p > s) p += 2;
    while (*p) {
        const char *nl = strchr(p, '\n');
        row *r = add(t, R_TEXT);
        snprintf(r->a, sizeof(r->a), "%.*s", (int)(nl ? nl - p : (long)strlen(p)), p);
        r->style = !strncmp(p, "== ", 3) ? BOLD : !strncmp(p, "!! ", 3) || !strncmp(p, "ERROR", 5) ? BAD : DIM;
        p = nl ? nl + 1 : p + strlen(p);
    }
}

static void build(tui *t)
{
    app *a = t->a;
    cfg *c = &a->c;
    char w[700], url[VAL_CAP + 64];
    sbuf o = {0};
    t->rn = 0;
    switch (a->step) {
    case S_WELCOME:
        say(t, BOLD, "Hi! This puts Cinder on a Linux machine.");
        gap(t);
        say(t, N, "It checks the machine, asks a few questions, shows you everything it is going to do, and then installs and starts her. Nothing changes before you say so on the Review step.");
        gap(t);
        say(t, N, "Arrow keys move, Enter opens or changes a line, Tab jumps to the button. Your answers are saved as you go, never the passwords or tokens.");
        if (t->resume_ask) {
            gap(t);
            say(t, WARN, "You have an earlier run saved.");
            act_row(t, A_RESUME, 0, "Pick up where I left off", "");
            act_row(t, A_FRESH, 0, "Start fresh", "");
        }
        break;
    case S_TARGET: target_view(t); break;
    case S_WHAT:
        step_fields(t, S_WHAT);
        if (desk_blocked(c, &a->h)) {
            gap(t);
            say(t, WARN, "Her desktop needs XFCE and this machine has none.");
            act_row(t, A_XFCE, 0, "Install XFCE now", "your current desktop stays");
        }
        break;
    case S_MODELS: models_view(t); break;
    case S_CONFIG:
        step_fields(t, S_CONFIG);
        if (cfg_get(c, F_DISCORD_TOKEN)[0]) act_row(t, A_TOKEN, 0, "Test the token with Discord", "");
        break;
    case S_ACCESS:
        step_fields(t, S_ACCESS);
        gap(t);
        if (exposure_warning(c, w, sizeof(w))) say(t, WARN, w);
        public_url(c, url, sizeof(url));
        snprintf(w, sizeof(w), "The dashboard will be at %s", url);
        say(t, N, w);
        if (cfg_int(c, F_LOGIN) == L_SSO) {
            char *p = strstr(url, "/cinder/");
            if (p) *p = 0;
            snprintf(w, sizeof(w), "Register this redirect URL in your OAuth app: %s/oauth2/callback", url);
            say(t, N, w);
        }
        break;
    case S_CHANNEL:
        step_fields(t, S_CHANNEL);
        gap(t);
        if (channel_warning(c, w, sizeof(w))) say(t, WARN, w);
        break;
    case S_REVIEW: app_review_text(a, &o); break;
    case S_INSTALL:
    case S_VERIFY: task_view(t); break;
    case S_DONE: app_done_text(a, &o); break;
    }
    if (o.s) say(t, N, o.s[0] == '\n' ? o.s + 1 : o.s);
    sb_free(&o);
}

static int selectable(const row *r) { return r->type != R_TEXT; }
static int foot(const tui *t) { return t->h >= 20 ? 4 : 2; }
static int view_h(const tui *t) { return t->h - 3 - foot(t) - 2; }

static void clamp(tui *t)
{
    int vh = view_h(t), last = t->rn - vh;
    if (t->sel >= t->rn) t->sel = t->rn - 1;
    if (t->sel < 0) t->sel = 0;
    if (t->follow && last > 0) t->top = last;
    if (t->top > last) t->top = last;
    if (t->top < 0) t->top = 0;
}

static const char *button_name(const tui *t)
{
    const app *a = t->a;
    switch (a->step) {
    case S_TARGET: return a->have_hw ? "Continue" : "Check the machine";
    case S_REVIEW: return a->mode != EX_REAL ? "Walk through it (nothing runs)" : cfg_updating(&a->c) ? "Update now" : "Install now";
    case S_INSTALL:
    case S_VERIFY: return t->run.finished ? "Continue" : t->run.failed ? "What now?" : "Working...";
    case S_DONE: return "Close";
    }
    return "Continue";
}

static void draw(tui *t)
{
    app *a = t->a;
    char line[700];
    clear(t);
    if (t->w < MIN_W || t->h < MIN_H) {
        snprintf(line, sizeof(line), "Window too small: %dx%d", t->w, t->h);
        text(t, 0, 0, t->w, BOLD, line);
        text(t, 1, 0, t->w, N, "Needs 40x12 or more.");
        text(t, 2, 0, t->w, N, "Resize it, or press q.");
        return;
    }
    build(t);
    clamp(t);
    fill(t, 0, 0, t->w, BAR, ' ');
    text(t, 0, 1, t->w - 2, BAR, "Cinder installer " APP_VERSION);
    const char *mode = a->mode == EX_TEST ? "TEST MODE" : a->mode == EX_DRY ? "DRY RUN" : cfg_remote(&a->c) ? cfg_get(&a->c, F_HOST) : "this machine";
    int ml = (int)strlen(mode);
    if (ml + 30 < t->w) text(t, 0, t->w - ml - 1, ml, BAR, mode);
    int of = 0, at = 0;
    for (int s = S_TARGET; s < S_DONE; s++)
        if (step_used(&a->c, s)) of++, at += s <= a->step;
    if (a->step == S_WELCOME || a->step == S_DONE) snprintf(line, sizeof(line), "%s", STEP_NAMES[a->step]);
    else snprintf(line, sizeof(line), "Step %d of %d: %s", at, of, STEP_NAMES[a->step]);
    int x = text(t, 1, 1, t->w - 2, RED, line);
    if (t->w >= 78 && a->step != S_WELCOME && a->step != S_DONE) {
        int bw = t->w - x - 4 > 40 ? 40 : t->w - x - 4;
        x = t->w - bw - 1;
        for (int i = 0; i < bw; i++) fill(t, 1, x + i, 1, i * of < at * bw ? RED : DIM, i * of < at * bw ? '#' : '.');
    }
    fill(t, 2, 0, t->w, DIM, 0x2500);
    int vh = view_h(t), lw = t->w >= 90 ? 44 : t->w >= 60 ? 30 : t->w / 2 - 2;
    if (lw < 16) lw = 16;
    for (int i = 0; i < vh && t->top + i < t->rn; i++) {
        row *r = &t->r[t->top + i];
        int y = 3 + i, on = !t->button && t->top + i == t->sel && selectable(r);
        if (r->type == R_TEXT) {
            text(t, y, 2, t->w - 3, r->style, r->a);
            continue;
        }
        if (on) fill(t, y, 0, t->w, SEL, ' ');
        text(t, y, 0, 2, on ? SEL : DIM, on ? "\xe2\x96\xb8 " : "  ");
        int used = (int)strlen(r->a) + 2, lab = r->type == R_ACT && r->act != A_PART && used > lw ? used : lw, vx = 2 + lab;
        text(t, y, 2, lab - 1, on ? SEL : r->type == R_ACT ? BOLD : N, r->a);
        text(t, y, vx, t->w - vx - 1, on ? SEL : r->style ? r->style : r->type == R_ACT ? DIM : N, r->b);
    }
    if (t->top > 0) text(t, 2, t->w - 12, 11, DIM, " more above ");
    int by = 3 + vh;
    fill(t, by, 0, t->w, DIM, 0x2500);
    if (t->top + vh < t->rn) text(t, by, t->w - 12, 11, DIM, " more below ");
    snprintf(line, sizeof(line), "[ %s ]", button_name(t));
    text(t, by + 1, 2, t->w - 4, t->button ? SEL : BOLD, line);
    const row *r = !t->button && t->sel < t->rn && selectable(&t->r[t->sel]) ? &t->r[t->sel] : NULL;
    const char *help = t->msg;
    char err[260];
    int st = t->msg_style;
    if (!t->msg[0] && r && r->type == R_FIELD) {
        help = FIELDS[r->f].help, st = DIM;
        if (!cfg_check(&a->c, r->f, err, sizeof(err))) help = err, st = BAD;
    }
    int work = (a->step == S_INSTALL || a->step == S_VERIFY) && !t->run.finished && t->run.cur < t->run.tl.n;
    if (work && !t->msg[0]) snprintf(err, sizeof(err), "%d of %d: %s", t->run.cur + 1, t->run.tl.n, t->run.tl.t[t->run.cur].title), help = err, st = BOLD;
    int hl = foot(t) - 1;
    for (int i = 0; i < hl && *help; i++) {
        help += wrap(help, t->w - 3, line, sizeof(line));
        if (i == hl - 1 && *help && strlen(line) > 4) memcpy(line + strlen(line) - 3, "...", 4);
        text(t, by + 2 + i, 1, t->w - 2, st, line);
    }
    const char *keys = work ? "PgUp/PgDn scroll  Ctrl-C stop" : t->w >= 78 ? "Up/Down move  Enter change  Tab button  n next  Esc back  ? help  q quit" : "Enter change  n next  Esc back  q quit";
    text(t, t->h - 1, 1, t->w - 3, DIM, keys);
}

static void box(tui *t, int *x, int *y, int *w, int *h, const char *title)
{
    if (*w > t->w - 2) *w = t->w - 2;
    if (*h > t->h - 2) *h = t->h - 2;
    *x = (t->w - *w) / 2, *y = (t->h - *h) / 2;
    for (int i = 0; i < *h; i++) {
        fill(t, *y + i, *x, *w, N, ' ');
        fill(t, *y + i, *x, 1, RED, 0x2502);
        fill(t, *y + i, *x + *w - 1, 1, RED, 0x2502);
    }
    fill(t, *y, *x, *w, RED, 0x2500);
    fill(t, *y + *h - 1, *x, *w, RED, 0x2500);
    fill(t, *y, *x, 1, RED, 0x250c), fill(t, *y, *x + *w - 1, 1, RED, 0x2510);
    fill(t, *y + *h - 1, *x, 1, RED, 0x2514), fill(t, *y + *h - 1, *x + *w - 1, 1, RED, 0x2518);
    char line[200];
    snprintf(line, sizeof(line), " %s ", title);
    text(t, *y, *x + 2, *w - 4, BOLD, line);
}

typedef struct {
    char s[220];
    int off, id, arg;
} opt;

static int too_small(const tui *t) { return t->w < MIN_W || t->h < MIN_H; }

static int choose(tui *t, const char *title, const char *info, const opt *o, int n, int at)
{
    int top = 0;
    for (;;) {
        draw(t);
        if (!too_small(t)) {
            int w = 60, il = 0, x, y, h;
            for (int i = 0; i < n; i++)
                if ((int)strlen(o[i].s) + 10 > w) w = (int)strlen(o[i].s) + 10;
            if (w > t->w - 2) w = t->w - 2;
            char line[300];
            for (const char *p = info; *p;) p += wrap(p, w - 4, line, sizeof(line)), il++;
            if (il > t->h - 8) il = t->h - 8 > 0 ? t->h - 8 : 0;
            h = n + il + 3 + (il > 0);
            box(t, &x, &y, &w, &h, title);
            int row0 = y + 1;
            const char *p = info;
            for (int i = 0; i < il; i++) p += wrap(p, w - 4, line, sizeof(line)), text(t, row0++, x + 2, w - 4, N, line);
            if (il) row0++;
            int vis = y + h - 2 - row0;
            if (vis < 1) vis = 1;
            if (at < top) top = at;
            if (at >= top + vis) top = at - vis + 1;
            for (int i = 0; i < vis && top + i < n; i++) {
                int k = top + i, st = k == at ? SEL : o[k].off ? DIM : N;
                fill(t, row0 + i, x + 1, w - 2, st, ' ');
                snprintf(line, sizeof(line), k < 9 ? "%d  %s" : "   %.0d%s", k < 9 ? k + 1 : 0, o[k].s);
                text(t, row0 + i, x + 2, w - 4, st, line);
            }
            text(t, y + h - 2, x + 2, w - 4, DIM, n > vis ? "Up/Down for more, Enter pick, Esc back" : "Enter or a number picks, Esc back");
        }
        flush(t);
        int k = key(t, -1);
        if (k == K_GONE || k == 3) return t->quit = 1, -1;
        if (k == K_ESC || k == 'q' || k == K_LEFT) return -1;
        if (k == K_UP || k == 'k') at = at > 0 ? at - 1 : n - 1;
        if (k == K_DOWN || k == 'j' || k == '\t') at = at < n - 1 ? at + 1 : 0;
        if (k == K_HOME || k == K_PGUP) at = 0;
        if (k == K_END || k == K_PGDN) at = n - 1;
        if (k >= '1' && k <= '9' && k - '1' < n) at = k - '1', k = '\r';
        if ((k == '\r' || k == ' ') && !too_small(t) && !o[at].off) return at;
    }
}

static int confirm(tui *t, const char *title, const char *info, const char *yes, const char *no, int def)
{
    opt o[2];
    memset(o, 0, sizeof(o));
    snprintf(o[0].s, sizeof(o[0].s), "%s", yes);
    snprintf(o[1].s, sizeof(o[1].s), "%s", no);
    return choose(t, title, info, o, 2, def ? 0 : 1) == 0;
}

static size_t cp_back(const char *s, size_t at)
{
    while (at > 0 && ((unsigned char)s[--at] & 0xc0) == 0x80) {
    }
    return at;
}

static int edit(tui *t, const char *title, const char *help, char *buf, size_t cap, int secret, int f)
{
    char err[260] = "", b[VAL_CAP];
    snprintf(b, sizeof(b), "%s", secret ? "" : buf);
    size_t at = strlen(b);
    int show = 0;
    if (cap > sizeof(b)) cap = sizeof(b);
    for (;;) {
        draw(t);
        if (!too_small(t)) {
            int w = t->w > 84 ? 80 : t->w - 2, x, y, hl = 0, h;
            char line[400];
            for (const char *p = help; *p;) p += wrap(p, w - 4, line, sizeof(line)), hl++;
            if (hl > t->h - 8) hl = t->h - 8;
            h = hl + 6;
            box(t, &x, &y, &w, &h, title);
            const char *p = help;
            for (int i = 0; i < hl; i++) p += wrap(p, w - 4, line, sizeof(line)), text(t, y + 1 + i, x + 2, w - 4, DIM, line);
            int iw = w - 4, ey = y + h - 4, cur = 0;
            for (size_t i = 0; b[i]; i++)
                if (((unsigned char)b[i] & 0xc0) != 0x80) cur += i < at;
            int skip = cur >= iw ? cur - iw + 1 : 0, k = 0;
            fill(t, ey, x + 2, iw, EDIT, ' ');
            for (const char *q = b; *q && k - skip < iw; k++) {
                uint32_t c = next_char(&q);
                if (k >= skip) t->now[ey][x + 2 + k - skip].ch = secret && !show ? '*' : wide(c) || !c ? '?' : c;
            }
            t->now[ey][x + 2 + cur - skip].st = SEL;
            text(t, y + h - 3, x + 2, w - 4, WARN, err);
            text(t, y + h - 2, x + 2, w - 4, DIM, secret ? "Enter saves, Esc cancels, Ctrl-R shows it" : "Enter saves, Esc cancels, Ctrl-U clears");
        }
        flush(t);
        int k = key(t, -1);
        size_t n = strlen(b);
        if (k == K_GONE || k == 3) return memset(b, 0, sizeof(b)), t->quit = 1, 0;
        if (k == K_ESC) return memset(b, 0, sizeof(b)), 0;
        if (k == '\r') {
            if (too_small(t)) continue;
            if (secret && !b[0]) return 0;
            if (f >= 0) {
                char was[VAL_CAP];
                snprintf(was, sizeof(was), "%s", cfg_get(&t->a->c, f));
                cfg_set(&t->a->c, f, b);
                if (b[0] && !cfg_check(&t->a->c, f, err, sizeof(err))) {
                    cfg_set(&t->a->c, f, was);
                    continue;
                }
            }
            snprintf(buf, cap, "%s", b);
            memset(b, 0, sizeof(b));
            return 1;
        }
        err[0] = 0;
        if (k == 18) show = !show;
        else if (k == 21) b[0] = 0, at = 0;
        else if (k == K_LEFT) at = cp_back(b, at);
        else if (k == K_RIGHT && at < n)
            do at++;
            while (((unsigned char)b[at] & 0xc0) == 0x80);
        else if (k == K_HOME || k == 1) at = 0;
        else if (k == K_END || k == 5) at = n;
        else if ((k == 127 || k == 8) && at > 0) {
            size_t to = cp_back(b, at);
            memmove(b + to, b + at, n - at + 1);
            at = to;
        } else if (k == K_DEL && at < n) {
            size_t e = at + 1;
            while (((unsigned char)b[e] & 0xc0) == 0x80) e++;
            memmove(b + at, b + e, n - e + 1);
        } else if (k == K_PASTE || (k >= 32 && k < 127) || (k >= 0xa0 && k < 0x110000)) {
            char one[8] = "";
            const char *in = t->paste;
            if (k != K_PASTE) {
                sbuf u = {0};
                int was = t->utf8;
                t->utf8 = 1, add_char(t, &u, (uint32_t)k), t->utf8 = was;
                snprintf(one, sizeof(one), "%s", u.s);
                sb_free(&u);
                in = one;
            } else
                while (*in == ' ') in++;
            size_t l = strlen(in);
            if (n + l + 1 > cap) snprintf(err, sizeof(err), "that is too long");
            else memmove(b + at + l, b + at, n - at + 1), memcpy(b + at, in, l), at += l;
            memset(t->paste, 0, sizeof(t->paste));
        }
    }
}

static tui *ticking;

static int tick(void)
{
    tui *t = ticking;
    static long last;
    if (!t) return 0;
    if (now_ms() - last >= 120) {
        last = now_ms();
        draw(t);
        if (!too_small(t)) {
            int w = (int)strlen(t->busy) + 10, h = 4, x, y;
            char line[160];
            if (w < 40) w = 40;
            box(t, &x, &y, &w, &h, "One moment");
            snprintf(line, sizeof(line), "%c %s", "|/-\\"[t->spin++ & 3], t->busy);
            text(t, y + 1, x + 2, w - 4, N, line);
            text(t, y + 2, x + 2, w - 4, DIM, "Esc stops it");
        }
        flush(t);
    }
    int k = key(t, 0);
    if (k == K_GONE) return t->quit = t->stopped = 1;
    if (k == K_ESC || k == 3) t->stopped = 1;
    return t->stopped;
}

static void busy(tui *t, const char *what)
{
    snprintf(t->busy, sizeof(t->busy), "%s", what);
    t->stopped = 0;
    ticking = t, ex_tick = tick;
    tick();
}

static void idle(tui *t) { ex_tick = NULL, ticking = NULL; }

static void note(tui *t, int style, const char *s)
{
    snprintf(t->msg, sizeof(t->msg), "%s", s);
    size_t n = strlen(t->msg);
    while (n && t->msg[n - 1] == '\n') t->msg[--n] = 0;
    t->msg_style = style;
}

static void scan(tui *t, int lan)
{
    sbuf o = {0};
    char m[200];
    busy(t, lan ? "looking for servers on the local network" : "looking for servers on that machine");
    int n = app_scan(t->a, lan, NULL, &o);
    idle(t);
    if (o.s) note(t, WARN, o.s);
    else if (lan) snprintf(m, sizeof(m), n > 0 ? "found %d more. Pick them on the Models step" : "nothing new on the local network", n), note(t, n > 0 ? GOOD : N, m);
    sb_free(&o);
}

static int check_machine(tui *t)
{
    app *a = t->a;
    char e[300];
    int bad = -1;
    t->msg[0] = 0;
    a->have_hw = 0;
    if (!cfg_check_step(&a->c, S_TARGET, e, sizeof(e), &bad)) {
        note(t, BAD, e);
        for (int i = 0; i < t->rn; i++)
            if (t->r[i].type == R_FIELD && t->r[i].f == bad) t->sel = i, t->button = 0;
        return -1;
    }
    sbuf o = {0};
    if (cfg_remote(&a->c)) {
        busy(t, "asking for the host key");
        int k = app_hostkey(a, &o);
        idle(t);
        if (k < 0) return note(t, BAD, o.s ? o.s : "could not read the host key"), sb_free(&o), -1;
        if (k == 1) {
            int y = confirm(t, "First time on this machine", o.s ? o.s : "", "The fingerprint is right, connect", "Stop, let me check it", 0);
            if (!y) return note(t, WARN, "not connected"), sb_free(&o), -1;
            app_trust_host(a);
        }
        sb_clear(&o);
    }
    busy(t, "checking the machine, nothing is changed");
    int r = app_probe(a, &o);
    idle(t);
    if (r) note(t, BAD, t->stopped ? "stopped" : o.s ? o.s : "the check did not work");
    sb_free(&o);
    if (r || t->quit) return -1;
    if (!a->scanned && !cfg_updating(&a->c)) scan(t, 0);
    t->sel = t->top = 0;
    return 0;
}

static void enter(tui *t, int step)
{
    app *a = t->a;
    if (step > S_WHAT && a->step <= S_TARGET) {
        busy(t, "reading the settings of the old install");
        app_prefill(a);
        idle(t);
    }
    a->step = step;
    t->sel = t->top = 0, t->button = 1, t->follow = 0;
    if (step == S_ACCESS && !cfg_get(&a->c, F_LAN_IP)[0] && a->h.lan_ip[0]) cfg_set(&a->c, F_LAN_IP, a->h.lan_ip);
    if (step == S_INSTALL || step == S_VERIFY) {
        sb_clear(&t->log);
        runner_begin(a, &t->run, step == S_VERIFY);
        t->run_on = t->follow = 1;
    }
    app_save(a);
    build(t);
    char e[300];
    int bad = -1;
    if (step > S_TARGET && step < S_REVIEW && !app_gate(a, step, e, sizeof(e), &bad))
        for (int i = 0; i < t->rn; i++)
            if (t->r[i].type == R_FIELD && t->r[i].f == bad) t->sel = i, t->button = 0;
}

static int ack(tui *t, int bad)
{
    app *a = t->a;
    if (bad == F_ROCM_INSTALL && cfg_on(&a->c, bad) && !a->ack_rocm) {
        if (confirm(t, "Install ROCm?", "It is several GB, needs root, and falls back to Vulkan if it does not work.", "Yes, install ROCm", "No, stay on Vulkan", 0)) return a->ack_rocm = 1;
        if (!t->quit) cfg_set(&a->c, bad, "0");
        return !t->quit;
    }
    if (bad == F_SUDOERS && cfg_on(&a->c, bad) && !a->ack_sudoers) {
        if (confirm(t, "Add the sudo rule?", "The bot's account can then run systemd-run, systemctl and install as root without a password. That is close to full root. Her desktop, terminal and game tools need it.", "Yes, add the rule", "No, leave it out", 0)) return a->ack_sudoers = 1;
        if (!t->quit) cfg_set(&a->c, bad, "0");
        return !t->quit;
    }
    if (bad == F_AUTO_UPDATE && cfg_on(&a->c, bad) && !a->ack_update) {
        if (confirm(t, "Auto-update on a test channel?", "Every new beta or dev build installs itself, and those can break. It rolls back when she does not come up.", "Yes, keep it on", "No, turn auto-update off", 0)) return a->ack_update = 1;
        if (!t->quit) cfg_set(&a->c, bad, "0");
        return !t->quit;
    }
    return 0;
}

static void next(tui *t)
{
    app *a = t->a;
    char e[400];
    int bad = -1;
    t->msg[0] = 0;
    if (a->step == S_DONE) {
        t->quit = 2;
        return;
    }
    if (a->step == S_WELCOME) {
        if (t->resume_ask) app_resume(a), t->resume_ask = 0;
        enter(t, S_TARGET);
        if (!cfg_remote(&a->c)) check_machine(t);
        return;
    }
    if (a->step == S_TARGET && !a->have_hw) {
        check_machine(t);
        return;
    }
    if ((a->step == S_INSTALL || a->step == S_VERIFY) && !t->run.finished) return;
    while (!app_gate(a, a->step, e, sizeof(e), &bad)) {
        if (ack(t, bad)) continue;
        if (t->quit) return;
        note(t, BAD, e);
        for (int i = 0; i < t->rn; i++)
            if ((t->r[i].type == R_FIELD && t->r[i].f == bad) || (t->r[i].type == R_ACT && t->r[i].act == A_PART && t->r[i].arg < MK_COUNT && model_mode_field(t->r[i].arg) == bad)) t->sel = i, t->button = 0;
        return;
    }
    if (a->step == S_TARGET && !cfg_container(&a->c)) {
        busy(t, "checking sudo");
        int r = app_check_sudo(a, e, sizeof(e));
        idle(t);
        if (r) {
            note(t, BAD, e);
            return;
        }
    }
    enter(t, step_from(&a->c, a->step, 1));
}

static void back(tui *t)
{
    app *a = t->a;
    t->msg[0] = 0;
    if (a->step == S_INSTALL || a->step == S_DONE || a->step == S_WELCOME || (a->step == S_VERIFY && !t->run.finished)) return;
    if (a->step == S_VERIFY) enter(t, S_REVIEW);
    else enter(t, step_from(&a->c, a->step, -1));
}

static void pick_ssh(tui *t)
{
    ssh_host hs[100];
    static opt o[100];
    char m[300];
    int n = app_ssh_hosts(t->a, hs, 100);
    memset(o, 0, sizeof(o));
    for (int i = 0; i < n; i++) snprintf(o[i].s, sizeof(o[i].s), "%s", hs[i].name);
    if (!n) return note(t, WARN, "no hosts in ~/.ssh/config, type the address instead");
    int k = choose(t, "Install on which host?", "", o, n, 0);
    if (k < 0) return;
    if (app_use_ssh(t->a, hs[k].name, m, sizeof(m))) note(t, BAD, m);
    else check_machine(t);
}

static void pick_preset(tui *t, int k)
{
    app *a = t->a;
    static opt o[60];
    int n = model_count(&a->models, k), be = kind_be(&a->c, k), at = 0;
    memset(o, 0, sizeof(o));
    if (n > 60) n = 60;
    for (int i = 0; i < n; i++) {
        const model *m = model_nth(&a->models, k, i);
        int lvl;
        const char *fit = model_fit(m, k, be, a->h.ram_mb, a->h.vram_mb, &lvl);
        snprintf(o[i].s, sizeof(o[i].s), "%-34s %6d MB  %s", m->label, m->size_mb, fit);
        o[i].off = !model_usable(m, k, be);
        if (m == model_pick(&a->models, &a->c, k)) at = i;
    }
    int i = choose(t, PARTS[k], "", o, n, at);
    if (i < 0) return;
    app_use_local(a, k);
    cfg_set(&a->c, model_mode_field(k), "2");
    cfg_set(&a->c, model_value_field(k), model_nth(&a->models, k, i)->id);
}

static void pick_provider(tui *t, int k)
{
    app *a = t->a;
    static opt o[64];
    char m[300], b[VAL_CAP];
    int n = 0;
    memset(o, 0, sizeof(o));
    for (int i = 0; i < a->providers.n && n < 64; i++) {
        const provider *p = &a->providers.p[i];
        if (p->cap[k] != CAP_OK || !strcmp(p->id, "ollama-remote") || !strcmp(p->id, "cinder-services")) continue;
        snprintf(o[n].s, sizeof(o[n].s), "%s", p->label);
        o[n++].arg = i;
    }
    if (!n) return note(t, WARN, "no online provider does this part yet");
    int i = choose(t, "Which provider?", a->providers.hosted_loses, o, n, 0);
    if (i < 0) return;
    const provider *p = &a->providers.p[o[i].arg];
    if (k < MK_COUNT) cfg_set(&a->c, model_mode_field(k), "3");
    api_pick(&a->c, &a->providers, k, p->id);
    if (!strcmp(p->id, "custom")) {
        snprintf(b, sizeof(b), "%s", cfg_get(&a->c, F_AU_CHAT + k));
        if (edit(t, "Address", "The base address, usually ending in /v1.", b, sizeof(b), 0, -1)) cfg_set(&a->c, F_AU_CHAT + k, b);
    }
    snprintf(b, sizeof(b), "%s", cfg_get(&a->c, F_AM_CHAT + k));
    snprintf(m, sizeof(m), "%s%s", p->models[k][0] ? "Known to work: " : "The model name the provider uses.", p->models[k]);
    if (!t->quit && edit(t, "Model name", m, b, sizeof(b), 0, -1)) cfg_set(&a->c, F_AM_CHAT + k, b);
    int kf = api_key_field(k);
    if (!t->quit && kf >= 0 && field_shown(&a->c, kf)) {
        snprintf(b, sizeof(b), "%s", cfg_get(&a->c, kf));
        edit(t, FIELDS[kf].label, FIELDS[kf].help, b, sizeof(b), 1, kf);
        memset(b, 0, sizeof(b));
        ex_secrets_from(&a->ex, &a->c);
    }
    if (t->quit || !confirm(t, "Test it?", "One tiny request from the target machine.", "Test it now", "Skip", 1)) return;
    busy(t, "asking the provider");
    int r = app_test_api(a, k, m, sizeof(m));
    idle(t);
    note(t, r ? BAD : GOOD, m);
}

static void pick_part(tui *t, int k)
{
    enum { WAY_SERVER, WAY_LOCAL, WAY_PRESET, WAY_PATH, WAY_URL, WAY_API, WAY_OFF, WAY_ON };
    app *a = t->a;
    static const int on[MK_COUNT] = {F_OLLAMA, F_OLLAMA, F_STT, F_TTS, F_IMAGE};
    static opt o[40];
    char s[300], m[400] = "", b[VAL_CAP];
    int n = 0, fits = 0, was = 0;
    memset(o, 0, sizeof(o));
#define OPT(what, ...) (snprintf(o[n].s, sizeof(o[n].s), __VA_ARGS__), o[n++].id = (what))
    if (k < MK_COUNT && !model_enabled(&a->c, k)) was = 1, cfg_set(&a->c, on[k], "1");
    for (int i = 0; k < MK_COUNT && i < a->found.n && n < 28; i++) {
        if (!server_fits(&a->found.s[i], k)) continue;
        o[n].arg = i, fits++;
        OPT(WAY_SERVER, "Use %s", server_text(&a->found.s[i], s, sizeof(s)));
    }
    if (k < MK_COUNT) {
        const model *d = model_default_be(&a->models, k, kind_be(&a->c, k), a->h.ram_mb, a->h.vram_mb);
        int box = cfg_container(&a->c), can = !box || k <= PK_STT;
        if (d && can) OPT(WAY_LOCAL, box ? "Run it in a container: %s, %d MB" : "Install it here: %s, %d MB", d->label, d->size_mb);
        if (can) OPT(WAY_PRESET, "Install another model from the list");
        if (!box) OPT(WAY_PATH, "Use a model file that is already on the machine");
        OPT(WAY_URL, "Type the address of a server");
    }
    OPT(WAY_API, "Use an online provider with an API key");
    OPT(WAY_OFF, k == PK_CHAT || k == PK_VISION ? "Turn chat and vision off" : "Turn it off");
#undef OPT
    int i = choose(t, PARTS[k], k >= MK_COUNT ? "She can pass hard questions on to a bigger model." : fits ? "" : a->lan_scanned ? "No server for this part was found." : "No server for this part was found yet. The Target step can also look on your local network.", o, n, 0);
    if (i < 0 && was) cfg_set(&a->c, on[k], "0");
    if (i < 0) return;
    switch (o[i].id) {
    case WAY_SERVER:
        if (app_use_server(a, k, o[i].arg, m, sizeof(m))) return note(t, BAD, m);
        return note(t, strstr(m, "pull") ? WARN : GOOD, m);
    case WAY_LOCAL: app_use_local(a, k); return;
    case WAY_PRESET: pick_preset(t, k); return;
    case WAY_PATH:
        b[0] = 0;
        if (!edit(t, "Model file", "Full path on the target. Chat and vision take a .gguf, speech a faster-whisper folder, voice a Piper .onnx, pictures an SDXL .safetensors.", b, sizeof(b), 0, -1)) return;
        if (b[0] != '/' || !envval_ok(b) || strchr(b, ' ')) return note(t, BAD, "that needs to be a full path with no spaces");
        app_use_local(a, k);
        cfg_set(&a->c, model_mode_field(k), "1");
        cfg_set(&a->c, model_value_field(k), b);
        return;
    case WAY_URL: {
        b[0] = 0;
        if (!edit(t, "Server address", k <= PK_VISION ? "An Ollama server, like 192.0.2.30:11434. An OpenAI-compatible one ends in /v1." : "A Cinder service on another machine, like 192.0.2.30. The usual port is filled in.", b, sizeof(b), 0, -1)) return;
        busy(t, "asking that server");
        int r = app_use_url(a, k, b, m, sizeof(m));
        idle(t);
        return note(t, r ? BAD : strstr(m, "nothing") ? WARN : GOOD, m);
    }
    case WAY_API: pick_provider(t, k); return;
    case WAY_OFF:
        if (k == PK_HELPER) cfg_set(&a->c, F_AP_HELPER, "");
        else cfg_set(&a->c, on[k], "0");
    }
}

static void changed(tui *t, int f)
{
    app *a = t->a;
    if (f == F_TARGET || f == F_HOST || f == F_PORT || f == F_USER || f == F_AUTH || f == F_KEY || f == F_SSH_PASS) app_target_changed(a);
    if (f == F_SUDO_PASS || FIELDS[f].kind == K_SECRET) ex_secrets_from(&a->ex, &a->c);
    if (f == F_AUTO_UPDATE || f == F_CHANNEL) a->ack_update = 0;
    if (f == F_EXISTING && !cfg_updating(&a->c) && !a->scanned) scan(t, 0);
    if (f == F_TARGET && !cfg_remote(&a->c)) check_machine(t);
}

static void change(tui *t, const row *r, int dir)
{
    app *a = t->a;
    const field *d = &FIELDS[r->f];
    char b[VAL_CAP];
    int f = r->f;
    if (d->kind == K_BOOL) {
        cfg_set(&a->c, f, cfg_on(&a->c, f) ? "0" : "1");
        if (f == F_ROCM_INSTALL) a->ack_rocm = 0;
        if (f == F_SUDOERS) a->ack_sudoers = 0;
        changed(t, f);
    } else if (d->kind == K_CHOICE) {
        static opt o[12];
        int n = choice_count(d->choices), v = cfg_int(&a->c, f);
        memset(o, 0, sizeof(o));
        for (int i = 0; i < n && i < 12; i++) choice_at(d->choices, i, o[i].s, sizeof(o[i].s));
        int k = dir ? (v + dir + n) % n : choose(t, d->label, d->help, o, n, v);
        if (k < 0 || k == v) return;
        snprintf(b, sizeof(b), "%d", k);
        cfg_set(&a->c, f, b);
        changed(t, f);
    } else if (!dir) {
        snprintf(b, sizeof(b), "%s", cfg_get(&a->c, f));
        if (edit(t, d->label, d->help, b, sizeof(b), d->kind == K_SECRET, f)) changed(t, f);
        memset(b, 0, sizeof(b));
    }
}

static void xfce(tui *t)
{
    app *a = t->a;
    task k;
    xfce_task(&a->c, &a->h, &k);
    int y = confirm(t, "Install XFCE?", k.does.s ? k.does.s : "", "Yes, install it now", "No", 0);
    sb_free(&k.script);
    sb_free(&k.does);
    if (!y) return;
    sbuf o = {0};
    busy(t, "installing XFCE, this can take a few minutes");
    int r = app_switch_xfce(a, &o);
    idle(t);
    note(t, r ? BAD : GOOD, r ? "XFCE is still missing, the log says why. You can turn her desktop off and carry on." : "XFCE is there");
    sb_free(&o);
}

static void act(tui *t, const row *r)
{
    app *a = t->a;
    char m[300];
    t->msg[0] = 0;
    switch (r->act) {
    case A_SSH: pick_ssh(t); break;
    case A_CHECK:
        app_target_changed(a);
        check_machine(t);
        break;
    case A_LAN_SCAN: scan(t, 1); break;
    case A_PART: pick_part(t, r->arg); break;
    case A_XFCE: xfce(t); break;
    case A_TOKEN: {
        busy(t, "asking Discord who that token is");
        int bad = app_test_token(a, m, sizeof(m));
        idle(t);
        note(t, bad ? BAD : GOOD, m);
        break;
    }
    case A_RESUME:
        next(t);
        break;
    case A_FRESH:
        a->done[0] = 0;
        t->resume_ask = 0;
        next(t);
        break;
    }
}

static void move(tui *t, int dir)
{
    int vh = view_h(t), last = t->rn - 1;
    t->msg[0] = 0;
    t->follow = 0;
    if (t->button) {
        if (dir > 0) return;
        t->button = 0;
        for (t->sel = last; t->sel > 0 && !selectable(&t->r[t->sel]); t->sel--) {
        }
        if (t->sel >= t->top && selectable(&t->r[t->sel])) {
            if (t->sel >= t->top + vh) t->top = t->sel - vh + 1;
            return;
        }
        t->button = 1;
        if (t->top > 0) t->top--;
        else if (selectable(&t->r[t->sel])) t->button = 0;
        return;
    }
    int to = t->sel + dir;
    while (to >= 0 && to <= last && !selectable(&t->r[to])) to += dir;
    if (to < 0 || to > last) {
        if (dir < 0) {
            if (t->top > 0) t->top--;
        } else if (t->top + vh <= last)
            t->top++;
        else t->button = 1;
        return;
    }
    if (dir > 0 && to >= t->top + vh) {
        t->top++;
        if (to >= t->top + vh) return;
    }
    if (dir < 0 && to < t->top) {
        t->top--;
        if (to < t->top) return;
    }
    t->sel = to;
}

static int leave(tui *t)
{
    int run = t->run_on && !t->run.finished && (t->a->step == S_INSTALL || t->a->step == S_VERIFY);
    if (!run) return 1;
    int y = confirm(t, "Stop the install?", "The step that runs right now is told to stop, but one that runs as root may still finish. Run the installer again to pick up from here.", "Stop here", "Keep going", 0);
    if (y || t->quit) ex_stop(&t->a->ex, &t->run.j);
    return y;
}

static void help(tui *t)
{
    static const opt ok[1] = {{"Got it", 0, 0, 0}};
    int f = !t->button && t->sel < t->rn && t->r[t->sel].type == R_FIELD ? t->r[t->sel].f : -1;
    choose(t, f >= 0 ? FIELDS[f].label : "Keys", f >= 0 ? FIELDS[f].help : "Up and Down move, Enter opens a line or presses the button, Space or Left and Right switch an option. Tab jumps between the list and the button, n goes on, Esc goes back, q quits.", ok, 1, 0);
}

static void run_tick(tui *t)
{
    app *a = t->a;
    sbuf l = {0};
    if (!t->run_on || t->run.finished) return;
    runner_step(a, &t->run, &l);
    if (l.s) sb_add(&t->log, l.s);
    sb_free(&l);
    if (t->run.finished) {
        t->run_on = 0;
        t->button = 1;
        if (a->step == S_INSTALL) enter(t, S_VERIFY);
        else t->follow = 0, t->top = 0;
        return;
    }
    if (!t->run.failed) return;
    static const opt o[4] = {{"Try that step again", 0, 0, 0}, {"Go back and change my answers", 0, 0, 0}, {"Skip it and go on", 0, 0, 0}, {"Stop here", 0, 0, 0}};
    char m[900];
    const char *s = t->log.s ? t->log.s : "", *p = s + t->log.len;
    int n = 0;
    while (p > s && n < 6) n += *--p == '\n';
    snprintf(m, sizeof(m), "%.500s\nThe whole log is in %s/install.log", *p == '\n' ? p + 1 : p, a->state_dir);
    int k = choose(t, "That step failed", m, o, 4, 0);
    if (k == 0) runner_retry(&t->run);
    else if (k == 1 && a->step == S_INSTALL) t->run_on = 0, a->done[0] = 0, enter(t, S_REVIEW);
    else if (k == 2) runner_skip(&t->run);
    else if (k == 3 || t->quit) t->quit = 1;
}

static int loop(tui *t)
{
    app *a = t->a;
    while (!t->quit) {
        int work = t->run_on && !t->run.finished && (a->step == S_INSTALL || a->step == S_VERIFY);
        if (work) run_tick(t);
        if (t->quit) break;
        draw(t);
        flush(t);
        int k = key(t, work ? 40 : -1), vh = view_h(t);
        if (k == K_GONE) break;
        if (k == K_NONE || k == K_SIZE) continue;
        if (k == 3 || k == 'q') {
            if (leave(t)) break;
            continue;
        }
        if (too_small(t)) continue;
        row *r = t->sel < t->rn ? &t->r[t->sel] : NULL;
        int list = r && !t->button && selectable(r);
        switch (k) {
        case K_UP: move(t, -1); break;
        case K_DOWN: move(t, 1); break;
        case K_PGUP: t->top -= vh - 1, t->follow = 0; break;
        case K_PGDN: t->top += vh - 1; break;
        case K_HOME: t->top = 0, t->follow = 0; break;
        case K_END: t->top = t->rn; break;
        case '\t':
        case K_BTAB:
            t->button = !t->button;
            if (t->button) break;
            for (int i = 0; i < t->rn; i++)
                if (selectable(&t->r[i]) && (i >= t->top || i + 1 == t->rn)) {
                    t->sel = i;
                    break;
                }
            if (t->sel >= t->rn || !selectable(&t->r[t->sel])) t->button = 1;
            break;
        case '?': help(t); break;
        case 'n':
        case K_F10: next(t); break;
        case 'b':
        case K_ESC: back(t); break;
        case ' ':
        case K_RIGHT:
        case K_LEFT:
            if (list && r->type == R_FIELD && FIELDS[r->f].kind != K_TEXT) {
                row keep = *r;
                t->msg[0] = 0;
                change(t, &keep, FIELDS[r->f].kind == K_CHOICE ? (k == K_LEFT ? -1 : 1) : 0);
                break;
            }
            if (k != ' ') break;
            list ? (void)0 : next(t);
            break;
        case '\r':
            if (!list) next(t);
            else {
                row keep = *r;
                t->msg[0] = 0;
                if (keep.type == R_FIELD) change(t, &keep, 0);
                else act(t, &keep);
            }
        }
        for (int i = t->sel; !t->button && i < t->rn; i++)
            if (selectable(&t->r[i])) {
                t->sel = i;
                break;
            }
    }
    return t->quit == 2 || a->step == S_DONE ? 0 : 1;
}

int run_tui(app *a)
{
    char why[200];
    if (!tui_possible(why, sizeof(why))) return 99;
    int own = open("/dev/tty", O_RDWR | O_NOCTTY), fd = own >= 0 ? own : 0;
    if (tcgetattr(fd, &saved)) {
        if (own >= 0) close(own);
        return 99;
    }
    tui *t = calloc(1, sizeof(*t));
    if (!t) return 1;
    t->a = a, t->fd = fd, t->utf8 = locale_utf8(), t->button = 1;
    pick_colors();
    term_fd = fd;
    atexit(term_restore);
    handle(SIGWINCH, on_size), handle(SIGCONT, on_cont), handle(SIGTSTP, on_tstp);
    handle(SIGINT, on_stop), handle(SIGTERM, on_stop), handle(SIGHUP, on_stop), handle(SIGQUIT, on_stop);
    handle(SIGSEGV, on_death), handle(SIGABRT, on_death), handle(SIGBUS, on_death), handle(SIGFPE, on_death);
    signal(SIGPIPE, SIG_IGN);
    term_raw(fd);
    size_now(t);
    a->step = S_WELCOME;
    t->resume_ask = app_has_state(a);
    if (t->resume_ask) t->button = 0;
    if (a->mode == EX_TEST && a->goto_step > S_WELCOME) {
        check_machine(t);
        while (!t->quit && a->step < a->goto_step && a->step < S_REVIEW) enter(t, step_from(&a->c, a->step, 1));
    }
    build(t);
    for (int i = 0; !t->button && i < t->rn; i++)
        if (selectable(&t->r[i])) {
            t->sel = i;
            break;
        }
    int r = loop(t), step = a->step;
    if (t->run_on && !t->run.finished) ex_stop(&a->ex, &t->run.j);
    int fails = t->run.verify && t->run.finished ? t->run.fails : 0;
    term_restore();
    app_save(a);
    if (step == S_DONE) {
        sbuf o = {0};
        app_done_text(a, &o);
        for (char *p = o.s; p && *p; p++)
            if ((*p != '!' && *p != '#') || (p != o.s && p[-1] != '\n')) putchar(*p);
        sb_free(&o);
    } else
        printf("Stopped. Your answers are saved (not the passwords or tokens), run it again to pick up.\n");
    runner_free(&t->run);
    sb_free(&t->log);
    free(t);
    if (own >= 0) close(own);
    return got_stop ? 128 + got_stop : r ? r : fails ? 1 : 0;
}
