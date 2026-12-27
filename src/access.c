#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"

#define OAUTH2_VERSION "v7.15.6"

const char *oauth2_version(void) { return OAUTH2_VERSION; }

static int https_lan(const cfg *c) { return cfg_int(c, F_ACCESS) == A_LAN && cfg_int(c, F_HTTPS) != H_PLAIN; }

const char *public_url(const cfg *c, char *out, size_t cap)
{
    int a = cfg_int(c, F_ACCESS);
    if (a == A_TUNNEL) snprintf(out, cap, "https://%s/cinder/", cfg_get(c, F_CF_HOST));
    else if (a == A_LAN) snprintf(out, cap, "%s://%s:%s/cinder/", https_lan(c) ? "https" : "http", cfg_get(c, F_LAN_IP), cfg_get(c, F_PROXY_PORT));
    else snprintf(out, cap, "http://127.0.0.1:%s/cinder/", cfg_get(c, F_PROXY_PORT));
    return out;
}

static void origin(const cfg *c, char *out, size_t cap)
{
    char u[VAL_CAP + 64];
    public_url(c, u, sizeof(u));
    char *p = strstr(u, "/cinder/");
    if (p) *p = 0;
    snprintf(out, cap, "%s", u);
}

void render_caddyfile(const cfg *c, const char *hash, sbuf *out)
{
    int a = cfg_int(c, F_ACCESS), l = cfg_int(c, F_LOGIN), h = cfg_int(c, F_HTTPS);
    const char *port = cfg_get(c, F_PROXY_PORT);
    sb_addf(out, "{\n\tadmin off\n\t%s\n}\n\n", a == A_LAN && h == H_SELF ? "auto_https disable_redirects\n\tskip_install_trust" : "auto_https off");
    if (a == A_LAN && h == H_SELF) sb_addf(out, "https://%s:%s {\n\ttls internal\n", cfg_get(c, F_LAN_IP), port);
    else if (a == A_LAN && h == H_OWN) sb_addf(out, "https://:%s {\n\ttls %s %s\n", port, cfg_get(c, F_CERT), cfg_get(c, F_CERT_KEY));
    else if (a == A_LAN) sb_addf(out, "http://:%s {\n", port);
    else sb_addf(out, "http://127.0.0.1:%s {\n\tbind 127.0.0.1\n", port);
    const char *upstream_user = l == L_PASSWORD ? "{http.auth.user.id}" : cfg_get(c, F_DASH_USER);
    if (l == L_CF_ACCESS) sb_add(out, "\t@direct not header Cf-Access-Jwt-Assertion *\n\trespond @direct \"only through Cloudflare Access\" 403\n");
    if (l == L_PASSWORD) sb_addf(out, "\tbasicauth {\n\t\t%s %s\n\t}\n", cfg_get(c, F_DASH_USER), hash);
    if (l == L_SSO) {
        sb_add(out, "\thandle /oauth2/* {\n\t\treverse_proxy 127.0.0.1:4180 {\n\t\t\theader_up X-Real-IP {remote_host}\n\t\t\theader_up X-Forwarded-Uri {uri}\n\t\t}\n\t}\n\thandle {\n");
        sb_add(out, "\tforward_auth 127.0.0.1:4180 {\n\t\turi /oauth2/auth\n\t\tcopy_headers X-Auth-Request-Email\n\t\t@out status 401\n\t\thandle_response @out {\n\t\t\tredir * /oauth2/sign_in?rd={scheme}://{hostport}{uri}\n\t\t}\n\t}\n");
    }
    sb_addf(out, "\treverse_proxy 127.0.0.1:%s {\n\t\theader_up X-Cinder-Key {env.WEB_KEY}\n\t\theader_up Remote-User %s\n\t}\n%s}\n", cfg_get(c, F_WEB_PORT), upstream_user, l == L_SSO ? "\t}\n" : "");
}

void render_oauth2(const cfg *c, const char *cookie_secret, sbuf *out)
{
    static const char *prov[] = {"google", "github", "oidc"};
    char org[VAL_CAP + 64];
    origin(c, org, sizeof(org));
    int sso = cfg_int(c, F_SSO);
    if (sso < 0 || sso > 2) sso = SSO_OIDC;
    sb_add(out, "http_address = \"127.0.0.1:4180\"\nreverse_proxy = true\n");
    sb_addf(out, "provider = \"%s\"\n", prov[sso]);
    if (sso == SSO_OIDC) sb_addf(out, "oidc_issuer_url = \"%s\"\n", cfg_get(c, F_SSO_ISSUER));
    sb_addf(out, "client_id = \"%s\"\nclient_secret = \"%s\"\ncookie_secret = \"%s\"\n", cfg_get(c, F_SSO_ID), cfg_get(c, F_SSO_SECRET), cookie_secret);
    sb_addf(out, "cookie_secure = %s\nredirect_url = \"%s/oauth2/callback\"\n", strncmp(org, "https://", 8) ? "false" : "true", org);
    sb_add(out, "trusted_proxy_ips = [\"127.0.0.1/32\", \"::1/128\"]\nauthenticated_emails_file = \"@P@/proxy/emails.txt\"\nset_xauthrequest = true\nupstreams = [\"static://202\"]\nskip_provider_button = true\n");
}

void render_cf_ingress(const cfg *c, sbuf *out)
{
    sb_addf(out, "tunnel: @TID@\ncredentials-file: @P@/cloudflared/@TID@.json\ningress:\n  - hostname: %s\n    service: http://127.0.0.1:%s\n  - service: http_status:404\n", cfg_get(c, F_CF_HOST), cfg_get(c, F_PROXY_PORT));
}

static void emails(const cfg *c, sbuf *b)
{
    const char *p = cfg_get(c, F_EMAILS);
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        const char *e = p;
        while (*e && *e != ',' && *e != ' ') e++;
        if (e > p) sb_addn(b, p, (size_t)(e - p)), sb_add(b, "\n");
        p = e;
    }
}

static const char CF_API_PY[] =
    "import json, os, sys, urllib.request\n"
    "T = os.environ['CF_API_TOKEN']\n"
    "host, zone, name, port, mode, emails, out = sys.argv[1:8]\n"
    "def call(method, path, body=None):\n"
    "    req = urllib.request.Request('https://api.cloudflare.com/client/v4' + path, method=method, data=None if body is None else json.dumps(body).encode(), headers={'Authorization': 'Bearer ' + T, 'Content-Type': 'application/json'})\n"
    "    try:\n"
    "        r = json.load(urllib.request.urlopen(req, timeout=30))\n"
    "    except urllib.error.HTTPError as e:\n"
    "        r = json.load(e)\n"
    "    if not r.get('success'):\n"
    "        sys.exit('cloudflare said no to %s %s: %s' % (method, path, '; '.join(x.get('message', '') for x in r.get('errors', []))))\n"
    "    return r['result']\n"
    "z = call('GET', '/zones?name=' + zone)\n"
    "if not z: sys.exit('zone %s is not on this Cloudflare account' % zone)\n"
    "zid, acct = z[0]['id'], z[0]['account']['id']\n"
    "print('==> zone %s found' % zone)\n"
    "if mode in ('api', 'both'):\n"
    "    t = call('GET', '/accounts/%s/cfd_tunnel?is_deleted=false&name=%s' % (acct, name))\n"
    "    tid = t[0]['id'] if t else call('POST', '/accounts/%s/cfd_tunnel' % acct, {'name': name, 'config_src': 'cloudflare'})['id']\n"
    "    print('==> tunnel %s is %s' % (name, tid))\n"
    "    call('PUT', '/accounts/%s/cfd_tunnel/%s/configurations' % (acct, tid), {'config': {'ingress': [{'hostname': host, 'service': 'http://127.0.0.1:' + port}, {'service': 'http_status:404'}]}})\n"
    "    rec = {'type': 'CNAME', 'name': host, 'content': tid + '.cfargotunnel.com', 'proxied': True}\n"
    "    old = call('GET', '/zones/%s/dns_records?name=%s' % (zid, host))\n"
    "    if old: call('PUT', '/zones/%s/dns_records/%s' % (zid, old[0]['id']), rec)\n"
    "    else: call('POST', '/zones/%s/dns_records' % zid, rec)\n"
    "    print('==> %s points at the tunnel' % host)\n"
    "    tok = call('GET', '/accounts/%s/cfd_tunnel/%s/token' % (acct, tid))\n"
    "    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)\n"
    "    os.write(fd, ('TUNNEL_TOKEN=%s\\n' % tok).encode())\n"
    "    os.close(fd)\n"
    "if mode in ('access', 'both'):\n"
    "    inc = [{'email': {'email': e.strip()}} for e in emails.split(',') if e.strip()]\n"
    "    app = {'name': 'Cinder dashboard', 'domain': host, 'type': 'self_hosted', 'session_duration': '24h', 'policies': [{'name': 'Cinder owners', 'decision': 'allow', 'include': inc}]}\n"
    "    apps = [a for a in call('GET', '/accounts/%s/access/apps' % acct) if a.get('domain') == host]\n"
    "    if apps: call('PUT', '/accounts/%s/access/apps/%s' % (acct, apps[0]['id']), app)\n"
    "    else: call('POST', '/accounts/%s/access/apps' % acct, app)\n"
    "    print('==> Cloudflare Access protects %s' % host)\n";

static void cf_install(sbuf *b, const hw *h)
{
    sb_add(b, "if ! command -v cloudflared >/dev/null 2>&1; then\n  say \"installing cloudflared\"\n");
    if (!strcmp(h->pm, "apt-get"))
        sb_add(b, "  mkdir -p --mode=0755 /usr/share/keyrings\n  curl -fsSL https://pkg.cloudflare.com/cloudflare-main.gpg -o /usr/share/keyrings/cloudflare-main.gpg\n"
                  "  echo 'deb [signed-by=/usr/share/keyrings/cloudflare-main.gpg] https://pkg.cloudflare.com/cloudflared any main' > /etc/apt/sources.list.d/cloudflared.list\n"
                  "  DEBIAN_FRONTEND=noninteractive apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q cloudflared\n");
    else if (!strcmp(h->pm, "dnf"))
        sb_add(b, "  curl -fsSL https://pkg.cloudflare.com/cloudflared.repo -o /etc/yum.repos.d/cloudflared.repo\n  dnf install -y cloudflared\n");
    else if (!strcmp(h->pm, "pacman"))
        sb_add(b, "  pacman -Syu --needed --noconfirm cloudflared\n");
    else
        sb_add(b, "  a=$(uname -m); case \"$a\" in x86_64) a=amd64 ;; aarch64) a=arm64 ;; esac\n"
                  "  curl -fsSL -o \"$S/rel-cf.json\" https://api.github.com/repos/cloudflare/cloudflared/releases/latest\n"
                  "  want=$(python3 -c 'import json,sys,re; b=json.load(open(sys.argv[1]))[\"body\"]; m=re.search(r\"^cloudflared-linux-\" + sys.argv[2] + r\": ([0-9a-f]{64})\", b, re.M); print(m.group(1) if m else \"\")' \"$S/rel-cf.json\" \"$a\")\n"
                  "  [ -n \"$want\" ] || fail \"no checksum for cloudflared-linux-$a in the release notes\"\n"
                  "  curl -fsSL -o \"$S/cloudflared\" \"https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-$a\"\n"
                  "  [ \"$(sha256sum \"$S/cloudflared\" | cut -d' ' -f1)\" = \"$want\" ] || fail \"cloudflared checksum does not match\"\n"
                  "  install -m 755 \"$S/cloudflared\" /usr/local/bin/cloudflared\n");
    sb_add(b, "fi\ncommand -v cloudflared >/dev/null 2>&1 || fail \"cloudflared did not install\"\nsay \"$(cloudflared --version 2>&1 | head -n1)\"\n");
}

static void zone_of(const cfg *c, char *out, size_t cap)
{
    const char *z = cfg_get(c, F_CF_ZONE);
    if (*z) {
        snprintf(out, cap, "%s", z);
        return;
    }
    const char *host = cfg_get(c, F_CF_HOST), *last = strrchr(host, '.'), *p = host, *prev = host;
    if (!last) {
        snprintf(out, cap, "%s", host);
        return;
    }
    for (const char *q = host; q < last; q++)
        if (*q == '.') prev = p, p = q + 1;
    (void)prev;
    snprintf(out, cap, "%s", p);
}

void access_tasks(const cfg *c, const hw *h, const char *prefix, const char *ru, task_list *out)
{
    if (!cfg_on(c, F_BOT)) return;
    int sys = !cfg_user_units(c), l = cfg_int(c, F_LOGIN), a = cfg_int(c, F_ACCESS);
    char err[200], tmp[VAL_CAP * 2];
    task *t;
    if (exposure_check(c, err, sizeof(err))) {
        if ((t = task_add(out, "refused", "Refused: unsafe dashboard setup", 0))) {
            sb_addf(&t->script, "echo \"ERROR: %s\" >&2\nexit 1\n", err);
            sb_addf(&t->does, "stop: %s\n", err);
        }
        return;
    }
    if (l == L_SSO && (t = task_add(out, "oauth2-proxy", "Single sign-on (oauth2-proxy)", sys))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "a=$(uname -m); case \"$a\" in x86_64) a=amd64 ;; aarch64) a=arm64 ;; esac\nV=" OAUTH2_VERSION "\nf=\"oauth2-proxy-$V.linux-$a\"\n"
                           "if [ ! -x \"$P/bin/oauth2-proxy\" ] || ! \"$P/bin/oauth2-proxy\" --version 2>&1 | grep -q \"$V\"; then\n"
                           "  say \"downloading oauth2-proxy $V\"\n"
                           "  curl -fsSL --retry 3 -o \"$S/$f.tar.gz\" \"https://github.com/oauth2-proxy/oauth2-proxy/releases/download/$V/$f.tar.gz\"\n"
                           "  curl -fsSL --retry 3 -o \"$S/$f.sha\" \"https://github.com/oauth2-proxy/oauth2-proxy/releases/download/$V/$f.tar.gz-sha256sum.txt\"\n"
                           "  [ \"$(cut -d' ' -f1 \"$S/$f.sha\")\" = \"$(sha256sum \"$S/$f.tar.gz\" | cut -d' ' -f1)\" ] || fail \"oauth2-proxy checksum does not match\"\n"
                           "  say \"checksum ok\"\n  tar -xzf \"$S/$f.tar.gz\" -C \"$S\"\n  mkdir -p \"$P/bin\"\n  install -m 755 \"$S/$f/oauth2-proxy\" \"$P/bin/oauth2-proxy\"\n  rm -rf \"$S/$f\" \"$S/$f.tar.gz\" \"$S/$f.sha\"\nfi\n"
                           "mkdir -p \"$P/proxy\"\numask 077\n"
                           "CS=$(sed -n 's/^cookie_secret = \"\\(.*\\)\"$/\\1/p' \"$P/proxy/oauth2-proxy.cfg\" 2>/dev/null | head -n1)\n"
                           "[ -n \"$CS\" ] || CS=$(python3 -c 'import os,base64; print(base64.urlsafe_b64encode(os.urandom(32)).decode())')\n");
        sbuf cfgtxt = {0};
        render_oauth2(c, "@CS@", &cfgtxt);
        sb_add(&t->script, "cat > \"$P/proxy/oauth2-proxy.cfg\" <<'CINDER_OAUTH_END'\n");
        sb_add(&t->script, cfgtxt.s);
        sb_add(&t->script, "CINDER_OAUTH_END\nsed -i \"s|@CS@|$CS|; s|@P@|$P|\" \"$P/proxy/oauth2-proxy.cfg\"\ncat > \"$P/proxy/emails.txt\" <<'CINDER_EMAILS_END'\n");
        sb_free(&cfgtxt);
        emails(c, &t->script);
        sb_add(&t->script, "CINDER_EMAILS_END\nchmod 600 \"$P/proxy/oauth2-proxy.cfg\" \"$P/proxy/emails.txt\"\n");
        if (sys) sb_add(&t->script, "chown -R \"$U\" \"$P/proxy\"\n");
        units_prelude(&t->script, c);
        sb_add(&t->script, "PYV=\n");
        task_unit(&t->script, c, "cinder-oauth2", "Cinder dashboard sign-in (oauth2-proxy)", "", "ExecStart=@P@/bin/oauth2-proxy --config @P@/proxy/oauth2-proxy.cfg\n", 1);
        sb_add(&t->script, "$SC daemon-reload\n$SC enable cinder-oauth2 >/dev/null 2>&1\n$SC restart cinder-oauth2 || fail \"oauth2-proxy did not start\"\nsay \"sign-in is up on 127.0.0.1:4180\"\n");
        origin(c, tmp, sizeof(tmp));
        sb_addf(&t->does, "install oauth2-proxy %s (sha256 checked) with %s sign-in, only the listed emails get in\n", OAUTH2_VERSION, cfg_int(c, F_SSO) == SSO_GOOGLE ? "Google" : cfg_int(c, F_SSO) == SSO_GITHUB ? "GitHub" : "OpenID Connect");
        sb_addf(&t->does, "register %s/oauth2/callback as the redirect URL in your OAuth app\n", tmp);
    }
    if ((t = task_add(out, "proxy", "Dashboard login proxy (Caddy)", sys))) {
        task_header(&t->script, c, prefix, ru);
        sb_add(&t->script, "command -v caddy >/dev/null 2>&1 || fail \"caddy is not installed\"\nmkdir -p \"$P/proxy\"\n");
        if (l == L_PASSWORD) {
            sb_add(&t->script, "DP=");
            shq(&t->script, cfg_get(c, F_DASH_PASS));
            sb_add(&t->script, "\nH=\nif [ -z \"$DP\" ]; then H=$(grep -o '\\$2[aby]\\$[^ ]*' \"$P/proxy/Caddyfile\" 2>/dev/null | head -n1); [ -n \"$H\" ] || fail \"there is no old dashboard password to keep, type a new one\"; say \"keeping the dashboard password\"; fi\n[ -n \"$H\" ] || H=$(printf '%s\\n' \"$DP\" | caddy hash-password 2>/dev/null | tail -n1)\n"
                               "case \"$H\" in '$2'*) ;; *) H=$(caddy hash-password --plaintext \"$DP\" | tail -n1) ;; esac\n"
                               "case \"$H\" in '$2'*) ;; *) fail \"caddy hash-password did not work\" ;; esac\n");
        }
        sbuf cf = {0};
        render_caddyfile(c, "@HASH@", &cf);
        sb_add(&t->script, "umask 077\ncat > \"$P/proxy/Caddyfile\" <<'CINDER_CADDY_END'\n");
        sb_add(&t->script, cf.s);
        sb_add(&t->script, "CINDER_CADDY_END\n");
        sb_free(&cf);
        if (l == L_PASSWORD) sb_add(&t->script, "python3 -c 'import sys; p=sys.argv[1]; s=open(p).read().replace(\"@HASH@\", sys.argv[2]); open(p,\"w\").write(s)' \"$P/proxy/Caddyfile\" \"$H\"\n");
        sb_add(&t->script, "chmod 600 \"$P/proxy/Caddyfile\"\n");
        if (sys) sb_add(&t->script, "chown -R \"$U\" \"$P/proxy\"\n");
        sb_add(&t->script, "WEB_KEY=dummy caddy validate --config \"$P/proxy/Caddyfile\" --adapter caddyfile >/dev/null 2>&1 || fail \"the generated Caddyfile does not validate\"\n");
        units_prelude(&t->script, c);
        sb_add(&t->script, "PYV=\n");
        task_unit(&t->script, c, "cinder-proxy", "Cinder dashboard login (Caddy)", "", "EnvironmentFile=@P@/cinder.env\nEnvironment=XDG_DATA_HOME=@P@/proxy/data\nEnvironment=XDG_CONFIG_HOME=@P@/proxy/config\nExecStart=/usr/bin/env caddy run --config @P@/proxy/Caddyfile --adapter caddyfile\n", a != A_LAN);
        sb_add(&t->script, "$SC daemon-reload\n$SC enable cinder-proxy >/dev/null 2>&1\n$SC restart cinder-proxy || fail \"the proxy did not start\"\n");
        if (a == A_LAN && sys)
            sb_addf(&t->script, "if command -v ufw >/dev/null 2>&1 && ufw status 2>/dev/null | grep -q active; then echo \"note: ufw is on, allow your LAN only: ufw allow from <your LAN>/24 to any port %s proto tcp\"; fi\n"
                                "if command -v firewall-cmd >/dev/null 2>&1 && firewall-cmd --state >/dev/null 2>&1; then echo \"note: firewalld is on, open port %s/tcp in the zone your LAN uses\"; fi\n",
                    cfg_get(c, F_PROXY_PORT), cfg_get(c, F_PROXY_PORT));
        public_url(c, tmp, sizeof(tmp));
        sb_addf(&t->does, "put Caddy in front of the dashboard at %s\n", tmp);
        static const char *ln[] = {"username and password (bcrypt hash)", "single sign-on", "Cloudflare Access (direct requests without it are refused)", "no login (localhost only)"};
        sb_addf(&t->does, "login: %s\n", ln[l >= 0 && l <= 3 ? l : 0]);
        if (a == A_LAN) sb_add(&t->does, "remind you to open the port for your LAN only\n");
    }
    if (a != A_TUNNEL) return;
    if ((t = task_add(out, "tunnel", "Cloudflare Tunnel", 1))) {
        task_header(&t->script, c, prefix, ru);
        cf_install(&t->script, h);
        int m = cfg_int(c, F_CF_METHOD);
        char zone[300];
        zone_of(c, zone, sizeof(zone));
        sb_add(&t->script, "mkdir -p \"$P/cloudflared\"\nchmod 700 \"$P/cloudflared\"\numask 077\n");
        if (m == CF_TOKEN) {
            sb_add(&t->script, "TT=");
            shq(&t->script, cfg_get(c, F_CF_TUNNEL_TOKEN));
            sb_add(&t->script, "\nif [ -n \"$TT\" ]; then printf 'TUNNEL_TOKEN=%s\\n' \"$TT\" > \"$P/cloudflared/tunnel.env\"; else [ -s \"$P/cloudflared/tunnel.env\" ] || fail \"there is no old tunnel token to keep, paste one\"; fi\n");
            sb_add(&t->does, "install cloudflared and run your tunnel with its token (kept in a mode 600 file)\n");
            sb_addf(&t->does, "you point the tunnel's public hostname %s at http://127.0.0.1:%s in the Cloudflare dashboard\n", cfg_get(c, F_CF_HOST), cfg_get(c, F_PROXY_PORT));
        }
        if (m == CF_API || l == L_CF_ACCESS) {
            sb_add(&t->script, "CF_API_TOKEN=");
            shq(&t->script, cfg_get(c, F_CF_API));
            sb_add(&t->script, "\nexport CF_API_TOKEN\ncat > \"$S/cf.py\" <<'CINDER_PY_END'\n");
            sb_add(&t->script, CF_API_PY);
            sb_add(&t->script, "CINDER_PY_END\n");
            const char *mode = m == CF_API ? (l == L_CF_ACCESS ? "both" : "api") : "access";
            sb_add(&t->script, "python3 \"$S/cf.py\" ");
            shq(&t->script, cfg_get(c, F_CF_HOST));
            sb_add(&t->script, " ");
            shq(&t->script, zone);
            sb_add(&t->script, " ");
            shq(&t->script, cfg_get(c, F_CF_NAME));
            sb_addf(&t->script, " %s %s ", cfg_get(c, F_PROXY_PORT), mode);
            shq(&t->script, cfg_get(c, F_EMAILS));
            sb_add(&t->script, " \"$P/cloudflared/tunnel.env\"\nrm -f \"$S/cf.py\"\n");
            if (m == CF_API) sb_addf(&t->does, "with your API token: make or reuse the tunnel %s, route %s to the dashboard and set its DNS record\n", cfg_get(c, F_CF_NAME), cfg_get(c, F_CF_HOST));
            if (l == L_CF_ACCESS) sb_addf(&t->does, "make or update a Cloudflare Access app for %s that only lets the listed emails in\n", cfg_get(c, F_CF_HOST));
        }
        if (m == CF_LOGIN) {
            sbuf ing = {0};
            render_cf_ingress(c, &ing);
            sb_add(&t->script, "N=");
            shq(&t->script, cfg_get(c, F_CF_NAME));
            sb_add(&t->script, "\nHN=");
            shq(&t->script, cfg_get(c, F_CF_HOST));
            sb_add(&t->script, "\nC=\"$P/cloudflared/cert.pem\"\n"
                               "if [ ! -s \"$C\" ]; then\n  say \"open the link below in your browser and pick the domain\"\n  cloudflared tunnel login 2>&1 | grep -v '^$'\n  [ -s \"$HOME/.cloudflared/cert.pem\" ] || fail \"the browser login did not finish\"\n  cp \"$HOME/.cloudflared/cert.pem\" \"$C\"\nfi\n"
                               "TID=$(cloudflared --origincert \"$C\" tunnel list -o json -n \"$N\" 2>/dev/null | python3 -c 'import json,sys; d=json.load(sys.stdin) or []; print(d[0][\"id\"] if d else \"\")')\n"
                               "if [ -z \"$TID\" ]; then cloudflared --origincert \"$C\" tunnel create --credentials-file \"$P/cloudflared/new.json\" \"$N\"; TID=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))[\"TunnelID\"])' \"$P/cloudflared/new.json\"); mv \"$P/cloudflared/new.json\" \"$P/cloudflared/$TID.json\"; fi\n"
                               "[ -s \"$P/cloudflared/$TID.json\" ] || fail \"the tunnel $N exists but its credentials file is not in $P/cloudflared, delete the tunnel or copy $TID.json there\"\n"
                               "cloudflared --origincert \"$C\" tunnel route dns --overwrite-dns \"$N\" \"$HN\"\n"
                               "cat > \"$P/cloudflared/config.yml\" <<'CINDER_CF_END'\n");
            sb_add(&t->script, ing.s);
            sb_add(&t->script, "CINDER_CF_END\nsed -i \"s|@TID@|$TID|g; s|@P@|$P|g\" \"$P/cloudflared/config.yml\"\n");
            sb_free(&ing);
            sb_addf(&t->does, "log in with cloudflared (it prints a link for your browser), make or reuse the tunnel %s and route %s to it\n", cfg_get(c, F_CF_NAME), cfg_get(c, F_CF_HOST));
        }
        sb_add(&t->script, "chmod 600 \"$P\"/cloudflared/* 2>/dev/null || true\n");
        if (sys) sb_add(&t->script, "chown -R \"$U\" \"$P/cloudflared\"\n");
        units_prelude(&t->script, c);
        sb_add(&t->script, "PYV=\n");
        if (m == CF_LOGIN) task_unit(&t->script, c, "cinder-tunnel", "Cinder Cloudflare Tunnel", "cinder-proxy.service", "ExecStart=/usr/bin/env cloudflared --no-autoupdate --config @P@/cloudflared/config.yml tunnel run\n", 1);
        else task_unit(&t->script, c, "cinder-tunnel", "Cinder Cloudflare Tunnel", "cinder-proxy.service", "EnvironmentFile=@P@/cloudflared/tunnel.env\nExecStart=/usr/bin/env cloudflared --no-autoupdate tunnel run\n", 1);
        sb_add(&t->script, "$SC daemon-reload\n$SC enable cinder-tunnel >/dev/null 2>&1\n$SC restart cinder-tunnel || fail \"cloudflared did not start\"\nsay \"tunnel started\"\n");
        sb_add(&t->does, "run it as the cinder-tunnel service\n");
    }
}

void access_verify(const cfg *c, sbuf *b)
{
    if (!cfg_on(c, F_BOT)) return;
    int a = cfg_int(c, F_ACCESS), l = cfg_int(c, F_LOGIN);
    char url[VAL_CAP + 64];
    public_url(c, url, sizeof(url));
    const char *local = a == A_TUNNEL ? "" : url;
    char lu[VAL_CAP + 64];
    if (a == A_TUNNEL) snprintf(lu, sizeof(lu), "http://127.0.0.1:%s/cinder/", cfg_get(c, F_PROXY_PORT));
    else snprintf(lu, sizeof(lu), "%s", local);
    sb_add(b, "LU=");
    shq(b, lu);
    sb_add(b, "\ncode=$(curl -sk -o /dev/null -w '%{http_code}' \"$LU\" 2>/dev/null)\n");
    if (l == L_PASSWORD) {
        sb_add(b, "if [ \"$code\" = 401 ]; then ok login-page \"the dashboard asks for a login\"; else bad login-page \"proxy answered $code instead of 401: $J -u cinder-proxy -n 50\"; fi\nDU=");
        shq(b, cfg_get(c, F_DASH_USER));
        sb_add(b, "\nDP=");
        shq(b, cfg_get(c, F_DASH_PASS));
        sb_add(b, "\nif [ -n \"$DP\" ]; then code=$(printf 'user = \"%s:%s\"\\n' \"$DU\" \"$DP\" | curl -sk -o /dev/null -w '%{http_code}' -K - \"$LU\" 2>/dev/null)\n"
                  "if [ \"$code\" = 200 ]; then ok dashboard \"logging in works\"; else bad dashboard \"logged in but got $code: check that the bot runs and WEB_KEY is in cinder.env, then $J -u cinder-bot -n 50\"; fi; fi\n");
    } else if (l == L_SSO)
        sb_add(b, "case \"$code\" in 302|401|403) ok login-page \"strangers get sent to sign in ($code)\" ;; *) bad login-page \"expected a redirect to sign in, got $code: $J -u cinder-oauth2 -n 50\" ;; esac\n"
                  "if curl -fsS -m 5 http://127.0.0.1:4180/ping >/dev/null 2>&1; then ok sign-in \"oauth2-proxy answers\"; else bad sign-in \"oauth2-proxy is not answering: $J -u cinder-oauth2 -n 50\"; fi\n");
    else if (l == L_CF_ACCESS)
        sb_add(b, "if [ \"$code\" = 403 ]; then ok direct \"requests that skip Cloudflare Access are refused\"; else bad direct \"a request without Access got $code: $J -u cinder-proxy -n 50\"; fi\n");
    else
        sb_add(b, "if [ \"$code\" = 200 ]; then ok dashboard \"answers on localhost (no login, as picked)\"; else bad dashboard \"got $code: $J -u cinder-bot -n 50\"; fi\n");
    if (a == A_TUNNEL) {
        sb_add(b, "if $SC is-active --quiet cinder-tunnel; then ok tunnel \"cloudflared is running\"; else bad tunnel \"cloudflared is not running: $J -u cinder-tunnel -n 50\"; fi\n"
                  "if $J -u cinder-tunnel --since '-30min' --no-pager 2>/dev/null | grep -qi 'registered tunnel connection'; then ok tunnel-link \"connected to Cloudflare\"; else bad tunnel-link \"no tunnel connection seen yet: $J -u cinder-tunnel -n 50\"; fi\nPU=");
        shq(b, url);
        sb_add(b, "\npc=$(curl -s -o /dev/null -m 20 -w '%{http_code}' \"$PU\" 2>/dev/null)\n"
                  "case \"$pc\" in 200) bad public \"$PU answered without a login, check the setup now\" ;; 302|401|403) ok public \"$PU is up and asks for a login\" ;; 530|502|000) bad public \"$PU is not reachable yet ($pc), DNS can take a few minutes\" ;; *) bad public \"$PU answered $pc\" ;; esac\n");
    }
}
