#!/bin/bash
# Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
# SPDX-License-Identifier: Apache-2.0
# Build the models and their tests: test/build.sh
#
# BSIM_OUT_PATH, BSIM_COMPONENTS_PATH: BabbleSim, already built, with the ext_SubG components
# NATIVE_SIM_PATH: native_simulator (zephyr/scripts/native_simulator)
# SIMPLICITY_SDK_PATH: the RAIL headers (modules/hal/silabs/simplicity_sdk)
set -eu
: "${BSIM_OUT_PATH:?}" "${BSIM_COMPONENTS_PATH:?}" "${NATIVE_SIM_PATH:?}" "${SIMPLICITY_SDK_PATH:?}"
cd "$(dirname "$0")/.."
here=$PWD

# As the rest of BabbleSim: 32 bits
ARCH=-m32
export BSIM_BASE_PATH=${BSIM_BASE_PATH:-$BSIM_COMPONENTS_PATH}
make -s ARCH=$ARCH EXTRA_CC_FLAGS=-Werror install

out=$BSIM_OUT_PATH/components/ext_rail_hw_models/test
rail_flags=$(make -s -f - print <<<'include make_inc/rail_flags.mk
print: ; @echo ${RAIL_FLAGS}')
includes="-I$here/src/HW_models -I$here/src/rail -I$here/src/rail_config -I$here/test/board
  -I$NATIVE_SIM_PATH/common/src/include -I$BSIM_COMPONENTS_PATH/libUtilv1/src
  -I$BSIM_COMPONENTS_PATH/libRandv2/src -I$BSIM_COMPONENTS_PATH/libPhyComv1/src
  -I$BSIM_COMPONENTS_PATH/ext_SubG_libPhyComv1/src"
lib=$BSIM_OUT_PATH/lib

# embedded <name> <source files>: build a program, and link it with the simulator
embedded() {
  local name=$1
  shift
  mkdir -p "$out/$name"
  # The software is a single object, whose undefined symbols are those of the hardware
  # shellcheck disable=SC2086 # They are several options
  gcc $ARCH -g -std=gnu11 -Wall -Wextra -Werror -fno-pie -fno-pic -fvisibility=hidden \
    $includes $rail_flags -r -nostdlib -o "$out/$name/sw.elf" "$@" test/board/cpu.c
  make -s -f "$NATIVE_SIM_PATH/Makefile" NSI_PATH="$NATIVE_SIM_PATH/" \
    NSI_BUILD_PATH="$out/$name" NSI_EXE="$BSIM_OUT_PATH/bin/bs_$name" \
    NSI_EMBEDDED_CPU_SW="$out/$name/sw.elf" NSI_ARCH=$ARCH NSI_COVERAGE= \
    NSI_EXTRA_SRCS="$here/test/board/runner.c" NSI_EXTRA_INCLUDES="$(echo $includes)" \
    NSI_EXTRA_LIBS="$lib/librail_hw_models.32.a $lib/libSubGPhyComv1.32.a \
      $lib/libPhyComv1.32.a $lib/libUtilv1.32.a $lib/libRandv2.32.a" \
    link_with_esw
}

embedded rail_test test/app_rail.c
