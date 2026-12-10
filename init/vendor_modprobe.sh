#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: Qualcomm Innovation Center, Inc.
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: BSD-3-Clause-Clear
#

VENDOR_DIR="/vendor/lib/modules"
VENDOR_DLKM_DIR="/vendor_dlkm/lib/modules"

MODPROBE="/vendor/bin/modprobe"

POSSIBLE_DIRS="${VENDOR_DLKM_DIR} ${VENDOR_DIR}"

for dir in ${POSSIBLE_DIRS}; do
    if [ ! -e ${dir}/modules.load ]; then
        continue
    fi
    if [ -e ${dir}/modules.blocklist ]; then
        blocklist_expr="$(sed -n -e 's/blocklist \(.*\)/\1/p' ${dir}/modules.blocklist | sed -e 's/-/_/g' -e 's/^/-e /')"
    else
        blocklist_expr="-e %"
    fi
    load_modules=""
    for module in $(cat ${dir}/modules.load); do
        norm="${module//-/_}"
        if ! echo "${norm%.ko}" | grep -w -q ${blocklist_expr}; then
            load_modules="${load_modules} ${module}"
        fi
    done
    for module in ${load_modules}; do
        (${MODPROBE} -b -s -d ${dir} -a ${module} > /dev/null) &
    done

    wait

    setprop vendor.all.modules.ready 1
    exit 0
done

exit 1
