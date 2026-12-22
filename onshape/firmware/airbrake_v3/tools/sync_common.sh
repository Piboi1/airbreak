#!/bin/sh
# Copies the shared headers from common/ into the sketch folders (Arduino only compiles files inside the sketch folder).
# Run after editing anything in common/. The host tests check that the copies are identical.
cd "$(dirname "$0")/.." || exit 1
cp common/ab_link.h common/flight_core.h common/pad_wifi.h mercury_fc/
cp common/ab_link.h xiao_airbrake/
echo "synced common/ -> mercury_fc/, xiao_airbrake/"
