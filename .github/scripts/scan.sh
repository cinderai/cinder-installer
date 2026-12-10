#!/bin/sh
set -u
cd "$(dirname "$0")/../.." || exit 1
files=$(git ls-files 2>/dev/null || find . -type f -not -path './.git/*' -not -path './build/*')
bad=0
hit() {
  printf 'FOUND %s:\n%s\n\n' "$1" "$2"
  bad=1
}
scan() {
  out=$(printf '%s\n' "$files" | grep -v -e '^docs/.*\.png$' -e '^LICENSE$' | while IFS= read -r f; do grep -HnE "$2" "$f" 2>/dev/null; done | grep -vE "${3:-^$}")
  [ -n "$out" ] && hit "$1" "$out"
}
scan "Discord bot token" '[MNO][A-Za-z0-9_-]{23,27}\.[A-Za-z0-9_-]{6}\.[A-Za-z0-9_-]{27,}' 'MTIzNDU2Nzg5MDEyMzQ1Njc4OQ'
scan "GitHub token" 'gh[pousr]_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{50,}'
scan "cloud key" 'AKIA[0-9A-Z]{16}|xox[abpr]-[A-Za-z0-9-]{10,}|sk-[A-Za-z0-9]{32,}'
scan "private key" '-----BEGIN [A-Z ]*PRIVATE KEY-----'
scan "email address" '[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}' '@example\.(com|net|org)|@[a-z.-]*\.example[^a-z]|noreply@|users\.noreply\.github\.com|git@github\.com'
scan "IP address" '(^|[^0-9.])([0-9]{1,3}\.){3}[0-9]{1,3}([^0-9.]|$)' '127\.0\.0\.1|0\.0\.0\.0|192\.0\.2\.|198\.51\.100\.|203\.0\.113\.|1\.1\.1\.1|[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+[.:]?[0-9]*[a-z]|v[0-9]+\.[0-9]+\.[0-9]+\.[0-9]|python3\.[0-9]'
scan "home folder" '/home/[a-z][a-z0-9_-]*' '/home/example|/home/cinder|P/home'
if [ "$bad" = 0 ]; then echo "scan clean"; fi
exit "$bad"
