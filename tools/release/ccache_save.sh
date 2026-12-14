#!/usr/bin/env bash
# Run after ccache -z and a successful build. Keep the existing snapshot when
# fewer than 5% of cacheable compilations missed. Changes accumulate against
# the last saved cache until a refresh is worthwhile. Unknown stats save as usual.
set -eu
save=true
if stats=$(ccache --print-stats); then
    if awk '
        NF == 2 && $1 == "direct_cache_hit" && $2 ~ /^[0-9]+$/ { direct = $2; d++ }
        NF == 2 && $1 == "preprocessed_cache_hit" && $2 ~ /^[0-9]+$/ { pre = $2; p++ }
        NF == 2 && $1 == "cache_miss" && $2 ~ /^[0-9]+$/ { misses = $2; m++ }
        END {
            total = direct + pre + misses
            exit !(d == 1 && p == 1 && m == 1 && total > 0 && 20 * misses < total)
        }
    ' <<< "${stats//$'\r'/}"; then
        save=false
    fi
fi
echo "Save compiler cache: $save"
echo "save=$save" >> "$GITHUB_OUTPUT"
