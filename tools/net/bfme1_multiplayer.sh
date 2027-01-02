#!/bin/bash
# BFME1's own multiplayer screens end to end (docs/BFME1.md, Multiplayer): two headless clients that only move and press the mouse
# (godot/tests/bfme1_multiplayer_test.gd) go from the main menu into a game against each other and play it for 150 logic frames.
#   lan     Multiplayer, Network, Create Game / a row of the list and Join Game, Play Game; the two talk over 127.0.0.1
#   online  Multiplayer, Online, Log In, Custom Match, Host / a row and Join, Play Game; against a lobby (services/online/lobby), a relay
#           (openbfme_relay) and the platform's fake (tools/platform_fake) of the script's own, never the public service. Needs Node.js.
# DISPLAY_ARGS: the engine's display arguments in place of --headless, for pictures of every step in BFME1_MP_SHOTS (an existing folder).
# Pass: both clients end with PASS, their state hashes agree at every printed frame, and no desync.
#   tools/net/bfme1_multiplayer.sh lan|online <out dir>      (from the worktree; BFME1_INSTALL set; RELAY=<openbfme_relay>, default $B/relay/openbfme_relay)
set -u
WT=$(pwd)
WAY=${1:?usage: bfme1_multiplayer.sh lan|online <out dir>}
OUT=${2:?usage: bfme1_multiplayer.sh lan|online <out dir>}
RELAY=${RELAY:-${B:-}/relay/openbfme_relay}
GODOT=${GODOT:-godot}
NODE=${NODE:-node}
PROJECT=${PROJECT:-$WT/godot}
case "$WAY" in lan|online) ;; *) echo "BFME1MP: the way is lan or online, not $WAY"; exit 1;; esac
[ -n "${BFME1_INSTALL:-}" ] || { echo "BFME1MP SKIP: BFME1_INSTALL is not set"; exit 77; }
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
port() { python3 -c "import socket;s=socket.socket(socket.AF_INET,socket.$1);s.bind(('127.0.0.1',0));print(s.getsockname()[1])"; }
D=$(mktemp -d /tmp/openbfme-bfme1-mp.XXXX)
mkdir -p "$D/data" "$D/home-a" "$D/home-b" "$D/relaylog"
SERVERS=()
if [ "$WAY" = online ]; then
  LPORT=$(port SOCK_STREAM); FPORT=$(port SOCK_STREAM); RPORT=$(port SOCK_DGRAM)
  KEY=000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f
  (umask 077; printf '1:%s\n' $KEY > "$D/keys.txt")
  "$RELAY" --bind 127.0.0.1:$RPORT --keys "$D/keys.txt" --log-dir "$D/relaylog" --status "$D/rs.json" --stats-s 0 --idle-s 120 > "$OUT/relay.log" 2>&1 & SERVERS+=($!)
  LOBBY_BIND=127.0.0.1:$LPORT LOBBY_DATA="$D/data" TICKET_KEYS="1:$KEY" SESSION_KEY=a0a1a2a3a4a5a6a7a8a9aaabacadaeaf RELAYS="local=127.0.0.1:$RPORT" \
    "$NODE" "$WT/services/online/lobby/src/server.mjs" > "$OUT/lobby.log" 2>&1 & SERVERS+=($!)
  python3 -S "$WT/tools/platform_fake/fake_server.py" --admin-token bfme1-mp --port $FPORT > "$OUT/platform.log" 2>&1 & SERVERS+=($!)
  sleep 2
  ARGS=(--online-lobby=http://127.0.0.1:$LPORT --platform-url=http://127.0.0.1:$FPORT/v1)
else
  ARGS=(--lan-targets=127.0.0.1 --lan-port-base=$(port SOCK_DGRAM))
fi
client() { # client <a|b> <role> <args...>
  local c=$1 role=$2
  shift 2
  HOME="$D/home-$c" XDG_DATA_HOME="$D/home-$c/.local/share" BFME1_MP_ROLE=$role timeout -k 5 260 "$GODOT" ${DISPLAY_ARGS:---headless} --audio-driver Dummy --path "$PROJECT" \
    --script res://tests/bfme1_multiplayer_test.gd -- --game=bfme1 --movies=off --no-update-check "${ARGS[@]}" "$@" > "$OUT/$WAY-$c.log" 2>&1
}
client a "$WAY-host" --net-name=Elrond & AP=$!
client b "$WAY-join" --net-name=Gimli --online-name=Gimli & BP=$!
wait $AP; AR=$?
wait $BP; BR=$?
[ ${#SERVERS[@]} -gt 0 ] && { kill "${SERVERS[@]}" 2>/dev/null; wait 2>/dev/null; }
rm -rf "$D"
ok=1
for c in a b; do
  grep -a 'BFME1MP' "$OUT/$WAY-$c.log" | grep -v 'BFME1MP hash' | sed "s/^/$c: /"
  grep -aq 'BFME1MP PASS' "$OUT/$WAY-$c.log" || { echo "BFME1MP: client $c did not pass"; ok=0; }
done
# the frames whose hash both sides took, and those of them that differ
hashes() { grep -ao 'BFME1MP hash [0-9]* [0-9A-F]*' "$OUT/$WAY-$1.log" | awk '{print $3, $4}' | sort -u -k1,1; }
COMMON=$(join -j 1 <(hashes a) <(hashes b))
[ "$(echo "$COMMON" | grep -c .)" -ge 10 ] || { echo "BFME1MP: fewer than 10 frames whose hash both sides took"; ok=0; }
DIFFERENT=$(echo "$COMMON" | awk 'NF == 3 && $2 != $3')
[ -z "$DIFFERENT" ] || { echo "BFME1MP: the clients' hashes differ: $DIFFERENT"; ok=0; }
grep -aq 'desyncs [1-9]' "$OUT/$WAY-a.log" "$OUT/$WAY-b.log" && { echo "BFME1MP: desync"; ok=0; }
echo "client exits: $AR $BR"
[ $ok = 1 ] && { echo "BFME1MP $WAY PASS ($(echo "$COMMON" | wc -l) equal hashes)"; exit 0; }
[ $AR = 77 ] && [ $BR = 77 ] && exit 77
echo "BFME1MP $WAY FAIL"
exit 1
