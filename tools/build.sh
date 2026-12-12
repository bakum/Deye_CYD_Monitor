#!/usr/bin/env bash
# Краткая сборка для AI-агентов: печатает только итог по каждому env,
# а не весь вывод PlatformIO (экономит контекст).
#   bash tools/build.sh              — собрать cyd
#   bash tools/build.sh cyd cyd_mini — собрать обе прошивки
# Полный лог каждого env: .pio/last_build_<env>.log (читать при FAILED).
# Код выхода: 0 — все env собрались, 1 — хотя бы один упал.

cd "$(dirname "$0")/.." || exit 1
PIO=~/.platformio/penv/Scripts/pio.exe
[ $# -eq 0 ] && set -- cyd

rc=0
for env in "$@"; do
    log=".pio/last_build_${env}.log"
    mkdir -p .pio
    if "$PIO" run -e "$env" >"$log" 2>&1; then
        echo "== $env: SUCCESS"
        grep -E '^(RAM|Flash):' "$log"
    else
        rc=1
        echo "== $env: FAILED (полный лог: $log)"
        # Сначала ошибки компилятора/линкера, иначе хвост лога
        errs=$(grep -E 'error:|undefined reference|overflowed|Error [0-9]+|\*\*\*' "$log" | head -n 20)
        if [ -n "$errs" ]; then echo "$errs"; else tail -n 20 "$log"; fi
    fi
    # Предупреждения в коде проекта (не библиотек), кроме ожидаемого TOUCH_CS
    warns=$(grep -E '^(src|include)/[^:]+:[0-9]+:[0-9]+: warning:' "$log" | sort -u | head -n 10)
    [ -n "$warns" ] && echo "-- warnings:" && echo "$warns"
done
exit $rc
