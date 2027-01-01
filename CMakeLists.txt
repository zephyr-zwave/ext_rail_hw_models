# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2019 Oticon A/S
# Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
# Derived from that of ext_nRF_hw_models

# CMake file to compile this BabbleSim component as a west module in Zephyr

if(CONFIG_RAIL_HW_MODELS)

  if (NOT DEFINED ENV{BSIM_COMPONENTS_PATH})
    message(FATAL_ERROR "This Zephyr module requires the BabbleSim simulator.\
 Please set the  environment variable BSIM_COMPONENTS_PATH to point to its\
 components folder. More information can be found in\
 https://babblesim.github.io/folder_structure_and_env.html")
  endif()

  set(RAIL_LIB_DIR ${ZEPHYR_HAL_SILABS_MODULE_DIR}/simplicity_sdk/platform/radio/rail_lib)
  set(RAIL_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rail_config
    ${RAIL_LIB_DIR}/common
    ${RAIL_LIB_DIR}/chip/efr32/efr32xg2x
    ${RAIL_LIB_DIR}/protocol/zwave
    ${RAIL_LIB_DIR}/plugin/sl_rail_util_compatible_pa
    ${RAIL_LIB_DIR}/plugin/pa-conversions
    ${ZEPHYR_HAL_SILABS_MODULE_DIR}/simplicity_sdk/platform/common/inc
  )

  zephyr_include_directories(src/HW_models src/rail ${RAIL_INCLUDES})
  zephyr_compile_definitions(SL_RAIL_LIB_MULTIPROTOCOL_SUPPORT=0)

  # The HW models are built in the runner context, so they have access to the host OS
  file(STRINGS make_inc/hw_files HW_MODEL_SRCS)
  list(TRANSFORM HW_MODEL_SRCS PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/)
  target_sources(native_simulator INTERFACE ${HW_MODEL_SRCS})

  set(RUNNER_INCLUDES
    ${NSI_DIR}/common/src/include
    ${NSI_DIR}/common/src
    $ENV{BSIM_COMPONENTS_PATH}/libUtilv1/src
    $ENV{BSIM_COMPONENTS_PATH}/libPhyComv1/src
    $ENV{BSIM_COMPONENTS_PATH}/ext_SubG_libPhyComv1/src
    $ENV{BSIM_COMPONENTS_PATH}/libRandv2/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/HW_models
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rail
    ${RAIL_INCLUDES}
  )
  list(TRANSFORM RUNNER_INCLUDES PREPEND -I)
  target_compile_options(native_simulator BEFORE INTERFACE
    ${RUNNER_INCLUDES}
    -DSL_RAIL_LIB_MULTIPROTOCOL_SUPPORT=0
    -std=gnu11
  )
endif()
