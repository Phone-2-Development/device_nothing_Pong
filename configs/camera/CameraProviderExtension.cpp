/*
 * Copyright (C) 2024 LibreMobileOS Foundation
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "CameraProviderExtension.h"

#include <algorithm>
#include <fstream>

#define TORCH_BRIGHTNESS "brightness"
#define TOGGLE_SWITCH "/sys/devices/platform/soc/c42d000.qcom,spmi/spmi-0/0-02/c42d000.qcom,spmi:qcom,pm8350c@2:qcom,flash_led@ee00/leds/led:switch_2/brightness"
#define TOGGLE_SWITCH_TRIGGER "/sys/devices/platform/soc/c42d000.qcom,spmi/spmi-0/0-02/c42d000.qcom,spmi:qcom,pm8350c@2:qcom,flash_led@ee00/leds/led:switch_2/trigger"
#define SWITCH_TRIGGER_NAME "switch2_trigger"

static std::string kTorchLedPaths[] = {
        "/sys/devices/platform/soc/c42d000.qcom,spmi/spmi-0/0-02/c42d000.qcom,spmi:qcom,pm8350c@2:qcom,flash_led@ee00/leds/led:torch_0",
        "/sys/devices/platform/soc/c42d000.qcom,spmi/spmi-0/0-02/c42d000.qcom,spmi:qcom,pm8350c@2:qcom,flash_led@ee00/leds/led:torch_1",
};

/**
 * Write value to path and close file.
 */
template <typename T>
static void set(const std::string& path, const T& value) {
    std::ofstream file(path);
    file << value;
}

/**
 * Read value from the path and close file.
 */
template <typename T>
static T get(const std::string& path, const T& def) {
    std::ifstream file(path);
    T result;
    file >> result;
    return file.fail() ? def : result;
}

bool supportsTorchStrengthControlExt() {
    return true;
}

int32_t getTorchDefaultStrengthLevelExt() {
    return 50;
}

int32_t getTorchMaxStrengthLevelExt() {
    // 230 (out of 500) is a sane max brightness
    return 230;
}

int32_t getTorchStrengthLevelExt() {
    if (get(TOGGLE_SWITCH, 0) == 0)
        return getTorchDefaultStrengthLevelExt();

    auto node = kTorchLedPaths[0] + "/" + TORCH_BRIGHTNESS;
    return std::clamp(get(node, 0) * 2, 1, getTorchMaxStrengthLevelExt());
}

void setTorchStrengthLevelExt(int32_t torchStrength, bool enabled) {
    if (!enabled) {
        if (get(TOGGLE_SWITCH, 1) != 0)
            set(TOGGLE_SWITCH, 0);
        set(TOGGLE_SWITCH_TRIGGER, SWITCH_TRIGGER_NAME);
        return;
    }

    const int32_t level = std::max(torchStrength, 2);
    for (auto& path : kTorchLedPaths) {
        auto node = path + "/" + TORCH_BRIGHTNESS;
        set(node, level);
    }
    set(TOGGLE_SWITCH, 255);
}
