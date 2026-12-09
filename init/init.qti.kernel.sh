#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The Linux Foundation
# SPDX-FileCopyrightText: Qualcomm Innovation Center, Inc.
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: BSD-3-Clause
#

pin_display_and_gpu_irqs() {
    while read -r col1 rest; do
        irq="${col1%:}"
        case "$rest" in
            *" msm_drm")
                echo 2 > "/proc/irq/${irq}/smp_affinity_list" 2>/dev/null
                ;;
            *" kgsl_3d0_irq")
                echo 1 > "/proc/irq/${irq}/smp_affinity_list" 2>/dev/null
                ;;
        esac
    done < /proc/interrupts
}

start_msm_irqbalance() {
    if [ -f /vendor/bin/msm_irqbalance ]; then
        start vendor.msm_irqbalance
    fi
}

pin_display_and_gpu_irqs
start_msm_irqbalance
