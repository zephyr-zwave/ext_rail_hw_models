# Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
# SPDX-License-Identifier: Apache-2.0
# What both the models and the software need to use the RAIL headers.
# They are Silicon Labs' own, so they are not part of this repository.
RAIL_LIB_PATH:=${SIMPLICITY_SDK_PATH}/platform/radio/rail_lib
RAIL_FLAGS:=\
  -isystem ${RAIL_LIB_PATH}/common \
  -isystem ${RAIL_LIB_PATH}/chip/efr32/efr32xg2x \
  -isystem ${RAIL_LIB_PATH}/protocol/zwave \
  -isystem ${RAIL_LIB_PATH}/plugin/sl_rail_util_compatible_pa \
  -isystem ${RAIL_LIB_PATH}/plugin/pa-conversions \
  -isystem ${SIMPLICITY_SDK_PATH}/platform/common/inc \
  -DSL_RAIL_LIB_MULTIPROTOCOL_SUPPORT=0
