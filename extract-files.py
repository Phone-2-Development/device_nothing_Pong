#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.fixups_lib import (
    lib_fixups,
    lib_fixups_user_type,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)

namespace_imports = [
    'device/nothing/Pong',
    'hardware/qcom-caf/sm8450',
    'hardware/qcom-caf/wlan',
    'vendor/qcom/opensource/commonsys/display',
    'vendor/qcom/opensource/commonsys-intf/display',
    'vendor/qcom/opensource/dataservices',
]

def lib_fixup_vendor_suffix(lib: str, partition: str, *args, **kwargs):
    return f'{lib}_{partition}' if partition == 'vendor' else None

def lib_fixup_system_suffix(lib: str, partition: str, *args, **kwargs):
    return f'{lib}_system' if partition not in ('vendor', 'odm') else lib

lib_fixups: lib_fixups_user_type = {
    **lib_fixups,
    'libaudiofoundation': lib_fixup_system_suffix,
    (
        'com.qualcomm.qti.dpm.api@1.0',
        'vendor.qti.diaghal@1.0',
        'vendor.qti.hardware.dpmservice@1.0',
        'vendor.qti.hardware.wifidisplaysession@1.0',
        'vendor.qti.imsrtpservice@3.0',
    ): lib_fixup_vendor_suffix,
}

blob_fixups: blob_fixups_user_type = {
    'system_ext/bin/wfdservice64': blob_fixup()
        .add_needed('libwfdmmsrc_shim.so'),
    'system_ext/lib64/libwfdcommonutils.so': blob_fixup()
        .remove_needed('libheif.so'),
    'system_ext/etc/init/wfdservice.rc': blob_fixup()
        .regex_replace(r'service wfdservice /system_ext/bin/wfdservice[\s\S]*?oneshot\n\n', '')
        .regex_replace(r'\b(start|stop) wfdservice\b', r'\1 wfdservice64'),
    'system_ext/etc/permissions/privapp-permissions-NTCamera.xml': blob_fixup()
        .regex_replace(r'.*mediatek\.permission\.ACCESS_APU_SYS.*\n', ''),
    'system_ext/etc/seccomp_policy/tcmd.policy': blob_fixup()
        .add_line_if_missing('lseek: 1'),
    'system_ext/lib64/libofflineproc_jni.so': blob_fixup()
        .add_needed('libofflineproc_shim.so'),
    'system_ext/lib64/libwfdavenhancements.so': blob_fixup()
        .sig_replace(
            'a5 c8 42 f9 e1 03 16 2a e2 03 17 aa e3 03 1f aa e4 03 1f aa 00 01 3f d6',
            'a3 c8 42 f9 e1 03 16 2a e2 03 17 aa 1f 20 03 d5 1f 20 03 d5 00 01 3f d6',
        )
        .sig_replace(
            'a5 c8 42 f9 e1 03 14 2a e2 03 1a aa e3 03 1f aa e4 03 1f aa 00 01 3f d6',
            'a3 c8 42 f9 e1 03 14 2a e2 03 1a aa 1f 20 03 d5 1f 20 03 d5 00 01 3f d6',
        ),
    'system_ext/lib64/libwfdmmsrc_system.so': blob_fixup()
        .add_needed('libaudiobase.so')
        .add_needed('libgui_shim.so'),
    'system_ext/lib64/libwfdnative.so': blob_fixup()
        .add_needed('libinput_shim.so'),
    'system_ext/lib64/libwfdservice.so': blob_fixup()
        .add_needed('libaudiobase.so')
        .replace_needed('android.media.audio.common.types-V4-cpp.so', 'android.media.audio.common.types-V6-cpp.so'),
    (
        'vendor/bin/cnd',
        'vendor/bin/hw/android.hardware.bluetooth@1.0-service-qti',
        'vendor/bin/netmgrd',
        'vendor/lib64/lib-imscommon.so',
        'vendor/lib64/lib-imsrcsservice.so',
        'vendor/lib64/lib-imsservice.so',
        'vendor/lib64/lib-rtpsl.so',
        'vendor/lib64/libcne.so',
        'vendor/lib64/libwqe.so',
    ): blob_fixup()
        .replace_needed('libqti_vndfwk_detect_vendor.so', 'libqti_vndfwk_detect.so'),
    (
        'vendor/bin/hw/android.hardware.gnss-aidl-service-qti',
        'vendor/lib64/hw/android.hardware.gnss-aidl-impl-qti.so',
    ): blob_fixup()
        .replace_needed('android.hardware.gnss-V1-ndk_platform.so', 'android.hardware.gnss-V1-ndk.so')
        .replace_needed('libqti_vndfwk_detect_vendor.so', 'libqti_vndfwk_detect.so'),
    (
        'vendor/bin/hw/android.hardware.security.keymint-service-qti',
        'vendor/lib64/libqtikeymint.so',
    ): blob_fixup()
        .add_needed('android.hardware.security.rkp-V1-ndk.so')
        .replace_needed('android.hardware.security.keymint-V1-ndk_platform.so', 'android.hardware.security.keymint-V1-ndk.so')
        .replace_needed('android.hardware.security.secureclock-V1-ndk_platform.so', 'android.hardware.security.secureclock-V1-ndk.so')
        .replace_needed('android.hardware.security.sharedsecret-V1-ndk_platform.so', 'android.hardware.security.sharedsecret-V1-ndk.so'),
    (
        'vendor/bin/hw/vendor.qti.camera.provider@2.7-service_64',
        'vendor/lib64/camx.device@3.4-ext-impl.so',
        'vendor/lib64/camx.device@3.5-ext-impl.so',
        'vendor/lib64/camx.device@3.6-ext-impl.so',
        'vendor/lib64/camx.provider@2.4-external.so',
        'vendor/lib64/camx.provider@2.4-impl.so',
        'vendor/lib64/camx.provider@2.4-legacy.so',
        'vendor/lib64/camx.provider@2.5-external.so',
        'vendor/lib64/camx.provider@2.5-legacy.so',
        'vendor/lib64/camx.provider@2.6-legacy.so',
        'vendor/lib64/camx.provider@2.7-legacy.so',
        'vendor/lib64/liblearningmodule.so',
        'vendor/lib64/libsnapdragoncolor-manager.so',
    ): blob_fixup()
        .replace_needed('libtinyxml2.so', 'libtinyxml2-v34.so'),
    'vendor/etc/init/init_thermal-engine-v2.rc': blob_fixup()
        .regex_replace(r'\n# jay\.fan[\s\S]*', '\n'),
    'vendor/etc/init/vendor.sensors.qti.rc': blob_fixup()
        .regex_replace(r'\n\nservice vendor-sensor-sh[\s\S]*', '\n'),
    'vendor/etc/media_codecs_cape.xml': blob_fixup()
        .regex_replace('.*media_codecs_(c2_audio|google_audio|google_c2|google_telephony|google_video|vendor_audio).*\\n', ''),
    'vendor/etc/msm_irqbalance.conf': blob_fixup()
        .regex_replace('IGNORED_IRQ=27,23,38$', 'IGNORED_IRQ=27,23,38,115,332'),
    'vendor/etc/perf/perfboostsconfig.xml': blob_fixup()
        .regex_replace(
            r'(<Config\s+Id="(0x0000(?:1080|1087|1098|1099|109A))"([^>]*?Target="taro,cape,ukee"[^>]*?)\s+Fps="90"([^>]*?)/>)',
            r'\1\n        <Config\n            Id="\2"\3\4/>',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001081" Type="1" Enable="true" Timeout=")2000(" Target="taro,cape,ukee"\s+Resources="[^"]*?)0x40800000, 0xFFF, 0x40800100, 0xFFF, 0x40800200, 0xFFF,([^"]*?)0x40400000, 0x1, ([^"]*?)0x4281C000, 2000',
            r'\g<1>900\g<2>0x40800000, 1555, 0x40800100, 1132, 0x40800200, 1401,\g<3>\g<4>0x4281C000, 500',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001081" Type="6" Enable="true" Timeout=")2000(" Target="taro,cape,ukee"\s+Resources="[^"]*?)0x40408000, 0x63,([^"]*?)0x40800200, 0x76C,\s+0x40800000, 0x76C, 0x40800100, 0x4B0',
            r'\g<1>1000\g<2>0x40408000, 0x14,\g<3>0x40800200, 1401, 0x40800000, 1440, 0x40800100, 1056',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001083" Enable="true" Timeout="400"\s+Resources="[^"]*?)0x40800000, 0xFFF, 0x40800100, 0xFFF, 0x40800200, 0xFFF',
            r'\g<1>0x40800000, 1209, 0x40800100, 940, 0x40800200, 1171',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001088" Enable="true" Target="taro,cape,ukee"\s+Resources="[^"]*?)0x40800000,0xFFF, 0x40800100,0xFFF, 0x40800200, 0xFFF',
            r'\g<1>0x40800000, 1766, 0x40800100, 1324, 0x40800200, 1766',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001089" Enable="true" Timeout=")1500("\s+Resources="[^"]*?)0x40800000,0xFFF, 0x40800100,0xFFF, 0x40800200,0xFFF',
            r'\g<1>700\g<2>0x40800000, 1324, 0x40800100, 1056, 0x40800200, 1286',
        )
        .regex_replace(
            r'(<Config\s+Id="0x000010(?:80|87)" Type="(?:1|4)" Enable="true"(?: Timeout="(?:0|80)")? Target="taro,cape,ukee"(?: Fps="(?:60|90|120)")?\s+Resources="[^"]*?)0x40800000, 1000, 0x40800100, 1000, 0x40800200, 1000,',
            r'\g<1>0x40800000, 883, 0x40800100, 806,',
        )
        .regex_replace(
            r'(<Config\s+Id="0x000010(?:80|87)" Type="(?:1|4)" Enable="true"(?: Timeout="(?:0|80)")? Target="taro,cape,ukee"(?: Fps="(?:60|90)")?\s+Resources="[^"]*?)0x40408000, 0x63,([^"]*?)0x41000000, 3',
            r'\g<1>0x40408000, 0x14,\g<2>0x41000000, 1',
        )
        .regex_replace(
            r'(<Config\s+Id="0x000010(?:80|87)" Type="(?:1|4)" Enable="true"(?: Timeout="(?:0|80)")? Target="taro,cape,ukee" Fps="120"\s+Resources="[^"]*?)0x40408000, 0x63,([^"]*?)0x41000000, 3, 0x40C78000, 0, 0x40C7C000, 0, 0x41000200, 1,\s+0x40CE0200, 0x0023000A',
            r'\g<1>0x40408000, 0x14,\g<2>0x41000000, 2',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001090" Enable="true" Timeout="1000" Target="taro,cape,ukee"\s+Resources=")0x40800100, 1000, 0x42804000, 0',
            r'\g<1>0x40800100, 940, 0x42804000, 7',
        )
        .regex_replace(
            r'(<Config\s+Id="0x00001097" Type="0" Enable="true" Timeout=")5000(" Target="taro,cape,ukee" Fps="120"\s+Resources=")0x40800000, 1500, 0x42804000, 0',
            r'\g<1>1200\g<2>0x40800000, 1209, 0x42804000, 7',
        ),
    'vendor/etc/seccomp_policy/codec2.vendor.ext-arm64.policy': blob_fixup()
        .add_line_if_missing('fsetxattr: 1')
        .add_line_if_missing('sendmsg: 1')
        .add_line_if_missing('setsockopt: 1')
        .add_line_if_missing('uname: 1'),
    'vendor/etc/seccomp_policy/qcrilnr@2.0.policy': blob_fixup()
        .regex_replace('socket: arg0 == .*', 'socket: 1')
        .add_line_if_missing('faccessat2: 1'),
    (
        'vendor/lib64/libarcsoft_dark_vision_raw.so',
    ): blob_fixup()
        .clear_symbol_version('remote_handle_close')
        .clear_symbol_version('remote_handle_invoke')
        .clear_symbol_version('remote_handle_open')
        .clear_symbol_version('remote_register_buf_attr')
        .clear_symbol_version('remote_register_buf'),
    'vendor/lib64/libcamximageformatutils.so': blob_fixup()
        .replace_needed('vendor.qti.hardware.display.config-V2-ndk_platform.so', 'vendor.qti.hardware.display.config-V2-ndk.so'),
    (
        'vendor/lib64/libntofflinepostproc.so',
        'vendor/lib64/vendor.qti.hardware.camera.postproc@1.0-service-impl.so',
    ): blob_fixup()
        .replace_needed('vendor.qti.hardware.camera.postproc@1.0.so', 'vendor.qti.hardware.camera.postproc@1.0-nt.so'),
    'vendor/lib64/vendor.qti.hardware.camera.postproc@1.0-nt.so': blob_fixup()
        .fix_soname(),
    'vendor/lib64/libmorpho_video_stabilizer.so': blob_fixup()
        .add_needed('libutils.so'),
    (
        'vendor/lib64/libntcamallocator.so',
        'vendor/lib64/vendor.noth.hardware.camera-service-impl.so',
    ): blob_fixup()
        .add_needed('libui_shim.so'),
    'vendor/lib64/libqcodec2_core.so': blob_fixup()
        .add_needed('libcodec2_shim.so'),
    'vendor/lib64/vendor.libdpmframework.so': blob_fixup()
        .add_needed('libhidlbase_shim.so'),
    (
        'vendor/lib64/libqcrilNr.so',
        'vendor/lib64/libril-db.so',
    ): blob_fixup()
        .binary_regex_replace(rb'persist\.vendor\.radio\.poweron_opt', rb'persist.vendor.radio.poweron_ign'),
}  # fmt: skip

module = ExtractUtilsModule(
    'Pong',
    'nothing',
    blob_fixups=blob_fixups,
    lib_fixups=lib_fixups,
    namespace_imports=namespace_imports,
)

if __name__ == '__main__':
    utils = ExtractUtils.device(module)
    utils.run()
