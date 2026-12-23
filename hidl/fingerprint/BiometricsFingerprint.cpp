/*
 * Copyright (C) 2017 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#define LOG_TAG "android.hardware.biometrics.fingerprint@2.3-service.nt.pong"

#include "BiometricsFingerprint.h"

#include <android-base/file.h>
#include <errno.h>
#include <fcntl.h>
#include <hardware/hardware.h>
#include <hardware/hw_auth_token.h>
#include <inttypes.h>
#include <poll.h>
#include <unistd.h>

#include <chrono>

#define FOD_UI_PATH "/sys/devices/platform/soc/soc:qcom,dsi-display-primary/fod_ui"
#define FOD_HBM_PATH "/sys/devices/platform/soc/soc:qcom,dsi-display-primary/force_fod_ui"

namespace android {
namespace hardware {
namespace biometrics {
namespace fingerprint {
namespace V2_3 {
namespace implementation {

namespace {

constexpr int kFodUiWaitTimeoutMs = 500;

void setFodHbm(bool status) {
    if (!android::base::WriteStringToFile(status ? "1" : "0", FOD_HBM_PATH)) {
        ALOGE("Failed to write %s to %s", status ? "1" : "0", FOD_HBM_PATH);
    }
}

bool readBool(int fd) {
    if (fd < 0) {
        return false;
    }
    if (lseek(fd, 0, SEEK_SET) < 0) {
        ALOGE("Failed to seek fod_ui fd: %d", errno);
        return false;
    }
    char c = '0';
    ssize_t rc = TEMP_FAILURE_RETRY(read(fd, &c, sizeof(c)));
    if (rc != 1) {
        ALOGE("Failed to read fod_ui fd: %zd", rc);
        return false;
    }
    return c != '0';
}

void drainPipeFd(int fd) {
    if (fd < 0) {
        return;
    }
    char buf[32];
    while (TEMP_FAILURE_RETRY(read(fd, buf, sizeof(buf))) > 0) {
    }
}

}  // namespace

// Supported fingerprint HAL version
static const uint16_t kVersion = HARDWARE_MODULE_API_VERSION(2, 1);

using RequestStatus = android::hardware::biometrics::fingerprint::V2_1::RequestStatus;

BiometricsFingerprint* BiometricsFingerprint::sInstance = nullptr;

BiometricsFingerprint::BiometricsFingerprint()
    : mClientCallback(nullptr),
      mDevice(nullptr),
      mFodUiFd(-1),
      mWakePipeFd{-1, -1},
      mStopFodThread(false),
      mFingerDown(false),
      mGoodixFingerDown(false) {
    sInstance = this;  // keep track of the most recent instance
    mDevice = openHal();
    if (!mDevice) {
        ALOGE("Can't open HAL module");
    } else {
        startFodWaitLoop();
    }
}

BiometricsFingerprint::~BiometricsFingerprint() {
    ALOGV("~BiometricsFingerprint()");
    setFodHbm(false);
    stopFodWaitLoop();
    if (mDevice == nullptr) {
        ALOGE("No valid device");
        return;
    }
    int err;
    if (0 != (err = mDevice->common.close(reinterpret_cast<hw_device_t*>(mDevice)))) {
        ALOGE("Can't close fingerprint module, error: %d", err);
        return;
    }
    mDevice = nullptr;
}

Return<RequestStatus> BiometricsFingerprint::ErrorFilter(int32_t error) {
    switch (error) {
        case 0:
            return RequestStatus::SYS_OK;
        case -2:
            return RequestStatus::SYS_ENOENT;
        case -4:
            return RequestStatus::SYS_EINTR;
        case -5:
            return RequestStatus::SYS_EIO;
        case -11:
            return RequestStatus::SYS_EAGAIN;
        case -12:
            return RequestStatus::SYS_ENOMEM;
        case -13:
            return RequestStatus::SYS_EACCES;
        case -14:
            return RequestStatus::SYS_EFAULT;
        case -16:
            return RequestStatus::SYS_EBUSY;
        case -22:
            return RequestStatus::SYS_EINVAL;
        case -28:
            return RequestStatus::SYS_ENOSPC;
        case -110:
            return RequestStatus::SYS_ETIMEDOUT;
        default:
            ALOGE("An unknown error returned from fingerprint vendor library: %d", error);
            return RequestStatus::SYS_UNKNOWN;
    }
}

FingerprintError BiometricsFingerprint::VendorErrorFilter(int32_t error, int32_t* vendorCode) {
    switch (error) {
        case FINGERPRINT_ERROR_HW_UNAVAILABLE:
            return FingerprintError::ERROR_HW_UNAVAILABLE;
        case FINGERPRINT_ERROR_UNABLE_TO_PROCESS:
            return FingerprintError::ERROR_UNABLE_TO_PROCESS;
        case FINGERPRINT_ERROR_TIMEOUT:
            return FingerprintError::ERROR_TIMEOUT;
        case FINGERPRINT_ERROR_NO_SPACE:
            return FingerprintError::ERROR_NO_SPACE;
        case FINGERPRINT_ERROR_CANCELED:
            return FingerprintError::ERROR_CANCELED;
        case FINGERPRINT_ERROR_UNABLE_TO_REMOVE:
            return FingerprintError::ERROR_UNABLE_TO_REMOVE;
        case FINGERPRINT_ERROR_LOCKOUT:
            return FingerprintError::ERROR_LOCKOUT;
        default:
            if (error >= FINGERPRINT_ERROR_VENDOR_BASE) {
                *vendorCode = error - FINGERPRINT_ERROR_VENDOR_BASE;
                return FingerprintError::ERROR_VENDOR;
            }
    }
    ALOGE("Unknown error from fingerprint vendor library: %d", error);
    return FingerprintError::ERROR_UNABLE_TO_PROCESS;
}

FingerprintAcquiredInfo BiometricsFingerprint::VendorAcquiredFilter(int32_t info,
                                                                    int32_t* vendorCode) {
    switch (info) {
        case FINGERPRINT_ACQUIRED_GOOD:
            return FingerprintAcquiredInfo::ACQUIRED_GOOD;
        case FINGERPRINT_ACQUIRED_PARTIAL:
            return FingerprintAcquiredInfo::ACQUIRED_PARTIAL;
        case FINGERPRINT_ACQUIRED_INSUFFICIENT:
            return FingerprintAcquiredInfo::ACQUIRED_INSUFFICIENT;
        case FINGERPRINT_ACQUIRED_IMAGER_DIRTY:
            return FingerprintAcquiredInfo::ACQUIRED_IMAGER_DIRTY;
        case FINGERPRINT_ACQUIRED_TOO_SLOW:
            return FingerprintAcquiredInfo::ACQUIRED_TOO_SLOW;
        case FINGERPRINT_ACQUIRED_TOO_FAST:
            return FingerprintAcquiredInfo::ACQUIRED_TOO_FAST;
        case FINGERPRINT_ACQUIRED_DETECTED:
            *vendorCode = 0;
            return FingerprintAcquiredInfo::ACQUIRED_VENDOR;
        default:
            if (info >= FINGERPRINT_ACQUIRED_VENDOR_BASE) {
                *vendorCode = info - FINGERPRINT_ACQUIRED_VENDOR_BASE;
                return FingerprintAcquiredInfo::ACQUIRED_VENDOR;
            }
    }
    ALOGE("Unknown acquiredmsg from fingerprint vendor library: %d", info);
    return FingerprintAcquiredInfo::ACQUIRED_INSUFFICIENT;
}

Return<uint64_t> BiometricsFingerprint::setNotify(
        const sp<IBiometricsFingerprintClientCallback>& clientCallback) {
    std::lock_guard<std::mutex> lock(mClientCallbackMutex);
    mClientCallback = clientCallback;
    return reinterpret_cast<uint64_t>(mDevice);
}

Return<uint64_t> BiometricsFingerprint::preEnroll() {
    if (!mDevice) return 0;
    return mDevice->pre_enroll(mDevice);
}

Return<RequestStatus> BiometricsFingerprint::enroll(const hidl_array<uint8_t, 69>& hat,
                                                    uint32_t gid, uint32_t timeoutSec) {
    if (!mDevice) return RequestStatus::SYS_UNKNOWN;
    const hw_auth_token_t* authToken = reinterpret_cast<const hw_auth_token_t*>(hat.data());
    return ErrorFilter(mDevice->enroll(mDevice, authToken, gid, timeoutSec));
}

Return<RequestStatus> BiometricsFingerprint::postEnroll() {
    if (!mDevice) {
        std::lock_guard<std::mutex> lock(mFingerMutex);
        setFodHbm(false);
        return RequestStatus::SYS_UNKNOWN;
    }
    {
        std::lock_guard<std::mutex> lock(mFingerMutex);
        setFodHbm(false);
        mFingerDown = false;
        wakeFodWaitLoop();
        mGoodixFingerDown = false;
        if (mDevice->goodixExtCmd) {
            mDevice->goodixExtCmd(mDevice, 0, 0);
        }
    }
    return ErrorFilter(mDevice->post_enroll(mDevice));
}

Return<uint64_t> BiometricsFingerprint::getAuthenticatorId() {
    if (!mDevice) return 0;
    return mDevice->get_authenticator_id(mDevice);
}

Return<RequestStatus> BiometricsFingerprint::cancel() {
    if (!mDevice) {
        std::lock_guard<std::mutex> lock(mFingerMutex);
        setFodHbm(false);
        return RequestStatus::SYS_UNKNOWN;
    }
    {
        std::lock_guard<std::mutex> lock(mFingerMutex);
        setFodHbm(false);
        mFingerDown = false;
        wakeFodWaitLoop();
        mGoodixFingerDown = false;
        if (mDevice->goodixExtCmd) {
            mDevice->goodixExtCmd(mDevice, 0, 0);
        }
    }
    return ErrorFilter(mDevice->cancel(mDevice));
}

Return<RequestStatus> BiometricsFingerprint::enumerate() {
    if (!mDevice) return RequestStatus::SYS_UNKNOWN;
    return ErrorFilter(mDevice->enumerate(mDevice));
}

Return<RequestStatus> BiometricsFingerprint::remove(uint32_t gid, uint32_t fid) {
    if (!mDevice) return RequestStatus::SYS_UNKNOWN;
    return ErrorFilter(mDevice->remove(mDevice, gid, fid));
}

Return<RequestStatus> BiometricsFingerprint::setActiveGroup(uint32_t gid,
                                                            const hidl_string& storePath) {
    if (!mDevice) return RequestStatus::SYS_UNKNOWN;
    if (storePath.size() >= PATH_MAX || storePath.size() <= 0) {
        ALOGE("Bad path length: %zd", storePath.size());
        return RequestStatus::SYS_EINVAL;
    }
    if (access(storePath.c_str(), W_OK)) {
        return RequestStatus::SYS_EINVAL;
    }

    return ErrorFilter(mDevice->set_active_group(mDevice, gid, storePath.c_str()));
}

Return<RequestStatus> BiometricsFingerprint::authenticate(uint64_t operationId, uint32_t gid) {
    if (!mDevice) return RequestStatus::SYS_UNKNOWN;
    return ErrorFilter(mDevice->authenticate(mDevice, operationId, gid));
}

IBiometricsFingerprint* BiometricsFingerprint::getInstance() {
    if (!sInstance) {
        sInstance = new BiometricsFingerprint();
    }
    return sInstance;
}

fingerprint_device_t* BiometricsFingerprint::openHal() {
    int err;
    const hw_module_t* hw_mdl = nullptr;
    ALOGD("Opening fingerprint hal library...");
    if (0 != (err = hw_get_module(FINGERPRINT_HARDWARE_MODULE_ID, &hw_mdl))) {
        ALOGE("Can't open fingerprint HW Module, error: %d", err);
        return nullptr;
    }

    if (hw_mdl == nullptr) {
        ALOGE("No valid fingerprint module");
        return nullptr;
    }

    fingerprint_module_t const* module = reinterpret_cast<const fingerprint_module_t*>(hw_mdl);
    if (module->common.methods == nullptr || module->common.methods->open == nullptr) {
        ALOGE("No valid open method");
        return nullptr;
    }

    hw_device_t* device = nullptr;
    if (0 != (err = module->common.methods->open(hw_mdl, nullptr, &device)) || device == nullptr) {
        ALOGE("Can't open fingerprint methods, error: %d", err);
        return nullptr;
    }

    if (kVersion != device->version) {
        ALOGE("Wrong fp version. Expected %d, got %d", kVersion, device->version);
        device->close(device);
        return nullptr;
    }

    fingerprint_device_t* fp_device = reinterpret_cast<fingerprint_device_t*>(device);
    if (0 != (err = fp_device->set_notify(fp_device, BiometricsFingerprint::notify))) {
        ALOGE("Can't register fingerprint module callback, error: %d", err);
        device->close(device);
        return nullptr;
    }

    return fp_device;
}

void BiometricsFingerprint::notify(const fingerprint_msg_t* msg) {
    if (msg == nullptr) {
        return;
    }
    BiometricsFingerprint* thisPtr =
            static_cast<BiometricsFingerprint*>(BiometricsFingerprint::getInstance());
    if (thisPtr == nullptr) {
        ALOGE("Receiving callbacks before BiometricsFingerprint is initialized.");
        return;
    }

    sp<IBiometricsFingerprintClientCallback> clientCallback;
    {
        std::lock_guard<std::mutex> lock(thisPtr->mClientCallbackMutex);
        clientCallback = thisPtr->mClientCallback;
    }
    if (clientCallback == nullptr) {
        ALOGE("Receiving callbacks before the client callback is registered.");
        return;
    }

    const uint64_t devId = reinterpret_cast<uint64_t>(thisPtr->mDevice);
    bool releaseHbmAndFinger = false;

    switch (msg->type) {
        case FINGERPRINT_ERROR: {
            int32_t vendorCode = 0;
            FingerprintError result = VendorErrorFilter(msg->data.error, &vendorCode);
            ALOGD("onError(%d)", result);
            if (!clientCallback->onError(devId, result, vendorCode).isOk()) {
                ALOGE("failed to invoke fingerprint onError callback");
            }
            releaseHbmAndFinger = true;
        } break;
        case FINGERPRINT_ACQUIRED: {
            int32_t vendorCode = 0;
            FingerprintAcquiredInfo result =
                    VendorAcquiredFilter(msg->data.acquired.acquired_info, &vendorCode);
            ALOGD("onAcquired(%d)", result);
            if (result != FingerprintAcquiredInfo::ACQUIRED_VENDOR) {
                if (!clientCallback->onAcquired(devId, result, vendorCode).isOk()) {
                    ALOGE("failed to invoke fingerprint onAcquired callback");
                }
            }
        } break;
        case FINGERPRINT_TEMPLATE_ENROLLING:
            ALOGD("onEnrollResult(fid=%d, gid=%d, rem=%d)", msg->data.enroll.finger.fid,
                  msg->data.enroll.finger.gid, msg->data.enroll.samples_remaining);
            if (!clientCallback
                         ->onEnrollResult(devId, msg->data.enroll.finger.fid,
                                          msg->data.enroll.finger.gid,
                                          msg->data.enroll.samples_remaining)
                         .isOk()) {
                ALOGE("failed to invoke fingerprint onEnrollResult callback");
            }
            if (msg->data.enroll.samples_remaining == 0) {
                releaseHbmAndFinger = true;
            }
            break;
        case FINGERPRINT_TEMPLATE_REMOVED:
            ALOGD("onRemove(fid=%d, gid=%d, rem=%d)", msg->data.removed.finger.fid,
                  msg->data.removed.finger.gid, msg->data.removed.remaining_templates);
            if (!clientCallback
                         ->onRemoved(devId, msg->data.removed.finger.fid,
                                     msg->data.removed.finger.gid,
                                     msg->data.removed.remaining_templates)
                         .isOk()) {
                ALOGE("failed to invoke fingerprint onRemoved callback");
            }
            break;
        case FINGERPRINT_AUTHENTICATED:
            if (msg->data.authenticated.finger.fid != 0) {
                ALOGD("onAuthenticated(fid=%d, gid=%d)", msg->data.authenticated.finger.fid,
                      msg->data.authenticated.finger.gid);
                const uint8_t* hat = reinterpret_cast<const uint8_t*>(&msg->data.authenticated.hat);
                const hidl_vec<uint8_t> token(
                        std::vector<uint8_t>(hat, hat + sizeof(msg->data.authenticated.hat)));
                if (!clientCallback
                             ->onAuthenticated(devId, msg->data.authenticated.finger.fid,
                                               msg->data.authenticated.finger.gid, token)
                             .isOk()) {
                    ALOGE("failed to invoke fingerprint onAuthenticated callback");
                }
                releaseHbmAndFinger = true;
            } else {
                if (!clientCallback
                             ->onAuthenticated(devId, msg->data.authenticated.finger.fid,
                                               msg->data.authenticated.finger.gid,
                                               hidl_vec<uint8_t>())
                             .isOk()) {
                    ALOGE("failed to invoke fingerprint onAuthenticated callback");
                }
            }
            break;
        case FINGERPRINT_TEMPLATE_ENUMERATING:
            ALOGD("onEnumerate(fid=%d, gid=%d, rem=%d)", msg->data.enumerated.finger.fid,
                  msg->data.enumerated.finger.gid, msg->data.enumerated.remaining_templates);
            if (!clientCallback
                         ->onEnumerate(devId, msg->data.enumerated.finger.fid,
                                       msg->data.enumerated.finger.gid,
                                       msg->data.enumerated.remaining_templates)
                         .isOk()) {
                ALOGE("failed to invoke fingerprint onEnumerate callback");
            }
            break;
    }

    if (releaseHbmAndFinger) {
        thisPtr->onFingerUp();
    }
}

void BiometricsFingerprint::startFodWaitLoop() {
    mFodUiFd = TEMP_FAILURE_RETRY(open(FOD_UI_PATH, O_RDONLY | O_CLOEXEC));
    if (mFodUiFd < 0) {
        ALOGE("Failed to open %s: %d", FOD_UI_PATH, errno);
        return;
    }

    if (pipe2(mWakePipeFd, O_CLOEXEC | O_NONBLOCK) < 0) {
        ALOGE("Failed to create FOD wake pipe: %d", errno);
        close(mFodUiFd);
        mFodUiFd = -1;
        mWakePipeFd[0] = -1;
        mWakePipeFd[1] = -1;
        return;
    }

    readBool(mFodUiFd);
    mFodThread = std::thread(&BiometricsFingerprint::fodWaitLoop, this);
}

void BiometricsFingerprint::stopFodWaitLoop() {
    {
        std::lock_guard<std::mutex> lock(mFingerMutex);
        mStopFodThread = true;
        mFingerDown = false;
        wakeFodWaitLoop();
    }
    if (mFodThread.joinable()) {
        mFodThread.join();
    }
    if (mFodUiFd >= 0) {
        close(mFodUiFd);
        mFodUiFd = -1;
    }
    if (mWakePipeFd[0] >= 0) {
        close(mWakePipeFd[0]);
        mWakePipeFd[0] = -1;
    }
    if (mWakePipeFd[1] >= 0) {
        close(mWakePipeFd[1]);
        mWakePipeFd[1] = -1;
    }
}

void BiometricsFingerprint::wakeFodWaitLoop() {
    if (mWakePipeFd[1] >= 0) {
        char c = '1';
        TEMP_FAILURE_RETRY(write(mWakePipeFd[1], &c, sizeof(c)));
    }
    mFingerCv.notify_all();
}

void BiometricsFingerprint::sendGoodixFingerLocked(bool down) {
    if (mGoodixFingerDown == down) {
        return;
    }
    mGoodixFingerDown = down;
    if (mDevice && mDevice->goodixExtCmd) {
        mDevice->goodixExtCmd(mDevice, down ? 1 : 0, 0);
    }
}

void BiometricsFingerprint::fodWaitLoop() {
    std::unique_lock<std::mutex> lock(mFingerMutex);

    while (!mStopFodThread) {
        mFingerCv.wait(lock, [&] {
            return mStopFodThread || (mFingerDown && !mGoodixFingerDown);
        });
        if (mStopFodThread) {
            break;
        }

        drainPipeFd(mWakePipeFd[0]);
        if (readBool(mFodUiFd)) {
            sendGoodixFingerLocked(true);
            continue;
        }

        const auto deadline =
                std::chrono::steady_clock::now() + std::chrono::milliseconds(kFodUiWaitTimeoutMs);

        while (!mStopFodThread && mFingerDown && !mGoodixFingerDown) {
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now());
            if (remaining.count() <= 0) {
                ALOGW("Timed out waiting for fod_ui; triggering capture");
                sendGoodixFingerLocked(true);
                break;
            }

            struct pollfd polls[2] = {
                    {.fd = mWakePipeFd[0], .events = POLLIN, .revents = 0},
                    {.fd = mFodUiFd, .events = POLLERR | POLLPRI, .revents = 0},
            };

            lock.unlock();
            int rc = TEMP_FAILURE_RETRY(poll(polls, 2, static_cast<int>(remaining.count())));
            lock.lock();

            if (polls[0].revents & POLLIN) {
                drainPipeFd(mWakePipeFd[0]);
            }

            if (mStopFodThread || !mFingerDown || mGoodixFingerDown) {
                break;
            }

            if (rc < 0) {
                ALOGE("Failed to poll %s: %d", FOD_UI_PATH, errno);
                sendGoodixFingerLocked(true);
                break;
            }

            if (rc == 0) {
                ALOGW("Timed out waiting for fod_ui; triggering capture");
                sendGoodixFingerLocked(true);
                break;
            }

            if ((polls[1].revents & (POLLPRI | POLLERR)) && readBool(mFodUiFd)) {
                sendGoodixFingerLocked(true);
                break;
            }
        }
    }
}

Return<bool> BiometricsFingerprint::isUdfps(uint32_t /* sensorId */) {
    return true;
}

Return<void> BiometricsFingerprint::onFingerDown(uint32_t /* x */, uint32_t /* y */,
                                                 float /* minor */, float /* major */) {
    std::lock_guard<std::mutex> lock(mFingerMutex);
    setFodHbm(true);
    mFingerDown = true;
    if (mFodUiFd < 0 || !mFodThread.joinable() || readBool(mFodUiFd)) {
        sendGoodixFingerLocked(true);
    } else {
        mFingerCv.notify_one();
    }
    return Void();
}

Return<void> BiometricsFingerprint::onFingerUp() {
    std::lock_guard<std::mutex> lock(mFingerMutex);
    setFodHbm(false);
    mFingerDown = false;
    wakeFodWaitLoop();
    sendGoodixFingerLocked(false);
    return Void();
}

}  // namespace implementation
}  // namespace V2_3
}  // namespace fingerprint
}  // namespace biometrics
}  // namespace hardware
}  // namespace android
