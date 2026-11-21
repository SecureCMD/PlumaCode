#!/bin/sh
# The destination is the argument before the last one (the remote command, sh).
for a; do dest=$prev; prev=$a; done
echo "$@" >> "$FAKE_SSH_LOG"
case "$dest" in
  password-*)
    answer=$("$SSH_ASKPASS" "$dest's password: ")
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
