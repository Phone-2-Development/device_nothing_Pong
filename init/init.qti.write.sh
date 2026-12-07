#!/vendor/bin/sh
#
# SPDX-FileCopyrightText: Qualcomm Innovation Center, Inc.
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: BSD-3-Clause-Clear
#

write_with_check() {
    local i=60
    while [ $i -gt 0 ]; do
        if [ -f "$1" ]; then
            break
        fi

        sleep 1
        i=$(($i - 1))
    done

    if [ ! -f "$1" ]; then
        exit 1
    fi

    echo $2 > $1
}

write_with_check "$1" "$2"
