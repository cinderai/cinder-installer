#!/bin/sh
set -u

here=$(cd "$(dirname "$0")" && pwd)
ENV_FILE=${CINDER_UPDATE_ENV:-$here/../auto-update.env}
if [ -f "$ENV_FILE" ]; then
  while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in ''|'#'*) continue ;; esac
    k=${line%%=*}
    v=${line#*=}
    case "$v" in \"*\") v=${v#\"}; v=${v%\"} ;; esac
    case "$k" in
      AUTO_UPDATE_ENABLED|REPO|CHANNEL|ASSET|TARGET_DIR|SERVICE|SERVICE_SCOPE|CINDER_ENV|STATE_DIR|HEALTH_TIMEOUT|EXCLUDES|GH_TOKEN|PARTS|UI_REPO|UI_CHANNEL|UI_DIR|UI_KEEP_FILE|BROWSER_REPO|BROWSER_CHANNEL|BROWSER_ASSET|BROWSER_DIR|SHIMS_REPO|SHIMS_CHANNEL|SHIMS_DIR|SHIM_SERVICES) eval "$k=\$v" ;;
    esac
  done < "$ENV_FILE"
fi

AUTO_UPDATE_ENABLED=${AUTO_UPDATE_ENABLED:-0}
REPO=${REPO:-cinderai/cinder}
CHANNEL=${CHANNEL:-stable}
ASSET=${ASSET:-cinder-linux-x64.tar.gz}
TARGET_DIR=${TARGET_DIR:-}
SERVICE=${SERVICE:-cinder-bot}
SERVICE_SCOPE=${SERVICE_SCOPE:-system}
CINDER_ENV=${CINDER_ENV:-}
STATE_DIR=${STATE_DIR:-$here/../update-state}
HEALTH_TIMEOUT=${HEALTH_TIMEOUT:-90}
EXCLUDES=${EXCLUDES:-data/ ui/ logs/ *.env .env cinder.env* persona.md appearance.md look.txt desktop_apps.json libdave.so libopus.so libsodium.so}
PARTS=${PARTS:-bot}
UI_REPO=${UI_REPO:-cinderai/cinder-ui}
UI_CHANNEL=${UI_CHANNEL:-$CHANNEL}
UI_DIR=${UI_DIR:-}
UI_KEEP_FILE=${UI_KEEP_FILE:-}
BROWSER_REPO=${BROWSER_REPO:-cinderai/cinder-browser}
BROWSER_CHANNEL=${BROWSER_CHANNEL:-$CHANNEL}
BROWSER_ASSET=${BROWSER_ASSET:-cinder-browser.zip}
BROWSER_DIR=${BROWSER_DIR:-}
SHIMS_REPO=${SHIMS_REPO:-cinderai/cinder-installer}
SHIMS_CHANNEL=${SHIMS_CHANNEL:-$CHANNEL}
SHIMS_DIR=${SHIMS_DIR:-}
SHIM_SERVICES=${SHIM_SERVICES:-}
API=${GITHUB_API:-https://api.github.com}
DOWNLOAD=${GITHUB_DOWNLOAD:-https://github.com}
SYSTEMCTL=${SYSTEMCTL:-systemctl}
GH_TOKEN=${GH_TOKEN:-}

mode=run
now=0
case "${1:-}" in
  "") ;;
  --dry-run) mode=dry ;;
  --status) mode=status ;;
  --now) now=1 ;;
  -h|--help) echo "usage: cinder-update.sh [--now|--dry-run|--status]"; exit 0 ;;
  *) echo "unknown option $1" >&2; exit 2 ;;
esac

if [ "$mode" = run ] && [ "$now" = 0 ] && [ "$AUTO_UPDATE_ENABLED" != 1 ]; then
  exit 0
fi

branch_of() {
  case "$1" in
    stable) echo main ;;
    beta|dev) echo "$1" ;;
    *) return 1 ;;
  esac
}

for part in $PARTS; do
  case "$part" in
    bot) ch=$CHANNEL; [ -n "$TARGET_DIR" ] || { echo "TARGET_DIR is not set in $ENV_FILE" >&2; exit 2; } ;;
    ui) ch=$UI_CHANNEL; [ -n "$UI_DIR" ] || { echo "UI_DIR is not set in $ENV_FILE" >&2; exit 2; } ;;
    browser) ch=$BROWSER_CHANNEL; [ -n "$BROWSER_DIR" ] || { echo "BROWSER_DIR is not set in $ENV_FILE" >&2; exit 2; } ;;
    shims) ch=$SHIMS_CHANNEL; [ -n "$SHIMS_DIR" ] || { echo "SHIMS_DIR is not set in $ENV_FILE" >&2; exit 2; } ;;
    *) echo "unknown part '$part' in PARTS" >&2; exit 2 ;;
  esac
  branch_of "$ch" >/dev/null || { echo "the $part channel must be stable, beta or dev, not '$ch'" >&2; exit 2; }
done

mkdir -p "$STATE_DIR" 2>/dev/null || true
log_file=$STATE_DIR/update.log

log() {
  line="$(date '+%F %T') $*"
  echo "$line"
  if [ "$mode" = run ]; then echo "$line" >> "$log_file"; fi
}

die() {
  log "error: $*"
  exit 1
}

sc() {
  if [ "$SERVICE_SCOPE" = user ]; then "$SYSTEMCTL" --user "$@"; else "$SYSTEMCTL" "$@"; fi
}

get() {
  if [ -n "$GH_TOKEN" ]; then
    printf 'header = "Authorization: Bearer %s"\n' "$GH_TOKEN" | curl -fsSL --max-time 120 -K - -o "$2" "$1"
  else
    curl -fsSL --max-time 120 -o "$2" "$1"
  fi
}

env_value() {
  [ -n "$CINDER_ENV" ] && [ -r "$CINDER_ENV" ] || return 0
  sed -n "s/^$1=//p" "$CINDER_ENV" | head -n 1
}

dash() {
  port=$(env_value WEB_PORT)
  key=$(env_value WEB_KEY)
  [ -n "$port" ] && [ -n "$key" ] || return 1
  printf 'header = "X-Cinder-Key: %s"\n' "$key" | curl -fsS --max-time 10 -K - "http://127.0.0.1:$port/cinder/api/$1"
}

release_tag() {
  repo=$1
  ch=$2
  out=$work/rel-$(echo "$repo" | tr '/' '-').json
  if [ "$ch" = stable ]; then
    get "$API/repos/$repo/releases/latest" "$out" || return 1
    python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("tag_name", ""))' "$out"
  else
    get "$API/repos/$repo/releases?per_page=40" "$out" || return 1
    python3 -c '
import json, re, sys
rel = [r for r in json.load(open(sys.argv[1])) if r.get("prerelease") and not r.get("draft") and re.match(r"^" + sys.argv[2] + r"-[0-9a-f]{7,40}$", r.get("tag_name", ""))]
rel.sort(key=lambda r: r.get("created_at", ""))
print(rel[-1]["tag_name"] if rel else "")
' "$out" "$(branch_of "$ch")"
  fi
}

branch_sha() {
  out=$work/commit-$(echo "$1" | tr '/' '-').json
  get "$API/repos/$1/commits/$2" "$out" || return 1
  python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("sha", "")[:12])' "$out"
}

available() {
  case "$1" in
    bot) release_tag "$REPO" "$CHANNEL" ;;
    ui) branch_sha "$UI_REPO" "$(branch_of "$UI_CHANNEL")" ;;
    browser) release_tag "$BROWSER_REPO" "$BROWSER_CHANNEL" ;;
    shims) branch_sha "$SHIMS_REPO" "$(branch_of "$SHIMS_CHANNEL")" ;;
  esac
}

channel_for() {
  case "$1" in
    bot) echo "$CHANNEL" ;;
    ui) echo "$UI_CHANNEL" ;;
    browser) echo "$BROWSER_CHANNEL" ;;
    shims) echo "$SHIMS_CHANNEL" ;;
  esac
}

dir_for() {
  case "$1" in
    bot) echo "$TARGET_DIR" ;;
    ui) echo "$UI_DIR" ;;
    browser) echo "$BROWSER_DIR" ;;
    shims) echo "$SHIMS_DIR" ;;
  esac
}

busy() {
  st=$(dash status) || { echo "the dashboard does not answer"; return 0; }
  tr=$(dash training) || tr='{}'
  printf '%s\n%s\n' "$st" "$tr" | python3 -c '
import json, sys
lines = sys.stdin.read().split("\n", 1)
try:
    st = json.loads(lines[0])
    tr = json.loads(lines[1]) if len(lines) > 1 and lines[1].strip() else {}
except ValueError:
    print("the dashboard sent something odd")
    sys.exit(0)
why = []
if (st.get("voice") or {}).get("connected"):
    why.append("she is in a voice call")
if ((st.get("gpu") or {}).get("manager") or {}).get("leases"):
    why.append("a game holds the GPU")
state = (tr.get("run") or {}).get("state", "idle")
if state not in ("idle", None):
    why.append("training is " + str(state))
print(", ".join(why))
'
}

keep_items() {
  from=$1
  to=$2
  set -f
  for pattern in $3; do
    set +f
    name=${pattern%/}
    for item in "$from"/$name; do
      [ -e "$item" ] || [ -L "$item" ] || continue
      rel=${item#"$from"/}
      mkdir -p "$to/$(dirname "$rel")"
      rm -rf "${to:?}/$rel"
      cp -a "$item" "$to/$rel"
    done
    set -f
  done
  set +f
}

ui_keep() {
  echo "data/ cinder.env .env *.env logs/ venv*/ .venv/"
  if [ -n "$UI_KEEP_FILE" ] && [ -r "$UI_KEEP_FILE" ]; then
    grep -v '^[[:space:]]*$' "$UI_KEEP_FILE" | grep -v '^#' | tr '\n' ' '
  fi
}

unpack_tarball() {
  mkdir -p "$2"
  tar -xzf "$1" -C "$2" || return 1
  n=$(find "$2" -mindepth 1 -maxdepth 1 | wc -l)
  first=$(find "$2" -mindepth 1 -maxdepth 1 | head -n 1)
  if [ "$n" = 1 ] && [ -d "$first" ]; then
    mv "$first" "$2.inner" && rm -rf "$2" && mv "$2.inner" "$2"
  fi
}

stage() {
  part=$1
  version=$2
  dir=$(dir_for "$part")
  new=$dir.new
  rm -rf "$new"
  case "$part" in
    bot)
      get "$DOWNLOAD/$REPO/releases/download/$version/$ASSET" "$work/$ASSET" || { log "download of $version failed"; return 1; }
      get "$DOWNLOAD/$REPO/releases/download/$version/$ASSET.sha256" "$work/$ASSET.sha256" || { log "$version has no $ASSET.sha256"; return 1; }
      [ "$(cut -d' ' -f1 "$work/$ASSET.sha256")" = "$(sha256sum "$work/$ASSET" | cut -d' ' -f1)" ] || { log "$version: sha256 does not match"; return 1; }
      mkdir -p "$new"
      tar -xzf "$work/$ASSET" -C "$new" || { log "could not unpack $version"; return 1; }
      [ -x "$new/cinder" ] || { log "$version has no cinder binary"; return 1; }
      keep_items "$dir" "$new" "$EXCLUDES"
      ;;
    ui)
      get "$API/repos/$UI_REPO/tarball/$version" "$work/ui.tar.gz" || { log "download of cinder-ui $version failed"; return 1; }
      unpack_tarball "$work/ui.tar.gz" "$new" || { log "could not unpack cinder-ui $version"; return 1; }
      if [ ! -f "$new/persona.md" ] || [ ! -d "$new/ui" ]; then log "cinder-ui $version does not look like cinder-ui"; return 1; fi
      keep_items "$dir" "$new" "$(ui_keep)"
      ;;
    browser)
      get "$DOWNLOAD/$BROWSER_REPO/releases/download/$version/$BROWSER_ASSET" "$work/browser.zip" || { log "download of the extension $version failed"; return 1; }
      if get "$DOWNLOAD/$BROWSER_REPO/releases/download/$version/$BROWSER_ASSET.sha256" "$work/browser.zip.sha256"; then
        [ "$(cut -d' ' -f1 "$work/browser.zip.sha256")" = "$(sha256sum "$work/browser.zip" | cut -d' ' -f1)" ] || { log "extension $version: sha256 does not match"; return 1; }
      fi
      mkdir -p "$new"
      python3 -c 'import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$work/browser.zip" "$new" || { log "could not unpack the extension $version"; return 1; }
      [ -f "$new/manifest.json" ] || { log "extension $version has no manifest.json"; return 1; }
      chmod -R a+rX "$new"
      ;;
    shims)
      get "$API/repos/$SHIMS_REPO/tarball/$version" "$work/shims.tar.gz" || { log "download of the shims $version failed"; return 1; }
      unpack_tarball "$work/shims.tar.gz" "$work/installer" || { log "could not unpack the shims $version"; return 1; }
      cp -a "$dir" "$new"
      for f in "$new"/*.py; do
        [ -f "$f" ] || continue
        b=${f##*/}
        [ -f "$work/installer/shims/$b" ] && cp "$work/installer/shims/$b" "$f"
      done
      ;;
  esac
  if [ -d "$dir" ]; then
    owner=$(stat -c %u:%g "$dir")
    chown -R "$owner" "$new" 2>/dev/null || true
  fi
  return 0
}

swap_in() {
  dir=$(dir_for "$1")
  rm -rf "$dir.prev"
  if [ -d "$dir" ]; then mv "$dir" "$dir.prev" || return 1; fi
  mv "$dir.new" "$dir" || { [ -d "$dir.prev" ] && mv "$dir.prev" "$dir"; return 1; }
}

swap_back() {
  dir=$(dir_for "$1")
  [ -d "$dir.prev" ] || return 0
  rm -rf "$dir.failed"
  [ -d "$dir" ] && mv "$dir" "$dir.failed"
  mv "$dir.prev" "$dir"
}

refresh_bot_ui() {
  [ -d "$UI_DIR/ui" ] && [ -d "$TARGET_DIR" ] || return 0
  rm -rf "$TARGET_DIR/ui.new"
  cp -a "$UI_DIR/ui" "$TARGET_DIR/ui.new" && rm -rf "$TARGET_DIR/ui" && mv "$TARGET_DIR/ui.new" "$TARGET_DIR/ui"
  if [ -d "$TARGET_DIR.prev/ui/site" ] && [ ! -d "$TARGET_DIR/ui/site" ]; then cp -a "$TARGET_DIR.prev/ui/site" "$TARGET_DIR/ui/site"; fi
}

restart_all() {
  sc restart "$SERVICE" || true
  if echo " $pending " | grep -q " shims "; then
    for s in $SHIM_SERVICES; do sc restart "$s" || true; done
  fi
}

healthy() {
  i=0
  while [ "$i" -lt "$HEALTH_TIMEOUT" ]; do
    ok=1
    sc is-active --quiet "$SERVICE" && dash status >/dev/null 2>&1 || ok=0
    if [ "$ok" = 1 ] && echo " $pending " | grep -q " shims "; then
      for s in $SHIM_SERVICES; do sc is-active --quiet "$s" || ok=0; done
    fi
    [ "$ok" = 1 ] && return 0
    sleep 2
    i=$((i + 2))
  done
  return 1
}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

pending=""
plan=""
for part in $PARTS; do
  ch=$(channel_for "$part")
  avail=$(available "$part") || avail="?"
  cur=$(cat "$STATE_DIR/$part.last" 2>/dev/null || true)
  fail=$(cat "$STATE_DIR/$part.failed" 2>/dev/null || true)
  if [ "$avail" = "?" ]; then state="cannot read the $ch versions"
  elif [ -z "$avail" ]; then state="no $ch release yet"
  elif [ "$avail" = "$cur" ]; then state="up to date"
  elif [ "$avail" = "$fail" ] && [ "$now" = 0 ]; then state="skipped, failed before"
  else
    state="update ready"
    pending="$pending $part"
    eval "want_$part=\$avail"
  fi
  plan="$plan$(printf '%-8s %-7s current %-16s available %-16s %s' "$part" "$ch" "${cur:-unknown}" "${avail:-none}" "$state")
"
done
pending=${pending# }

if [ "$mode" = status ]; then
  echo "enabled:  $AUTO_UPDATE_ENABLED"
  echo "service:  $SERVICE ($SERVICE_SCOPE)"
  printf '%s' "$plan"
  exit 0
fi

if [ -z "$pending" ]; then
  if [ "$mode" = dry ] || [ "$now" = 1 ]; then printf '%snothing to update\n' "$plan"; fi
  if [ "$now" = 1 ]; then case "$plan" in *"cannot read"*) exit 4 ;; esac; fi
  exit 0
fi

if [ "$mode" = dry ]; then
  printf '%s' "$plan"
  echo "would update: $pending"
  echo "  download and check each part, snapshot every touched folder, swap them in together"
  echo "  keep: bot $EXCLUDES; cinder-ui $(ui_keep)"
  echo "  wait until she is idle, restart once, roll everything back if she is not up in ${HEALTH_TIMEOUT}s"
  why=$(busy)
  [ -n "$why" ] && echo "right now it would wait: $why"
  exit 0
fi

if [ "$now" = 1 ] && ! sc is-active --quiet "$SERVICE"; then why=; else why=$(busy); fi
if [ -n "$why" ]; then
  log "updates ready for $pending, waiting: $why"
  if [ "$now" = 1 ]; then echo "try again when she is free"; exit 3; fi
  exit 0
fi

log "updating $pending"
touched=""
for part in $pending; do
  eval "v=\$want_$part"
  stage "$part" "$v" || {
    for p in $PARTS; do rm -rf "$(dir_for "$p").new"; done
    echo "$v" > "$STATE_DIR/$part.failed"
    die "$part $v could not be prepared, nothing was changed"
  }
done
if echo " $pending " | grep -q " ui " && ! echo " $pending " | grep -q " bot "; then
  rm -rf "$TARGET_DIR.new"
  cp -a "$TARGET_DIR" "$TARGET_DIR.new" || die "could not snapshot the bot"
  pending="$pending bot"
  eval "want_bot=current"
fi
for part in $pending; do
  if swap_in "$part"; then touched="$touched $part"; else
    for p in $touched; do swap_back "$p"; done
    die "could not swap in $part, everything put back"
  fi
done
if echo " $pending " | grep -q " ui "; then refresh_bot_ui; fi
restart_all
if healthy; then
  for part in $pending; do
    eval "v=\$want_$part"
    [ "$v" = current ] || echo "$v" > "$STATE_DIR/$part.last"
  done
  log "updated: $pending"
  exit 0
fi

log "she did not come up after updating $pending, rolling everything back"
for part in $touched; do swap_back "$part"; done
for part in $pending; do
  eval "v=\$want_$part"
  [ "$v" = current ] || echo "$v" > "$STATE_DIR/$part.failed"
done
restart_all
if healthy; then log "rolled back"; else log "rolled back, but $SERVICE still does not come up, check: journalctl -u $SERVICE"; fi
exit 1
