#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: The Linux Foundation
# SPDX-FileCopyrightText: Qualcomm Innovation Center, Inc.
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: BSD-3-Clause
#

function configure_zram_parameters() {
    if [ -f /sys/block/zram0/disksize ]; then
        if [ -f /sys/block/zram0/comp_algorithm ]; then
            echo lz4 > /sys/block/zram0/comp_algorithm
        fi
        echo 4096M > /sys/block/zram0/disksize

        mkswap /dev/block/zram0
        swapon /dev/block/zram0 -p 32758
    fi
}

function configure_read_ahead_kb_values() {
    dmpts=$(ls /sys/block/*/queue/read_ahead_kb | grep -e dm -e sd)
    for dm in $dmpts; do
        if [ $(cat $(dirname $dm)/../removable) -eq 0 ]; then
            echo 128 > $dm
        fi
    done
}

function configure_memory_parameters() {
    configure_zram_parameters
    configure_read_ahead_kb_values
    echo 100 > /proc/sys/vm/swappiness
    echo 0 > /proc/sys/vm/compaction_proactiveness

    if [ -f /sys/kernel/mm/transparent_hugepage/enabled ]; then
        echo never > /sys/kernel/mm/transparent_hugepage/enabled
    fi

    echo 11584 > /proc/sys/vm/min_free_kbytes
}

function configure_sleep_and_socinfo() {
    # Sleep / LPM
    echo s2idle > /sys/power/mem_sleep
    echo N > /sys/devices/system/cpu/qcom_lpm/parameters/sleep_disabled

    # Report build info to socinfo
    if [ -f /sys/devices/soc0/select_image ]; then
        image_version="10:$(getprop ro.build.id):$(getprop ro.build.version.incremental)"
        image_variant="$(getprop ro.product.name)-$(getprop ro.build.type)"
        oem_version="$(getprop ro.build.version.codename)"
        echo 10 > /sys/devices/soc0/select_image
        echo $image_version > /sys/devices/soc0/image_version
        echo $image_variant > /sys/devices/soc0/image_variant
        echo $oem_version > /sys/devices/soc0/image_crm_version
    fi
}

bootmode=$(getprop ro.bootmode)
if [ "$bootmode" = "charger" ]; then
    configure_sleep_and_socinfo
    setprop vendor.post_boot.parsed 1
    exit 0
fi

configure_memory_parameters

if [ "$(cat /sys/devices/system/cpu/cpu7/online)" = "0" ]; then
    echo 1 > /sys/devices/system/cpu/cpu7/online
fi

# Core control parameters for gold
echo 1 > /sys/devices/system/cpu/cpu4/core_ctl/min_cpus
echo 60 > /sys/devices/system/cpu/cpu4/core_ctl/busy_up_thres
echo 30 > /sys/devices/system/cpu/cpu4/core_ctl/busy_down_thres
echo 100 > /sys/devices/system/cpu/cpu4/core_ctl/offline_delay_ms
echo 3 > /sys/devices/system/cpu/cpu4/core_ctl/task_thres

# Core control parameters for gold+
echo 0 > /sys/devices/system/cpu/cpu7/core_ctl/min_cpus
echo 60 > /sys/devices/system/cpu/cpu7/core_ctl/busy_up_thres
echo 30 > /sys/devices/system/cpu/cpu7/core_ctl/busy_down_thres
echo 100 > /sys/devices/system/cpu/cpu7/core_ctl/offline_delay_ms
echo 1 > /sys/devices/system/cpu/cpu7/core_ctl/task_thres
echo 1 > /sys/devices/system/cpu/cpu7/core_ctl/nr_prev_assist_thresh

# Disable core control on silver
echo 0 > /sys/devices/system/cpu/cpu0/core_ctl/enable

# WALT scheduler parameters
echo 85 85 > /proc/sys/walt/sched_downmigrate
echo 95 95 > /proc/sys/walt/sched_upmigrate
echo 85 > /proc/sys/walt/sched_group_downmigrate
echo 100 > /proc/sys/walt/sched_group_upmigrate
echo 1 > /proc/sys/walt/sched_walt_rotate_big_tasks
echo 400000000 > /proc/sys/walt/sched_coloc_downmigrate_ns
echo 20000000 20000000 20000000 20000000 20000000 20000000 20000000 5000000 > /proc/sys/walt/sched_coloc_busy_hyst_cpu_ns
echo 240 > /proc/sys/walt/sched_coloc_busy_hysteresis_enable_cpus
echo 10 10 10 10 10 10 10 95 > /proc/sys/walt/sched_coloc_busy_hyst_cpu_busy_pct
echo 5000000 5000000 5000000 5000000 5000000 5000000 5000000 2000000 > /proc/sys/walt/sched_util_busy_hyst_cpu_ns
echo 255 > /proc/sys/walt/sched_util_busy_hysteresis_enable_cpus
echo 15 15 15 15 15 15 15 15 > /proc/sys/walt/sched_util_busy_hyst_cpu_util
echo 1 > /proc/sys/walt/sched_conservative_pl
echo 325 > /proc/sys/walt/walt_low_latency_task_threshold

# Cpuset parameters
echo 0-3 > /dev/cpuset/background/cpus
echo 0-3 > /dev/cpuset/system-background/cpus

# Disable boot scheduler boost and default RT boost
echo 0 > /proc/sys/walt/sched_boost
echo 0 > /proc/sys/kernel/sched_util_clamp_min_rt_default

# Silver cluster governor
echo "walt" > /sys/devices/system/cpu/cpufreq/policy0/scaling_governor
echo 0 > /sys/devices/system/cpu/cpufreq/policy0/walt/down_rate_limit_us
echo 0 > /sys/devices/system/cpu/cpufreq/policy0/walt/up_rate_limit_us
echo 1056000 > /sys/devices/system/cpu/cpufreq/policy0/walt/hispeed_freq
echo 691200 > /sys/devices/system/cpu/cpufreq/policy0/walt/rtg_boost_freq
echo 300000 > /sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq
echo 1804800 > /sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq
echo 1 > /sys/devices/system/cpu/cpufreq/policy0/walt/pl

# Input boost
echo 940800 0 0 0 0 0 0 0 > /proc/sys/walt/input_boost/input_boost_freq
echo 60 > /proc/sys/walt/input_boost/input_boost_ms

# Gold cluster governor
echo "walt" > /sys/devices/system/cpu/cpufreq/policy4/scaling_governor
echo 0 > /sys/devices/system/cpu/cpufreq/policy4/walt/down_rate_limit_us
echo 500 > /sys/devices/system/cpu/cpufreq/policy4/walt/up_rate_limit_us
echo 1324800 > /sys/devices/system/cpu/cpufreq/policy4/walt/hispeed_freq
echo 1 > /sys/devices/system/cpu/cpufreq/policy4/walt/pl

# Gold+ cluster governor
echo "walt" > /sys/devices/system/cpu/cpufreq/policy7/scaling_governor
echo 0 > /sys/devices/system/cpu/cpufreq/policy7/walt/down_rate_limit_us
echo 500 > /sys/devices/system/cpu/cpufreq/policy7/walt/up_rate_limit_us
echo 1401600 > /sys/devices/system/cpu/cpufreq/policy7/walt/hispeed_freq
echo 1 > /sys/devices/system/cpu/cpufreq/policy7/walt/pl

# Colocation V3
echo 0 > /sys/devices/system/cpu/cpufreq/policy4/walt/rtg_boost_freq

# GPU
echo 12 > /sys/class/kgsl/kgsl-3d0/default_pwrlevel

# Bus DCVS
bus_dcvs="/sys/devices/system/cpu/bus_dcvs"

for device in $bus_dcvs/*; do
    cat $device/hw_min_freq > $device/boost_freq
done

for llccbw in $bus_dcvs/LLCC/*bwmon-llcc; do
    echo "4577 7110 9155 12298 14236 15258" > $llccbw/mbps_zones
    echo 4 > $llccbw/sample_ms
    echo 80 > $llccbw/io_percent
    echo 20 > $llccbw/hist_memory
    echo 10 > $llccbw/hyst_length
    echo 30 > $llccbw/down_thres
    echo 0 > $llccbw/guard_band_mbps
    echo 250 > $llccbw/up_scale
    echo 1600 > $llccbw/idle_mbps
    echo 806000 > $llccbw/max_freq
    echo 40 > $llccbw/window_ms
done

for ddrbw in $bus_dcvs/DDR/*bwmon-ddr; do
    echo "1720 2086 2929 3879 6515 7980 12191" > $ddrbw/mbps_zones
    echo 4 > $ddrbw/sample_ms
    echo 80 > $ddrbw/io_percent
    echo 20 > $ddrbw/hist_memory
    echo 10 > $ddrbw/hyst_length
    echo 30 > $ddrbw/down_thres
    echo 0 > $ddrbw/guard_band_mbps
    echo 250 > $ddrbw/up_scale
    echo 1600 > $ddrbw/idle_mbps
    echo 2092000 > $ddrbw/max_freq
    echo 40 > $ddrbw/window_ms
done

for latfloor in $bus_dcvs/*/*latfloor; do
    echo 25000 > $latfloor/ipm_ceil
done

for l3silver in $bus_dcvs/L3/*silver; do
    echo 1708800 > $l3silver/max_freq
done

for l3gold in $bus_dcvs/L3/*gold; do
    echo 4000 > $l3gold/ipm_ceil
    echo 1708800 > $l3gold/max_freq
done

for l3prime in $bus_dcvs/L3/*prime; do
    echo 20000 > $l3prime/ipm_ceil
    echo 1708800 > $l3prime/max_freq
done

for l3pcompute in $bus_dcvs/L3/*prime-compute; do
    echo 1708800 > $l3pcompute/max_freq
done

for ddrprime in $bus_dcvs/DDR/*prime; do
    echo 25 > $ddrprime/freq_scale_pct
    echo 1881 > $ddrprime/freq_scale_limit_mhz
done

for qosgold in $bus_dcvs/DDRQOS/*gold; do
    echo 50 > $qosgold/ipm_ceil
done

configure_sleep_and_socinfo

setprop vendor.post_boot.parsed 1
