#!/bin/sh
# Verdict on a frame log: compares its "budget v1:" line against
# budgets.conf. Usage: verdict.sh <frames.txt> [budgets.conf]
# Exit 0 all within budget, 1 at least one over, 2 no budget line.
set -eu
log=${1:?usage: verdict.sh <frames.txt> [budgets.conf]}
conf=${2:-$(dirname "$0")/budgets.conf}

line=$(grep '^budget v1:' "$log" || true)
if [ -z "$line" ]; then
    echo "NO VERDICT: no 'budget v1:' line in $log (log from an older build?)"
    exit 2
fi

awk -v line="$line" '
BEGIN {
    n = split(line, f, " ")
    for (i = 1; i <= n; i++)
        if (split(f[i], kv, "=") == 2)
            v[kv[1]] = kv[2]
}
/^[[:space:]]*(#|$)/ { next }
{
    key = $1; max = $2
    if (!(key in v)) {
        printf "MISS  %-20s not in the log line\n", key
        bad = 1
    } else if (v[key] + 0 > max + 0) {
        printf "FAIL  %-20s %s, budget %s\n", key, v[key], max
        bad = 1
    } else
        printf "ok    %-20s %s, budget %s\n", key, v[key], max
}
END { exit bad }
' "$conf"
