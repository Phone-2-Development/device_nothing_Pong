/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "WFDMMSRCOVERLAYCAPTURE"

#include <binder/IBinder.h>
#include <gui/IGraphicBufferProducer.h>
#include <gui/Surface.h>
#include <gui/SurfaceComposerClient.h>
#include <log/log.h>
#include <ui/DisplayMode.h>
#include <ui/DisplayState.h>
#include <ui/LayerStack.h>
#include <ui/Rect.h>
#include <ui/Rotation.h>
#include <utils/RefBase.h>

#include <cstdint>

using android::IBinder;
using android::IGraphicBufferProducer;
using android::NO_ERROR;
using android::Rect;
using android::sp;
using android::status_t;
using android::Surface;
using android::SurfaceComposerClient;
namespace ui = android::ui;

namespace {

constexpr int kOmxErrorNone = 0;
constexpr int kOmxErrorInsufficientResources = static_cast<int>(0x80001000u);
constexpr int kOmxErrorUndefined = static_cast<int>(0x80001001u);

struct WFDMMSourceOverlayCapture {
    uint8_t pad0[0x18];
    int32_t mWidth;
    int32_t mHeight;
    bool mIsSecure;
    uint8_t pad1[0x0f];
    sp<IGraphicBufferProducer> mSurface;
    sp<IBinder> mVirtualDisplay;
    uint8_t pad2[0x08];
    sp<IBinder> mMainDisplay;
};

static_assert(sizeof(WFDMMSourceOverlayCapture) == 0x50);

}  // namespace

extern "C" int _ZN25WFDMMSourceOverlayCapture23configureVirtualDisplayEv(
        WFDMMSourceOverlayCapture* thisptr) {
    if (thisptr->mMainDisplay == nullptr) {
        ALOGE("configureVDS(): Main Display handle is NULL");
        return kOmxErrorInsufficientResources;
    }

    ui::DisplayState displayState{};
    status_t err = SurfaceComposerClient::getDisplayState(thisptr->mMainDisplay, &displayState);
    if (err != NO_ERROR) {
        ALOGE("isLandscapeOrientation(): Can't get display state %d", err);
        return kOmxErrorUndefined;
    }

    ui::DisplayMode displayMode{};
    err = SurfaceComposerClient::getActiveDisplayMode(thisptr->mMainDisplay, &displayMode);
    if (err != NO_ERROR) {
        ALOGE("isLandscapeOrientation(): Can't get display config %d", err);
        return kOmxErrorUndefined;
    }

    const int32_t width = displayMode.resolution.getWidth();
    const int32_t height = displayMode.resolution.getHeight();
    if (width == 0 || height == 0) {
        ALOGE("configureVDS(): Failed to get Display width/height");
        return kOmxErrorUndefined;
    }

    const bool isLandscape = displayState.orientation == ui::ROTATION_90 ||
                             displayState.orientation == ui::ROTATION_270;
    const int32_t srcWidth = isLandscape ? height : width;
    const int32_t srcHeight = isLandscape ? width : height;
    const Rect layerStackRect(srcWidth, srcHeight);
    const Rect displayRect(thisptr->mWidth, thisptr->mHeight);

    if (thisptr->mVirtualDisplay == nullptr) {
        thisptr->mVirtualDisplay =
                SurfaceComposerClient::createVirtualDisplay("wfd-overlay", thisptr->mIsSecure);
        if (thisptr->mVirtualDisplay == nullptr) {
            ALOGE("configureVDS(): Unable to create Virtual Display");
            return kOmxErrorInsufficientResources;
        }
    }

    SurfaceComposerClient::Transaction t;
    sp<Surface> surface =
            thisptr->mSurface != nullptr ? sp<Surface>::make(thisptr->mSurface) : nullptr;
    t.setDisplaySurface(thisptr->mVirtualDisplay, surface);
    t.setDisplayProjection(thisptr->mVirtualDisplay, ui::ROTATION_0, layerStackRect, displayRect);
    t.setDisplayLayerStack(thisptr->mVirtualDisplay, ui::DEFAULT_LAYER_STACK);
    t.apply();

    return kOmxErrorNone;
}
