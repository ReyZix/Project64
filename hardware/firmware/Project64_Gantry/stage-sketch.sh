#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
  echo "Usage: $0 DESTINATION_PARENT" >&2
  exit 2
fi

source_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
planner_dir="$source_dir/../../../movement_algorithm/firmware"
destination="$1/Project64_Gantry"
mkdir -p "$1"
mkdir "$destination"
cp "$source_dir/Project64_Gantry.ino" "$source_dir/gantry_config.h" "$destination/"
cp "$planner_dir/movement_planner.cpp" "$planner_dir/movement_planner.hpp" "$destination/"
cp "$source_dir/../Project64_BLE_Demo/hall_move_monitor.h" "$destination/"
printf '%s\n' "$destination"
