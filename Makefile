# Copyright 2018 Oticon A/S
# Copyright 2023 Nordic Semiconductor ASA
# Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
# SPDX-License-Identifier: Apache-2.0
# Derived from the makefiles of ext_nRF_hw_models

ifndef NATIVE_SIM_PATH
$(error NATIVE_SIM_PATH must be set to the native_simulator checkout folder)
endif

ifndef SIMPLICITY_SDK_PATH
$(error SIMPLICITY_SDK_PATH must be set to the folder of the Simplicity SDK with platform/radio/rail_lib)
endif

ifndef BSIM_OUT_PATH
$(error BSIM_OUT_PATH must be set to the folder where BabbleSim is compiled to)
endif

# Out of tree also when it is built outside of BabbleSim's components folder
COMPONENT_OUTPUT_DIR?=${BSIM_OUT_PATH}/components/ext_rail_hw_models

include make_inc/pre.mk
include make_inc/rail_flags.mk

SRCS=$(shell cat make_inc/hw_files)

INCLUDES:=-I${NATIVE_SIM_PATH}/common/src/include/ \
          -I${NATIVE_SIM_PATH}/common/src/ \
          -I${libUtilv1_COMP_PATH}/src/ \
          -I${libPhyComv1_COMP_PATH}/src/ \
          -I${SubG_libPhyComv1_COMP_PATH}/src \
          -I${libRandv2_COMP_PATH}/src/ \
          -Isrc/HW_models/ \
          -Isrc/rail/ \
          -Isrc/rail_config/

LIB_NAME=librail_hw_models.32
A_LIBS:=
CFLAGS=${COMMON_CC_FLAGS} ${INCLUDES} ${RAIL_FLAGS}
CPPFLAGS:=

include make_inc/common_post.mk
make_inc/rail_flags.mk: ;
Makefile: ;
