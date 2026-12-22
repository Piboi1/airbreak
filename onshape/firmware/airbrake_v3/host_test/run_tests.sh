#!/bin/sh
# Builds and runs the flight-brain tests on a computer (Linux/Mac, needs g++ or clang++).
cd "$(dirname "$0")" || exit 1
# the sketch folders must hold the same shared headers as common/ (run tools/sync_common.sh after editing common/)
for f in ../mercury_fc/ab_link.h ../mercury_fc/flight_core.h ../mercury_fc/pad_wifi.h ../xiao_airbrake/ab_link.h; do
  cmp -s "$f" "../common/$(basename "$f")" || { echo "OUT OF DATE: $f - run tools/sync_common.sh"; exit 1; }
done
${CXX:-g++} -std=c++17 -O2 -Wall -Wextra -o test_core test_core.cpp && ./test_core || exit 1
${CXX:-g++} -std=c++17 -O2 -Istubs -o test_servo test_servo.cpp && ./test_servo
