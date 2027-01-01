#!/bin/bash
# Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
# SPDX-License-Identifier: Apache-2.0
# Test the RAIL models against each other and against bare devices: test/run_tests.sh
# Run build.sh before, with the same environment. KEEP=<folder> keeps the output of the devices
set -u
cd "${BSIM_OUT_PATH:?}/bin" || exit 1
tmp=$(mktemp -d)
trap '${KEEP:+cp -r "$tmp" "$KEEP"}; rm -rf "$tmp"' EXIT
failures=0

# EU channels (5005 Table 3.1), as the devices tune to them: R1 is 20 kHz up (G.9959 Table 7-4)
R1=868420000
R2=868400000
R3=869850000
MS=1000

fail() {
  echo "FAIL: $*"
  failures=$((failures + 1))
}

# simulate <name> <phy options> <device 0> <device 1>...
# A device is "<program> <role>", or a script for bs_device_SubG_script.
# Output: $tmp/<name>.<device>
simulate() {
  local name=$1 phy_opts=$2 n=0 pids=() device
  shift 2
  for device; do
    case $device in
      rail*) # shellcheck disable=SC2086 # It is program and role
        set -- $device
        timeout 20 ./bs_$1 -s="rail_$name" -d=$n -no-color -role=$2 > "$tmp/$name.$n" 2>&1 & ;;
      *)
        echo "$device" > "$tmp/script.$n"
        timeout 20 ./bs_device_SubG_script -s="rail_$name" -d=$n -no-color \
          -script="$tmp/script.$n" > "$tmp/$name.$n" 2>&1 & ;;
    esac
    pids+=($!)
    n=$((n + 1))
  done
  # shellcheck disable=SC2086 # It is several options
  timeout 20 ./bs_SubG_phy_v1 -s="rail_$name" -D=$n -no-color -sim_length=100e6 $phy_opts \
    > "$tmp/$name.phy" 2>&1 || { fail "exit code of the phy in $name:"; cat "$tmp/$name.phy"; }
  for n in "${!pids[@]}"; do
    wait "${pids[$n]}" || { fail "exit code of device $n in $name:"; tail -20 "$tmp/$name.$n"; }
  done
}

# expect <what> <count: number or min-max> <pattern> <name>.<device>
expect() {
  local n min=${2%-*} max=${2#*-}
  n=$(grep -c -- "$3" "$tmp/$4")
  if [ "$n" -ge "$min" ] && [ "$n" -le "$max" ]; then
    echo "PASS: $1 ($n)"
  else
    fail "$1: $n times '$3', instead of $2, in:"
    tail -20 "$tmp/$4"
  fi
}

f0=00010203040506070809 # What role "send" sends in each channel
f1=0102030405060708090a
f2=02030405060708090a0b

simulate exchange "" "rail_test send" "rail_test echo"
expect "invalid calls refused" 5 " REFUSED" exchange.0
expect "invalid calls not refused" 0 "NOT REFUSED" exchange.0
expect "frames sent" 4 "TX SENT" exchange.0
expect "R3 frame received" 1 "RX FRAME channel 0 rssi -[0-9]* $f0$" exchange.1
expect "R2 frame received" 1 "RX FRAME channel 1 rssi -[0-9]* $f1$" exchange.1
expect "R1 frame received" 1 "RX FRAME channel 2 rssi -[0-9]* $f2$" exchange.1
expect "R3 frame of 170 bytes received" 1 "RX FRAME channel 0 .* 0001.*a7$" exchange.1
expect "answers received after sending" 4 "RX FRAME" exchange.0
# R3: 40 bytes of preamble, 1 of start of frame, 10 and 2 of FCS, of 80 us each, after 1000 us
expect "answer sent at its scheduled time" 1 "ANSWERED IN 5240 us" exchange.1

cat > "$tmp/cut" <<X
0 1 : 200
1 0 : 200
X
simulate cut "-argschannel -file=$tmp/cut" "rail_test send" "rail_test listen"
expect "frames sent into a cut link" 4 "TX SENT" cut.0
expect "nothing received in a cut link" 0 "RX [FBE]" cut.1

# The interferer starts during the second frame; the first one is aborted by the sender
simulate interferer "" "rail_test abort" "rail_test listen" "$((63 * MS + 500)) CW $R3 0 $((10 * MS))"
expect "frame corrupted by an interferer" 0 "RX FRAME" interferer.1
expect "frames received with errors" 2 "RX ERROR" interferer.1

simulate busy "" "rail_test send" "rail_test listen" "$((5 * MS)) CW $R3 0 $((30 * MS))"
expect "CCA of a busy channel" 1 "TX BUSY" busy.0
expect "frames sent in the other channels, and later" 3 "TX SENT" busy.0

simulate abort "" "rail_test abort" "rail_test listen"
expect "invalid calls refused" 5 " REFUSED" abort.0
expect "invalid calls not refused" 0 "NOT REFUSED" abort.0
expect "memory needed for hopping" 1 "HOP BUFFER 1050" abort.0
expect "transmission aborted" 1 "00:00:00.015.*TX ABORTED" abort.0
expect "radio idle afterwards" 1 "STATE IDLE" abort.0
expect "aborted frame not received" 1 "RX ERROR" abort.1
expect "frame received afterwards" 1 "RX FRAME" abort.1

simulate beam "" "rail_test beam_tx" "rail_test beam_rx"
expect "beam without a fixed length refused" 1 "TX ERROR" beam.0
expect "beam sent with repeated transmissions" 1 "BEAM SENT 51" beam.0
expect "invalid calls refused" 3 " REFUSED" beam.1
expect "invalid calls not refused" 0 "NOT REFUSED" beam.1
expect "beam found in brief checks" 2 "RX BEAM channel 1 node 5 hash 31" beam.1
expect "no beam before, after, or for another node" 3 "NO BEAM" beam.1

simulate beam_sweep "" "rail_test beam_tx" "rail_test beam_sweep"
expect "beam found whenever the check starts" 21 "RX BEAM" beam_sweep.1
expect "beam never missed" 0 "NO BEAM" beam_sweep.1

simulate beam_script "" "$((10 * MS)) BEAM R2 $R2 0 5 31 $((275 * MS))
$((350 * MS)) TX R3 $R3 0 0102030401410a0d0255aa" "rail_test beam_rx"
expect "beam of a bare device found in brief checks" 2 "RX BEAM channel 1 node 5 hash" beam_script.1
expect "frame received after checking for beams" 1 "RX FRAME channel 0" beam_script.1

simulate no_beam "" "$((10 * MS)) TX R1 $R1 0 0102030401410a0d0255aa" "rail_test beam_rx"
expect "no beam found when there is none" 5 "NO BEAM" no_beam.1

# Long Range: an end device has channels A and B, and this controlling device only A
simulate lr "" "rail_test lr_send" "rail_test lr_listen" "rail_test lr_beam"
expect "LR1 frame of 190 bytes received by a controller" 1 "RX FRAME channel 3 .* 0001.*bb$" lr.1
expect "nothing else received" 1 "RX [FE]" lr.1
expect "LR1 frames received by an end device" 1 "RX FRAME channel 0 .* 0001.*bb$" lr.2
expect "in its other channel too" 1 "RX FRAME channel 1 .* 0102.*bc$" lr.2
expect "LR1 beam found" 1 "RX BEAM channel 0 node 258 hash 31 .* power 7" lr.2
expect "no beam before, or for another node" 2 "NO BEAM" lr.2

# Determinism, with a link in which some frames are lost
marginal="-rs=7 -argschannel -at=100 -atextra=3"
simulate marginal "$marginal" "rail_test send" "rail_test echo"
cat "$tmp"/marginal.[01] > "$tmp/first"
expect "a marginal link loses some of the frames" 1-7 "RX FRAME" first
simulate marginal "$marginal" "rail_test send" "rail_test echo"
if cat "$tmp"/marginal.[01] | cmp - "$tmp/first"; then
  echo "PASS: the same seed gives the same result"
else
  fail "the same seed gave another result"
fi

[ $failures = 0 ] && echo "All tests passed" || echo "$failures failures"
exit $((failures > 0))
