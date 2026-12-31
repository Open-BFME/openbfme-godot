#!/usr/bin/env bash
# Run after ccache -z and a successful build. First drop every object this build did not use (a restored snapshot keeps the times of
# its files, and a hit renews them): a snapshot holds one build's objects, not the leftovers of older ones, so several fit into GitHub's
# 10 GB and none pushes another out.
# Then keep the existing snapshot when fewer than 1% of cacheable compilations missed: every pull request compiles again what the
# snapshot lacks. Changes accumulate against the last saved cache until a refresh is worthwhile. Unknown stats save as usual.
set -eu
save=true
if stats=$(ccache --print-stats); then
    stats=${stats//$'\r'/}
    zeroed=$(awk 'NF == 2 && $1 == "stats_zeroed_timestamp" && $2 ~ /^[1-9][0-9]*$/ { print $2 }' <<< "$stats")
    if [ -n "$zeroed" ]; then
        ccache --evict-older-than "$(( $(date +%s) - zeroed + 10 ))s"
        ccache -s
    fi
    if awk '
        NF == 2 && $1 == "direct_cache_hit" && $2 ~ /^[0-9]+$/ { direct = $2; d++ }
        NF == 2 && $1 == "preprocessed_cache_hit" && $2 ~ /^[0-9]+$/ { pre = $2; p++ }
        NF == 2 && $1 == "cache_miss" && $2 ~ /^[0-9]+$/ { misses = $2; m++ }
        END {
            total = direct + pre + misses
            exit !(d == 1 && p == 1 && m == 1 && total > 0 && 100 * misses < total)
        }
    ' <<< "$stats"; then
        save=false
    fi
fi
echo "Save compiler cache: $save"
echo "save=$save" >> "$GITHUB_OUTPUT"
