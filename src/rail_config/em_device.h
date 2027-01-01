/*
 * Copyright (c) 2026-2027 Yago Fontoura do Rosario <yago.rosario@hotmail.com.br>
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief The device which the RAIL headers should think they are built for: an EFR32xG23, the
 *        sub-GHz SoC of series 2.
 *
 * It replaces the CMSIS device header, which is only for Arm. Both the models and the software
 * which uses them must be built with this directory in the include path.
 */
#ifndef EM_DEVICE_H
#define EM_DEVICE_H

/** Series 2. */
#define _SILICON_LABS_32B_SERIES 2
/** EFR32xG23. */
#define _SILICON_LABS_32B_SERIES_2_CONFIG 3
/** See _SILICON_LABS_32B_SERIES_2_CONFIG. */
#define _SILICON_LABS_32B_SERIES_2_CONFIG_3
/** Radio for the 2.4 GHz band only. */
#define _SILICON_LABS_EFR32_RADIO_2G4HZ 1
/** Radio for the sub-GHz bands only. */
#define _SILICON_LABS_EFR32_RADIO_SUBGHZ 2
/** Radio for both. */
#define _SILICON_LABS_EFR32_RADIO_DUALBAND 3
/** Type of radio. */
#define _SILICON_LABS_EFR32_RADIO_TYPE _SILICON_LABS_EFR32_RADIO_SUBGHZ
/** It has a power amplifier for sub-GHz. */
#define _SILICON_LABS_EFR32_SUBGHZ_HP_PA_PRESENT 1
/** Its biggest output power. */
#define _SILICON_LABS_EFR32_SUBGHZ_HP_PA_MAX_OUTPUT_DBM 20

#endif
