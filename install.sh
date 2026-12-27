#!/bin/sh
set -eu

main() {

build_only=0
check=0
yes=0
safe=0
prebuilt=0
channel=stable
ichannel=
want=
for a in "$@"; do
  if [ -n "$want" ]; then
    if [ "$want" = channel ]; then channel=$a; else ichannel=$a; fi
    want=
    continue
  fi
  case "$a" in
    --prebuilt) prebuilt=1 ;;
    --channel) want=channel ;;
    --channel=*) channel=${a#--channel=} ;;
    --installer-channel) want=installer ;;
    --installer-channel=*) ichannel=${a#--installer-channel=} ;;
    --test|--dry-run) safe=1 ;;
    --build-only) build_only=1 ;;
    --check) check=1 ;;
    --yes|-y) yes=1 ;;
  esac
done

say() { printf '%s\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }

if [ "$want" = channel ]; then die "--channel needs stable, beta or dev"; fi
if [ -n "$want" ]; then die "--installer-channel needs stable, beta or dev"; fi
check_channel() {
  case "$1" in
    stable|beta|dev) ;;
    *) die "the channel must be stable, beta or dev, not '$1'" ;;
  esac
}
check_channel "$channel"
[ -z "$ichannel" ] || check_channel "$ichannel"
[ -n "$ichannel" ] || ichannel=$channel
if [ "$channel" != stable ] || [ "$ichannel" != stable ]; then
  say "channel: $channel (installer prebuilt: $ichannel). Beta and dev are not the stable release, dev may break."
fi

ask() {
  printf '%s [y/N] ' "$1"
  if [ "$yes" = 1 ]; then say yes; return 0; fi
  ans=
  if [ -t 0 ]; then read -r ans || ans=
  elif [ -r /dev/tty ]; then read -r ans < /dev/tty || ans=
  fi
  case "$ans" in y|Y|yes|YES) return 0 ;; *) return 1 ;; esac
}

fetch() {
  if command -v curl >/dev/null 2>&1; then curl -fsSL -o "$2" "$1"
  elif command -v wget >/dev/null 2>&1; then wget -q -O "$2" "$1"
  else die "curl or wget is needed to download the installer"; fi
}

bootstrap() {
  branch=$ichannel
  [ "$branch" = stable ] && branch=main
  dest=${CINDER_INSTALLER_DIR:-${HOME:-/tmp}/.local/share/cinder-installer}
  url=${CINDER_INSTALLER_URL:-https://github.com/cinderai/cinder-installer/archive/refs/heads/$branch.tar.gz}
  if [ -e "$dest" ] && [ ! -f "$dest/src/main.c" ]; then die "$dest is something else, move it away or set CINDER_INSTALLER_DIR"; fi
  command -v tar >/dev/null 2>&1 || die "tar is needed to unpack the installer"
  command -v gzip >/dev/null 2>&1 || die "gzip is needed to unpack the installer"
  mkdir -p "$(dirname "$dest")"
  new=$(mktemp -d "$dest.XXXXXX")
  say "downloading the installer ($branch) to $dest"
  if ! fetch "$url" "$new/i.tar.gz" 2>/dev/null && [ -z "${CINDER_INSTALLER_URL:-}" ] && command -v gh >/dev/null 2>&1; then
    say "that needs a login, trying your gh account"
    gh api "repos/cinderai/cinder-installer/tarball/$branch" > "$new/i.tar.gz" 2>/dev/null || rm -f "$new/i.tar.gz"
  fi
  if [ ! -s "$new/i.tar.gz" ] || ! tar -xzf "$new/i.tar.gz" -C "$new"; then
    rm -rf "$new"
    die "could not download $url"
  fi
  set -- "$new"/*/install.sh "$@"
  got=$(dirname "$1")
  shift
  if [ ! -f "$got/src/main.c" ]; then rm -rf "$new"; die "that download is not the installer"; fi
  rm -rf "$dest"
  mv "$got" "$dest"
  rm -rf "$new"
  if (: < /dev/tty) 2>/dev/null; then exec sh "$dest/install.sh" "$@" < /dev/tty; fi
  exec sh "$dest/install.sh" "$@" < /dev/null
}

here=
case "$0" in
  */*|install.sh) if [ -f "$(dirname "$0")/src/main.c" ]; then here=$(cd "$(dirname "$0")" && pwd); fi ;;
esac
if [ -z "$here" ]; then bootstrap "$@"; fi
cd "$here"

pm=
for p in apt-get dnf pacman zypper apk xbps-install; do
  if command -v "$p" >/dev/null 2>&1; then pm=$p; break; fi
done

need_pkgs() {
  case "$pm" in
    apt-get) say "build-essential" ;;
    dnf) say "gcc glibc-devel" ;;
    pacman) say "gcc" ;;
    zypper) say "gcc glibc-devel" ;;
    apk) say "build-base" ;;
    xbps-install) say "gcc" ;;
    *) say "" ;;
  esac
}

branch_hint() {
  b=$1
  [ "$b" = stable ] && b=main
  cur=$(git rev-parse --abbrev-ref HEAD 2>/dev/null || true)
  if [ -n "$cur" ] && [ "$cur" != "$b" ]; then
    say "this checkout is on $cur. For the $b installer from source: git fetch origin $b && git checkout $b"
  fi
}

fetch_prebuilt() {
  arch=$(uname -m)
  f=cinder-installer-linux-$arch.tar.gz
  if [ "$ichannel" = stable ]; then
    base=https://github.com/cinderai/cinder-installer/releases/latest/download
  else
    tag=$(curl -fsSL "https://api.github.com/repos/cinderai/cinder-installer/releases?per_page=50" 2>/dev/null | grep -o "\"tag_name\": *\"$ichannel-[0-9a-f]*\"" | head -n1 | sed 's/.*"\([^"]*\)"$/\1/')
    if [ -z "$tag" ]; then
      say "no $ichannel prerelease of the installer yet"
      branch_hint "$ichannel"
      return 1
    fi
    base=https://github.com/cinderai/cinder-installer/releases/download/$tag
  fi
  mkdir -p build
  say "downloading the prebuilt installer ($f, $ichannel)"
  curl -fsSL -o "build/$f" "$base/$f" || return 1
  curl -fsSL -o "build/$f.sha256" "$base/$f.sha256" || return 1
  want=$(cut -d' ' -f1 "build/$f.sha256")
  got=$(sha256sum "build/$f" | cut -d' ' -f1)
  [ "$want" = "$got" ] || die "the prebuilt installer's checksum does not match, nothing was run"
  tar -xzf "build/$f" -C build
  rm -f "build/$f" "build/$f.sha256"
  [ -x build/cinder-installer ] || die "the prebuilt archive had no cinder-installer in it"
  say "checksum ok"
}

install_pkgs() {
  if [ "$safe" = 1 ]; then die "test mode and dry runs need a C compiler already (gcc or clang). Nothing was installed."; fi
  pk=$(need_pkgs)
  [ -n "$pk" ] || die "no C compiler, and no package manager I know. Install gcc or clang, then run this again."
  case "$pm" in
    apt-get) cmd="apt-get update -q && apt-get install -y -q $pk" ;;
    dnf) cmd="dnf install -y $pk" ;;
    pacman) cmd="pacman -Syu --needed --noconfirm $pk" ;;
    zypper) cmd="zypper --non-interactive install $pk" ;;
    apk) cmd="apk add $pk" ;;
    xbps-install) cmd="xbps-install -Sy $pk" ;;
  esac
  say "The installer is a small C program and needs a C compiler to build: $pk"
  if [ "$(id -u)" = 0 ]; then
    ask "Install it now?" || die "stopped, nothing was installed"
    sh -c "$cmd"
  else
    command -v sudo >/dev/null 2>&1 || die "sudo is missing. As root run: $cmd"
    ask "Install it now with sudo ($cmd)?" || die "stopped, nothing was installed"
    sudo sh -c "$cmd"
  fi
}

cc=${CC:-}
if [ -z "$cc" ]; then
  for c in cc gcc clang; do
    if command -v "$c" >/dev/null 2>&1; then cc=$c; break; fi
  done
fi

if [ "$prebuilt" = 1 ]; then
  if fetch_prebuilt; then use_prebuilt=1
  elif [ "$ichannel" != stable ]; then say "building it from this checkout instead"; use_prebuilt=0
  else die "could not download the prebuilt installer"; fi
else
  use_prebuilt=0
fi

mkdir -p build/obj
probe=build/obj/probe
printf '#include <stdio.h>\n#include <stdlib.h>\nint main(void){puts("ok");return 0;}\n' > "$probe.c"
if [ "$use_prebuilt" = 0 ] && { [ -z "$cc" ] || ! "$cc" -o "$probe" "$probe.c" >/dev/null 2>&1; }; then
  if ask "No working C compiler here. Download the prebuilt installer instead (checksum checked, nothing installed)?" && fetch_prebuilt; then
    use_prebuilt=1
  else
    install_pkgs
  fi
fi
if [ "$use_prebuilt" = 0 ] && { [ -z "$cc" ] || ! "$cc" -o "$probe" "$probe.c" >/dev/null 2>&1; }; then
  if [ -z "$cc" ]; then
    for c in cc gcc clang; do
      if command -v "$c" >/dev/null 2>&1; then cc=$c; break; fi
    done
  fi
  if [ -z "$cc" ] || ! "$cc" -o "$probe" "$probe.c" >/dev/null 2>&1; then die "the compiler still does not work"; fi
fi
rm -f "$probe" "$probe.c"

if [ ! -s vendor/goome.h ]; then
  say "fetching goome.h"
  mkdir -p vendor
  curl -fsSL -o vendor/goome.h https://raw.githubusercontent.com/goome-ui/c-goome/v0.5.8/goome.h || die "could not download goome.h"
fi

ccx() {
  "$cc" -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation -Ivendor -Isrc "$@"
}

build() {
  set --
  for n in util cfg models hw detect exec tasks access app answers ui_text ui_tui ui_gui main; do
    o=build/obj/$n.o
    if [ ! -f "$o" ] || [ -n "$(find "src/$n.c" src/core.h -newer "$o")" ]; then
      ccx -c "src/$n.c" -o "$o"
    fi
    set -- "$@" "$o"
  done
  if [ ! -f build/obj/goome_impl.o ] || [ -n "$(find vendor/goome.h -newer build/obj/goome_impl.o)" ]; then
    say "building goome (takes a few seconds the first time)"
    "$cc" -std=c99 -O2 -w -Ivendor -c src/goome_impl.c -o build/obj/goome_impl.o
  fi
  "$cc" -o build/cinder-installer "$@" build/obj/goome_impl.o -lm -ldl -lpthread
}

unit_tests() {
  set --
  for n in util cfg models hw detect exec tasks access app answers; do set -- "$@" "build/obj/$n.o"; done
  ccx -o build/core_test tests/core_test.c "$@" -lm -ldl -lpthread
  ./build/core_test
}

if [ "$use_prebuilt" = 0 ]; then build; fi
if [ "$check" = 1 ]; then
  unit_tests
  exit $?
fi
if [ "$build_only" = 1 ]; then
  say "built build/cinder-installer"
  exit 0
fi

exec ./build/cinder-installer "$@"
}

main "$@"
