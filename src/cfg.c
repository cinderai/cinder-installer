#define _DEFAULT_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "core.h"

int cfg_test_mode;

static int is_remote(const cfg *c) { return cfg_int(c, F_TARGET) == 1; }
static int remote_key(const cfg *c) { return is_remote(c) && cfg_int(c, F_AUTH) == 0; }
static int remote_pass(const cfg *c) { return is_remote(c) && cfg_int(c, F_AUTH) == 1; }
static int in_container(const cfg *c) { return cfg_int(c, F_TARGET) == 2; }
static int sys_units(const cfg *c) { return cfg_int(c, F_UNITS) == 0; }
static int bot_on(const cfg *c) { return cfg_on(c, F_BOT); }
static int bot_local(const cfg *c) { return bot_on(c) && cfg_int(c, F_BOT_SRC) == 2; }
static int ui_local(const cfg *c) { return bot_on(c) && cfg_int(c, F_UI_SRC) == 1; }
static int any_github(const cfg *c) { return (bot_on(c) && (cfg_int(c, F_BOT_SRC) != 2 || cfg_int(c, F_UI_SRC) == 0)) || cfg_on(c, F_BROWSER); }
static int dave_path(const cfg *c) { return bot_on(c) && cfg_int(c, F_DAVE) == 1; }
static int dave_on(const cfg *c) { return bot_on(c); }
static int browser_on(const cfg *c) { return bot_on(c) && cfg_on(c, F_BROWSER); }
static int helper_key(const cfg *c) { return api_key_shown(c, PK_HELPER); }
static int chat_key(const cfg *c) { return api_key_shown(c, PK_CHAT); }
static int vision_key(const cfg *c) { return api_key_shown(c, PK_VISION); }
static int media_key(const cfg *c, int kind)
{
    if (!bot_on(c) || !api_hosted(c, kind)) return 0;
    const provider *p = provider_by_id(cfg_providers, cfg_get(c, F_AP_CHAT + kind));
    return p && strcmp(p->key, "none");
}
static int stt_key(const cfg *c) { return media_key(c, PK_STT); }
static int tts_key(const cfg *c) { return media_key(c, PK_TTS); }
static int image_key(const cfg *c) { return media_key(c, PK_IMAGE); }
static int tts_voice(const cfg *c) { return bot_on(c) && api_hosted(c, PK_TTS); }
static int sudoers_shown(const cfg *c) { return bot_on(c) && sys_units(c) && cfg_on(c, F_DESKTOP); }
static int talk_channels_shown(const cfg *c) { return bot_on(c) && cfg_int(c, F_TALK_WHERE) == 1; }
static int acc(const cfg *c) { return bot_on(c); }
static int lan_shown(const cfg *c) { return bot_on(c) && cfg_int(c, F_ACCESS) == A_LAN; }
static int https_shown(const cfg *c) { return lan_shown(c); }
static int cert_shown(const cfg *c) { return lan_shown(c) && cfg_int(c, F_HTTPS) == H_OWN; }
static int login(const cfg *c) { return bot_on(c) ? cfg_int(c, F_LOGIN) : -1; }
static int pass_shown(const cfg *c) { return login(c) == L_PASSWORD; }
static int user_shown(const cfg *c) { return bot_on(c); }
static int sso_shown(const cfg *c) { return login(c) == L_SSO; }
static int issuer_shown(const cfg *c) { return sso_shown(c) && cfg_int(c, F_SSO) == SSO_OIDC; }
static int emails_shown(const cfg *c) { return login(c) == L_SSO || login(c) == L_CF_ACCESS; }
static int tunnel(const cfg *c) { return bot_on(c) && cfg_int(c, F_ACCESS) == A_TUNNEL; }
static int cf_tok(const cfg *c) { return tunnel(c) && cfg_int(c, F_CF_METHOD) == CF_TOKEN; }
static int cf_api(const cfg *c) { return tunnel(c) && (cfg_int(c, F_CF_METHOD) == CF_API || login(c) == L_CF_ACCESS); }
static int cf_name(const cfg *c) { return tunnel(c) && cfg_int(c, F_CF_METHOD) != CF_TOKEN; }
static int cf_zone(const cfg *c) { return tunnel(c) && cfg_int(c, F_CF_METHOD) == CF_API; }
static int hidden(const cfg *c) { return 0; }
static int found_old(const cfg *c) { return cfg_found(c); }
static int on_host(const cfg *c) { return !in_container(c); }
static int amd_profile(const cfg *c) { return cfg_int(c, F_PROFILE) == P_AMD && !cfg_on(c, F_ROCM); }
static int au_shown(const cfg *c) { return cfg_on(c, F_BOT); }
static int au_on(const cfg *c) { return cfg_on(c, F_BOT) && cfg_on(c, F_AUTO_UPDATE); }
static int ch_split(const cfg *c) { return !cfg_on(c, F_CH_SAME); }
static int ch_bot(const cfg *c) { return ch_split(c) && channel_used(c, CP_BOT); }
static int ch_ui(const cfg *c) { return ch_split(c) && channel_used(c, CP_UI); }
static int ch_browser(const cfg *c) { return ch_split(c) && channel_used(c, CP_BROWSER); }

const char *STEP_NAMES[S_COUNT] = {"Welcome", "Target", "What to install", "Models", "Settings", "Access", "Channel", "Review", "Install", "Verify", "Done"};

#define CH_CHOICES "Stable (main)|Beta|Dev"
#define MODEL_CHOICES "Download our default|Point to a path|Choose from the preset list|Use an API provider"

const field FIELDS[F_COUNT] = {
    [F_TARGET] = {"target", "Install on", "Pick where Cinder should live. Over SSH, everything runs on the other machine through one shared connection. The container option runs her with Docker or Podman on this machine.", "0", K_CHOICE, S_TARGET, "This machine|Another machine over SSH|A container on this machine (Docker or Podman)", NULL},
    [F_HOST] = {"host", "SSH host", "Hostname or address of the other machine, like cinder-host.example or 192.0.2.10.", "", K_TEXT, S_TARGET, NULL, is_remote},
    [F_PORT] = {"port", "SSH port", "Usually 22.", "22", K_INT, S_TARGET, NULL, is_remote},
    [F_USER] = {"user", "SSH user", "The account to log in as. It needs sudo for system packages.", "", K_TEXT, S_TARGET, NULL, is_remote},
    [F_AUTH] = {"auth", "Log in with", "A key file (or your ssh agent) is best. A password is asked once and only kept in memory.", "0", K_CHOICE, S_TARGET, "Key file or ssh agent|Password", is_remote},
    [F_KEY] = {"key", "Key file", "Path to the private key on this machine. Leave empty to use your ssh agent or ~/.ssh/config.", "", K_TEXT, S_TARGET, NULL, remote_key},
    [F_SSH_PASS] = {"ssh_pass", "SSH password", "Only used to open the connection, never saved or logged.", "", K_SECRET, S_TARGET, NULL, remote_pass},
    [F_SUDO_PASS] = {"sudo_pass", "sudo password", "Leave empty if sudo needs no password or you log in as root. Never saved or logged.", "", K_SECRET, S_TARGET, NULL, NULL},
    [F_ENGINE] = {"engine", "Container engine", "Automatic takes Docker when it is there, Podman otherwise.", "0", K_CHOICE, S_TARGET, "Automatic|Docker|Podman", in_container},
    [F_FOUND] = {"found", "Cinder already here", "", "", K_TEXT, S_TARGET, NULL, hidden},
    [F_EXISTING] = {"existing", "What to do with it", "Update keeps cinder.env, the logins and every key exactly as they are and only brings in the newest version of each part. Change settings walks through the steps again: the tokens and keys you leave empty stay the same, and settings the installer does not know are kept too.", "0", K_CHOICE, S_TARGET, "Update it, keep every setting|Change its settings", found_old},
    [F_PROFILE] = {"profile", "Hardware profile", "Picked from what the check found, change it if you like. Every part works in every profile, only the speed changes.", "0", K_CHOICE, S_TARGET, "NVIDIA GPU (CUDA)|No GPU (CPU only)|AMD GPU (ROCm or Vulkan)|Intel GPU (Vulkan)", NULL},
    [F_RAM] = {"ram", "RAM", "", "0", K_INT, S_TARGET, NULL, hidden},
    [F_VRAM] = {"vram", "VRAM", "", "0", K_INT, S_TARGET, NULL, hidden},
    [F_ROCM] = {"rocm", "ROCm found", "", "0", K_BOOL, S_TARGET, NULL, hidden},
    [F_VULKAN] = {"vulkan", "Vulkan found", "", "0", K_BOOL, S_TARGET, NULL, hidden},
    [F_ROCM_INSTALL] = {"rocm_install", "Install AMD's ROCm for this card", "ROCm is AMD's compute stack. With it, chat, vision and pictures run on the card through ROCm, which is usually faster than Vulkan. The installer uses AMD's amdgpu-install on Ubuntu, Debian, RHEL and SUSE, or the distro packages on Fedora and Arch. It does not replace your kernel driver (no DKMS), but it is a big download (several GB). If the card is not supported or the install fails, everything stays on Vulkan.", "0", K_BOOL, S_TARGET, NULL, amd_profile},
    [F_LLM_BE] = {"llm_be", "Chat and vision run on", "Automatic picks CUDA on NVIDIA, ROCm on AMD cards that have the ROCm driver, Vulkan on other AMD and Intel GPUs, and the CPU otherwise.", "0", K_CHOICE, S_TARGET, "Automatic|CUDA|ROCm|Vulkan|CPU", NULL},
    [F_STT_BE] = {"stt_be", "Speech to text runs on", "Automatic: faster-whisper on CUDA for NVIDIA, whisper.cpp on Vulkan for AMD and Intel, faster-whisper int8 on the CPU otherwise.", "0", K_CHOICE, S_TARGET, "Automatic|GPU|CPU", NULL},
    [F_IMG_BE] = {"img_be", "Pictures run on", "Automatic: Cinder's own picture server on CUDA for NVIDIA, stable-diffusion.cpp on ROCm or Vulkan for AMD and Intel, stable-diffusion.cpp on the CPU otherwise.", "0", K_CHOICE, S_TARGET, "Automatic|GPU|CPU", NULL},
    [F_PREFIX] = {"prefix", "Install folder", "Everything Cinder uses goes in here: the bot, models, venvs and her data. ~/ means the target user's home.", "/srv/cinder", K_TEXT, S_WHAT, NULL, NULL},
    [F_UNITS] = {"units", "Run as", "System services start at boot under their own user. User services run as you (lingering is turned on so they survive logout).", "0", K_CHOICE, S_WHAT, "System services (needs sudo)|User services (systemctl --user)", NULL},
    [F_SVC_USER] = {"svc_user", "Service user", "Linux account the bot and services run as. It is created if missing, with no login shell. Her desktop gets its own account, cinder.", "cinder-bot", K_TEXT, S_WHAT, NULL, sys_units},
    [F_BOT] = {"bot", "Cinder bot", "The bot itself (C#). Without it the rest is just a model server.", "1", K_BOOL, S_WHAT, NULL, NULL},
    [F_BOT_SRC] = {"bot_src", "Get the bot from", "The GitHub release is a ready self-contained build, no .NET needed. Building from source installs the .NET 10 SDK into the install folder.", "0", K_CHOICE, S_WHAT, "GitHub release (no .NET needed)|Build from source (.NET 10 SDK)|Folder or tarball on this machine", bot_on},
    [F_BOT_PATH] = {"bot_path", "Bot folder or tarball", "A publish folder with the cinder binary, a source checkout, or a .tar.gz of either. Over SSH it gets copied across.", "", K_TEXT, S_WHAT, NULL, bot_local},
    [F_UI_SRC] = {"ui_src", "Get cinder-ui from", "cinder-ui has the dashboard files, her persona and the speech and picture services. The bot needs it.", "0", K_CHOICE, S_WHAT, "GitHub (the branch of the channel you pick)|Folder or tarball on this machine", bot_on},
    [F_UI_PATH] = {"ui_path", "cinder-ui folder or tarball", "A cinder-ui checkout or a .tar.gz of one.", "", K_TEXT, S_WHAT, NULL, ui_local},
    [F_GH_TOKEN] = {"gh_token", "GitHub token (optional)", "Downloads work without one. Only fill this in if a download asks for a login, for example a private fork. Never saved or logged.", "", K_SECRET, S_WHAT, NULL, any_github},
    [F_DAVE] = {"dave", "Voice encryption (libdave)", "Discord voice needs libdave. The download is Discord's own build (1.2.1, the version Cinder is tested with).", "0", K_CHOICE, S_WHAT, "Download libdave 1.2.1|Use a libdave.so I already have|Skip it (no voice calls)", dave_on},
    [F_DAVE_PATH] = {"dave_path", "libdave.so path", "Path on the target machine.", "", K_TEXT, S_WHAT, NULL, dave_path},
    [F_OLLAMA] = {"ollama", "Local LLM (Ollama)", "Runs her chat and vision models with Ollama: CUDA, ROCm, Vulkan or the CPU, whatever this machine has. Installed with Ollama's own script if it is missing.", "1", K_BOOL, S_WHAT, NULL, NULL},
    [F_STT] = {"stt", "Speech to text (Whisper)", "Lets her hear people in voice calls. faster-whisper on NVIDIA, whisper.cpp on AMD and Intel GPUs, a small int8 model on the CPU.", "1", K_BOOL, S_WHAT, NULL, NULL},
    [F_TTS] = {"tts", "Text to speech (Piper)", "Her voice in calls. Runs on the CPU, small download.", "1", K_BOOL, S_WHAT, NULL, NULL},
    [F_IMAGE] = {"image", "Picture generation", "Lets her draw. Cinder's own picture server on NVIDIA, stable-diffusion.cpp on AMD, Intel and the CPU (a small turbo model there, about a minute per picture on a CPU).", "1", K_BOOL, S_WHAT, NULL, NULL},
    [F_BROWSER] = {"browser", "Browser extension", "cinder-browser, a Brave extension so she can browse properly. You load it into Brave yourself after the install.", "0", K_BOOL, S_WHAT, NULL, bot_on},
    [F_DESKTOP] = {"desktop", "Her desktop", "Her own XFCE session on a virtual display (:2) plus the tools she uses on it (xdotool, wmctrl, tesseract, ffmpeg). Needs XFCE on the machine.", "0", K_BOOL, S_WHAT, NULL, NULL},
    [F_AVATAR] = {"avatar", "Her avatar", "The animated picture of her on the dashboard, also used as a stream overlay. It is only a web page, so it works on a server without a screen.", "1", K_BOOL, S_WHAT, NULL, bot_on},
    [F_VNC] = {"vnc", "Add a VNC server", "", "0", K_BOOL, S_TARGET, NULL, hidden},
    [F_SUDOERS] = {"sudoers", "Let the bot start her desktop apps (sudo rule)", "The bot starts her terminal, desktop and game apps in her own cinder account with sudo -n systemd-run. This adds a sudo rule so the service user can run systemd-run, systemctl and install as root without a password. That is close to full root for that account, so only turn it on if you want those tools.", "1", K_BOOL, S_WHAT, NULL, sudoers_shown},
    [F_M_CHAT_MODE] = {"m_chat_mode", "Chat model", "", "0", K_CHOICE, S_MODELS, MODEL_CHOICES, hidden},
    [F_M_CHAT] = {"m_chat", "Chat model value", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_M_VISION_MODE] = {"m_vision_mode", "Vision model", "", "0", K_CHOICE, S_MODELS, MODEL_CHOICES, hidden},
    [F_M_VISION] = {"m_vision", "Vision model value", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_M_STT_MODE] = {"m_stt_mode", "Speech to text model", "", "0", K_CHOICE, S_MODELS, MODEL_CHOICES, hidden},
    [F_M_STT] = {"m_stt", "Speech to text value", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_M_TTS_MODE] = {"m_tts_mode", "Voice", "", "0", K_CHOICE, S_MODELS, MODEL_CHOICES, hidden},
    [F_M_TTS] = {"m_tts", "Voice value", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_M_IMAGE_MODE] = {"m_image_mode", "Picture model", "", "0", K_CHOICE, S_MODELS, MODEL_CHOICES, hidden},
    [F_M_IMAGE] = {"m_image", "Picture model value", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_DISCORD_TOKEN] = {"discord_token", "Discord bot token", "From the Discord developer portal, Bot page, Reset Token. Never saved in the installer state or logs, only in the env file on the target (mode 600).", "", K_SECRET, S_CONFIG, NULL, bot_on},
    [F_OWNER_ID] = {"owner_id", "Your Discord user id", "Right click yourself in Discord with developer mode on, Copy User ID. Empty = whoever owns the bot application.", "", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_GUILD_ID] = {"guild_id", "Server (guild) id", "The one server she answers in. Right click the server icon, Copy Server ID.", "", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_BOT_NAME] = {"bot_name", "Her name", "What people call her. Used as the speech to text hint word so she hears her own name.", "Cinder", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_OWNER_NAME] = {"owner_name", "Your name", "What she calls you. If you leave it empty she calls her owner ned.", "", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_TIMEZONE] = {"timezone", "Her time zone", "Like Europe/Berlin. Filled in from the machine, empty leaves it at America/Chicago.", "", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_TALK_WHERE] = {"talk_where", "Where she talks", "Everywhere in her server, or only in the channels you list. In the other channels she doesn't read or remember anything.", "0", K_CHOICE, S_CONFIG, "Everywhere|Only some channels", bot_on},
    [F_TALK_CHANNELS] = {"talk_channels", "Her channels", "Channel ids separated by commas. A category id covers every channel in it. Right click a channel with developer mode on, Copy Channel ID.", "", K_TEXT, S_CONFIG, NULL, talk_channels_shown},
    [F_TOOLS] = {"tools", "Tools she may use", "Everything keeps all of them. Safe only turns off commands, her desktop, games, messaging and changing her own profile. No tools leaves her chatting and nothing else.", "0", K_CHOICE, S_CONFIG, "Everything|Safe only|No tools", bot_on},
    [F_PERSONA] = {"persona", "Persona file (optional)", "Your own persona.md on this machine, copied over the default one. Empty keeps the stock persona.", "", K_TEXT, S_CONFIG, NULL, bot_on},
    [F_WEB_PORT] = {"web_port", "Bot web port", "Where the bot's own web server listens, always on 127.0.0.1. The login proxy sits in front of it.", "8088", K_INT, S_CONFIG, NULL, bot_on},
    [F_WEB_KEY] = {"web_key", "Dashboard key", "Shared secret between the proxy and the bot. Empty = keep the one from an earlier install, or make a random one.", "", K_SECRET, S_CONFIG, NULL, bot_on},
    [F_DEEPSEEK] = {"deepseek", "Helper API key", "From the helper provider's dashboard (for DeepSeek: platform.deepseek.com, API keys). Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, helper_key},
    [F_BRIDGE_PORT] = {"bridge_port", "Bridge port", "Websocket the browser extension connects to (ws://127.0.0.1:<port>).", "8000", K_INT, S_CONFIG, NULL, browser_on},
    [F_BRIDGE_TOKEN] = {"bridge_token", "Bridge token", "Put the same token in the extension's options. Empty = keep the one from an earlier install, or make a random one.", "", K_SECRET, S_CONFIG, NULL, browser_on},
    [F_REGEN] = {"regen", "Make new dashboard and bridge keys", "Off keeps the keys from an earlier install so nothing you set up breaks. On makes fresh ones (the extension then needs the new bridge token).", "0", K_BOOL, S_CONFIG, NULL, bot_on},
    [F_AP_CHAT] = {"ap_chat", "Chat provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AP_VISION] = {"ap_vision", "Vision provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AP_STT] = {"ap_stt", "Speech to text provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AP_TTS] = {"ap_tts", "Voice provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AP_IMAGE] = {"ap_image", "Picture provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AP_HELPER] = {"ap_helper", "Helper provider", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_CHAT] = {"au_chat", "Chat address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_VISION] = {"au_vision", "Vision address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_STT] = {"au_stt", "Speech to text address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_TTS] = {"au_tts", "Voice address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_IMAGE] = {"au_image", "Picture address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AU_HELPER] = {"au_helper", "Helper address", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_CHAT] = {"am_chat", "Chat model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_VISION] = {"am_vision", "Vision model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_STT] = {"am_stt", "Speech to text model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_TTS] = {"am_tts", "Voice model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_IMAGE] = {"am_image", "Picture model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AM_HELPER] = {"am_helper", "Helper model name", "", "", K_TEXT, S_MODELS, NULL, hidden},
    [F_AK_STT] = {"ak_stt", "Speech to text API key", "Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, stt_key},
    [F_AK_TTS] = {"ak_tts", "Voice API key", "Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, tts_key},
    [F_AK_IMAGE] = {"ak_image", "Picture API key", "Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, image_key},
    [F_AK_CHAT] = {"ak_chat", "Chat API key", "Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, chat_key},
    [F_AK_VISION] = {"ak_vision", "Vision API key", "Only needed when vision uses another provider or address than chat. Written only to cinder.env (mode 600), never saved by the installer or logged.", "", K_SECRET, S_MODELS, NULL, vision_key},
    [F_AV_TTS] = {"av_tts", "API voice", "The provider's voice name or id. OpenAI: nova, shimmer, alloy and so on (empty = nova). ElevenLabs: the voice id from your voice library. Her pitch and tempo chain still runs on top.", "", K_TEXT, S_MODELS, NULL, tts_voice},
    [F_ACCESS] = {"access", "How you reach the dashboard", "Cloudflare Tunnel gives you an https address from anywhere, with a login in front. Local network keeps it on your LAN. Only this machine never leaves the box (use an ssh tunnel from elsewhere).", "2", K_CHOICE, S_ACCESS, "Cloudflare Tunnel, with a login|Local network, with a login|Only this machine (localhost)", acc},
    [F_LOGIN] = {"login", "Login in front of it", "Username and password is simplest. Single sign-on lets you log in with Google, GitHub or any OpenID Connect provider (through oauth2-proxy). Cloudflare Access puts Cloudflare's own login (email code or your identity provider) in front, tunnel only. No login is only allowed on localhost.", "0", K_CHOICE, S_ACCESS, "Username and password|Single sign-on (OIDC)|Cloudflare Access|No login (localhost only)", acc},
    [F_LAN_IP] = {"lan_ip", "LAN address", "The address other machines on your network use for the target. Filled in from the machine check.", "", K_TEXT, S_ACCESS, NULL, lan_shown},
    [F_PROXY_PORT] = {"proxy_port", "Dashboard port", "Where the login proxy listens. Open http(s)://<address>:<this port>/cinder/ in a browser.", "8090", K_INT, S_ACCESS, NULL, acc},
    [F_HTTPS] = {"https", "HTTPS on the LAN", "Self-signed means your browser warns once and then it is encrypted. Your own certificate needs the cert and key files on the target.", "1", K_CHOICE, S_ACCESS, "Plain http|Self-signed HTTPS (Caddy makes it)|My own certificate", https_shown},
    [F_CERT] = {"cert", "Certificate file", "PEM certificate on the target.", "", K_TEXT, S_ACCESS, NULL, cert_shown},
    [F_CERT_KEY] = {"cert_key", "Key file", "PEM private key on the target.", "", K_TEXT, S_ACCESS, NULL, cert_shown},
    [F_DASH_USER] = {"dash_user", "Dashboard username", "The name the bot sees as the owner. With a password login it is also the login name.", "owner", K_TEXT, S_ACCESS, NULL, user_shown},
    [F_DASH_PASS] = {"dash_pass", "Dashboard password", "At least 8 characters. Stored only as a bcrypt hash in the proxy config.", "", K_SECRET, S_ACCESS, NULL, pass_shown},
    [F_SSO] = {"sso", "Sign-in provider", "Make an OAuth app with the provider and paste its client id and secret. Discord is not an OpenID Connect provider, so it needs a bridge like Authelia or Keycloak (pick Other).", "0", K_CHOICE, S_ACCESS, "Google|GitHub|Other OpenID Connect provider", sso_shown},
    [F_SSO_ISSUER] = {"sso_issuer", "Issuer URL", "The provider's issuer, for example https://auth.example.com.", "", K_TEXT, S_ACCESS, NULL, issuer_shown},
    [F_SSO_ID] = {"sso_id", "Client id", "From the OAuth app. The redirect URL to register is shown below.", "", K_TEXT, S_ACCESS, NULL, sso_shown},
    [F_SSO_SECRET] = {"sso_secret", "Client secret", "From the OAuth app. Written only to a mode 600 file on the target.", "", K_SECRET, S_ACCESS, NULL, sso_shown},
    [F_EMAILS] = {"emails", "Who may log in", "Email addresses, comma separated. Everyone else is turned away.", "", K_TEXT, S_ACCESS, NULL, emails_shown},
    [F_CF_HOST] = {"cf_host", "Public hostname", "The address you want, on a domain that is on your Cloudflare account, like cinder.example.com.", "", K_TEXT, S_ACCESS, NULL, tunnel},
    [F_CF_METHOD] = {"cf_method", "Set up the tunnel with", "Tunnel token: make the tunnel in the Cloudflare dashboard (Zero Trust, Networks, Tunnels), point its public hostname at http://127.0.0.1:<dashboard port> and paste the token. API token: the installer makes the tunnel, route and DNS record. Browser login: cloudflared prints a link, you approve it in your browser.", "0", K_CHOICE, S_ACCESS, "Tunnel token from the Cloudflare dashboard|API token (the installer creates everything)|Browser login (cloudflared tunnel login)", tunnel},
    [F_CF_TUNNEL_TOKEN] = {"cf_tunnel_token", "Tunnel token", "The long token from the tunnel's install page. Written only to a mode 600 file on the target.", "", K_SECRET, S_ACCESS, NULL, cf_tok},
    [F_CF_API] = {"cf_api", "Cloudflare API token", "Make one under My Profile, API Tokens with: Account > Cloudflare Tunnel > Edit, Zone > DNS > Edit (for that zone), and for Cloudflare Access also Account > Access: Apps and Policies > Edit. Never saved or logged.", "", K_SECRET, S_ACCESS, NULL, cf_api},
    [F_CF_ZONE] = {"cf_zone", "Zone (domain)", "The domain on Cloudflare. Empty = the last two parts of the hostname.", "", K_TEXT, S_ACCESS, NULL, cf_zone},
    [F_CF_NAME] = {"cf_name", "Tunnel name", "Name of the tunnel the installer creates or reuses.", "cinder", K_TEXT, S_ACCESS, NULL, cf_name},
    [F_CHANNEL] = {"channel", "Release channel", "Stable is the main branch, the build to run. Beta is for testing and should work. Dev is the newest code and may break. The bot and the extension come from that channel's release (beta and dev are GitHub prereleases), cinder-ui from that branch.", "0", K_CHOICE, S_CHANNEL, CH_CHOICES, NULL},
    [F_CH_SAME] = {"channel_same", "Same channel for every part", "Turn this off to pick a channel per part, for example a stable bot with the dev extension. Mixed channels can break when one part expects something only the newer one has.", "1", K_BOOL, S_CHANNEL, NULL, NULL},
    [F_CH_BOT] = {"channel_bot", "cinder (the bot)", "Which build of the bot. If that channel has no release yet, the installer builds its branch from source (.NET 10 SDK).", "0", K_CHOICE, S_CHANNEL, "Same as above|" CH_CHOICES, ch_bot},
    [F_CH_UI] = {"channel_ui", "cinder-ui", "Which branch of cinder-ui to download.", "0", K_CHOICE, S_CHANNEL, "Same as above|" CH_CHOICES, ch_ui},
    [F_CH_BROWSER] = {"channel_browser", "cinder-browser", "Which build of the extension. If that channel has no release yet, the installer takes its branch.", "0", K_CHOICE, S_CHANNEL, "Same as above|" CH_CHOICES, ch_browser},
    [F_CH_INSTALLER] = {"channel_installer", "This installer's prebuilt", "The channel to use for the prebuilt installer next time: Review and Done show it with the matching sh install.sh --prebuilt --channel command. It does not change the one running now.", "0", K_CHOICE, S_CHANNEL, "Same as above|" CH_CHOICES, ch_split},
    [F_AUTO_UPDATE] = {"auto_update", "Auto-update everything from these channels", "Checks for new versions of every part that is installed: the bot, cinder-ui, the browser extension and the GPU shims, each on its own channel. When something new lands it waits until she is idle (no voice call, no game holding the GPU, no training), snapshots every part it touches, swaps them in together, restarts her once and rolls all of them back if she does not come back up. Config, data, models, your persona and anything listed in update-ui-keep.txt are never overwritten. Beta and dev builds can break.", "0", K_BOOL, S_CHANNEL, NULL, au_shown},
    [F_AU_EVERY] = {"au_every", "Check every", "How often the updater looks for a new release.", "1", K_CHOICE, S_CHANNEL, "15 minutes|30 minutes|1 hour|3 hours", au_on},
};

const char *cfg_get(const cfg *c, int f) { return c->v[f]; }
int cfg_int(const cfg *c, int f) { return atoi(c->v[f]); }
int cfg_on(const cfg *c, int f) { return c->v[f][0] == '1'; }
void cfg_set(cfg *c, int f, const char *v) { snprintf(c->v[f], VAL_CAP, "%s", v ? v : ""); }
int cfg_remote(const cfg *c) { return is_remote(c); }
int cfg_container(const cfg *c) { return in_container(c); }
int cfg_found(const cfg *c) { return on_host(c) && cfg_get(c, F_FOUND)[0]; }
int cfg_updating(const cfg *c) { return cfg_found(c) && cfg_int(c, F_EXISTING) == 0; }
int cfg_cpu(const cfg *c) { return cfg_int(c, F_PROFILE) != P_NVIDIA; }

static int gpu_be(const cfg *c)
{
    switch (cfg_int(c, F_PROFILE)) {
    case P_NVIDIA: return B_CUDA;
    case P_AMD: return cfg_on(c, F_ROCM) || cfg_on(c, F_ROCM_INSTALL) ? B_ROCM : B_VULKAN;
    case P_INTEL: return B_VULKAN;
    }
    return B_CPU;
}

int be_llm(const cfg *c)
{
    static const int forced[] = {-1, B_CUDA, B_ROCM, B_VULKAN, B_CPU};
    int o = cfg_int(c, F_LLM_BE);
    if (o > 0 && o < 5) return forced[o];
    return gpu_be(c);
}

int be_stt(const cfg *c)
{
    int g = gpu_be(c), o = cfg_int(c, F_STT_BE);
    if (o == 2 || g == B_CPU) return B_CPU;
    return g == B_CUDA ? B_CUDA : B_VULKAN;
}

int be_img(const cfg *c)
{
    int g = gpu_be(c), o = cfg_int(c, F_IMG_BE);
    if (o == 2 || g == B_CPU) return B_CPU;
    return g;
}

const char *be_name(int be)
{
    static const char *n[] = {"CPU", "CUDA", "ROCm", "Vulkan"};
    return be >= 0 && be < 4 ? n[be] : "?";
}

const char *backend_note(const cfg *c, int kind, char *out, size_t cap)
{
    int b;
    switch (kind) {
    case MK_CHAT:
    case MK_VISION:
        b = be_llm(c);
        snprintf(out, cap, "Ollama on %s: %s", be_name(b), b == B_CPU ? "replies take 10 seconds to a minute, a smaller model is picked" : b == B_VULKAN ? "a few times faster than the CPU, model sized to the GPU" : "fast");
        break;
    case MK_STT:
        b = be_stt(c);
        snprintf(out, cap, "%s on %s: %s", b == B_VULKAN ? "whisper.cpp" : "faster-whisper", be_name(b), b == B_CPU ? "a second or two per sentence with the small default model" : "near instant");
        break;
    case MK_TTS: snprintf(out, cap, "Piper on the CPU in every profile: quick"); break;
    case MK_IMAGE:
        b = be_img(c);
        snprintf(out, cap, "%s on %s: %s", b == B_CUDA ? "Cinder's picture server" : "stable-diffusion.cpp", be_name(b), b == B_CPU ? "about a minute per picture with a small turbo model" : b == B_CUDA ? "10 to 30 seconds per picture, with her look references" : "10 seconds to a few minutes per picture depending on the GPU, no look references");
        break;
    default: out[0] = 0;
    }
    return out;
}
int cfg_user_units(const cfg *c) { return !sys_units(c); }
const char *cfg_run_user(const cfg *c) { return sys_units(c) ? cfg_get(c, F_SVC_USER) : ""; }
int field_shown(const cfg *c, int f) { return !FIELDS[f].shown || FIELDS[f].shown(c); }

void cfg_defaults(cfg *c)
{
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < F_COUNT; i++) cfg_set(c, i, FIELDS[i].def);
    const char *u = getenv("USER");
    if (u && *u) cfg_set(c, F_USER, u);
}

int cfg_find(const char *key)
{
    for (int i = 0; i < F_COUNT; i++)
        if (!strcmp(FIELDS[i].key, key)) return i;
    return -1;
}

int choice_count(const char *choices)
{
    if (!choices) return 0;
    int n = 1;
    for (const char *p = choices; *p; p++) n += *p == '|';
    return n;
}

const char *choice_at(const char *choices, int i, char *out, size_t cap)
{
    out[0] = 0;
    if (!choices) return out;
    const char *p = choices;
    while (i-- > 0) {
        p = strchr(p, '|');
        if (!p) return out;
        p++;
    }
    const char *e = strchr(p, '|');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n >= cap) n = cap - 1;
    memcpy(out, p, n);
    out[n] = 0;
    return out;
}

int choice_parse(const char *choices, const char *v)
{
    int n = choice_count(choices), hit = -1;
    size_t l = strlen(v);
    char item[200];
    if (!l) return -1;
    if (strspn(v, "0123456789") == l) return atoi(v) >= 1 && atoi(v) <= n ? atoi(v) - 1 : -1;
    for (int i = 0; i < n; i++) {
        choice_at(choices, i, item, sizeof(item));
        if (!strcasecmp(item, v)) return i;
        if (strncasecmp(item, v, l)) continue;
        if (hit >= 0) return -1;
        hit = i;
    }
    return hit;
}

int step_used(const cfg *c, int step)
{
    if (cfg_updating(c)) return step != S_WHAT && step != S_MODELS && step != S_CONFIG && step != S_ACCESS && step != S_CHANNEL;
    if (in_container(c)) return step != S_WHAT && step != S_ACCESS;
    return 1;
}

int step_from(const cfg *c, int step, int dir)
{
    do step += dir;
    while (step > S_WELCOME && step < S_DONE && !step_used(c, step));
    return step < S_WELCOME ? S_WELCOME : step > S_DONE ? S_DONE : step;
}

int envval_ok(const char *s)
{
    size_t n = strlen(s);
    if (n && (s[0] == ' ' || s[n - 1] == ' ')) return 0;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 32 || ch == 127 || ch == '"' || ch == '\'' || ch == '\\' || ch == '$' || ch == '`') return 0;
    }
    return 1;
}

int snowflake_ok(const char *s)
{
    size_t n = strlen(s);
    if (n < 15 || n > 21) return 0;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static int b64v(int ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '-' || ch == '+') return 62;
    if (ch == '_' || ch == '/') return 63;
    return -1;
}

int token_check(const char *tok, char *app_id, size_t cap)
{
    if (app_id && cap) app_id[0] = 0;
    const char *d1 = strchr(tok, '.');
    if (!d1) return 0;
    const char *d2 = strchr(d1 + 1, '.');
    if (!d2 || strchr(d2 + 1, '.')) return 0;
    size_t l1 = (size_t)(d1 - tok), l2 = (size_t)(d2 - d1 - 1), l3 = strlen(d2 + 1);
    if (l1 < 16 || l1 > 40 || l2 < 4 || l2 > 10 || l3 < 20 || l3 > 64) return 0;
    for (const char *p = tok; *p; p++)
        if (*p != '.' && b64v((unsigned char)*p) < 0) return 0;
    char id[48];
    size_t o = 0;
    int acc = 0, bits = 0;
    for (size_t i = 0; i < l1; i++) {
        acc = (acc << 6) | b64v((unsigned char)tok[i]);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o + 1 >= sizeof(id)) return 0;
            id[o++] = (char)((acc >> bits) & 255);
        }
    }
    id[o] = 0;
    if (!snowflake_ok(id)) return 0;
    if (app_id && cap) snprintf(app_id, cap, "%s", id);
    return 1;
}

void invite_url(const char *app_id, char *out, size_t cap)
{
    snprintf(out, cap, "https://discord.com/oauth2/authorize?client_id=%s&scope=bot%%20applications.commands&permissions=104188992", app_id);
}

static int user_ok(const char *s)
{
    if (!*s || strlen(s) > 32) return 0;
    if (!(islower((unsigned char)*s) || *s == '_')) return 0;
    for (; *s; s++)
        if (!(islower((unsigned char)*s) || isdigit((unsigned char)*s) || *s == '_' || *s == '-' || *s == '.')) return 0;
    return 1;
}

static int host_ok(const char *s)
{
    if (!*s || *s == '-' || strlen(s) > 253) return 0;
    for (; *s; s++)
        if (!(isalnum((unsigned char)*s) || *s == '.' || *s == '-' || *s == ':' || *s == '_' || *s == '[' || *s == ']')) return 0;
    return 1;
}

static int path_ok(const char *s)
{
    if (!(s[0] == '/' || (s[0] == '~' && s[1] == '/'))) return 0;
    if (strstr(s, "/../") || strstr(s, "/./")) return 0;
    for (; *s; s++)
        if (!(isalnum((unsigned char)*s) || strchr("/._-~+@", *s))) return 0;
    return 1;
}

static int port_ok(const char *s)
{
    if (!*s) return 0;
    for (const char *p = s; *p; p++)
        if (!isdigit((unsigned char)*p)) return 0;
    int n = atoi(s);
    return n > 0 && n < 65536;
}

int cfg_check(const cfg *c, int f, char *err, size_t cap)
{
    const char *v = c->v[f];
    err[0] = 0;
    if (!field_shown(c, f)) return 1;
    int req = !cfg_test_mode, old = cfg_found(c);
    switch (f) {
    case F_HOST:
        if (!host_ok(v)) snprintf(err, cap, "needs a hostname or address");
        break;
    case F_USER:
    case F_SVC_USER:
        if (!user_ok(v)) snprintf(err, cap, "lowercase letters, digits, _ - . only");
        break;
    case F_PORT:
    case F_WEB_PORT:
    case F_PROXY_PORT:
    case F_BRIDGE_PORT:
        if (!port_ok(v)) snprintf(err, cap, "needs a port number 1-65535");
        break;
    case F_KEY:
        if (*v && !cfg_test_mode && access(v, R_OK)) snprintf(err, cap, "cant read that key file");
        break;
    case F_SSH_PASS:
        if (req && !*v) snprintf(err, cap, "needs the password");
        break;
    case F_PREFIX:
        if (!path_ok(v)) snprintf(err, cap, "needs an absolute path (or ~/...) with no spaces");
        else if (!strcmp(v, "/") || !strcmp(v, "~/") || !strncmp(v, "/usr", 4) || !strncmp(v, "/etc", 4) || !strncmp(v, "/bin", 4)) snprintf(err, cap, "pick a folder of its own, not a system folder");
        break;
    case F_BOT_PATH:
    case F_UI_PATH:
    case F_DAVE_PATH:
        if (!*v) snprintf(err, cap, "needs a path");
        else if (!path_ok(v)) snprintf(err, cap, "needs an absolute path with no spaces");
        break;
    case F_PERSONA:
        if (*v && !path_ok(v)) snprintf(err, cap, "needs an absolute path with no spaces");
        else if (*v && !cfg_test_mode && access(v, R_OK)) snprintf(err, cap, "cant read that file");
        break;
    case F_AK_STT:
    case F_AK_CHAT:
    case F_AK_VISION:
    case F_AK_TTS:
    case F_AK_IMAGE:
        if (!envval_ok(v) || strchr(v, ' ')) snprintf(err, cap, "that doesnt look like an API key");
        break;
    case F_AV_TTS:
        if (!envval_ok(v) || strlen(v) > 64) snprintf(err, cap, "up to 64 plain characters");
        break;
    case F_GH_TOKEN:
    case F_CF_API:
    case F_CF_TUNNEL_TOKEN:
    case F_SSO_SECRET:
        if (!envval_ok(v) || strchr(v, ' ')) snprintf(err, cap, "that doesnt look like a token");
        else if (req && !*v && f != F_GH_TOKEN && !(old && f == F_CF_TUNNEL_TOKEN)) snprintf(err, cap, "needed for this setup");
        break;
    case F_SSO_ID:
        if (req && !*v) snprintf(err, cap, "needs the client id");
        else if (!envval_ok(v) || strchr(v, ' ')) snprintf(err, cap, "that doesnt look like a client id");
        break;
    case F_SSO_ISSUER:
        if (req && strncmp(v, "https://", 8)) snprintf(err, cap, "needs an https:// issuer URL");
        else if (!envval_ok(v) || strchr(v, ' ')) snprintf(err, cap, "that doesnt look like a URL");
        break;
    case F_EMAILS:
        if (req && !strchr(v, '@')) snprintf(err, cap, "add at least one email address");
        else {
            for (const char *p = v; *p; p++)
                if (!(isalnum((unsigned char)*p) || strchr("@.,_+- ", *p))) {
                    snprintf(err, cap, "only email addresses separated by commas");
                    break;
                }
        }
        break;
    case F_CF_HOST:
    case F_CF_ZONE:
        if (f == F_CF_ZONE && !*v) break;
        if (!host_ok(v) || !strchr(v, '.') || strchr(v, ':') || strchr(v, '_')) snprintf(err, cap, "needs a hostname like cinder.example.com");
        break;
    case F_CF_NAME:
        if (!user_ok(v)) snprintf(err, cap, "lowercase letters, digits, _ - . only");
        break;
    case F_LAN_IP:
        if (!host_ok(v) || strchr(v, '_')) snprintf(err, cap, "needs the machine's LAN address");
        break;
    case F_CERT:
    case F_CERT_KEY:
        if (!path_ok(v)) snprintf(err, cap, "needs an absolute path with no spaces");
        break;
    case F_LOGIN:
    case F_ACCESS:
        if (bot_on(c) && exposure_check(c, err, cap)) break;
        break;
    case F_DISCORD_TOKEN:
        if (!*v && req && !old) snprintf(err, cap, "needs the bot token");
        else if (*v && !token_check(v, NULL, 0)) snprintf(err, cap, "that doesnt look like a Discord bot token");
        break;
    case F_OWNER_ID:
        if (*v && !snowflake_ok(v)) snprintf(err, cap, "a Discord id is 17-20 digits");
        break;
    case F_GUILD_ID:
        if (!*v && req && !old) snprintf(err, cap, "needs the server id");
        else if (*v && !snowflake_ok(v)) snprintf(err, cap, "a Discord id is 17-20 digits");
        break;
    case F_BOT_NAME:
        if (!*v || strlen(v) > 32 || !envval_ok(v)) snprintf(err, cap, "1-32 plain characters");
        break;
    case F_OWNER_NAME:
        if (strlen(v) > 32 || !envval_ok(v)) snprintf(err, cap, "up to 32 plain characters");
        break;
    case F_TIMEZONE:
        if (strlen(v) > 40 || strspn(v, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+-/") != strlen(v)) snprintf(err, cap, "a name like Europe/Berlin");
        break;
    case F_TALK_CHANNELS:
        if (!channel_ids_ok(v)) snprintf(err, cap, "one or more Discord ids (17-20 digits) separated by commas");
        break;
    case F_DASH_USER:
        if (!user_ok(v)) snprintf(err, cap, "lowercase letters, digits, _ - . only");
        break;
    case F_DASH_PASS:
        if (!*v && req && !old) snprintf(err, cap, "needs a password");
        else if (*v && strlen(v) < 8) snprintf(err, cap, "at least 8 characters");
        else if (!envval_ok(v)) snprintf(err, cap, "no quotes, backslashes, $ or backticks");
        break;
    case F_WEB_KEY:
    case F_BRIDGE_TOKEN:
    case F_DEEPSEEK:
        if (!envval_ok(v) || strchr(v, ' ')) snprintf(err, cap, "no spaces, quotes, backslashes, $ or backticks");
        break;
    default:
        break;
    }
    if (!err[0] && FIELDS[f].kind == K_CHOICE) {
        int n = cfg_int(c, f);
        if (n < 0 || n >= choice_count(FIELDS[f].choices)) snprintf(err, cap, "pick one of the options");
    }
    return err[0] == 0;
}

int exposure_check(const cfg *c, char *err, size_t cap)
{
    int a = cfg_int(c, F_ACCESS), l = cfg_int(c, F_LOGIN);
    err[0] = 0;
    if (l == L_NONE && a != A_LOCAL) snprintf(err, cap, "no login is only allowed when the dashboard stays on this machine, pick a login");
    else if (l == L_CF_ACCESS && a != A_TUNNEL) snprintf(err, cap, "Cloudflare Access only works with the Cloudflare Tunnel");
    return err[0] != 0;
}

int exposure_warning(const cfg *c, char *out, size_t cap)
{
    int a = cfg_int(c, F_ACCESS), l = cfg_int(c, F_LOGIN);
    out[0] = 0;
    if (a == A_LOCAL && l == L_NONE) snprintf(out, cap, "No login: anything that can reach 127.0.0.1 on that machine (other accounts, other programs) can open her dashboard.");
    else if (a == A_LAN && cfg_int(c, F_HTTPS) == H_PLAIN && l == L_PASSWORD) snprintf(out, cap, "Plain http on the LAN: the password travels unencrypted. Self-signed HTTPS is one click.");
    else if (a == A_LAN && cfg_int(c, F_HTTPS) == H_PLAIN && l == L_SSO) snprintf(out, cap, "Most sign-in providers refuse plain http redirects outside localhost. Use HTTPS.");
    else if (a == A_TUNNEL && l == L_PASSWORD) snprintf(out, cap, "The dashboard will be on the internet behind a password. Single sign-on or Cloudflare Access is stronger.");
    return out[0] != 0;
}

int cfg_check_step(const cfg *c, int step, char *err, size_t cap, int *bad)
{
    for (int f = 0; f < F_COUNT; f++) {
        if (FIELDS[f].step != step) continue;
        char e[200];
        if (!cfg_check(c, f, e, sizeof(e))) {
            snprintf(err, cap, "%s: %s", FIELDS[f].label, e);
            if (bad) *bad = f;
            return 0;
        }
    }
    if (step == S_MODELS) {
        static const char *names[PK_COUNT] = {"Chat model", "Vision model", "Speech to text", "Voice", "Picture model", "Helper"};
        for (int k = 0; k < PK_COUNT; k++) {
            char e[300];
            if (!api_check(c, cfg_providers, k, e, sizeof(e))) {
                snprintf(err, cap, "%s: %s", names[k], e);
                if (bad) *bad = F_AP_CHAT + k;
                return 0;
            }
        }
        int oc = model_enabled(c, MK_CHAT) && !api_hosted(c, MK_CHAT), ov = model_enabled(c, MK_VISION) && !api_hosted(c, MK_VISION);
        if (oc && ov && (api_on(c, MK_CHAT) != api_on(c, MK_VISION) || (api_on(c, MK_CHAT) && strcmp(cfg_get(c, F_AU_CHAT), cfg_get(c, F_AU_VISION))))) {
            snprintf(err, cap, "Cinder uses one Ollama server for chat and vision: make both local, or both the same server");
            if (bad) *bad = F_AP_VISION;
            return 0;
        }
    }
    if (step == S_ACCESS && cfg_on(c, F_BOT)) {
        int a = cfg_int(c, F_WEB_PORT), b = cfg_int(c, F_PROXY_PORT), d = cfg_on(c, F_BROWSER) ? cfg_int(c, F_BRIDGE_PORT) : -1;
        if (a == b || a == d || b == d) {
            snprintf(err, cap, "the dashboard, proxy and bridge ports must all be different");
            if (bad) *bad = F_PROXY_PORT;
            return 0;
        }
    }
    return 1;
}

int cfg_save(const cfg *c, const char *path, int step, const char *done)
{
    sbuf b = {0};
    sb_addf(&b, "version=%s\nstep=%d\ndone=%s\n", APP_VERSION, step, done ? done : "");
    for (int i = 0; i < F_COUNT; i++) {
        if (FIELDS[i].kind == K_SECRET) continue;
        if (strchr(c->v[i], '\n')) continue;
        sb_addf(&b, "%s=%s\n", FIELDS[i].key, c->v[i]);
    }
    int r = write_file(path, b.s, 0600);
    sb_free(&b);
    return r;
}

int cfg_load(cfg *c, const char *path, int *step, char *done, size_t done_cap)
{
    sbuf b = {0};
    if (read_file(path, &b)) return -1;
    char *line = b.s;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = 0;
            const char *val = eq + 1;
            if (!strcmp(line, "step") && step) *step = atoi(val);
            else if (!strcmp(line, "done") && done) snprintf(done, done_cap, "%s", val);
            else {
                int f = cfg_find(line);
                if (f >= 0 && FIELDS[f].kind != K_SECRET) cfg_set(c, f, val);
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    sb_free(&b);
    return 0;
}


const char *resolve_prefix(const cfg *c, const char *home, char *out, size_t cap)
{
    const char *p = cfg_get(c, F_PREFIX);
    if (p[0] == '~' && p[1] == '/') snprintf(out, cap, "%s/%s", home && *home ? home : "/root", p + 2);
    else snprintf(out, cap, "%s", p);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == '/') out[--n] = 0;
    return out;
}

const char *ENV_CARRY = "DISCORD_TOKEN ALLOWED_GUILD_ID OWNER_ID DEEPSEEK_API_KEY LLM_API_KEY VISION_API_KEY HELPER_API_KEY WHISPER_API_KEY TTS_API_KEY IMAGE_API_KEY";
const char *ENV_MANAGED = "DISCORD_TOKEN ALLOWED_GUILD_ID OWNER_ID DEEPSEEK_API_KEY OLLAMA_URL LOCAL_MODEL VISION_MODEL LLM_PROVIDER LLM_BASE_URL LLM_API_KEY LLM_MODEL "
                          "VISION_PROVIDER VISION_BASE_URL VISION_API_KEY HELPER_PROVIDER HELPER_BASE_URL HELPER_API_KEY HELPER_MODEL IMAGE_URL WHISPER_URL TTS_URL "
                          "WHISPER_PROVIDER WHISPER_BASE_URL WHISPER_API_KEY WHISPER_MODEL TTS_PROVIDER TTS_BASE_URL TTS_API_KEY TTS_MODEL IMAGE_PROVIDER IMAGE_BASE_URL IMAGE_API_KEY IMAGE_MODEL "
                          "WHISPER_HOTWORDS TTS_VOICE HF_HOME WHISPER_DEVICE WHISPER_COMPUTE LLM_TIMEOUT DECIDE_TIMEOUT CONTEXT_TOKENS KEEP_WARM PIPER_DIR IMAGE_CHECKPOINT CINDER_ROOT CINDER_UI "
                          "WEB_KEY WEB_PORT WEB_BIND BASE_PATH WEB_OWNER_USER CINDER_DESKTOP CINDER_SHELL CINDER_AVATAR BOT_NAME OWNER_NAME BOT_TIMEZONE DESKTOP_DISPLAY SCREEN_DISPLAY CINDER_BRIDGE CINDER_BRIDGE_BIND CINDER_BRIDGE_PORT CINDER_BRIDGE_TOKEN";

static const char *TOOL_GROUPS_SAFE = "shell,desktop,games,messaging,profile";
static const char *TOOL_GROUPS_ALL = "web,pictures,voice,memory,shell,desktop,games,messaging,profile,avatar,watch,moods,helper,reactions,context";

const char *tools_off_list(int preset) { return preset == 1 ? TOOL_GROUPS_SAFE : preset == 2 ? TOOL_GROUPS_ALL : ""; }

int tools_off_preset(const char *list)
{
    for (int i = 1; i <= 2; i++)
        if (!strcmp(list, tools_off_list(i))) return i;
    return 0;
}

int channel_ids_ok(const char *s)
{
    int n = 0;
    char id[VAL_CAP];
    for (const char *p = s; *p;) {
        while (*p == ' ' || *p == ',') p++;
        size_t len = strcspn(p, ", ");
        if (!len) break;
        if (len >= sizeof(id)) return 0;
        memcpy(id, p, len);
        id[len] = 0;
        if (!snowflake_ok(id)) return 0;
        n++;
        p += len;
    }
    return n > 0;
}

const char *channel_ids_join(const char *s, char *out, size_t cap)
{
    size_t o = 0;
    for (const char *p = s; *p && o + 1 < cap; p++) {
        if (*p == ' ' || *p == ',') {
            if (o && out[o - 1] != ',' && p[strspn(p, ", ")]) out[o++] = ',';
        } else
            out[o++] = *p;
    }
    out[o] = 0;
    return out;
}

static void kv(sbuf *b, const char *k, const char *v) { sb_addf(b, "%s=%s\n", k, v ? v : ""); }

void render_env(const cfg *c, const char *prefix, const model_list *ml, sbuf *out)
{
    char tmp[700];
    sb_add(out, "# written by cinder-installer, mode 600, keep it secret\n");
    kv(out, "DISCORD_TOKEN", cfg_get(c, F_DISCORD_TOKEN));
    kv(out, "ALLOWED_GUILD_ID", cfg_get(c, F_GUILD_ID));
    kv(out, "OWNER_ID", cfg_get(c, F_OWNER_ID));
    kv(out, "DEEPSEEK_API_KEY", api_on(c, PK_HELPER) && !strcmp(cfg_get(c, F_AP_HELPER), "deepseek") ? cfg_get(c, F_DEEPSEEK) : "");
    int rc = api_on(c, MK_CHAT) && !api_hosted(c, MK_CHAT), rv = api_on(c, MK_VISION) && !api_hosted(c, MK_VISION);
    kv(out, "OLLAMA_URL", rc ? cfg_get(c, F_AU_CHAT) : rv ? cfg_get(c, F_AU_VISION) : "http://127.0.0.1:11434");
    for (int k = MK_CHAT; k <= MK_VISION; k++) {
        const model *m = model_pick(ml, c, k);
        int mode = cfg_int(c, model_mode_field(k));
        const char *name = mode == MM_API ? cfg_get(c, F_AM_CHAT + k) : mode == MM_PATH ? (k == MK_CHAT ? "cinder-chat" : "cinder-vision") : m ? m->name : "";
        if (k == MK_CHAT && api_hosted(c, k)) continue;
        kv(out, k == MK_CHAT ? "LOCAL_MODEL" : "VISION_MODEL", name);
    }
    static const char *brain[3][2] = {{"LLM", "LLM_MODEL"}, {"VISION", NULL}, {"HELPER", "HELPER_MODEL"}};
    for (int i = 0; i < 3; i++) {
        int k = i == 2 ? PK_HELPER : i;
        if (!api_hosted(c, k)) continue;
        char name[40];
        snprintf(name, sizeof(name), "%s_PROVIDER", brain[i][0]);
        kv(out, name, cfg_get(c, F_AP_CHAT + k));
        snprintf(name, sizeof(name), "%s_BASE_URL", brain[i][0]);
        kv(out, name, cfg_get(c, F_AU_CHAT + k));
        snprintf(name, sizeof(name), "%s_API_KEY", brain[i][0]);
        kv(out, name, api_key_shown(c, k) ? cfg_get(c, api_key_field(k)) : k == PK_VISION && api_key_shown(c, PK_CHAT) ? cfg_get(c, F_AK_CHAT) : "");
        if (brain[i][1]) kv(out, brain[i][1], cfg_get(c, F_AM_CHAT + k));
    }
    kv(out, "IMAGE_URL", api_on(c, MK_IMAGE) && !api_hosted(c, MK_IMAGE) ? cfg_get(c, F_AU_IMAGE) : "http://127.0.0.1:7870");
    kv(out, "WHISPER_URL", api_on(c, MK_STT) && !api_hosted(c, MK_STT) ? cfg_get(c, F_AU_STT) : "http://127.0.0.1:7871");
    kv(out, "TTS_URL", api_on(c, MK_TTS) && !api_hosted(c, MK_TTS) ? cfg_get(c, F_AU_TTS) : "http://127.0.0.1:7872");
    static const char *media[3] = {"WHISPER", "TTS", "IMAGE"};
    for (int k = MK_STT; k <= MK_IMAGE; k++) {
        if (!api_hosted(c, k)) continue;
        const char *pre = media[k - MK_STT];
        char name[40];
        snprintf(name, sizeof(name), "%s_PROVIDER", pre);
        kv(out, name, cfg_get(c, F_AP_CHAT + k));
        snprintf(name, sizeof(name), "%s_BASE_URL", pre);
        kv(out, name, cfg_get(c, F_AU_CHAT + k));
        snprintf(name, sizeof(name), "%s_API_KEY", pre);
        kv(out, name, cfg_get(c, api_key_field(k)));
        snprintf(name, sizeof(name), "%s_MODEL", pre);
        kv(out, name, cfg_get(c, F_AM_CHAT + k));
    }
    if (api_hosted(c, MK_STT)) kv(out, "WHISPER_HOTWORDS", cfg_get(c, F_BOT_NAME));
    if (api_hosted(c, MK_TTS) && cfg_get(c, F_AV_TTS)[0]) kv(out, "TTS_VOICE", cfg_get(c, F_AV_TTS));
    snprintf(tmp, sizeof(tmp), "%s/hf", prefix);
    kv(out, "HF_HOME", tmp);
    if (local_on(c, MK_STT)) {
        const model *m = model_pick(ml, c, MK_STT);
        kv(out, "WHISPER_MODEL", cfg_int(c, F_M_STT_MODE) == MM_PATH ? cfg_get(c, F_M_STT) : m ? m->name : "small");
        kv(out, "WHISPER_HOTWORDS", cfg_get(c, F_BOT_NAME));
        int sb = be_stt(c);
        if (sb != B_VULKAN && sb != B_ROCM) {
            kv(out, "WHISPER_DEVICE", sb == B_CUDA ? "cuda" : "cpu");
            kv(out, "WHISPER_COMPUTE", sb == B_CUDA ? "int8_float16" : "int8");
        }
    }
    if (local_on(c, MK_CHAT) && be_llm(c) == B_CPU) {
        kv(out, "LLM_TIMEOUT", "300");
        kv(out, "DECIDE_TIMEOUT", "90");
        kv(out, "CONTEXT_TOKENS", "4096");
        kv(out, "KEEP_WARM", cfg_int(c, F_RAM) >= 16000 ? "1" : "0");
    } else if (local_on(c, MK_CHAT) && be_llm(c) == B_VULKAN) {
        kv(out, "LLM_TIMEOUT", "180");
        kv(out, "DECIDE_TIMEOUT", "60");
    }
    if (local_on(c, MK_TTS)) {
        if (cfg_int(c, F_M_TTS_MODE) == MM_PATH) {
            char dir[VAL_CAP], *slash;
            snprintf(dir, sizeof(dir), "%s", cfg_get(c, F_M_TTS));
            slash = strrchr(dir, '/');
            char voice[VAL_CAP];
            snprintf(voice, sizeof(voice), "%s", slash ? slash + 1 : dir);
            if (slash) *slash = 0;
            size_t n = strlen(voice);
            if (n > 5 && !strcmp(voice + n - 5, ".onnx")) voice[n - 5] = 0;
            kv(out, "PIPER_DIR", dir);
            kv(out, "TTS_VOICE", voice);
        } else {
            const model *m = model_pick(ml, c, MK_TTS);
            snprintf(tmp, sizeof(tmp), "%s/piper", prefix);
            kv(out, "PIPER_DIR", tmp);
            kv(out, "TTS_VOICE", m ? m->name : "");
        }
    }
    if (local_on(c, MK_IMAGE) && be_img(c) == B_CUDA) {
        if (cfg_int(c, F_M_IMAGE_MODE) == MM_PATH) kv(out, "IMAGE_CHECKPOINT", cfg_get(c, F_M_IMAGE));
        else {
            const model *m = model_pick(ml, c, MK_IMAGE);
            snprintf(tmp, sizeof(tmp), "%s/checkpoints/%s", prefix, m ? m->name : "model.safetensors");
            kv(out, "IMAGE_CHECKPOINT", tmp);
        }
    }
    if (strcmp(cfg_get(c, F_BOT_NAME), FIELDS[F_BOT_NAME].def)) kv(out, "BOT_NAME", cfg_get(c, F_BOT_NAME));
    if (cfg_get(c, F_OWNER_NAME)[0]) kv(out, "OWNER_NAME", cfg_get(c, F_OWNER_NAME));
    if (cfg_get(c, F_TIMEZONE)[0]) kv(out, "BOT_TIMEZONE", cfg_get(c, F_TIMEZONE));
    if (cfg_int(c, F_TALK_WHERE) == 1) {
        char ids[VAL_CAP];
        kv(out, "CHANNELS_ONLY", channel_ids_join(cfg_get(c, F_TALK_CHANNELS), ids, sizeof(ids)));
    }
    if (cfg_int(c, F_TOOLS) > 0) kv(out, "TOOLS_OFF", tools_off_list(cfg_int(c, F_TOOLS)));
    snprintf(tmp, sizeof(tmp), "%s/app", prefix);
    kv(out, "CINDER_ROOT", tmp);
    snprintf(tmp, sizeof(tmp), "%s/cs/ui", prefix);
    kv(out, "CINDER_UI", tmp);
    kv(out, "WEB_KEY", cfg_get(c, F_WEB_KEY)[0] ? cfg_get(c, F_WEB_KEY) : "@AUTO@");
    kv(out, "WEB_PORT", cfg_get(c, F_WEB_PORT));
    kv(out, "WEB_BIND", "127.0.0.1");
    kv(out, "BASE_PATH", "/cinder");
    kv(out, "WEB_OWNER_USER", cfg_get(c, F_DASH_USER));
    kv(out, "CINDER_DESKTOP", cfg_on(c, F_DESKTOP) ? "on" : "off");
    kv(out, "CINDER_SHELL", cfg_on(c, F_DESKTOP) ? "on" : "off");
    kv(out, "CINDER_AVATAR", cfg_on(c, F_AVATAR) ? "on" : "off");
    if (cfg_on(c, F_DESKTOP)) {
        kv(out, "DESKTOP_DISPLAY", ":2");
        kv(out, "SCREEN_DISPLAY", ":2");
    }
    if (cfg_on(c, F_BROWSER)) {
        kv(out, "CINDER_BRIDGE", "1");
        kv(out, "CINDER_BRIDGE_BIND", "127.0.0.1");
        kv(out, "CINDER_BRIDGE_PORT", cfg_get(c, F_BRIDGE_PORT));
        kv(out, "CINDER_BRIDGE_TOKEN", cfg_get(c, F_BRIDGE_TOKEN)[0] ? cfg_get(c, F_BRIDGE_TOKEN) : "@AUTO@");
    } else
        kv(out, "CINDER_BRIDGE", "0");
}

static const char *CH_NAMES[CH_COUNT] = {"stable", "beta", "dev"};
static const char *CH_BRANCHES[CH_COUNT] = {"main", "beta", "dev"};
static const char *CH_LABELS[CH_COUNT] = {"Stable (main)", "Beta", "Dev"};
static const char *CP_NAMES[CP_COUNT] = {"cinder", "cinder-ui", "cinder-browser", "installer prebuilt"};
static const int CP_FIELDS[CP_COUNT] = {F_CH_BOT, F_CH_UI, F_CH_BROWSER, F_CH_INSTALLER};

static int ch_ok(int ch) { return ch >= 0 && ch < CH_COUNT; }

int channel_parse(const char *s)
{
    if (!s) return -1;
    for (int i = 0; i < CH_COUNT; i++)
        if (!strcmp(s, CH_NAMES[i])) return i;
    return strcmp(s, "main") ? -1 : CH_STABLE;
}

const char *channel_name(int ch) { return CH_NAMES[ch_ok(ch) ? ch : CH_STABLE]; }
const char *channel_branch(int ch) { return CH_BRANCHES[ch_ok(ch) ? ch : CH_STABLE]; }
const char *channel_label(int ch) { return CH_LABELS[ch_ok(ch) ? ch : CH_STABLE]; }
const char *channel_part_name(int part) { return part >= 0 && part < CP_COUNT ? CP_NAMES[part] : ""; }

int channel_of(const cfg *c, int part)
{
    int g = cfg_int(c, F_CHANNEL);
    if (!ch_ok(g)) g = CH_STABLE;
    if (part < 0 || part >= CP_COUNT || cfg_on(c, F_CH_SAME)) return g;
    int o = cfg_int(c, CP_FIELDS[part]) - 1;
    return ch_ok(o) ? o : g;
}

int channel_used(const cfg *c, int part)
{
    switch (part) {
    case CP_BOT: return bot_on(c) && cfg_int(c, F_BOT_SRC) != 2;
    case CP_UI: return bot_on(c) && cfg_int(c, F_UI_SRC) == 0;
    case CP_BROWSER: return browser_on(c);
    case CP_INSTALLER: return 1;
    }
    return 0;
}

const char *channel_tarball_url(const char *repo, int ch, char *out, size_t cap)
{
    snprintf(out, cap, "https://github.com/%s/archive/refs/heads/%s.tar.gz", repo, channel_branch(ch));
    return out;
}

const char *channel_release_url(const char *repo, const char *asset, int ch, char *out, size_t cap)
{
    if (ch == CH_STABLE || !ch_ok(ch)) snprintf(out, cap, "https://github.com/%s/releases/latest/download/%s", repo, asset);
    else snprintf(out, cap, "https://api.github.com/repos/%s/releases?per_page=50", repo);
    return out;
}

void channel_set_global(cfg *c, int ch)
{
    char v[8];
    snprintf(v, sizeof(v), "%d", ch_ok(ch) ? ch : CH_STABLE);
    cfg_set(c, F_CHANNEL, v);
}

void channel_set_installer(cfg *c, int ch)
{
    if (!ch_ok(ch) || ch == channel_of(c, CP_INSTALLER)) return;
    char v[8];
    snprintf(v, sizeof(v), "%d", ch + 1);
    cfg_set(c, F_CH_SAME, "0");
    cfg_set(c, F_CH_INSTALLER, v);
}

void channel_summary(const cfg *c, sbuf *out)
{
    for (int p = 0; p < CP_COUNT; p++) {
        if (!channel_used(c, p)) continue;
        int ch = channel_of(c, p);
        const char *b = channel_branch(ch);
        if (p == CP_UI) sb_addf(out, "%s: %s (branch %s)\n", CP_NAMES[p], CH_LABELS[ch], b);
        else if (p == CP_INSTALLER) sb_addf(out, "%s: %s (what install.sh --prebuilt fetches)\n", CP_NAMES[p], CH_LABELS[ch]);
        else if (ch == CH_STABLE) sb_addf(out, "%s: %s (latest release)\n", CP_NAMES[p], CH_LABELS[ch]);
        else sb_addf(out, "%s: %s (newest %s prerelease, or the %s branch if there is none)\n", CP_NAMES[p], CH_LABELS[ch], b, b);
    }
}

int channel_warning(const cfg *c, char *out, size_t cap)
{
    int beta = 0, dev = 0;
    for (int p = 0; p < CP_COUNT; p++) {
        if (!channel_used(c, p)) continue;
        beta |= channel_of(c, p) == CH_BETA;
        dev |= channel_of(c, p) == CH_DEV;
    }
    out[0] = 0;
    if (!beta && !dev) return 0;
    snprintf(out, cap, "%s are not the stable release. Dev is the newest code and can break at any time, beta is for testing before it goes stable. Use them where a broken update is fine, and keep the parts on one channel unless you know the versions fit.",
             beta && dev ? "Beta and dev builds" : beta ? "Beta builds" : "Dev builds");
    return 1;
}

int au_minutes(const cfg *c)
{
    static const int m[] = {15, 30, 60, 180};
    int i = cfg_int(c, F_AU_EVERY);
    return i >= 0 && i < 4 ? m[i] : 30;
}

void render_update_units(const cfg *c, const char *prefix, sbuf *service, sbuf *timer)
{
    sb_addf(service, "[Unit]\nDescription=Cinder auto-update (%s channel)\nWants=network-online.target\nAfter=network-online.target\n\n[Service]\nType=oneshot\nEnvironment=CINDER_UPDATE_ENV=%s/auto-update.env\nExecStart=/bin/sh %s/updater/cinder-update.sh\nTimeoutStartSec=15min\nNice=10\n",
            channel_name(channel_of(c, CP_BOT)), prefix, prefix);
    sb_addf(timer, "[Unit]\nDescription=Look for a new Cinder release every %d minutes\n\n[Timer]\nOnBootSec=5min\nOnUnitActiveSec=%dmin\nRandomizedDelaySec=60\nPersistent=false\n\n[Install]\nWantedBy=timers.target\n", au_minutes(c), au_minutes(c));
}

void render_autoupdate(const cfg *c, const char *prefix, sbuf *out)
{
    kv(out, "AUTO_UPDATE_ENABLED", cfg_on(c, F_AUTO_UPDATE) ? "1" : "0");
    kv(out, "REPO", "cinderai/cinder");
    kv(out, "CHANNEL", channel_name(channel_of(c, CP_BOT)));
    kv(out, "ASSET", "cinder-linux-x64.tar.gz");
    sb_addf(out, "TARGET_DIR=%s/cs\n", prefix);
    kv(out, "SERVICE", "cinder-bot");
    kv(out, "SERVICE_SCOPE", cfg_user_units(c) ? "user" : "system");
    sb_addf(out, "CINDER_ENV=%s/cinder.env\nSTATE_DIR=%s/update-state\n", prefix, prefix);
    kv(out, "HEALTH_TIMEOUT", "90");
    kv(out, "EXCLUDES", "\"data/ ui/ logs/ *.env .env cinder.env* persona.md appearance.md look.txt desktop_apps.json libdave.so libopus.so libsodium.so\"");
    char parts[64] = "bot ui", svc[128];
    if (cfg_on(c, F_BROWSER)) strcat(parts, " browser");
    if (uses_shims(c)) strcat(parts, " shims");
    sb_addf(out, "PARTS=\"%s\"\n", parts);
    kv(out, "UI_REPO", "cinderai/cinder-ui");
    kv(out, "UI_CHANNEL", channel_name(channel_of(c, CP_UI)));
    sb_addf(out, "UI_DIR=%s/app\nUI_KEEP_FILE=%s/update-ui-keep.txt\n", prefix, prefix);
    kv(out, "BROWSER_REPO", "cinderai/cinder-browser");
    kv(out, "BROWSER_CHANNEL", channel_name(channel_of(c, CP_BROWSER)));
    kv(out, "BROWSER_ASSET", "cinder-browser.zip");
    sb_addf(out, "BROWSER_DIR=%s/browser\n", prefix);
    kv(out, "SHIMS_REPO", "cinderai/cinder-installer");
    kv(out, "SHIMS_CHANNEL", channel_name(channel_of(c, CP_INSTALLER)));
    sb_addf(out, "SHIMS_DIR=%s/shims\nSHIM_SERVICES=\"%s\"\n", prefix, shim_services(c, svc, sizeof(svc)));
}
