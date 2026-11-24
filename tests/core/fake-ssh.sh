#!/bin/sh
# The destination is the argument before the last one (the remote command, sh).
for a; do dest=$prev; prev=$a; done
echo "$@" >> "$FAKE_SSH_LOG"
case "$dest" in
  password-*)
    answer=$("$SSH_ASKPASS" "$dest's password: ")
    # As ssh does after a wrong password: says so and asks again.
    while [ "$answer" != "secret" ] && [ -n "$answer" ] && [ "${tries:=0}" -lt 2 ]; do
      tries=$((tries + 1))
      echo "Permission denied, please try again." >&2
      sleep 0.2
      answer=$("$SSH_ASKPASS" "$dest's password: ")
    done
    if [ "$answer" != "secret" ]; then
      echo "$dest: Permission denied (publickey,password)." >&2; exit 255
    fi ;;
  unknown-*)
    echo "ssh: Could not resolve hostname $dest: nodename nor servname provided, or not known" >&2; exit 255 ;;
  hang-*)
    # WS-08: a server that never answers.
    exec sleep 600 ;;
  changed-*)
    echo "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@" >&2
    echo "@    WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!     @" >&2
    echo "Host key verification failed." >&2; exit 255 ;;
esac
echo "Welcome to the fake server"
exec sh
