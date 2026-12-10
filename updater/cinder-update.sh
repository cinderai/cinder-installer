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
      AUTO_UPDATE_ENABLED|REPO|CHANNEL|ASSET|TARGET_DIR|SERVICE|SERVICE_SCOPE|CINDER_ENV|STATE_DIR|HEALTH_TIMEOUT|EXCLUDES|GH_TOKEN) eval "$k=\$v" ;;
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
API=${GITHUB_API:-https://api.github.com}
DOWNLOAD=${GITHUB_DOWNLOAD:-https://github.com}
SYSTEMCTL=${SYSTEMCTL:-systemctl}
GH_TOKEN=${GH_TOKEN:-}

mode=run
case "${1:-}" in
  "") ;;
  --dry-run) mode=dry ;;
  --status) mode=status ;;
  -h|--help) echo "usage: cinder-update.sh [--dry-run|--status]"; exit 0 ;;
  *) echo "unknown option $1" >&2; exit 2 ;;
esac

if [ "$mode" = run ] && [ "$AUTO_UPDATE_ENABLED" != 1 ]; then
  exit 0
fi

case "$CHANNEL" in
  stable) branch=main ;;
  beta|dev) branch=$CHANNEL ;;
  *) echo "CHANNEL must be stable, beta or dev, not '$CHANNEL'" >&2; exit 2 ;;
esac

[ -n "$TARGET_DIR" ] || { echo "TARGET_DIR is not set in $ENV_FILE" >&2; exit 2; }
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
    printf 'header = "Authorization: Bearer %s"\n' "$GH_TOKEN" | curl -fsSL --max-time 60 -K - -o "$2" "$1"
  else
    curl -fsSL --max-time 60 -o "$2" "$1"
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

latest_tag() {
  work=$1
  if [ "$CHANNEL" = stable ]; then
    get "$API/repos/$REPO/releases/latest" "$work/rel.json" || return 1
    python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get("tag_name", ""))' "$work/rel.json"
  else
    get "$API/repos/$REPO/releases?per_page=40" "$work/rel.json" || return 1
    python3 -c '
import json, re, sys
rel = [r for r in json.load(open(sys.argv[1])) if r.get("prerelease") and not r.get("draft") and re.match(r"^" + sys.argv[2] + r"-[0-9a-f]{7,40}$", r.get("tag_name", ""))]
rel.sort(key=lambda r: r.get("created_at", ""))
print(rel[-1]["tag_name"] if rel else "")
' "$work/rel.json" "$branch"
  fi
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

healthy() {
  i=0
  while [ "$i" -lt "$HEALTH_TIMEOUT" ]; do
    if sc is-active --quiet "$SERVICE" && dash status >/dev/null 2>&1; then return 0; fi
    sleep 2
    i=$((i + 2))
  done
  return 1
}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

tag=$(latest_tag "$work") || die "could not read the $CHANNEL releases of $REPO"
last=$(cat "$STATE_DIR/last" 2>/dev/null || true)
failed=$(cat "$STATE_DIR/failed" 2>/dev/null || true)

if [ "$mode" = status ]; then
  echo "enabled:  $AUTO_UPDATE_ENABLED"
  echo "channel:  $CHANNEL (follows $branch)"
  echo "repo:     $REPO"
  echo "folder:   $TARGET_DIR"
  echo "service:  $SERVICE ($SERVICE_SCOPE)"
  echo "deployed: ${last:-unknown}"
  echo "latest:   ${tag:-no $CHANNEL release yet}"
  [ -n "$failed" ] && echo "failed:   $failed (waiting for a newer release)"
  exit 0
fi

[ -n "$tag" ] || { log "no $CHANNEL release of $REPO yet"; exit 0; }
case "$tag" in "$branch"-*) ;; *) die "release tag $tag does not belong to $branch" ;; esac
if [ "$tag" = "$last" ]; then
  [ "$mode" = dry ] && echo "$tag is already deployed, nothing to do"
  exit 0
fi
if [ "$tag" = "$failed" ]; then
  [ "$mode" = dry ] && echo "$tag failed before and was rolled back, waiting for a newer one"
  exit 0
fi

if [ "$mode" = dry ]; then
  echo "would update $SERVICE in $TARGET_DIR from ${last:-unknown} to $tag ($CHANNEL)"
  echo "  download $DOWNLOAD/$REPO/releases/download/$tag/$ASSET and check its sha256"
  echo "  keep: $EXCLUDES"
  echo "  wait until she is idle, restart $SERVICE, roll back if it does not come up in ${HEALTH_TIMEOUT}s"
  why=$(busy)
  [ -n "$why" ] && echo "right now it would wait: $why"
  exit 0
fi

why=$(busy)
if [ -n "$why" ]; then
  log "$tag is ready, waiting: $why"
  exit 0
fi

log "updating to $tag"
get "$DOWNLOAD/$REPO/releases/download/$tag/$ASSET" "$work/$ASSET" || die "download of $tag failed"
if get "$DOWNLOAD/$REPO/releases/download/$tag/$ASSET.sha256" "$work/$ASSET.sha256"; then
  want=$(cut -d' ' -f1 "$work/$ASSET.sha256")
  got=$(sha256sum "$work/$ASSET" | cut -d' ' -f1)
  [ "$want" = "$got" ] || die "$tag: sha256 does not match, not deploying"
else
  die "$tag has no $ASSET.sha256, not deploying"
fi

new=$TARGET_DIR.new
prev=$TARGET_DIR.prev
rm -rf "$new"
mkdir -p "$new"
tar -xzf "$work/$ASSET" -C "$new" || die "could not unpack $tag"
[ -x "$new/cinder" ] || die "$tag has no cinder binary"
set -f
for pattern in $EXCLUDES; do
  set +f
  name=${pattern%/}
  for item in "$TARGET_DIR"/$name; do
    [ -e "$item" ] || [ -L "$item" ] || continue
    rm -rf "${new:?}/${item##*/}"
    cp -a "$item" "$new/"
  done
  set -f
done
set +f
owner=$(stat -c %u:%g "$TARGET_DIR")
chown -R "$owner" "$new" 2>/dev/null || true

rm -rf "$prev"
mv "$TARGET_DIR" "$prev" || die "could not move the old build aside"
mv "$new" "$TARGET_DIR" || { mv "$prev" "$TARGET_DIR"; die "could not put the new build in place"; }
sc restart "$SERVICE" || true
if healthy; then
  echo "$tag" > "$STATE_DIR/last"
  log "updated to $tag"
  exit 0
fi

log "$tag did not come up, rolling back"
rm -rf "$TARGET_DIR.failed"
mv "$TARGET_DIR" "$TARGET_DIR.failed"
mv "$prev" "$TARGET_DIR"
sc restart "$SERVICE" || true
echo "$tag" > "$STATE_DIR/failed"
if healthy; then log "rolled back to ${last:-the previous build}"; else log "rolled back, but $SERVICE still does not come up, check: journalctl -u $SERVICE"; fi
exit 1
