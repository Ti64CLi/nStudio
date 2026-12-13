#!/bin/sh
# Editor tests: the real editor, run on the build machine from key scripts
# (tests/editor_host.c), each scenario checked against what it should show and
# leave on disk.
#
#   sh tests/editor/run.sh <editor_host> [scenario...]
#
# Each folder under scenarios/ is one scenario, played in a scratch copy of
# itself under tests/build/editor/<name>, made over a copy of common/ (a
# program of two files, a nstudio.cfg and a tool.sh) so it can replace any of
# them:
#
#   script        the keys to press (the syntax is in tests/editor_host.c)
#   open          the name of the file to open; none opens an empty buffer
#   expect        the checks, one per line ('#' starts a comment):
#                   has <text>        the output shows <text> somewhere
#                   lacks <text>      ...and never shows it
#                   final <text>      the last screen shows it
#                   notfinal <text>   ...and does not
#                   same <file> <ref> <file> in the scratch copy is <ref>,
#                                     byte for byte (<ref> is in the scenario)
#                   exists <file>     <file> is in the scratch copy
#                   absent <file>     ...and is not
#   anything else is copied along: sources, a nstudio.cfg (where @DIR@ stands
#   for the scratch copy's path), a tool.sh to build with.
#
# The output - every snap, the final screen and what nl_exec ran - is kept in
# the scratch copy's `output`, to look at when a check fails.
set -u

[ $# -ge 1 ] || { echo "usage: $0 <editor_host> [scenario...]" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
shift
here=$(cd "$(dirname "$0")" && pwd)
build=$(cd "$here/../.." && pwd)/tests/build/editor
mkdir -p "$build"

if [ $# -eq 0 ]; then
  set -- $(ls "$here/scenarios")
fi

pass=0
fail=0

for name in "$@"; do
  scen=$here/scenarios/$name
  work=$build/$name
  rm -rf "$work"
  mkdir -p "$work"
  cp -R "$here/common/." "$work/"
  cp -R "$scen/." "$work/"
  [ -f "$work/nstudio.cfg" ] && sed -i "s|@DIR@|$work|g" "$work/nstudio.cfg"

  file=
  [ -f "$scen/open" ] && file=$work/$(cat "$scen/open")
  (cd "$work" && "$bin" script $file) >"$work/output" 2>&1
  rc=$?
  sed -n '/^--- final screen ---$/,$p' "$work/output" >"$work/final"

  bad=
  [ $rc -eq 0 ] || bad="harness exit status $rc"
  while IFS= read -r line; do
    case $line in '' | '#'*) continue ;; esac
    verb=${line%% *}
    arg=${line#* }
    ok=1
    case $verb in
    has) grep -qF -- "$arg" "$work/output" || ok=0 ;;
    lacks) ! grep -qF -- "$arg" "$work/output" || ok=0 ;;
    final) grep -qF -- "$arg" "$work/final" || ok=0 ;;
    notfinal) ! grep -qF -- "$arg" "$work/final" || ok=0 ;;
    same) cmp -s "$work/${arg%% *}" "$scen/${arg#* }" || ok=0 ;;
    exists) [ -e "$work/$arg" ] || ok=0 ;;
    absent) [ ! -e "$work/$arg" ] || ok=0 ;;
    *) ok=0 ;;
    esac
    [ $ok -eq 1 ] || bad="${bad:+$bad; }$line"
  done <"$scen/expect"

  if [ -z "$bad" ]; then
    pass=$((pass + 1))
  else
    echo "FAIL $name: $bad"
    echo "    (output in $work/output)"
    fail=$((fail + 1))
  fi
done

echo "-----------------------------------"
echo "$pass passed, $fail failed"
[ $fail -eq 0 ]
