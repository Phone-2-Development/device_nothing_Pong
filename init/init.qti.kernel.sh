#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The Linux Foundation
# SPDX-FileCopyrightText: Qualcomm Innovation Center, Inc.
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: BSD-3-Clause
#

start_online_prime_core() {
    bootmode=$(getprop ro.bootmode)
    if [ "$bootmode" != "charger" ]; then
        if [ "$(cat /sys/devices/system/cpu/cpu7/online)" = "0" ]; then
            echo 1 > /sys/devices/system/cpu/cpu7/online
        fi
    fi
}

start_msm_irqbalance() {
    if [ -f /vendor/bin/msm_irqbalance ]; then
        start vendor.msm_irqbalance
    fi
}

start_online_prime_core
start_msm_irqbalance
