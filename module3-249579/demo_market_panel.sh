#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
qt_options=()
if ! pkg-config --exists Qt5Widgets && [[ -d build/qt5-dev/usr/include ]]; then
    qt_options+=(QT5_DEV_ROOT=build/qt5-dev)
fi
make -f module3-249579/market_panel.mk "${qt_options[@]}" market-panel

fixture=$(mktemp -d)
gateway_pid=
engine_pid=
cleanup() {
    for pid in "$gateway_pid" "$engine_pid"; do
        if [[ -n $pid ]]; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    done
    rm -f -- "$fixture"/{trades_fifo,halt_fifo,orders_fifo,price_history.txt,halted}
    rmdir -- "$fixture"
}
trap cleanup EXIT
mkfifo "$fixture/trades_fifo" "$fixture/halt_fifo"

(
    while IFS= read -r record; do
        case "$record" in
            HALT) touch -- "$fixture/halted"; printf 'Gateway received HALT\n' ;;
            RESUME) rm -f -- "$fixture/halted"; printf 'Gateway received RESUME\n' ;;
        esac
    done < "$fixture/halt_fifo"
) &
gateway_pid=$!

(
    exec 3> "$fixture/trades_fifo"
    trade_id=0
    prices=(100 103 101 104 102 105)
    while true; do
        if [[ ! -e "$fixture/halted" ]]; then
            now=$(date +%s%3N)
            printf 'TRADE %d ABC %d 5 T1 T2 %s\n' "$((trade_id + 1))" "${prices[trade_id / 3 % ${#prices[@]}]}" "$now" >&3
            printf 'TRADE %d XYZ 205 8 T2 T3 %s\n' "$((trade_id + 2))" "$now" >&3
            printf 'TRADE %d PQR 83 6 T0 T1 %s\n' "$((trade_id + 3))" "$now" >&3
            trade_id=$((trade_id + 3))
        fi
        sleep 0.65
    done
) &
engine_pid=$!

./build/market_panel_demo "$fixture"
