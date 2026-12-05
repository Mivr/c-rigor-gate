#!/usr/bin/env bash
# gen_traces.sh DIR: writes the fixture oracle bundle (T2G7), the Rust side of the toy pad kiosk as vm-trace/1 traces plus oracle.toml:
# DIR/oracle.toml and DIR/files/ID.trace. The model here is the Rust viewmodel's stand-in; selftest/sim/oracle/replay.c is the C app's.
# The same bytes each time (selftest/sim.sh checks the committed bundle against them).
set -euo pipefail

dir=$1
src=0000000000000000000000000000000000000000
pad=4

pressed() { # pressed OP VALUE: the pad's next state and the fx lines of the input
  case $1 in
    digit) ((opened || entered == pad)) || entered=$((entered + 1)) ;;
    backspace) ((opened || entered == 0)) || entered=$((entered - 1)) ;;
    cancel) ((opened)) || entered=0 ;;
    submit)
      ((!opened && entered == pad)) || return 0
      printf '{"k":"fx","t":%d,"port":"%s"%s}\n' "$at" codes.role_of "" "$at" opener.open ',"row":1,"col":2'
      opened=1 entered=0 countdown=3000
      ;;
    tick)
      ((opened)) || return 0
      countdown=$((countdown - $2))
      ((countdown <= 0)) || return 0
      countdown=0 opened=0
      printf '{"k":"fx","t":%d,"port":"audit.append","kind":"closed"}\n' "$at"
      ;;
    ack_opened) ((!opened)) || opened=0 countdown=0 ;;
  esac
}
trace() { # trace ID SEED OP[=VALUE]...
  local id=$1 seed=$2 input op value entered=0 opened=0 countdown=0 at=0 screen
  shift 2
  printf '{"k":"cfg","v":"vm-trace/1","id":"%s","src":"%s","seed":%d,"start_ms":0,"lang":"bg",' "$id" "$src" "$seed"
  printf '"inventory":{"sizes":[1],"lockers":[{"id":1,"size":1,"row":1,"col":2}]},"codes":[{"code":"1234","role":"visitor"}],'
  printf '"pulse_units":5,"min_free_mb":10,"offline_age_ms":null}\n'
  for input; do
    op=${input%%=*} value=${input#"$op"}
    value=${value#=}
    [ "$op" != tick ] || at=$((at + value))
    case $op in
      digit) printf '{"k":"in","t":%d,"op":"digit","d":%d}\n' "$at" "$value" ;;
      tick) printf '{"k":"in","t":%d,"op":"tick","adv_ms":%d}\n' "$at" "$value" ;;
      *) printf '{"k":"in","t":%d,"op":"%s"}\n' "$at" "$op" ;;
    esac
    pressed "$op" "$value"
    screen=pad
    ((!opened)) || screen=opened
    printf '{"k":"vw","t":%d,"s":{"screen":"%s","entered":%d,"countdown_ms":%d}}\n' "$at" "$screen" "$entered" "$countdown"
  done
}
random_inputs() { # random_inputs SEED COUNT: `state` is a number of 64 bits, which the shell's numbers wrap to
  local state=$1 count=$2
  while ((count-- > 0)); do
    state=$((state * 6364136223846793005 + 1442695040888963407))
    case $(((state >> 33 & 0x7fffffff) % 10)) in
      [0-4]) echo "digit=$(((state >> 40 & 0xffffff) % 10))" ;;
      5) echo backspace ;;
      6) echo submit ;;
      7) echo cancel ;;
      8) echo "tick=$((250 * (1 + (state >> 45 & 0x7ffff) % 8)))" ;;
      9) echo ack_opened ;;
    esac
  done
}
bundle() { # bundle ID SEED INPUT...: the trace and its entry in oracle.toml
  trace "$@" > "$dir/files/$1.trace"
  printf '\n[trace."%s"]\nsha256 = "%s"\nsteps = %d\n' "$1" "$(sha256sum < "$dir/files/$1.trace" | cut -c1-64)" "$(($# - 2))" >> "$dir/oracle.toml"
}

mkdir -p "$dir/files"
printf 'product = "canary"\norigin = "T2G7-fixture"\nproduced_from = "%s"\n' "$src" > "$dir/oracle.toml"
for seed in 11 12; do
  mapfile -t inputs < <(random_inputs "$seed" 24)
  bundle "random-00$seed" "$seed" "${inputs[@]}"
done
bundle scripted-01 1 digit={1,2,3,4} submit tick=1000 tick=2000 digit=9 submit
bundle scripted-02 2 digit={5,6} backspace cancel submit digit={1,2,3,4,5,6} submit ack_opened tick=250
