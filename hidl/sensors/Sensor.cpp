/*
 * Copyright (C) 2019 The Android Open Source Project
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

#include "Sensor.h"

#include <errno.h>
#include <hardware/sensors.h>
#include <log/log.h>
#include <stdio.h>
#include <utils/SystemClock.h>

#include <algorithm>
#include <chrono>

namespace {

constexpr const char* kFodEnablePath = "/sys/devices/platform/goodix_ts.0/gesture/fod_en";
constexpr const char* kSingleTapEnablePath = "/sys/devices/platform/goodix_ts.0/gesture/single_en";
constexpr const char* kTouchDataPath = "/sys/devices/platform/goodix_ts.0/gesture/touch_data";
constexpr const char* kFpStatePath = "/sys/devices/platform/goodix_ts.0/fp_state";
constexpr const char* kSingleTapPath = "/sys/devices/platform/goodix_ts.0/single_tap";

void drainSysfsFd(int fd) {
    if (fd < 0) return;
    if (lseek(fd, 0, SEEK_SET) < 0) return;
    char discard[64];
    TEMP_FAILURE_RETRY(read(fd, discard, sizeof(discard)));
}

void writeSysfsToggle(const char* path, bool enable) {
    int fd = TEMP_FAILURE_RETRY(open(path, O_WRONLY | O_CLOEXEC));
    if (fd < 0) {
        ALOGE("failed to open %s: %d", path, errno);
        return;
    }
    const char val = enable ? '1' : '0';
    if (TEMP_FAILURE_RETRY(write(fd, &val, 1)) != 1) {
        ALOGE("failed to write %s: %d", path, errno);
    }
    close(fd);
}

void drainPipeFd(int fd) {
    if (fd < 0) return;
    char buf[32];
    while (TEMP_FAILURE_RETRY(read(fd, buf, sizeof(buf))) > 0) {
    }
}

bool readBool(int fd) {
    char c = '0';
    if (lseek(fd, 0, SEEK_SET) < 0) {
        ALOGE("failed to seek fd, err: %d", errno);
        return false;
    }
    ssize_t rc = TEMP_FAILURE_RETRY(read(fd, &c, sizeof(c)));
    if (rc != 1) {
        ALOGE("failed to read bool from fd, err: %zd", rc);
        return false;
    }
    return c != '0';
}

bool readFpState(int fd, int& screenX, int& screenY) {
    char buffer[128];
    int x = 0;
    int y = 0;
    int state = 0;

    if (lseek(fd, 0, SEEK_SET) < 0) {
        ALOGE("failed to seek: %d", errno);
        return false;
    }

    ssize_t rc = TEMP_FAILURE_RETRY(read(fd, buffer, sizeof(buffer) - 1));
    if (rc <= 0) {
        ALOGE("failed to read state: %zd", rc);
        return false;
    }
    buffer[rc] = '\0';

    if (sscanf(buffer, "%d,%d,%d", &x, &y, &state) != 3) {
        ALOGE("failed to parse fp state: %s", buffer);
        return false;
    }

    screenX = x;
    screenY = y;
    return state > 0;
}

void readTouchCoordinates(float& x, float& y) {
    x = 0.0f;
    y = 0.0f;

    int fd = TEMP_FAILURE_RETRY(open(kTouchDataPath, O_RDONLY | O_CLOEXEC));
    if (fd < 0) {
        ALOGW("failed to open %s: %d", kTouchDataPath, errno);
        return;
    }

    char buffer[64];
    ssize_t rc = TEMP_FAILURE_RETRY(read(fd, buffer, sizeof(buffer) - 1));
    close(fd);
    if (rc <= 0) {
        ALOGW("failed to read %s: %zd", kTouchDataPath, rc);
        return;
    }
    buffer[rc] = '\0';

    unsigned int rawX = 0;
    unsigned int rawY = 0;
    if (sscanf(buffer, "x:%x\ny:%x", &rawX, &rawY) == 2) {
        x = static_cast<float>(rawX);
        y = static_cast<float>(rawY);
    }
}

}  // anonymous namespace

namespace android {
namespace hardware {
namespace sensors {
namespace V2_1 {
namespace subhal {
namespace implementation {

using ::android::hardware::sensors::V1_0::MetaDataEventType;
using ::android::hardware::sensors::V1_0::OperationMode;
using ::android::hardware::sensors::V1_0::Result;
using ::android::hardware::sensors::V1_0::SensorFlagBits;
using ::android::hardware::sensors::V1_0::SensorStatus;
using ::android::hardware::sensors::V2_1::Event;
using ::android::hardware::sensors::V2_1::SensorInfo;
using ::android::hardware::sensors::V2_1::SensorType;

Sensor::Sensor(int32_t sensorHandle, ISensorsEventCallback* callback)
    : mIsEnabled(false),
      mSamplingPeriodNs(0),
      mLastSampleTimeNs(0),
      mStopThread(false),
      mCallback(callback),
      mMode(OperationMode::NORMAL) {
    mSensorInfo.sensorHandle = sensorHandle;
    mSensorInfo.vendor = "The LineageOS Project";
    mSensorInfo.version = 1;
    constexpr int32_t kDefaultMaxDelayUs = 1000 * 1000;
    mSensorInfo.maxDelay = kDefaultMaxDelayUs;
    mSensorInfo.fifoReservedEventCount = 0;
    mSensorInfo.fifoMaxEventCount = 0;
    mSensorInfo.requiredPermission = "";
    mSensorInfo.flags = 0;
}

Sensor::~Sensor() {
    stop();
}

void Sensor::start() {
    if (!mStopThread && !mRunThread.joinable()) {
        mRunThread = std::thread(startThread, this);
    }
}

void Sensor::stop() {
    {
        std::unique_lock<std::mutex> lock(mRunMutex);
        mStopThread = true;
        mIsEnabled = false;
        onStopLocked();
        mWaitCV.notify_all();
    }
    if (mRunThread.joinable()) {
        mRunThread.join();
    }
}

const SensorInfo& Sensor::getSensorInfo() const {
    return mSensorInfo;
}

void Sensor::batch(int32_t samplingPeriodNs) {
    samplingPeriodNs =
            std::clamp(samplingPeriodNs, mSensorInfo.minDelay * 1000, mSensorInfo.maxDelay * 1000);

    std::lock_guard<std::mutex> lock(mRunMutex);
    if (mSamplingPeriodNs != samplingPeriodNs) {
        mSamplingPeriodNs = samplingPeriodNs;
        mWaitCV.notify_all();
    }
}

void Sensor::activate(bool enable) {
    std::lock_guard<std::mutex> lock(mRunMutex);
    if (mIsEnabled != enable) {
        mIsEnabled = enable;
        mWaitCV.notify_all();
    }
}

Result Sensor::flush() {
    if (!mIsEnabled) {
        return Result::BAD_VALUE;
    }

    Event ev;
    ev.sensorHandle = mSensorInfo.sensorHandle;
    ev.sensorType = SensorType::META_DATA;
    ev.u.meta.what = MetaDataEventType::META_DATA_FLUSH_COMPLETE;
    std::vector<Event> evs{ev};
    mCallback->postEvents(evs, isWakeUpSensor());

    return Result::OK;
}

void Sensor::startThread(Sensor* sensor) {
    sensor->run();
}

void Sensor::run() {
    std::unique_lock<std::mutex> runLock(mRunMutex);
    constexpr int64_t kNanosecondsInSeconds = 1000 * 1000 * 1000;

    while (!mStopThread) {
        if (!mIsEnabled || mMode == OperationMode::DATA_INJECTION) {
            mWaitCV.wait(runLock, [&] {
                return ((mIsEnabled && mMode == OperationMode::NORMAL) || mStopThread);
            });
        } else {
            timespec curTime;
            clock_gettime(CLOCK_REALTIME, &curTime);
            int64_t now = (curTime.tv_sec * kNanosecondsInSeconds) + curTime.tv_nsec;
            int64_t nextSampleTime = mLastSampleTimeNs + mSamplingPeriodNs;

            if (now >= nextSampleTime) {
                mLastSampleTimeNs = now;
                nextSampleTime = mLastSampleTimeNs + mSamplingPeriodNs;
                mCallback->postEvents(readEvents(), isWakeUpSensor());
            }

            mWaitCV.wait_for(runLock, std::chrono::nanoseconds(nextSampleTime - now));
        }
    }
}

bool Sensor::isWakeUpSensor() {
    return mSensorInfo.flags & static_cast<uint32_t>(SensorFlagBits::WAKE_UP);
}

std::vector<Event> Sensor::readEvents() {
    std::vector<Event> events;
    Event event;
    event.sensorHandle = mSensorInfo.sensorHandle;
    event.sensorType = mSensorInfo.type;
    event.timestamp = ::android::elapsedRealtimeNano();
    event.u.vec3.x = 0;
    event.u.vec3.y = 0;
    event.u.vec3.z = 0;
    event.u.vec3.status = SensorStatus::ACCURACY_HIGH;
    events.push_back(event);
    return events;
}

void Sensor::setOperationMode(OperationMode mode) {
    std::lock_guard<std::mutex> lock(mRunMutex);
    if (mMode != mode) {
        mMode = mode;
        mWaitCV.notify_all();
    }
}

bool Sensor::supportsDataInjection() const {
    return mSensorInfo.flags & static_cast<uint32_t>(SensorFlagBits::DATA_INJECTION);
}

Result Sensor::injectEvent(const Event& event) {
    Result result = Result::OK;
    if (event.sensorType == SensorType::ADDITIONAL_INFO) {
    } else if (!supportsDataInjection()) {
        result = Result::INVALID_OPERATION;
    } else if (mMode == OperationMode::DATA_INJECTION) {
        mCallback->postEvents(std::vector<Event>{event}, isWakeUpSensor());
    } else {
        result = Result::BAD_VALUE;
    }
    return result;
}

OneShotSensor::OneShotSensor(int32_t sensorHandle, ISensorsEventCallback* callback)
    : Sensor(sensorHandle, callback) {
    mSensorInfo.minDelay = -1;
    mSensorInfo.maxDelay = 0;
    mSensorInfo.flags |= SensorFlagBits::ONE_SHOT_MODE;
}

UdfpsSensor::UdfpsSensor(int32_t sensorHandle, ISensorsEventCallback* callback)
    : OneShotSensor(sensorHandle, callback),
      mWaitPipeFd{-1, -1},
      mPollFd(-1),
      mScreenX(0),
      mScreenY(0) {
    mSensorInfo.name = "UDFPS Sensor";
    mSensorInfo.type =
            static_cast<SensorType>(static_cast<int32_t>(SensorType::DEVICE_PRIVATE_BASE) + 1);
    mSensorInfo.typeAsString = "org.lineageos.sensor.udfps";
    mSensorInfo.maxRange = 2412.0f;
    mSensorInfo.resolution = 1.0f;
    mSensorInfo.power = 0;
    mSensorInfo.flags |= SensorFlagBits::WAKE_UP;

    if (pipe2(mWaitPipeFd, O_CLOEXEC | O_NONBLOCK) < 0) {
        mWaitPipeFd[0] = -1;
        mWaitPipeFd[1] = -1;
        ALOGE("failed to open wait pipe: %d", errno);
    }

    mPollFd = TEMP_FAILURE_RETRY(open(kFpStatePath, O_RDONLY | O_CLOEXEC));
    if (mPollFd < 0) {
        ALOGE("failed to open %s: %d", kFpStatePath, errno);
    }

    if (mWaitPipeFd[0] < 0 || mWaitPipeFd[1] < 0 || mPollFd < 0) {
        if (mWaitPipeFd[0] >= 0) close(mWaitPipeFd[0]);
        if (mWaitPipeFd[1] >= 0) close(mWaitPipeFd[1]);
        if (mPollFd >= 0) close(mPollFd);
        mWaitPipeFd[0] = mWaitPipeFd[1] = mPollFd = -1;
        mStopThread = true;
        return;
    }

    writeSysfsToggle(kFodEnablePath, false);
    drainSysfsFd(mPollFd);

    mPolls[0] = {
            .fd = mWaitPipeFd[0],
            .events = POLLIN,
            .revents = 0,
    };

    mPolls[1] = {
            .fd = mPollFd,
            .events = POLLERR | POLLPRI,
            .revents = 0,
    };

    start();
}

UdfpsSensor::~UdfpsSensor() {
    stop();
    writeSysfsToggle(kFodEnablePath, false);
    if (mPollFd >= 0) close(mPollFd);
    if (mWaitPipeFd[0] >= 0) close(mWaitPipeFd[0]);
    if (mWaitPipeFd[1] >= 0) close(mWaitPipeFd[1]);
}

void UdfpsSensor::onStopLocked() {
    interruptPoll();
}

void UdfpsSensor::activate(bool enable) {
    std::lock_guard<std::mutex> lock(mRunMutex);

    if (mIsEnabled != enable) {
        mIsEnabled = enable;
        writeSysfsToggle(kFodEnablePath, enable);
        if (enable) {
            drainSysfsFd(mPollFd);
            mWaitCV.notify_all();
        } else {
            interruptPoll();
        }
    }
}

void UdfpsSensor::setOperationMode(OperationMode mode) {
    std::lock_guard<std::mutex> lock(mRunMutex);
    if (mMode != mode) {
        mMode = mode;
        interruptPoll();
        mWaitCV.notify_all();
    }
}

void UdfpsSensor::run() {
    std::unique_lock<std::mutex> runLock(mRunMutex);

    while (!mStopThread) {
        if (!mIsEnabled || mMode == OperationMode::DATA_INJECTION) {
            mWaitCV.wait(runLock, [&] {
                return ((mIsEnabled && mMode == OperationMode::NORMAL) || mStopThread);
            });
        } else {
            mPolls[0].revents = 0;
            mPolls[1].revents = 0;
            runLock.unlock();
            int rc = TEMP_FAILURE_RETRY(poll(mPolls, 2, -1));
            runLock.lock();

            if (rc < 0) {
                ALOGE("failed to poll: %d", errno);
                mStopThread = true;
                continue;
            }

            if (mPolls[0].revents & POLLIN) {
                drainPipeFd(mWaitPipeFd[0]);
            }

            if (mIsEnabled && mMode == OperationMode::NORMAL &&
                (mPolls[1].revents & (POLLPRI | POLLERR)) &&
                readFpState(mPollFd, mScreenX, mScreenY)) {
                mIsEnabled = false;
                writeSysfsToggle(kFodEnablePath, false);
                mCallback->postEvents(readEvents(), isWakeUpSensor());
            }
        }
    }
}

std::vector<Event> UdfpsSensor::readEvents() {
    std::vector<Event> events;
    Event event;
    event.sensorHandle = mSensorInfo.sensorHandle;
    event.sensorType = mSensorInfo.type;
    event.timestamp = ::android::elapsedRealtimeNano();
    event.u.data[0] = mScreenX;
    event.u.data[1] = mScreenY;
    events.push_back(event);
    return events;
}

void UdfpsSensor::interruptPoll() {
    if (mWaitPipeFd[1] < 0) return;

    char c = '1';
    TEMP_FAILURE_RETRY(write(mWaitPipeFd[1], &c, sizeof(c)));
}

SingleTapSensor::SingleTapSensor(int32_t sensorHandle, ISensorsEventCallback* callback)
    : OneShotSensor(sensorHandle, callback),
      mWaitPipeFd{-1, -1},
      mPollFd(-1) {
    mSensorInfo.name = "Single Tap Sensor";
    mSensorInfo.type =
            static_cast<SensorType>(static_cast<int32_t>(SensorType::DEVICE_PRIVATE_BASE) + 2);
    mSensorInfo.typeAsString = "org.lineageos.sensor.single_touch";
    mSensorInfo.maxRange = 2412.0f;
    mSensorInfo.resolution = 1.0f;
    mSensorInfo.power = 0;
    mSensorInfo.flags |= SensorFlagBits::WAKE_UP;

    if (pipe2(mWaitPipeFd, O_CLOEXEC | O_NONBLOCK) < 0) {
        mWaitPipeFd[0] = -1;
        mWaitPipeFd[1] = -1;
        ALOGE("failed to open wait pipe: %d", errno);
    }

    mPollFd = TEMP_FAILURE_RETRY(open(kSingleTapPath, O_RDONLY | O_CLOEXEC));
    if (mPollFd < 0) {
        ALOGE("failed to open %s: %d", kSingleTapPath, errno);
    }

    if (mWaitPipeFd[0] < 0 || mWaitPipeFd[1] < 0 || mPollFd < 0) {
        if (mWaitPipeFd[0] >= 0) close(mWaitPipeFd[0]);
        if (mWaitPipeFd[1] >= 0) close(mWaitPipeFd[1]);
        if (mPollFd >= 0) close(mPollFd);
        mWaitPipeFd[0] = mWaitPipeFd[1] = mPollFd = -1;
        mStopThread = true;
        return;
    }

    writeSysfsToggle(kSingleTapEnablePath, false);
    drainSysfsFd(mPollFd);

    mPolls[0] = {
            .fd = mWaitPipeFd[0],
            .events = POLLIN,
            .revents = 0,
    };

    mPolls[1] = {
            .fd = mPollFd,
            .events = POLLERR | POLLPRI,
            .revents = 0,
    };

    start();
}

SingleTapSensor::~SingleTapSensor() {
    stop();
    writeSysfsToggle(kSingleTapEnablePath, false);
    if (mPollFd >= 0) close(mPollFd);
    if (mWaitPipeFd[0] >= 0) close(mWaitPipeFd[0]);
    if (mWaitPipeFd[1] >= 0) close(mWaitPipeFd[1]);
}

void SingleTapSensor::onStopLocked() {
    interruptPoll();
}

void SingleTapSensor::activate(bool enable) {
    std::lock_guard<std::mutex> lock(mRunMutex);

    if (mIsEnabled != enable) {
        mIsEnabled = enable;
        writeSysfsToggle(kSingleTapEnablePath, enable);
        if (enable) {
            drainSysfsFd(mPollFd);
            mWaitCV.notify_all();
        } else {
            interruptPoll();
        }
    }
}

void SingleTapSensor::setOperationMode(OperationMode mode) {
    std::lock_guard<std::mutex> lock(mRunMutex);
    if (mMode != mode) {
        mMode = mode;
        interruptPoll();
        mWaitCV.notify_all();
    }
}

void SingleTapSensor::run() {
    std::unique_lock<std::mutex> runLock(mRunMutex);

    while (!mStopThread) {
        if (!mIsEnabled || mMode == OperationMode::DATA_INJECTION) {
            mWaitCV.wait(runLock, [&] {
                return ((mIsEnabled && mMode == OperationMode::NORMAL) || mStopThread);
            });
        } else {
            mPolls[0].revents = 0;
            mPolls[1].revents = 0;
            runLock.unlock();
            int rc = TEMP_FAILURE_RETRY(poll(mPolls, 2, -1));
            runLock.lock();

            if (rc < 0) {
                ALOGE("failed to poll: %d", errno);
                mStopThread = true;
                continue;
            }

            if (mPolls[0].revents & POLLIN) {
                drainPipeFd(mWaitPipeFd[0]);
            }

            if (mIsEnabled && mMode == OperationMode::NORMAL &&
                (mPolls[1].revents & (POLLPRI | POLLERR)) &&
                readBool(mPollFd)) {
                mIsEnabled = false;
                writeSysfsToggle(kSingleTapEnablePath, false);
                mCallback->postEvents(readEvents(), isWakeUpSensor());
            }
        }
    }
}

std::vector<Event> SingleTapSensor::readEvents() {
    std::vector<Event> events;
    Event event;
    event.sensorHandle = mSensorInfo.sensorHandle;
    event.sensorType = mSensorInfo.type;
    event.timestamp = ::android::elapsedRealtimeNano();
    float x = 0.0f;
    float y = 0.0f;
    readTouchCoordinates(x, y);
    event.u.data[0] = x;
    event.u.data[1] = y;
    events.push_back(event);
    return events;
}

void SingleTapSensor::interruptPoll() {
    if (mWaitPipeFd[1] < 0) return;

    char c = '1';
    TEMP_FAILURE_RETRY(write(mWaitPipeFd[1], &c, sizeof(c)));
}

}  // namespace implementation
}  // namespace subhal
}  // namespace V2_1
}  // namespace sensors
}  // namespace hardware
}  // namespace android
