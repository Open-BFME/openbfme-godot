# shellcheck shell=bash
# Sourced by package.sh and build_launcher.sh: parts of a package run that do not depend on each other, run at the same time. Every check
# of the serial run is still made, and one that fails still fails the run: start_job's job is always waited for (wait_job).
#
#   start_job <log> <command or function> [args]    runs it in the background with its output in <log>; JOB is its process id. A function
#                                                   runs in a subshell: it sees the caller's variables as they are now, and changes none
#   wait_job <pid>                                  waits for it; its exit status
#   stop_jobs                                       ends every job not waited for yet, with all it started (the caller's EXIT trap, before
#                                                   it removes the folders the jobs write to)
# Bash 3.2 (macOS) runs this too.
BACKGROUND_JOBS=""   # " <pid> " for each job not waited for yet
start_job() {
  local log=$1; shift
  set -m   # its own process group, so that stop_jobs also ends the programs it runs
  "$@" </dev/null >"$log" 2>&1 &   # no input: a background group that reads the terminal is stopped, and its wait never ends
  JOB=$!
  set +m
  BACKGROUND_JOBS="$BACKGROUND_JOBS $JOB "
}
wait_job() {
  local status=0
  wait "$1" || status=$?
  BACKGROUND_JOBS=${BACKGROUND_JOBS/ $1 /}
  return $status
}
stop_jobs() {
  local pid
  for pid in $BACKGROUND_JOBS; do kill -TERM -- "-$pid" 2>/dev/null || true; done
  for pid in $BACKGROUND_JOBS; do wait "$pid" 2>/dev/null || true; done
  BACKGROUND_JOBS=""
}
