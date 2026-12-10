/*
 * Copyright (c) 2018-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Qualcomm Innovation Center, Inc. All rights reserved.
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define LOG_TAG "vendor.qti.vibrator"

#include "include/Vibrator.h"

#include <errno.h>
#include <fcntl.h>
#include <log/log.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace aidl {
namespace android {
namespace hardware {
namespace vibrator {

namespace {

constexpr const char* kLedDevice = "/sys/class/leds/aw_vibrator";
constexpr int kMaxGain = 128;
constexpr int32_t kDoubleClickPulseMs = 12;
constexpr int32_t kDoubleClickGapMs = 88;

int scaleGain(int baseGain, float scale) {
    int scaled = static_cast<int>(std::lround(static_cast<float>(baseGain) * scale));
    return std::clamp(scaled, 1, kMaxGain);
}

}  // namespace

LedVibratorDevice::LedVibratorDevice() : mDetected(false), mGain(kMaxGain) {
    const std::string activatePath = std::string(kLedDevice) + "/activate";
    int fd = TEMP_FAILURE_RETRY(open(activatePath.c_str(), O_RDWR | O_CLOEXEC));
    if (fd < 0) {
        ALOGE("open %s failed, errno = %d", activatePath.c_str(), errno);
        return;
    }
    close(fd);
    mDetected = true;
}

int LedVibratorDevice::writeValue(const char* file, const char* value) {
    int fd = TEMP_FAILURE_RETRY(open(file, O_WRONLY | O_CLOEXEC));
    if (fd < 0) {
        int err = errno;
        ALOGE("open %s failed, errno = %d", file, err);
        return -err;
    }

    const size_t len = strlen(value);
    ssize_t written = TEMP_FAILURE_RETRY(write(fd, value, len));
    int ret = 0;
    if (written < 0) {
        ret = -errno;
        ALOGE("write %s failed, errno = %d", file, -ret);
    } else if (static_cast<size_t>(written) != len) {
        ret = -EAGAIN;
    }

    close(fd);
    return ret;
}

int LedVibratorDevice::writeValue(const char* file, int value) {
    const std::string str = std::to_string(value);
    return writeValue(file, str.c_str());
}

int LedVibratorDevice::on(int32_t timeoutMs) {
    int ret = writeValue("/sys/class/leds/aw_vibrator/duration", timeoutMs);
    if (ret < 0) return ret;

    if (timeoutMs <= 20) {
        int tapGain = mGain;
        if (timeoutMs < 10) {
            tapGain = scaleGain(25 + 4 * timeoutMs, static_cast<float>(mGain) / kMaxGain);
        }
        if ((ret = writeValue("/sys/class/leds/aw_vibrator/index", "1")) < 0) return ret;
        if ((ret = writeValue("/sys/class/leds/aw_vibrator/loop", "0 0")) < 0) return ret;
        if ((ret = writeValue("/sys/class/leds/aw_vibrator/vmax", "9000")) < 0) return ret;
        if ((ret = writeValue("/sys/class/leds/aw_vibrator/gain", tapGain)) < 0) return ret;
        return writeValue("/sys/class/leds/aw_vibrator/brightness", "1");
    }

    if ((ret = writeValue("/sys/class/leds/aw_vibrator/index", "4")) < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/vmax", "9000")) < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/gain", mGain)) < 0) return ret;
    return writeValue("/sys/class/leds/aw_vibrator/activate", "1");
}

int LedVibratorDevice::setAmplitude(float amplitude) {
    mGain = scaleGain(kMaxGain, amplitude);
    return writeValue("/sys/class/leds/aw_vibrator/gain", mGain);
}

int LedVibratorDevice::playPulse(int32_t durationMs, int index, int vmaxMv, int baseGain,
                                 float strengthScale) {
    int ret = writeValue("/sys/class/leds/aw_vibrator/duration", durationMs);
    if (ret < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/index", index)) < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/loop", "0 0")) < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/vmax", vmaxMv)) < 0) return ret;
    if ((ret = writeValue("/sys/class/leds/aw_vibrator/gain",
                          scaleGain(baseGain, strengthScale))) < 0) {
        return ret;
    }
    return writeValue("/sys/class/leds/aw_vibrator/brightness", "1");
}

int LedVibratorDevice::off() {
    return writeValue("/sys/class/leds/aw_vibrator/activate", "0");
}

Vibrator::Vibrator()
    : mStopping(false),
      mGeneration(0),
      mHasActiveTask(false),
      mTaskDurationMs(0),
      mTaskSecondClick(false),
      mTaskSecondClickScale(1.0f) {
    mWorker = std::thread(&Vibrator::workerLoop, this);
}

Vibrator::~Vibrator() {
    std::shared_ptr<IVibratorCallback> cb;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mStopping = true;
        mHasActiveTask = false;
        mGeneration++;
        cb = std::move(mPendingCallback);
    }
    mCv.notify_all();
    if (mWorker.joinable()) {
        mWorker.join();
    }
    if (cb != nullptr) {
        cb->onComplete();
    }
}

void Vibrator::scheduleLocked(int32_t totalDurationMs, bool secondClick, float secondClickScale,
                              const std::shared_ptr<IVibratorCallback>& callback,
                              std::shared_ptr<IVibratorCallback>* preemptedOut) {
    *preemptedOut = std::move(mPendingCallback);
    mGeneration++;
    mHasActiveTask = (callback != nullptr || secondClick);
    mTaskDurationMs = totalDurationMs;
    mTaskSecondClick = secondClick;
    mTaskSecondClickScale = secondClickScale;
    mPendingCallback = callback;
    mCv.notify_all();
}

void Vibrator::workerLoop() {
    std::unique_lock<std::mutex> lock(mMutex);
    while (!mStopping) {
        mCv.wait(lock, [this] { return mStopping || mHasActiveTask; });
        if (mStopping) break;

        const uint64_t gen = mGeneration;
        const int32_t totalMs = mTaskDurationMs;
        const bool secondClick = mTaskSecondClick;
        const float secondScale = mTaskSecondClickScale;

        if (secondClick) {
            const int32_t firstWaitMs = kDoubleClickPulseMs + kDoubleClickGapMs;
            mCv.wait_for(lock, std::chrono::milliseconds(firstWaitMs),
                         [this, gen] { return mStopping || mGeneration != gen; });
            if (mStopping || mGeneration != gen) {
                continue;
            }
            mLedVib.playPulse(kDoubleClickPulseMs, 1, 8500, kMaxGain, secondScale);
            const int32_t remMs = std::max<int32_t>(0, totalMs - firstWaitMs);
            mCv.wait_for(lock, std::chrono::milliseconds(remMs),
                         [this, gen] { return mStopping || mGeneration != gen; });
        } else {
            mCv.wait_for(lock, std::chrono::milliseconds(totalMs),
                         [this, gen] { return mStopping || mGeneration != gen; });
        }

        if (mStopping || mGeneration != gen) {
            continue;
        }

        mHasActiveTask = false;
        std::shared_ptr<IVibratorCallback> cb = std::move(mPendingCallback);
        lock.unlock();
        if (cb != nullptr && !cb->onComplete().isOk()) {
            ALOGE("Failed to invoke IVibratorCallback::onComplete");
        }
        lock.lock();
    }
}

ndk::ScopedAStatus Vibrator::getCapabilities(int32_t* _aidl_return) {
    *_aidl_return = IVibrator::CAP_ON_CALLBACK | IVibrator::CAP_PERFORM_CALLBACK |
                    IVibrator::CAP_AMPLITUDE_CONTROL;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::off() {
    int ret = 0;
    std::shared_ptr<IVibratorCallback> preempted;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        preempted = std::move(mPendingCallback);
        mHasActiveTask = false;
        mGeneration++;
        if (mLedVib.isDetected()) {
            ret = mLedVib.off();
        }
    }
    mCv.notify_all();

    if (preempted != nullptr) {
        std::thread([cb = std::move(preempted)] {
            if (!cb->onComplete().isOk()) {
                ALOGE("Failed to invoke preempted IVibratorCallback::onComplete");
            }
        }).detach();
    }

    if (ret != 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::on(int32_t timeoutMs,
                                const std::shared_ptr<IVibratorCallback>& callback) {
    if (timeoutMs <= 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    std::shared_ptr<IVibratorCallback> preempted;
    int ret = 0;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mLedVib.isDetected()) {
            ret = mLedVib.on(timeoutMs);
        }
        if (ret == 0) {
            scheduleLocked(timeoutMs, false, 1.0f, callback, &preempted);
        }
    }
    if (preempted != nullptr) {
        preempted->onComplete();
    }
    if (ret != 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::perform(Effect effect, EffectStrength es,
                                     const std::shared_ptr<IVibratorCallback>& callback,
                                     int32_t* _aidl_return) {
    float strengthScale = 1.0f;
    switch (es) {
        case EffectStrength::LIGHT:
            strengthScale = 0.5f;
            break;
        case EffectStrength::MEDIUM:
            strengthScale = 0.75f;
            break;
        case EffectStrength::STRONG:
            strengthScale = 1.0f;
            break;
        default:
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    int32_t playLengthMs = 0;
    int index = 1;
    int vmaxMv = 8500;
    int baseGain = kMaxGain;
    bool secondClick = false;

    switch (effect) {
        case Effect::CLICK:
            playLengthMs = 12;
            vmaxMv = 8500;
            baseGain = 128;
            break;
        case Effect::DOUBLE_CLICK:
            playLengthMs = 2 * kDoubleClickPulseMs + kDoubleClickGapMs;
            vmaxMv = 8500;
            baseGain = 128;
            secondClick = true;
            break;
        case Effect::TICK:
            playLengthMs = 8;
            vmaxMv = 8000;
            baseGain = 100;
            break;
        case Effect::THUD:
            playLengthMs = 16;
            index = 4;
            vmaxMv = 9000;
            baseGain = 110;
            break;
        case Effect::POP:
            playLengthMs = 10;
            vmaxMv = 8700;
            baseGain = 120;
            break;
        case Effect::HEAVY_CLICK:
            playLengthMs = 16;
            vmaxMv = 9000;
            baseGain = 128;
            break;
        case Effect::TEXTURE_TICK:
            playLengthMs = 6;
            vmaxMv = 7800;
            baseGain = 90;
            break;
        default:
            return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }

    std::shared_ptr<IVibratorCallback> preempted;
    int ret = 0;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mLedVib.isDetected()) {
            const int32_t pulseMs = secondClick ? kDoubleClickPulseMs : playLengthMs;
            ret = mLedVib.playPulse(pulseMs, index, vmaxMv, baseGain, strengthScale);
        }
        if (ret == 0) {
            scheduleLocked(playLengthMs, secondClick, strengthScale, callback, &preempted);
        }
    }
    if (preempted != nullptr) {
        preempted->onComplete();
    }
    if (ret != 0) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
    }

    *_aidl_return = playLengthMs;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::getSupportedEffects(std::vector<Effect>* _aidl_return) {
    *_aidl_return = {Effect::CLICK, Effect::DOUBLE_CLICK, Effect::TICK,       Effect::THUD,
                     Effect::POP,   Effect::HEAVY_CLICK,  Effect::TEXTURE_TICK};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setAmplitude(float amplitude) {
    if (std::isnan(amplitude) || amplitude <= 0.0f || amplitude > 1.0f) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }

    std::lock_guard<std::mutex> lock(mMutex);
    if (mLedVib.isDetected()) {
        int ret = mLedVib.setAmplitude(amplitude);
        if (ret != 0) {
            return ndk::ScopedAStatus::fromExceptionCode(EX_SERVICE_SPECIFIC);
        }
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setExternalControl(bool /*enabled*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getCompositionDelayMax(int32_t* /*maxDelayMs*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getCompositionSizeMax(int32_t* /*maxSize*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getSupportedPrimitives(std::vector<CompositePrimitive>* /*supported*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getPrimitiveDuration(CompositePrimitive /*primitive*/,
                                                  int32_t* /*durationMs*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::compose(const std::vector<CompositeEffect>& /*composite*/,
                                     const std::shared_ptr<IVibratorCallback>& /*callback*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getSupportedAlwaysOnEffects(std::vector<Effect>* /*_aidl_return*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::alwaysOnEnable(int32_t /*id*/, Effect /*effect*/,
                                            EffectStrength /*strength*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::alwaysOnDisable(int32_t /*id*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getResonantFrequency(float* /*resonantFreqHz*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getQFactor(float* /*qFactor*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getFrequencyResolution(float* /*freqResolutionHz*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getFrequencyMinimum(float* /*freqMinimumHz*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getBandwidthAmplitudeMap(std::vector<float>* /*_aidl_return*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getPwlePrimitiveDurationMax(int32_t* /*durationMs*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getPwleCompositionSizeMax(int32_t* /*maxSize*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::getSupportedBraking(std::vector<Braking>* /*supported*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

ndk::ScopedAStatus Vibrator::composePwle(const std::vector<PrimitivePwle>& /*composite*/,
                                         const std::shared_ptr<IVibratorCallback>& /*callback*/) {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

}  // namespace vibrator
}  // namespace hardware
}  // namespace android
}  // namespace aidl
