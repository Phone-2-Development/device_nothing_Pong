/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "Lights"

#include <aidl/android/hardware/light/BnLights.h>
#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using ::aidl::android::hardware::light::BnLights;
using ::aidl::android::hardware::light::HwLight;
using ::aidl::android::hardware::light::HwLightState;
using ::aidl::android::hardware::light::LightType;
using ::android::base::ParseUint;
using ::android::base::ReadFileToString;
using ::android::base::Trim;
using ::android::base::unique_fd;
using ::android::base::WriteStringToFile;

namespace {

constexpr const char* kBacklightBrightnessPath = "/sys/class/backlight/panel0-backlight/brightness";
constexpr const char* kBacklightMaxBrightnessPath =
        "/sys/class/backlight/panel0-backlight/max_brightness";
constexpr uint32_t kDefaultMaxBacklight = 4080;

constexpr const char* kGlyphDevPath = "/dev/led_strips";
constexpr const char* kGlyphModePath = "/sys/class/leds/led_strips/operating_mode";
constexpr const char* kGlyphAllWhitePath = "/sys/class/leds/led_strips/all_white_brightness";
constexpr const char* kGlyphSinglePath = "/sys/class/leds/led_strips/single_brightness";

constexpr unsigned int kLedStripsFreqSet = _IOW('x', 0x53, unsigned long);

constexpr int kGlyphRedLedId = 13;
constexpr int kGlyphRedBrightness = 255;
constexpr int kGlyphFillBrightness = 254;
constexpr auto kRedBlinkInterval = std::chrono::milliseconds(500);

constexpr int32_t kLightCameraVideo = 105;
constexpr int32_t kLightCameraFill = 106;
constexpr int32_t kLightCameraToy = 120;

constexpr int32_t kFillOn = 11;
constexpr int32_t kFillOff = 10;
constexpr int32_t kCountdownOn = 7;
constexpr int32_t kCountdownOff = 3;
constexpr int32_t kHal3sCountdownOn = 15;
constexpr int32_t kHal3sCountdownOff = 14;
constexpr int32_t kHal10sCountdownOn = 43;
constexpr int32_t kHal10sCountdownOff = 42;

uint8_t colorToBrightness(uint32_t color) {
    uint8_t alpha = (color >> 24) & 0xFF;
    uint8_t red = (color >> 16) & 0xFF;
    uint8_t green = (color >> 8) & 0xFF;
    uint8_t blue = color & 0xFF;

    if (alpha > 0 && alpha < 0xFF) {
        red = red * alpha / 0xFF;
        green = green * alpha / 0xFF;
        blue = blue * alpha / 0xFF;
    }

    return static_cast<uint8_t>((77 * red + 150 * green + 29 * blue) >> 8);
}

class Lights : public BnLights {
  public:
    Lights()
        : mMaxBacklight(readMaxBacklight()),
          mRedBlinkThread(&Lights::redBlinkLoop, this) {}

    ~Lights() override {
        {
            std::lock_guard<std::mutex> lock(mRedBlinkLock);
            mRedBlinkStop = true;
            mRedBlinkActive = false;
        }
        mRedBlinkCv.notify_one();
        if (mRedBlinkThread.joinable()) {
            mRedBlinkThread.join();
        }
    }

    ndk::ScopedAStatus setLightState(int32_t id, const HwLightState& state) override {
        switch (id) {
            case static_cast<int32_t>(LightType::BACKLIGHT):
                setBacklight(static_cast<uint32_t>(state.color));
                break;
            case kLightCameraVideo:
                setRedLed(state.color != 0);
                break;
            case kLightCameraFill:
                handleCameraFill(state.color);
                break;
            case kLightCameraToy:
                break;
            default:
                return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
        }
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus getLights(std::vector<HwLight>* lights) override {
        lights->push_back({
                .id = static_cast<int32_t>(LightType::BACKLIGHT),
                .ordinal = 0,
                .type = LightType::BACKLIGHT,
        });
        for (int32_t id : {kLightCameraVideo, kLightCameraFill, kLightCameraToy}) {
            lights->push_back({
                    .id = id,
                    .ordinal = 0,
                    .type = LightType::CAMERA,
            });
        }
        return ndk::ScopedAStatus::ok();
    }

  private:
    static uint32_t readMaxBacklight() {
        std::string content;
        uint32_t maxVal = kDefaultMaxBacklight;
        if (ReadFileToString(kBacklightMaxBrightnessPath, &content)) {
            ParseUint(Trim(content), &maxVal);
        }
        return maxVal > 0 ? maxVal : kDefaultMaxBacklight;
    }

    void setBacklight(uint32_t color) {
        std::lock_guard<std::mutex> lock(mBacklightLock);
        uint32_t brightness =
                static_cast<uint32_t>(colorToBrightness(color)) * mMaxBacklight / 0xFF;
        if (!WriteStringToFile(std::to_string(brightness), kBacklightBrightnessPath)) {
            PLOG(ERROR) << "Failed to write " << kBacklightBrightnessPath;
        }
    }

    void setCameraFreqMode(bool enable) {
        unique_fd fd(TEMP_FAILURE_RETRY(open(kGlyphDevPath, O_RDWR)));
        if (!fd.ok()) {
            PLOG(WARNING) << "Failed to open " << kGlyphDevPath;
            return;
        }
        unsigned char mode = enable ? 1 : 0;
        if (ioctl(fd.get(), kLedStripsFreqSet, &mode) < 0) {
            PLOG(WARNING) << "Failed to set LED strip frequency mode";
        }
    }

    void writeRedLed(bool on) {
        std::lock_guard<std::mutex> lock(mGlyphLock);
        if (on) {
            WriteStringToFile("1", kGlyphModePath);
        }
        std::string cmd =
                std::to_string(kGlyphRedLedId) + " " + std::to_string(on ? kGlyphRedBrightness : 0);
        if (!WriteStringToFile(cmd, kGlyphSinglePath)) {
            PLOG(ERROR) << "Failed to write " << kGlyphSinglePath;
        }
    }

    void redBlinkLoop() {
        std::unique_lock<std::mutex> lock(mRedBlinkLock);
        while (!mRedBlinkStop) {
            mRedBlinkCv.wait(lock, [this] { return mRedBlinkActive || mRedBlinkStop; });
            while (mRedBlinkActive && !mRedBlinkStop) {
                lock.unlock();
                writeRedLed(true);
                lock.lock();
                if (mRedBlinkCv.wait_for(lock, kRedBlinkInterval,
                                         [this] { return !mRedBlinkActive || mRedBlinkStop; })) {
                    break;
                }
                lock.unlock();
                writeRedLed(false);
                lock.lock();
                mRedBlinkCv.wait_for(lock, kRedBlinkInterval,
                                     [this] { return !mRedBlinkActive || mRedBlinkStop; });
            }
            lock.unlock();
            writeRedLed(false);
            lock.lock();
        }
    }

    void setRedLed(bool on) {
        {
            std::lock_guard<std::mutex> lock(mRedBlinkLock);
            if (mRedBlinkActive == on) {
                return;
            }
            mRedBlinkActive = on;
        }
        mRedBlinkCv.notify_one();
    }

    void setFillLight(bool on) {
        std::lock_guard<std::mutex> lock(mGlyphLock);
        if (on) {
            WriteStringToFile("1", kGlyphModePath);
            if (!mCameraFreqEnabled) {
                setCameraFreqMode(true);
                mCameraFreqEnabled = true;
            }
        }
        if (!WriteStringToFile(std::to_string(on ? kGlyphFillBrightness : 0), kGlyphAllWhitePath)) {
            PLOG(ERROR) << "Failed to write " << kGlyphAllWhitePath;
        }
        if (!on && mCameraFreqEnabled) {
            setCameraFreqMode(false);
            mCameraFreqEnabled = false;
        }
    }

    void handleCameraFill(int32_t color) {
        switch (color) {
            case kFillOn:
            case kCountdownOn:
            case kHal3sCountdownOn:
            case kHal10sCountdownOn:
                setFillLight(true);
                break;
            case 0:
            case kFillOff:
            case kCountdownOff:
            case kHal3sCountdownOff:
            case kHal10sCountdownOff:
                setFillLight(false);
                break;
            default:
                LOG(DEBUG) << "Ignoring camera fill command " << color;
                break;
        }
    }

    uint32_t mMaxBacklight;
    bool mCameraFreqEnabled = false;
    std::mutex mBacklightLock;
    std::mutex mGlyphLock;
    std::mutex mRedBlinkLock;
    std::condition_variable mRedBlinkCv;
    bool mRedBlinkActive = false;
    bool mRedBlinkStop = false;
    std::thread mRedBlinkThread;
};

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    std::shared_ptr<Lights> lights = ndk::SharedRefBase::make<Lights>();
    const std::string instance = std::string(Lights::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(lights->asBinder().get(), instance.c_str()), STATUS_OK);
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
