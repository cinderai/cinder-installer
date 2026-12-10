# cinder-installer

A guided installer for Cinder, the Discord cat girl. It walks you through every step and puts her on a Linux machine, either the one you run it on or another one over SSH. When it finishes, she is running with your settings.

```sh
git clone https://github.com/cinderai/cinder-installer; cd cinder-installer; sh install.sh
```

That line works the same in bash, zsh, fish, dash and plain sh. In nushell or PowerShell, run the three commands one at a time.

Flags go on the end: `sh install.sh --test`, `sh install.sh --text`, `sh install.sh --dry-run`, `sh install.sh --channel beta`.

`install.sh` checks for a C compiler. If there is none, it offers the prebuilt installer from the latest release (checksum checked), or asks before installing a compiler with sudo. Then it builds the installer (a few seconds) and opens the window. Over plain SSH, or with no display, you get the same steps as a text wizard.

## What it looks like

| | |
|---|---|
| ![target](docs/target.png) | ![models on a CPU-only machine](docs/models.png) |
| ![access](docs/access.png) | ![install](docs/install.png) |
| ![done](docs/done.png) | ![error row](docs/error.png) |
| ![channel](docs/channel.png) | |

```
 Welcome > Target > What to install > Models > Settings > Access > Channel > Review > Install > Verify > Done
           |        |                 |        |          |        |         |        |         |        |
           |        |                 |        |          |        |         |        |         |        dashboard link, invite link
           |        |                 |        |          |        |         |        |         health check per service
           |        |                 |        |          |        |         |        live log, retry or skip a failed step
           |        |                 |        |          |        |         every command it will run and the channel of every part
           |        |                 |        |          |        stable, beta or dev, for everything or per part
           |        |                 |        |          Cloudflare Tunnel, LAN or localhost, and the login in front
           |        |                 |        token, ids, keys, ports
           |        |                 default / your own file / preset list, sized for your GPU or RAM
           |        bot, Ollama, speech, voice, pictures, browser extension, desktop
           this machine or SSH: OS, CPU, RAM, disk, GPU, hardware profile
```

## Requirements

- Linux with systemd. Debian and Ubuntu are tested first. Fedora, Arch, openSUSE, Alpine and Void are best effort.
- x86_64 for the ready-made bot build. Other CPUs can build from source.
- sudo on the target, for system packages and services.
- A GPU is optional, see the next section. NVIDIA, AMD and Intel all work, and so does no GPU at all.
- XFCE, but only if you turn on her desktop features. If the target runs another desktop, the installer offers to add XFCE next to it and never removes what is there. Headless servers get XFCE on a virtual display. Everything else installs without XFCE.
- A Discord bot token, your server id and your user id.

## Hardware profiles

The machine check picks a profile from `lspci`, `rocminfo`, `vulkaninfo` and `nvidia-smi`. You can change the profile, and you can move each part to another backend yourself. Every part is on by default in every profile.

| part | NVIDIA | AMD | Intel | No GPU |
|---|---|---|---|---|
| chat and vision (Ollama) | CUDA, fast. Default Qwen3 8B | ROCm when it is installed or the installer installs it (see below), Vulkan otherwise. Model sized to the VRAM | Vulkan (`OLLAMA_VULKAN=1`). Model sized to the RAM, iGPUs share it | CPU. Qwen3 4B with 8 GB of RAM or more, 1.7B below that. 10 s to a minute per reply |
| speech to text | faster-whisper on CUDA (Cinder's own service) | whisper.cpp on Vulkan, near instant | whisper.cpp on Vulkan | faster-whisper int8 on the CPU, a second or two per sentence |
| voice | Piper on the CPU | Piper | Piper | Piper |
| pictures | Cinder's own picture server on CUDA, with her look references. Animagine XL | stable-diffusion.cpp on ROCm or Vulkan. Animagine XL with 8 GB of VRAM, SDXL Turbo with 5 GB, SD Turbo below | stable-diffusion.cpp on Vulkan, SD Turbo by default | stable-diffusion.cpp on the CPU with SD Turbo, about a minute per picture |
| weekly LoRA training | needs `nvidia-smi` and about 9 GB of VRAM. The installer does not set it up | off | off | off |

How it works off NVIDIA:
- **Cinder itself is not modified.** For speech to text, the installer builds whisper.cpp (pinned v1.9.6) with Vulkan and runs `whisper-server` on 127.0.0.1:7881. A small shim, [`shims/cinder_whisper_cpp.py`](shims/cinder_whisper_cpp.py), serves the API Cinder already speaks on 127.0.0.1:7871. For pictures, the installer downloads the pinned stable-diffusion.cpp release build (CPU, Vulkan or ROCm, sha256 checked), and [`shims/cinder_image_sdcpp.py`](shims/cinder_image_sdcpp.py) serves Cinder's picture API on 127.0.0.1:7870. It runs the same prompt safety checks as Cinder's CUDA picture server. Both shims are plain Python with no extra packages.
- **CPU speech to text** uses Cinder's own Whisper service through a small wrapper that starts it with `device=cpu, compute_type=int8`.
- **Ollama:** the installer writes a drop-in that picks the backend (`OLLAMA_VULKAN=1` for Vulkan, GPU libraries switched off for CPU) and puts the `ollama` user in the `render` and `video` groups. ROCm itself has to come from AMD's `amdgpu-install`. The installer does not install it, and without it AMD cards use Vulkan.
- **torch** comes from the CPU wheel index unless a part runs on CUDA.
- **Timeouts:** the CPU and Vulkan profiles give her longer timeouts (`LLM_TIMEOUT`). On the CPU she also gets a smaller context.

**ROCm on AMD cards.** On an AMD card without ROCm, the Target step offers **Install AMD's ROCm for this card**. It is ticked when the card is on ROCm's supported list and the distro has an install route, and it always asks you to confirm.
- **Card check:** the installer reads the chip from `rocminfo` when ROCm is there, otherwise from the lspci name (Navi 31 is gfx1100, for example).
- **Supported list:** gfx908, gfx90a, gfx942, gfx950, gfx1030, gfx1100, gfx1101, gfx1102, gfx1151, gfx1200 and gfx1201. It lives in `src/hw.c`. Older or smaller cards (RX 6600, RX 5000, most iGPUs) stay on Vulkan by default. You can still tick the box, but it may not work.
- **How it installs:**
  - Ubuntu 22.04 and 24.04: AMD's `amdgpu-install` from repo.radeon.com (`--usecase=rocm --no-dkms`, which keeps your kernel driver).
  - Debian 12 and 13: the same, using the Ubuntu 22.04 and 24.04 packages. This is best effort.
  - RHEL, Rocky, Alma and Oracle 8, 9 and 10: AMD's `el` packages.
  - SLES and openSUSE Leap 15 and 16: AMD's `sle` packages.
  - Fedora and Arch: the distro's own ROCm packages.
  - Other distros have no route and stay on Vulkan.
- **After the install:** the service user and `ollama` join the `render` and `video` groups, and `rocminfo` has to show the card.
- **If it fails:** when ROCm does not install, or `rocminfo` shows no GPU afterwards, the install carries on. Ollama gets a Vulkan drop-in instead, and stable-diffusion.cpp uses its Vulkan build. A reboot is sometimes needed before ROCm sees the card. Run the installer again after it.

What really stays NVIDIA-only:
- **Her look references and look LoRA for pictures.** The CUDA picture server uses IP-Adapter references and her look LoRA. The stable-diffusion.cpp shim accepts references but ignores them, so self portraits follow only her look text and drift more.
- **Her weekly LoRA training.** Cinder's training pipeline calls `nvidia-smi` and needs about 9 GB of VRAM. On other profiles it stays off. You can train on an NVIDIA machine and copy the model over, or skip it. The dashboard's GPU tab is empty without `nvidia-smi`, and that is fine.

## How you reach the dashboard

Cinder's dashboard always sits behind a small Caddy proxy that adds its key. The proxy refuses to put it anywhere public without a login. On the Access step you pick one of three setups:

1. **Cloudflare Tunnel, with a login.** You get an https address like `https://cinder.example.com/cinder/` from anywhere, with no open ports. cloudflared comes from Cloudflare's signed apt or rpm repo, Arch's own package, or the GitHub release with its sha256 checked. There are three ways to set up the tunnel:
   - **Tunnel token:** make the tunnel in the Cloudflare dashboard (Zero Trust, Networks, Tunnels), point its public hostname at `http://127.0.0.1:<dashboard port>`, and paste the token.
   - **API token:** the installer makes the tunnel, the route and the DNS record for you. The token needs `Account > Cloudflare Tunnel > Edit` and `Zone > DNS > Edit` for that zone, plus `Account > Access: Apps and Policies > Edit` if you pick Cloudflare Access.
   - **Browser login:** `cloudflared tunnel login` prints a link, and you approve it in your browser.

   The login in front is a username and password, single sign-on, or **Cloudflare Access**, which only lets the listed emails in (email code or your identity provider). With Access, requests that skip Cloudflare get a 403.
2. **Local network, with a login.** The dashboard is on `https://<LAN address>:8090/cinder/`. The HTTPS is self-signed by Caddy, or uses your own certificate, or you can pick plain http. The login is a username and password (bcrypt) or single sign-on. The installer also tells you how to open the port in ufw or firewalld for your LAN only.
3. **Only this machine.** It stays on `http://127.0.0.1:8090/cinder/`. Reach it with `ssh -L 8090:127.0.0.1:8090 you@target`. It still has the password login. You can turn the login off here, and only here, after a warning.

**Single sign-on** uses oauth2-proxy (a pinned release, sha256 checked) with Google, GitHub or any OpenID Connect provider. Only the emails you list get in. The installer shows the redirect URL to register with your provider. Discord is not an OpenID Connect provider, so put it behind something like Authelia or Keycloak and pick "Other".

Cloudflare tokens, the OAuth client secret and the dashboard password are never written to the installer's state file or log. The files on the target that hold them are mode 600.

## What it installs

Every part can be turned on or off. Each one has a short explanation in the installer.

| part | default | what |
|---|---|---|
| Cinder bot | on | the C# bot from the `cinder` release (self-contained, no .NET needed), or built from source with the .NET 10 SDK, or from a folder or tarball you have |
| cinder-ui | on with the bot | dashboard files, persona and the speech and picture services |
| libdave | on | Discord's voice encryption library (1.2.1), plus links to the system libopus and libsodium |
| Ollama | on | runs the chat and vision models |
| Speech to text | on | Whisper service on 127.0.0.1:7871 (faster-whisper on CUDA or CPU, whisper.cpp on AMD and Intel) |
| Text to speech | on | Piper voice service on 127.0.0.1:7872 |
| Pictures | on | picture service on 127.0.0.1:7870 (Cinder's own on CUDA, stable-diffusion.cpp on AMD, Intel and the CPU) |
| Browser extension | off | cinder-browser unpacked into the install folder, for you to load into Brave |
| Her desktop | off | her own XFCE on a virtual display (:2) in her own `cinder` account, with xdotool, wmctrl, tesseract and ffmpeg |
| Sudo rule | on with the desktop | lets the bot start her desktop apps with `sudo -n systemd-run` (that is close to root for the bot's account, so it asks you to confirm) |
| Dashboard proxy | always with the bot | Caddy plus the login from the Access step |

Everything goes into one folder (`/srv/cinder` by default). You can run the services as system services under their own user (`cinder-bot`), or as user services (`systemctl --user`, lingering turned on). Downloads from GitHub work without an account. A GitHub token is only needed for private forks.

## Models

For the chat model, vision model, speech to text, voice and picture model you get four buttons:

- **Download our default.** On an NVIDIA GPU: chat `huihui_ai/qwen3-abliterated:8b`, vision `qwen2.5vl:3b`, Whisper `small`, Piper `en_GB-jenny_dioco-medium`, pictures Animagine XL 4.0. On a CPU: chat `qwen3:4b` (or `qwen3:1.7b` with little RAM), vision `moondream`, Whisper `base`, the same Piper voice, pictures SD Turbo. On AMD and Intel GPUs the defaults are sized to the VRAM.
- **Point to a path.** A file already on the target. A `.gguf` for chat or vision gets imported into Ollama. Speech to text takes a faster-whisper model folder, the voice is a Piper `.onnx` with its `.onnx.json`, and pictures take an SDXL `.safetensors`.
- **Choose from the preset list.** A short list of models that work, with download size and the VRAM or RAM each needs. Each one is marked as fitting, slow on a CPU, too big, or needs an NVIDIA GPU. The list is [`models.json`](models.json). Each entry has `id`, `kind`, `source`, `name`, `url`, `size_mb`, `vram_mb`, `ram_mb`, `cpu_ok`, `cpu_default`, `default` and `note`. Picture models also have `steps`, `cfg_scale` and `gguf` (GGUF models only run on stable-diffusion.cpp). A weekly GitHub Action checks that every download link still answers.

- **Use an API provider.** Run that part somewhere else, see the next section.

Before anything downloads, the Models step shows the total download size and the VRAM or RAM the busiest moment needs.

## API providers

You can mix local parts and API parts freely. For each part you pick a provider, its address and a model name, and you can run a Test that makes one tiny request from the target. A box shows what you lose and what you gain with that choice. The Review step then lists which parts are local and which are API, with the combined impact.

What Cinder can use today:

| part | provider | what you need |
|---|---|---|
| chat and vision | Ollama on another machine (for example a GPU box on your LAN) | its address. If both use Ollama, they share one address |
| chat | OpenAI, Anthropic (Claude), DeepSeek, OpenRouter, Groq, Together, Mistral, Gemini, any OpenAI-compatible server | an API key (optional for your own server) and a model that can call tools |
| vision | the same providers except DeepSeek | an API key and a model that takes pictures. Same provider as chat reuses the chat key |
| speech to text, voice, pictures | Cinder's own services running on another machine | its address |
| speech to text | OpenAI, Groq, Together, any OpenAI-compatible server | an API key (optional for your own server) and a model name |
| voice | OpenAI, Groq, Together, ElevenLabs, any OpenAI-compatible server | an API key, a model name and a voice (OpenAI defaults to nova) |
| pictures | OpenAI, Together, any OpenAI-compatible server | an API key and a model name |
| helper for hard questions | any of the chat providers | an API key and a model name (DeepSeek fills it in) |

With hosted speech, voice or pictures her pitch and tempo voice chain and the picture safety checks still run in the bot, but her Piper voice, reference pictures and look LoRA don't apply. The bot's `docs/providers.md` has the details.

With hosted chat her own trained model isn't used, so her replies sound more generic, and training is off. Every reply sends her persona and recent chat to the provider, which costs per token. The bot's `docs/providers.md` has the per-provider notes. [docs/provider-support.md](docs/provider-support.md) lists what each part writes and what's still missing.

When a part is API only, the installer skips everything local for it: no Ollama, torch or model downloads, and no service unit. An install where everything is API needs no GPU and stays small. API keys are only written to `cinder.env` (mode 600), never to the installer's state or log. The provider list is [`providers.json`](providers.json). Each provider says which parts it can do (`ok`, `soon` or `no`), its default address, model suggestions, and what changes when you use it.

## Release channels

| Channel | Branch | What the installer downloads | What it means |
|---|---|---|---|
| Stable (default) | `main` | the latest `main-<sha>` release of cinder and cinder-browser, cinder-ui's `main` branch | the one to run |
| Beta | `beta` | the newest `beta-<sha>` prerelease, cinder-ui's `beta` branch | testing, should work |
| Dev | `dev` | the newest `dev-<sha>` prerelease, cinder-ui's `dev` branch | newest code, may break |

- The Channel step picks one channel for everything. Turn off "Same channel for every part" to pick one each for cinder, cinder-ui, cinder-browser and this installer's prebuilt.
- `sh install.sh --channel beta` (or `--channel=dev`) starts the wizard on that channel. `--installer-channel` sets only the prebuilt installer, and `--prebuilt --channel dev` fetches the newest dev build of the installer.
- Beta and dev only keep their newest 3 prereleases. If a channel has no release yet, the bot is built from that branch with the .NET 10 SDK, the extension is taken from that branch, and `--prebuilt` builds the installer from your checkout (it tells you how to switch the checkout to that branch).
- Picking beta or dev shows a warning on the Channel and Review steps. Review lists the channel of every part.

### Auto-update

The Channel step has **Auto-update everything from these channels**. It is off by default. When you tick it:

- `auto-update.env` gets `AUTO_UPDATE_ENABLED=1` and the bot's channel (`stable` follows `main`, `beta` and `dev` follow their branches). The installer also adds a `cinder-update.timer`, either a system or a user timer to match your services, that checks every 15 minutes, 30 minutes (the default), 1 hour or 3 hours.
- It updates every part that is installed, each on its own channel (per-part channels are honoured): the bot (its release asset, sha256 checked), cinder-ui (the channel's branch), the browser extension (its release) and the GPU shims (from this repo's branch, only when whisper.cpp or stable-diffusion.cpp are in use).
- When something new lands, [`updater/cinder-update.sh`](updater/cinder-update.sh) downloads and checks every part first. Then it waits until she is idle: no voice call, no game holding the GPU, no training.
- It snapshots every part it touches, swaps them in together, restarts her once and checks her health. If she is not back up within 90 seconds it rolls all of them back. A version that failed is skipped until a newer one comes out.
- **Never overwritten:** `cinder.env`, her data, the models, the voice libraries (libdave, libopus, libsodium) and the bot's persona files.
- **cinder-ui keeps** `data/`, env files, logs and venvs, plus anything listed in `update-ui-keep.txt` in the install folder, one path or pattern per line. If you put in your own persona, `persona.md` is listed there already. Add files you edited by hand.
- `--status` shows each part's channel, current version and newest version.
- Beta and dev builds can break, so turning auto-update on for them asks you to confirm.
- `sh <install folder>/updater/cinder-update.sh --status` shows the channel, what is deployed and the newest release. `--dry-run` shows what it would do and changes nothing. Verify checks that the timer is active and that `--status` works.
- With it off, the updater and its timer are still installed but switched off. Run the installer again to turn it on.
- Models and API provider settings don't depend on the channel.

All four cinderai repos use the same branches: work goes feature branch -> PR into `dev` -> PR `dev` into `beta` -> PR `beta` into `main`.

## Test mode, dry run and other flags

- `--test` runs through every screen with nothing real underneath.
  - The hardware is made up, and nothing is installed, downloaded, written or sent: no sudo, no ssh, no Cloudflare or Discord calls. Progress is faked.
  - The config is written only to a throwaway temp folder and shown on screen with the secrets hidden. The only other files it makes are the installer build in `build/`.
  - A TEST MODE banner stays up, and the last screen lists what a real run would have done.
  - Every command goes through one executor that refuses to start any process in test mode, and the unit tests check that with trap programs on the PATH.
- `--gpu none|nvidia|amd|amd-norocm|intel`, with `--test`, pretends the machine has that GPU (or none), so you can walk every profile.
- `--dry-run` checks the real machine (read only), then prints every install command into the log instead of running it.
- `--text` gives you the text wizard even when there is a display. Colours follow `NO_COLOR`.
- `--prebuilt` skips compiling and fetches the prebuilt installer from the latest release (or the newest beta or dev prerelease with `--channel`).
- `--channel stable|beta|dev` and `--installer-channel stable|beta|dev` pick the release channel, see above. They work with `--test`.
- `--fresh` ignores answers saved from an earlier run.
- The Test buttons for tokens and API providers are simulated in `--test` mode, and no request goes out.
- `--models FILE` uses another preset list.

## Safe to run again

- Answers are saved as you go in `~/.local/state/cinder-installer/state.env`. Passwords and tokens are never saved. Run it again and it picks up where you stopped.
- Every command and its output goes to `~/.local/state/cinder-installer/install.log`, with every password and token replaced by `****`.
- A failed step stops with Retry and Skip buttons.
- Nothing is ever removed. `cinder.env` is backed up before it is replaced. The dashboard key and the bridge token are kept from the earlier install unless you ask for new ones, and it tells you when the extension needs the new bridge token.
- Before installing, it checks that no other Cinder on the machine uses the same bot token (two bots on one token fight over every message) and that the ports are free.
- Over SSH:
  - It opens one connection and reuses it for every step.
  - The first time, it shows the host key fingerprints and asks before trusting them.
  - A password is handed to ssh once and then forgotten. No sshpass.

## Troubleshooting

- **"no window could be opened"**: it falls back to the text wizard by itself. Same steps.
- **She does not log in**: check the token and the server id, and turn on the Message Content and Server Members intents in the developer portal. Then `journalctl -u cinder-bot -n 80` (add `--user` for user services).
- **Speech to text does not start**: on NVIDIA `nvidia-smi` must work. On AMD and Intel, `vulkaninfo --summary` must list the GPU (install your distro's Mesa Vulkan drivers), and `journalctl -u cinder-whispercpp` tells you why. You can always move it to the CPU on the Target step.
- **Ollama runs on the CPU on an AMD or Intel GPU**: `journalctl -u ollama | grep -i 'inference compute'` shows the backend. Check `vulkaninfo --summary`, and on AMD with ROCm check `rocminfo`.
- **Replies are slow on a CPU**: pick a smaller chat model on the Models step, or give her more RAM.
- **Her terminal, desktop and game tools say they can't start**: they need the sudo rule from the What to install step.
- **The tunnel says 1033 or 530**: cloudflared is not connected yet. `journalctl -u cinder-tunnel -n 50`.
- **The dashboard says 401 or asks for a login**: that is the login. Use the username and password, your sign-in provider, or Cloudflare Access, whichever you picked.
- **The XFCE switch did not work**: install the xfce4 packages for your distro by hand and press Check again, or turn her desktop off.

## How it fits with the other cinderai repos

- `cinder`: the C# bot. The installer uses its release build, or builds it.
- `cinder-ui`: the dashboard files, persona, speech and picture services, and training tools. The bot reads its `ui/` folder and persona.
- `cinder-browser`: the Brave extension. It talks to the bot's bridge on 127.0.0.1.
- `cinder-installer` (this one): gets the three of them onto a machine and wires them together, from the channel you pick.

## Building and tests

```sh
sh install.sh --build-only
sh install.sh --check
```

`--build-only` builds `build/cinder-installer`. `--check` builds it and runs the unit tests, no display needed.

- **Code:** plain C99 with [goome](https://github.com/goome-ui/c-goome) for the window (`vendor/goome.h`, one header). `src/` has the core (steps, the local and SSH executor, config and proxy/tunnel writers, model presets, hardware and desktop checks) and two thin front ends, `ui_gui.c` and `ui_text.c`.
- **GitHub Actions:**
  - pushes and PRs to `dev`, `beta` and `main`: build, unit tests, shellcheck, the channel flags and a secret scan
  - weekly and on main: the `--test` walkthrough in sh, dash, bash, zsh and fish, with both `--gpu` overrides and a mix of stable, beta and dev channels
  - weekly: a model link check
  - after green CI on a push: a prebuilt tarball and its sha256 as `main-<sha>` (latest), `beta-<sha>` or `dev-<sha>` (prereleases, newest 3 kept); tags `v*` still make a release too

See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

GPL-3.0, see [LICENSE](LICENSE). `vendor/goome.h` is goome, also GPL-3.0.
