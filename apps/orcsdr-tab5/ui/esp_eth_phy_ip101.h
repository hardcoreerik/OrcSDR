/*
 * SPDX-FileCopyrightText: 2019-2024 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 *
 * Vendored from M5Stack M5CoreP4X-UserDemo (p4_ethernet_init) because
 * ESP-IDF 6.1 ships no IP101 PHY driver. Implementation:
 * esp_eth_phy_ip101_compat.c, same license.
 */
#pragma once

#include "esp_eth_phy.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_eth_phy_t *esp_eth_phy_new_ip101(const eth_phy_config_t *config);

#ifdef __cplusplus
}
#endif
