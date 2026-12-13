#!/bin/sh
# A stand-in for nasm: writes the scenario's report.json (with @DIR@ replaced
# by this folder) to the --diagnostics-file it is given, creates the program
# the report names, and exits with the status in exit_status (default 0).
# Without report.json it writes nothing, like an nasm too old to know the
# option.
dir=$(cd "$(dirname "$0")" && pwd)
echo "$*" >"$dir/tool_args"
for a in "$@"; do
  case $a in --diagnostics-file=*) report=${a#--diagnostics-file=} ;; esac
done
if [ -f "$dir/report.json" ] && [ -n "${report:-}" ]; then
  sed "s|@DIR@|$dir|g" "$dir/report.json" >"$report"
  out=$(sed -n 's/.*"output": *"\([^"]*\)".*/\1/p' "$report")
  [ -n "$out" ] && : >"$out"
fi
exit "$(cat "$dir/exit_status" 2>/dev/null || echo 0)"
