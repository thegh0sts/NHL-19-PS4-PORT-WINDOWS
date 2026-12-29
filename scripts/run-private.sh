#!/usr/bin/env bash
# NHL 19: two copies of the game on this PC, as two players of a private session on
# tools/nhl19_server.py (start that first). One MSYS2 CLANG64 window for each:
#
#   bash scripts/run-private.sh 1
#   bash scripts/run-private.sh 2
#
# Each has its own name, address (127.0.0.2, 127.0.0.3), user folder and log (out/run-1.txt,
# out/run-2.txt). Player 2's folder is made from player 1's (user-online) the first time.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
case ${1:-} in
    1) user=user-online ;;
    2) user=user-online2 ;;
    *) echo "usage: bash scripts/run-private.sh 1   (or 2)" >&2; exit 1 ;;
esac
player=$1; shift
if [[ $player == 2 && ! -d $user ]]; then
    [[ -d user-online ]] || { echo "run-private: start player 1 once first (no user-online folder yet)" >&2; exit 1; }
    mkdir "$user"
    for part in user-online/*; do
        [[ $(basename "$part") == temp0 ]] || cp -r "$part" "$user/"
    done
    echo "run-private: made $user from user-online"
fi
rm -rf "$user/temp0"
if [[ $player == 2 && -z ${BB_CONFIG:-} ]]; then  # settings changed in one copy stay out of the other's file
    mkdir -p out
    [[ -f out/private-2.ini || ! -f bbport.ini ]] || cp bbport.ini out/private-2.ini
    export BB_CONFIG=$PWD/out/private-2.ini
fi
export BB_USER_NAME="Player $player" BB_USER_DIR=$user
export BB_LOCAL_ADDRESS=127.0.0.$((player + 1)) BB_ONLINE_SERVER=127.0.0.1 BB_RUN_LOG=out/run-$player.txt
export BB_PRIVATE_SESSION=1 BB_SKIP_PREPARE=${BB_SKIP_PREPARE:-1}
export BB_GAME_LOG=${BB_GAME_LOG:-1} BB_NET_LOG=${BB_NET_LOG:-2}
echo "run-private: player $player, folder $user, address $BB_LOCAL_ADDRESS"
exec bash scripts/run-msys2.sh "$@"
