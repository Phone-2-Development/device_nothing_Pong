/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.dirac.pong;

import android.content.Context;
import android.content.SharedPreferences;
import android.hardware.display.DisplayManager;
import android.media.AudioAttributes;
import android.media.AudioDeviceAttributes;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.media.audiofx.AudioEffect;
import android.util.Log;
import android.view.Display;

import androidx.preference.PreferenceManager;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.Objects;
import java.util.UUID;

public final class DiracController {
    private static final String TAG = "PongDirac";

    public static final String KEY_ENABLED = "dirac_enabled";
    public static final String KEY_SPEAKER_PRESET = "dirac_speaker_preset";
    public static final String KEY_HEADSET_PRESET = "dirac_headset_preset";
    public static final String KEY_BLUETOOTH_ENABLED = "dirac_bluetooth_enabled";

    private static final UUID EFFECT_TYPE_DIRAC =
            UUID.fromString("ec7178ec-e5e1-4432-a3f4-4657e6795210");
    private static final UUID EFFECT_UUID_DIRAC =
            UUID.fromString("ae737c63-f2c0-5457-909e-1e940c91b67b");

    private static final AudioAttributes MEDIA_ATTRIBUTES =
            new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .build();

    private static final int CMD_SET_CONFIG = 0x10012de0;
    private static final int CMD_SET_FLOAT_PARAM = 0x10012de1;

    private static final int PARAM_ROTATION = 1;
    private static final int PARAM_VOLUME = 5;
    private static final int PARAM_ENABLE = 6;

    private enum Route {
        NONE,
        SPEAKER,
        HEADSET,
        BLUETOOTH
    }

    private static DiracController sInstance;

    private final Context mContext;
    private final AudioManager mAudioManager;
    private final DisplayManager mDisplayManager;
    private final SharedPreferences mPrefs;
    private AudioEffect mEffect;
    private Route mActiveRoute = Route.NONE;
    private String mActivePreset;
    private int mLastVolume = -1;

    private DiracController(Context context) {
        Context storageContext = context.createDeviceProtectedStorageContext();
        mContext = storageContext;
        mAudioManager = storageContext.getSystemService(AudioManager.class);
        mDisplayManager = storageContext.getSystemService(DisplayManager.class);
        mPrefs = PreferenceManager.getDefaultSharedPreferences(storageContext);
    }

    public static synchronized DiracController getInstance(Context context) {
        if (sInstance == null) {
            sInstance = new DiracController(context.getApplicationContext());
        }
        return sInstance;
    }

    private boolean hasLiveEffectLocked() {
        if (mEffect == null) {
            return false;
        }
        try {
            return mEffect.hasControl();
        } catch (RuntimeException e) {
            releaseEffectLocked();
            return false;
        }
    }

    private boolean ensureEffectLocked() {
        if (hasLiveEffectLocked()) {
            return false;
        }
        releaseEffectLocked();
        try {
            mEffect = new AudioEffect(EFFECT_TYPE_DIRAC, EFFECT_UUID_DIRAC, 0, 0);
            mLastVolume = -1;
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to instantiate Dirac AudioEffect", e);
            mEffect = null;
            return false;
        }
    }

    private void releaseEffectLocked() {
        if (mEffect != null) {
            try {
                mEffect.release();
            } catch (RuntimeException ignored) {
            }
            mEffect = null;
            mLastVolume = -1;
        }
    }

    private void disableAndReleaseLocked() {
        if (mEffect != null) {
            setFloatParamLocked(PARAM_ENABLE, 0.0f);
            try {
                mEffect.setEnabled(false);
            } catch (RuntimeException e) {
                Log.e(TAG, "Failed to disable Dirac effect", e);
            }
            releaseEffectLocked();
        }
        mActiveRoute = Route.NONE;
        mActivePreset = null;
    }

    public synchronized boolean isEnabled() {
        return mPrefs.getBoolean(KEY_ENABLED, true);
    }

    public synchronized void setEnabled(boolean enabled) {
        mPrefs.edit().putBoolean(KEY_ENABLED, enabled).apply();
        applyAll();
    }

    public synchronized void setSpeakerPreset(String preset) {
        mPrefs.edit().putString(KEY_SPEAKER_PRESET, preset).apply();
        applyLocked(false);
    }

    public synchronized void setHeadsetPreset(String preset) {
        mPrefs.edit().putString(KEY_HEADSET_PRESET, preset).apply();
        applyLocked(false);
    }

    public synchronized boolean isBluetoothEnabled() {
        return mPrefs.getBoolean(KEY_BLUETOOTH_ENABLED, false);
    }

    public synchronized void setBluetoothEnabled(boolean enabled) {
        mPrefs.edit().putBoolean(KEY_BLUETOOTH_ENABLED, enabled).apply();
        applyLocked(false);
    }

    public synchronized void applyAll() {
        applyLocked(true);
    }

    public synchronized void updateRouting() {
        applyLocked(false);
    }

    private void applyLocked(boolean force) {
        if (!isEnabled()) {
            disableAndReleaseLocked();
            return;
        }

        Route route = resolveMediaRoute();
        if (route == Route.NONE) {
            disableAndReleaseLocked();
            return;
        }

        String preset = route == Route.HEADSET
                ? mPrefs.getString(KEY_HEADSET_PRESET, "EXT_1")
                : mPrefs.getString(KEY_SPEAKER_PRESET, "MUSIC");

        boolean routeChanged = route != mActiveRoute;
        boolean presetChanged = !Objects.equals(preset, mActivePreset);
        if (!force && !routeChanged && !presetChanged && hasLiveEffectLocked()) {
            return;
        }

        boolean created = ensureEffectLocked();
        if (mEffect == null) {
            mActiveRoute = Route.NONE;
            mActivePreset = null;
            return;
        }

        setFloatParamLocked(PARAM_ENABLE, 1.0f);
        try {
            mEffect.setEnabled(true);
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to enable Dirac effect", e);
        }
        setConfigLocked(preset);
        mActiveRoute = route;
        mActivePreset = preset;
        updateVolumeLocked(force || created || routeChanged);
        updateRotationLocked();
    }

    public synchronized void updateVolume() {
        if (isEnabled() && mActiveRoute != Route.NONE && hasLiveEffectLocked()) {
            updateVolumeLocked(false);
        }
    }

    public synchronized void updateRotation() {
        if (isEnabled() && mActiveRoute != Route.NONE && hasLiveEffectLocked()) {
            updateRotationLocked();
        }
    }

    private void updateVolumeLocked(boolean force) {
        if (mEffect == null || mAudioManager == null) {
            return;
        }
        int maxVol = mAudioManager.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
        int curVol = mAudioManager.getStreamVolume(AudioManager.STREAM_MUSIC);
        int scaled = maxVol > 0
                ? Math.min(16, Math.max(0, Math.round((curVol * 16.0f) / maxVol)))
                : 0;
        if (!force && scaled == mLastVolume) {
            return;
        }
        mLastVolume = scaled;
        setFloatParamLocked(PARAM_VOLUME, (float) scaled);
    }

    private void updateRotationLocked() {
        if (mEffect == null || mDisplayManager == null) {
            return;
        }
        Display display = mDisplayManager.getDisplay(Display.DEFAULT_DISPLAY);
        int rot = display != null ? display.getRotation() : 0;
        setFloatParamLocked(PARAM_ROTATION, (float) rot);
    }

    private Route resolveMediaRoute() {
        if (mAudioManager == null) {
            return Route.NONE;
        }
        try {
            List<AudioDeviceAttributes> devices =
                    mAudioManager.getDevicesForAttributes(MEDIA_ATTRIBUTES);
            if (!devices.isEmpty()) {
                boolean hasHeadset = false;
                boolean hasSpeaker = false;
                boolean hasBluetooth = false;
                for (AudioDeviceAttributes dev : devices) {
                    int type = dev.getType();
                    if (isWiredOrUsbHeadset(type)) {
                        hasHeadset = true;
                    } else if (isSpeaker(type)) {
                        hasSpeaker = true;
                    } else if (isBluetoothOutput(type)) {
                        hasBluetooth = true;
                    } else {
                        return Route.NONE;
                    }
                }
                if (hasBluetooth) {
                    return isBluetoothEnabled() ? Route.BLUETOOTH : Route.NONE;
                }
                if (hasHeadset) {
                    return Route.HEADSET;
                }
                if (hasSpeaker) {
                    return Route.SPEAKER;
                }
                return Route.NONE;
            }
        } catch (RuntimeException e) {
            Log.w(TAG, "Failed to query active media route, falling back to output list", e);
        }

        AudioDeviceInfo[] outputs = mAudioManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS);
        boolean hasHeadset = false;
        for (AudioDeviceInfo dev : outputs) {
            int type = dev.getType();
            if (isBluetoothOutput(type)) {
                return isBluetoothEnabled() ? Route.BLUETOOTH : Route.NONE;
            }
            if (isWiredOrUsbHeadset(type)) {
                hasHeadset = true;
            }
        }
        return hasHeadset ? Route.HEADSET : Route.SPEAKER;
    }

    private static boolean isSpeaker(int type) {
        return type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER
                || type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER_SAFE;
    }

    private static boolean isWiredOrUsbHeadset(int type) {
        return type == AudioDeviceInfo.TYPE_WIRED_HEADSET
                || type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES
                || type == AudioDeviceInfo.TYPE_USB_HEADSET
                || type == AudioDeviceInfo.TYPE_USB_DEVICE;
    }

    private static boolean isBluetoothOutput(int type) {
        return type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP
                || type == AudioDeviceInfo.TYPE_BLE_HEADSET
                || type == AudioDeviceInfo.TYPE_BLE_SPEAKER
                || type == AudioDeviceInfo.TYPE_BLE_BROADCAST
                || type == AudioDeviceInfo.TYPE_HEARING_AID;
    }

    private void setConfigLocked(String configName) {
        if (mEffect == null || configName == null) {
            return;
        }
        byte[] param = ByteBuffer.allocate(4)
                .order(ByteOrder.LITTLE_ENDIAN)
                .putInt(CMD_SET_CONFIG)
                .array();
        byte[] value = (configName + "\0").getBytes(StandardCharsets.US_ASCII);
        try {
            mEffect.setParameter(param, value);
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to set Dirac config " + configName, e);
        }
    }

    private void setFloatParamLocked(int paramId, float val) {
        if (mEffect == null) {
            return;
        }
        byte[] param = ByteBuffer.allocate(4)
                .order(ByteOrder.LITTLE_ENDIAN)
                .putInt(CMD_SET_FLOAT_PARAM)
                .array();
        byte[] value = ByteBuffer.allocate(8)
                .order(ByteOrder.BIG_ENDIAN)
                .putInt(paramId)
                .putFloat(val)
                .array();
        try {
            mEffect.setParameter(param, value);
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to set Dirac float param " + paramId, e);
        }
    }
}
