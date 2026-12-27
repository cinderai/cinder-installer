#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "core.h"

void (*ex_line_hook)(const char *line);
int (*ex_tick)(void);

void ex_stop(executor *e, job *j)
{
    if (j->pid <= 0) return;
    ex_log(e, "---- stopped by the user ----");
    kill(-j->pid, SIGTERM);
}

void ex_init(executor *e, int mode, const char *state_dir)
{
    memset(e, 0, sizeof(*e));
    e->mode = mode;
    e->port = 22;
    snprintf(e->dir, sizeof(e->dir), "%s", state_dir);
    char log[700];
    snprintf(log, sizeof(log), "%s/install.log", state_dir);
    int fd = open(log, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) e->log = fdopen(fd, "a");
    ssize_t n = readlink("/proc/self/exe", e->self, sizeof(e->self) - 1);
    e->self[n > 0 ? n : 0] = 0;
}

void ex_close(executor *e)
{
    if (e->log) fclose(e->log);
    e->log = NULL;
    memset(e->secrets, 0, sizeof(e->secrets));
}

void ex_target(executor *e, const cfg *c)
{
    e->remote = cfg_remote(c);
    snprintf(e->host, sizeof(e->host), "%s", cfg_get(c, F_HOST));
    snprintf(e->user, sizeof(e->user), "%s", cfg_get(c, F_USER));
    snprintf(e->key, sizeof(e->key), "%s", cfg_get(c, F_KEY));
    e->port = cfg_int(c, F_PORT) > 0 ? cfg_int(c, F_PORT) : 22;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    snprintf(e->known, sizeof(e->known), "%s/known_hosts", e->dir);
    if (strlen(e->dir) > 60 && rt && *rt && strlen(rt) < 60) snprintf(e->ctl, sizeof(e->ctl), "%s/cinder-installer-%%C", rt);
    else snprintf(e->ctl, sizeof(e->ctl), "%s/ssh-%%C", e->dir);
}

void ex_secret(executor *e, const char *s)
{
    if (!s || strlen(s) < 4) return;
    for (int i = 0; i < e->nsecrets; i++)
        if (!strcmp(e->secrets[i], s)) return;
    if (e->nsecrets < MAX_SECRETS) snprintf(e->secrets[e->nsecrets++], VAL_CAP, "%s", s);
}

void ex_secrets_from(executor *e, const cfg *c)
{
    for (int f = 0; f < F_COUNT; f++)
        if (FIELDS[f].kind == K_SECRET) ex_secret(e, cfg_get(c, f));
}

void redact(const executor *e, const char *in, sbuf *out)
{
    const char *p = in;
    while (*p) {
        int hit = -1;
        size_t hl = 0;
        for (int i = 0; i < e->nsecrets; i++) {
            size_t l = strlen(e->secrets[i]);
            if (l && !strncmp(p, e->secrets[i], l) && l > hl) hit = i, hl = l;
        }
        if (hit >= 0) {
            sb_add(out, "****");
            p += hl;
        } else
            sb_addn(out, p++, 1);
    }
    if (!out->s) sb_add(out, "");
}

void ex_log(executor *e, const char *fmt, ...)
{
    if (!e->log) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    char *buf = malloc((size_t)n + 1);
    if (!buf) return;
    va_start(ap, fmt);
    vsnprintf(buf, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sbuf r = {0};
    redact(e, buf, &r);
    free(buf);
    time_t t = time(NULL);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", localtime(&t));
    fprintf(e->log, "%s %s\n", ts, r.s);
    fflush(e->log);
    sb_free(&r);
}

static const char *keep(char **store, size_t *left, const char *s)
{
    size_t n = strlen(s) + 1;
    if (n > *left) return NULL;
    memcpy(*store, s, n);
    const char *r = *store;
    *store += n, *left -= n;
    return r;
}

static const char *shell_for(const executor *e, int root)
{
    if (!root || e->sudo == SUDO_ROOT || e->sudo == SUDO_NONE) return "sh -s";
    if (e->sudo == SUDO_NOPASS) return "sudo -n sh -s";
    return "sudo -k -S -p '' sh -s";
}

int ex_argv(const executor *e, int root, const char **argv, int cap, char *store, size_t store_cap)
{
    int n = 0;
    size_t left = store_cap;
#define ARG(s)                                          \
    do {                                                \
        if (n + 1 >= cap) return -1;                    \
        if (!(argv[n++] = keep(&store, &left, (s)))) return -1; \
    } while (0)
    const char *sh = shell_for(e, root);
    if (e->remote) {
        char tmp[700];
        ARG("ssh");
        ARG("-S");
        ARG(e->ctl);
        ARG("-o");
        ARG("ControlMaster=no");
        ARG("-o");
        ARG("BatchMode=yes");
        ARG("-p");
        snprintf(tmp, sizeof(tmp), "%d", e->port);
        ARG(tmp);
        snprintf(tmp, sizeof(tmp), "%s@%s", e->user, e->host);
        ARG(tmp);
        ARG("--");
        ARG(sh);
    } else if (!strcmp(sh, "sh -s")) {
        ARG("sh");
        ARG("-s");
    } else if (e->sudo == SUDO_NOPASS) {
        ARG("sudo");
        ARG("-n");
        ARG("sh");
        ARG("-s");
    } else {
        ARG("sudo");
        ARG("-k");
        ARG("-S");
        ARG("-p");
        ARG("");
        ARG("sh");
        ARG("-s");
    }
    argv[n] = NULL;
#undef ARG
    return n;
}

int ex_spawn(executor *e, const char *const *argv, const char *input, size_t input_len, int readonly, const char *stdin_file, int *out_fd)
{
    if (out_fd) *out_fd = -1;
    if (e->mode == EX_TEST || (e->mode == EX_DRY && !readonly)) {
        e->refused++;
        ex_log(e, "blocked (%s mode): %s", e->mode == EX_TEST ? "test" : "dry-run", argv && argv[0] ? argv[0] : "?");
        return -1;
    }
    if (input_len > 60000) return -1;
    int in[2] = {-1, -1}, out[2];
    if (!stdin_file && pipe(in)) return -1;
    if (pipe(out)) {
        if (in[0] >= 0) close(in[0]), close(in[1]);
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (in[0] >= 0) close(in[0]), close(in[1]);
        close(out[0]), close(out[1]);
        return -1;
    }
    if (pid == 0) {
        setsid();
        int ifd = stdin_file ? open(stdin_file, O_RDONLY) : in[0];
        if (ifd < 0) _exit(126);
        dup2(ifd, 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        if (in[0] >= 0) close(in[0]), close(in[1]);
        close(out[0]), close(out[1]);
        signal(SIGPIPE, SIG_DFL);
        execvp(argv[0], (char *const *)argv);
        dprintf(2, "cant run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    e->spawned++;
    close(out[1]);
    if (in[0] >= 0) {
        close(in[0]);
        signal(SIGPIPE, SIG_IGN);
        size_t off = 0;
        while (off < input_len) {
            ssize_t w = write(in[1], input + off, input_len - off);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) break;
            off += (size_t)w;
        }
        close(in[1]);
    }
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL) | O_NONBLOCK);
    if (out_fd) *out_fd = out[0];
    else close(out[0]);
    return (int)pid;
}

static void fake_lines(const char *script, sbuf *fake, int dry)
{
    const char *p = script;
    sb_add(fake, dry ? "[dry-run] would run:\n" : "[test] simulated, nothing runs:\n");
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n) {
            sb_add(fake, "  | ");
            sb_addn(fake, p, n);
            sb_add(fake, "\n");
        }
        p = nl ? nl + 1 : p + n;
    }
}

int ex_start(executor *e, job *j, const char *script, int root, int readonly, const char *sudo_pass)
{
    sb_free(&j->buf);
    sb_free(&j->fake);
    memset(j, 0, sizeof(*j));
    j->out = -1, j->pid = -1, j->readonly = readonly, j->started = now_ms();
    ex_log(e, "---- run%s%s on %s ----\n%s", root ? " as root" : "", readonly ? " (read only)" : "", e->remote ? e->host : "this machine", script);
    if (e->mode == EX_TEST || (e->mode == EX_DRY && !readonly)) {
        sbuf r = {0};
        redact(e, script, &r);
        fake_lines(r.s, &j->fake, e->mode == EX_DRY);
        sb_free(&r);
        j->fake_ms = e->mode != EX_TEST || getenv("CINDER_TEST_FAST") ? 0 : 500;
        return 0;
    }
    if (root && e->sudo == SUDO_PASS && (!sudo_pass || !*sudo_pass)) {
        sb_add(&j->buf, "this step needs root and sudo wants a password: fill in the sudo password on the Target step\n");
        j->done = 1, j->code = 1;
        return -1;
    }
    if (root && e->sudo == SUDO_NONE) {
        sb_add(&j->buf, "this step needs root, but sudo is not available there\n");
        j->done = 1, j->code = 1;
        return -1;
    }
    const char *argv[32];
    char store[4096];
    if (ex_argv(e, root, argv, 32, store, sizeof(store)) < 0) {
        j->done = 1, j->code = 1;
        return -1;
    }
    sbuf in = {0};
    if (root && e->sudo == SUDO_PASS) sb_addf(&in, "%s\n", sudo_pass);
    sb_add(&in, script);
    int pid = ex_spawn(e, argv, in.s, in.len, readonly, NULL, &j->out);
    memset(in.s, 0, in.len);
    sb_free(&in);
    if (pid < 0) {
        sb_add(&j->buf, "could not start the command\n");
        j->done = 1, j->code = 1;
        return -1;
    }
    j->pid = pid;
    return 0;
}

static void emit(executor *e, const char *line, sbuf *lines)
{
    sbuf r = {0};
    redact(e, line, &r);
    if (lines) sb_addf(lines, "%s\n", r.s);
    if (e->log) {
        fprintf(e->log, "  %s\n", r.s);
        fflush(e->log);
    }
    if (ex_line_hook) ex_line_hook(r.s);
    sb_free(&r);
}

static void flush_lines(executor *e, job *j, sbuf *lines, int all)
{
    char *s = j->buf.s;
    if (!s) return;
    size_t start = 0;
    for (size_t i = 0; i < j->buf.len; i++)
        if (s[i] == '\n' || s[i] == '\r') {
            s[i] = 0;
            if (i > start) emit(e, s + start, lines);
            start = i + 1;
        }
    if (all && start < j->buf.len) emit(e, s + start, lines), start = j->buf.len;
    memmove(s, s + start, j->buf.len - start);
    j->buf.len -= start;
    s[j->buf.len] = 0;
}

int ex_poll(executor *e, job *j, sbuf *lines)
{
    if (j->fake.s) {
        long el = now_ms() - j->started;
        size_t want = j->fake_ms <= 0 || el >= j->fake_ms ? j->fake.len : (size_t)((double)j->fake.len * el / j->fake_ms);
        while ((size_t)j->fake_pos < want) {
            const char *s = j->fake.s + j->fake_pos;
            const char *nl = strchr(s, '\n');
            if (!nl) break;
            char line[1024];
            size_t n = (size_t)(nl - s);
            if (n >= sizeof(line)) n = sizeof(line) - 1;
            memcpy(line, s, n);
            line[n] = 0;
            if (lines) sb_addf(lines, "%s\n", line);
            if (ex_line_hook) ex_line_hook(line);
            j->fake_pos = (int)(nl - j->fake.s) + 1;
        }
        if ((size_t)j->fake_pos >= j->fake.len) {
            j->done = 1, j->code = 0;
            sb_free(&j->fake);
        }
        return j->done;
    }
    if (j->done) {
        flush_lines(e, j, lines, 1);
        return 1;
    }
    char buf[4096];
    int eof = j->out < 0;
    while (!eof) {
        ssize_t n = read(j->out, buf, sizeof(buf));
        if (n > 0) sb_addn(&j->buf, buf, (size_t)n);
        else if (n == 0) eof = 1;
        else break;
    }
    flush_lines(e, j, lines, 0);
    int st;
    if (j->pid > 0 && waitpid(j->pid, &st, WNOHANG) == j->pid) {
        while (j->out >= 0) {
            ssize_t n = read(j->out, buf, sizeof(buf));
            if (n <= 0) break;
            sb_addn(&j->buf, buf, (size_t)n);
        }
        if (j->out >= 0) close(j->out);
        j->out = -1;
        flush_lines(e, j, lines, 1);
        j->code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        j->done = 1, j->pid = -1;
        ex_log(e, "---- exit %d ----", j->code);
    }
    return j->done;
}

int ex_run(executor *e, const char *script, int root, int readonly, const char *sudo_pass, sbuf *out)
{
    job j = {0};
    ex_start(e, &j, script, root, readonly, sudo_pass);
    while (!ex_poll(e, &j, out)) {
        struct timespec ts = {0, 20 * 1000000L};
        nanosleep(&ts, NULL);
        if (ex_tick && ex_tick()) ex_stop(e, &j);
    }
    int code = j.code;
    sb_free(&j.buf);
    sb_free(&j.fake);
    return code;
}

static int wait_pid(int pid)
{
    int st;
    if (pid < 0) return -1;
    for (;;) {
        int r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) return -1;
        struct timespec ts = {0, 20 * 1000000L};
        nanosleep(&ts, NULL);
        if (ex_tick && ex_tick()) kill(-pid, SIGTERM);
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128;
}

int ex_connect(executor *e, const char *password, sbuf *out)
{
    if (!e->remote) return 0;
    if (e->mode == EX_TEST) {
        sb_addf(out, "[test] would open one ssh connection to %s@%s:%d and reuse it for every step\n", e->user, e->host, e->port);
        e->connected = 1;
        return 0;
    }
    char port[16], dest[400], askfile[700], logf[700];
    snprintf(port, sizeof(port), "%d", e->port);
    snprintf(dest, sizeof(dest), "%s@%s", e->user, e->host);
    snprintf(askfile, sizeof(askfile), "%s/askpass-%d", e->dir, (int)getpid());
    snprintf(logf, sizeof(logf), "%s/ssh-connect-%d.log", e->dir, (int)getpid());
    char cp[700];
    snprintf(cp, sizeof(cp), "ControlPath=%s", e->ctl);
    const char *argv[40];
    int n = 0;
    argv[n++] = "ssh", argv[n++] = "-M", argv[n++] = "-N", argv[n++] = "-f";
    argv[n++] = "-o", argv[n++] = "ControlMaster=yes";
    argv[n++] = "-o", argv[n++] = cp;
    argv[n++] = "-o", argv[n++] = "ControlPersist=30m";
    argv[n++] = "-o", argv[n++] = "ServerAliveInterval=30";
    argv[n++] = "-o", argv[n++] = "ConnectTimeout=15";
    char khf[800];
    snprintf(khf, sizeof(khf), "UserKnownHostsFile=~/.ssh/known_hosts %s", e->known);
    argv[n++] = "-o", argv[n++] = "StrictHostKeyChecking=yes";
    argv[n++] = "-o", argv[n++] = khf;
    argv[n++] = "-o", argv[n++] = "NumberOfPasswordPrompts=1";
    argv[n++] = "-E", argv[n++] = logf;
    if (!password || !*password) argv[n++] = "-o", argv[n++] = "BatchMode=yes";
    if (e->key[0]) argv[n++] = "-i", argv[n++] = e->key;
    argv[n++] = "-p", argv[n++] = port;
    argv[n++] = dest;
    argv[n] = NULL;
    sbuf cmd = {0};
    for (int i = 0; argv[i]; i++) sb_addf(&cmd, "%s%s", i ? " " : "", argv[i]);
    ex_log(e, "connect: %s", cmd.s);
    sb_free(&cmd);
    if (password && *password) {
        if (write_file(askfile, password, 0600)) {
            sb_add(out, "cant write the askpass file\n");
            return -1;
        }
        setenv("CINDER_ASKPASS_FILE", askfile, 1);
        setenv("SSH_ASKPASS", e->self, 1);
        setenv("SSH_ASKPASS_REQUIRE", "force", 1);
        if (!getenv("DISPLAY")) setenv("DISPLAY", ":0", 1);
    }
    int fd = -1;
    int pid = ex_spawn(e, argv, "", 0, 1, NULL, &fd);
    int code = wait_pid(pid);
    if (fd >= 0) close(fd);
    if (password && *password) {
        int afd = open(askfile, O_WRONLY);
        if (afd >= 0) {
            char zero[256] = {0};
            size_t l = strlen(password);
            while (l > 0) {
                size_t k = l > sizeof(zero) ? sizeof(zero) : l;
                if (write(afd, zero, k) <= 0) break;
                l -= k;
            }
            close(afd);
        }
        unlink(askfile);
        unsetenv("CINDER_ASKPASS_FILE");
        unsetenv("SSH_ASKPASS");
        unsetenv("SSH_ASKPASS_REQUIRE");
    }
    sbuf lg = {0};
    read_file(logf, &lg);
    unlink(logf);
    if (lg.s && *lg.s) {
        sbuf r = {0};
        redact(e, lg.s, &r);
        sb_add(out, r.s);
        sb_free(&r);
    }
    sb_free(&lg);
    if (code != 0) {
        sb_addf(out, "ssh to %s failed (exit %d)\n", dest, code);
        return -1;
    }
    e->connected = 1;
    sb_addf(out, "connected to %s\n", dest);
    return 0;
}

void ex_disconnect(executor *e)
{
    if (!e->remote || !e->connected || e->mode == EX_TEST) return;
    char port[16], dest[400];
    snprintf(port, sizeof(port), "%d", e->port);
    snprintf(dest, sizeof(dest), "%s@%s", e->user, e->host);
    const char *argv[] = {"ssh", "-S", e->ctl, "-O", "exit", "-p", port, dest, NULL};
    int fd = -1;
    int pid = ex_spawn(e, argv, "", 0, 1, NULL, &fd);
    wait_pid(pid);
    if (fd >= 0) close(fd);
    e->connected = 0;
}

int ex_local(executor *e, const char *const *argv, sbuf *out)
{
    int fd = -1;
    int pid = ex_spawn(e, argv, "", 0, 1, NULL, &fd);
    if (pid < 0) return -1;
    job j = {0};
    j.pid = pid, j.out = fd;
    void (*hook)(const char *) = ex_line_hook;
    ex_line_hook = NULL;
    sbuf tmp = {0};
    while (!ex_poll(e, &j, &tmp)) {
        struct timespec ts = {0, 20 * 1000000L};
        nanosleep(&ts, NULL);
        if (ex_tick && ex_tick()) ex_stop(e, &j);
    }
    ex_line_hook = hook;
    if (out && tmp.s) sb_add(out, tmp.s);
    sb_free(&tmp);
    sb_free(&j.buf);
    return j.code;
}

int ex_upload(executor *e, const char *local, const char *remote, sbuf *out)
{
    if (e->mode != EX_REAL) {
        sb_addf(out, "[%s] would copy %s to %s on the target\n", e->mode == EX_TEST ? "test" : "dry-run", local, remote);
        return 0;
    }
    char src[1100];
    struct stat st;
    if (stat(local, &st)) {
        sb_addf(out, "cant find %s\n", local);
        return -1;
    }
    snprintf(src, sizeof(src), "%s", local);
    if (S_ISDIR(st.st_mode)) {
        snprintf(src, sizeof(src), "%s/upload-%d.tar.gz", e->dir, (int)getpid());
        const char *targv[] = {"tar", "-C", local, "-czf", src, ".", NULL};
        int fd = -1;
        int code = wait_pid(ex_spawn(e, targv, "", 0, 0, NULL, &fd));
        if (fd >= 0) close(fd);
        if (code) {
            sb_addf(out, "tar of %s failed\n", local);
            return -1;
        }
    }
    int code;
    if (!e->remote) {
        const char *argv[] = {"cp", src, remote, NULL};
        int fd = -1;
        code = wait_pid(ex_spawn(e, argv, "", 0, 0, NULL, &fd));
        if (fd >= 0) close(fd);
    } else {
        char q[1200], cmd[2600], port[16], dest[400];
        sh_quote(remote, q, sizeof(q));
        snprintf(cmd, sizeof(cmd), "mkdir -p \"$(dirname %s)\" && cat > %s", q, q);
        snprintf(port, sizeof(port), "%d", e->port);
        snprintf(dest, sizeof(dest), "%s@%s", e->user, e->host);
        const char *argv[] = {"ssh", "-S", e->ctl, "-o", "ControlMaster=no", "-o", "BatchMode=yes", "-p", port, dest, "--", cmd, NULL};
        int fd = -1;
        code = wait_pid(ex_spawn(e, argv, NULL, 0, 0, src, &fd));
        if (fd >= 0) close(fd);
    }
    if (strcmp(src, local)) unlink(src);
    ex_log(e, "upload %s -> %s: exit %d", local, remote, code);
    if (code) sb_addf(out, "copying %s failed (exit %d)\n", local, code);
    return code ? -1 : 0;
}
