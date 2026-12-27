# Contributing

Thanks for helping. A few things keep this repo easy to work on.

## Build and test

```sh
sh install.sh --check
sh install.sh --test
sh install.sh --test --gpu none
sh install.sh --test --gpu amd
python3 -m unittest discover -s tests
```

The first one builds and runs the unit tests. The next three walk through every screen without touching the machine. The last one drives the terminal version through a pty at several sizes and lets it find stub servers on 127.0.77.x.

## How the code is laid out

- `src/core.h`: the shared types.
- `src/cfg.c`: every setting, its help text, its check, the env file it writes, and the release channels.
- `src/tasks.c`: the install steps as shell scripts.
- `src/access.c`: the proxy, single sign-on and Cloudflare parts.
- `src/models.c`: reads `models.json` and `providers.json`.
- `src/hw.c`: the machine check.
- `src/exec.c`: the only place that starts processes, locally or over ssh. In `--test` it refuses to start anything.
- `shims/`: small stdlib-only Python servers that give whisper.cpp and stable-diffusion.cpp the HTTP API Cinder already speaks. `python3 -m unittest discover -s shims -v` tests them against stub backends.
- `updater/`: the POSIX sh auto-updater the installer puts on the target. `python3 -m unittest discover -s updater -v` runs it against a stub GitHub, dashboard and systemctl.
- `src/detect.c`: looks for Ollama and other servers, and reads your ssh hosts.
- `src/answers.c`: the answers file for installs without questions.
- `src/ui_gui.c`, `src/ui_tui.c` and `src/ui_text.c`: the window, the full-screen terminal version and the plain questions. Keep logic out of them, it belongs in `src/app.c`.

## Rules

- C99, no new dependencies, `vendor/goome.h` stays a plain copy of goome.
- No comments in the code. Name things so they read on their own.
- `install.sh` stays POSIX sh and passes `shellcheck -s sh`.
- Every generated script must pass `sh -n`. The unit tests check that for the common setups.
- Anything that runs a command goes through `src/exec.c`, so test mode and the log redaction keep working.
- Never put real tokens, passwords, addresses or personal data in code, tests, docs or screenshots. Use `example.com`, `192.0.2.x` and the fake token in the tests. CI runs `.github/scripts/scan.sh`.
- New API providers go in `providers.json`. Only mark a part `ok` when Cinder itself can talk to it, everything else is `soon` (see docs/provider-support.md).
- New presets go in `models.json` with real sizes and RAM/VRAM numbers, and `cpu_ok` only if it really works on a CPU.

## Branches

- `dev`: newest, may break. Every PR goes here. Publishes a `dev-<sha>` prerelease.
- `beta`: testing. Gets `dev` by PR when it is worth trying. Publishes a `beta-<sha>` prerelease.
- `main`: stable, the default branch. Gets `beta` by PR once it held up. Publishes the `main-<sha>` latest release.

Branch off the latest `dev` and open the PR against `dev`. Nobody pushes to `dev`, `beta` or `main` directly. Promotions (`dev` -> `beta`, `beta` -> `main`) are their own PRs, merged with a merge commit so the branches keep sharing history.

## Pull requests

Small and focused. Say what you changed and how you tested it, and keep the commit messages short.
