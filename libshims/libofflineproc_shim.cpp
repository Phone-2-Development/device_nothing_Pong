/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <utils/RefBase.h>

namespace android {

class IBinder;

namespace hardware {

class IOfflineProcService : public RefBase {
  public:
    static sp<IOfflineProcService> asInterface(const sp<IBinder>& obj);
};

sp<IOfflineProcService> IOfflineProcService::asInterface(const sp<IBinder>& /*obj*/) {
    return nullptr;
}

}  // namespace hardware
}  // namespace android

extern "C" {

void _ZN7android17OfflineProcClientC1Ev() {}

void _ZN7android17OfflineProcClient11setListenerERKNS_2spINS_25OfflineProcClientListenerEEE() {}

void _ZN7android8hardware17OfflineParametersC1ENSt3__16vectorIP13native_handleNS2_9allocatorIS5_EEEES8_NS3_IiNS6_IiEEEESA_() {}

void* _ZTVN7android8hardware17OfflineParametersE[16] = {};

}  // extern "C"
