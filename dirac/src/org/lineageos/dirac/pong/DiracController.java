/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.dirac.pong;

import android.content.Context;
import android.content.SharedPreferences;
import android.hardware.display.DisplayManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.media.audiofx.AudioEffect;
import android.util.Log;
import android.view.Display;

import androidx.preference.PreferenceManager;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

public final class DiracController {
    private static final String TAG = "PongDirac";

    public static final String KEY_ENABLED = "dirac_enabled";
    public static final String KEY_SPEAKER_PRESET = "dirac_speaker_preset";
    public static final String KEY_HEADSET_PRESET = "dirac_headset_preset";

    private static final UUID EFFECT_TYPE_DIRAC =
            UUID.fromString("ec7178ec-e5e1-4432-a3f4-4657e6795210");
    private static final UUID EFFECT_UUID_DIRAC =
            UUID.fromString("ae737c63-f2c0-5457-909e-1e940c91b67b");

    private static final int CMD_SET_CONFIG = 0x10012de0;
    private static final int CMD_SET_FLOAT_PARAM = 0x10012de1;

    private static final int PARAM_ROTATION = 1;
    private static final int PARAM_VOLUME = 5;
    private static final int PARAM_ENABLE = 6;

    private static DiracController sInstance;

    private final Context mContext;
    private final AudioManager mAudioManager;
    private final DisplayManager mDisplayManager;
    private final SharedPreferences mPrefs;
    private AudioEffect mEffect;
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

    private void ensureEffectLocked() {
        if (mEffect != null) {
            try {
                if (mEffect.hasControl()) {
                    return;
                }
            } catch (RuntimeException e) {
                releaseEffectLocked();
            }
        }
        try {
            mEffect = new AudioEffect(EFFECT_TYPE_DIRAC, EFFECT_UUID_DIRAC, 0, 0);
            mLastVolume = -1;
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to instantiate Dirac AudioEffect", e);
            mEffect = null;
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

    public synchronized boolean isEnabled() {
        return mPrefs.getBoolean(KEY_ENABLED, true);
    }

    public synchronized void setEnabled(boolean enabled) {
        mPrefs.edit().putBoolean(KEY_ENABLED, enabled).apply();
        applyAll();
    }

    public synchronized void setSpeakerPreset(String preset) {
        mPrefs.edit().putString(KEY_SPEAKER_PRESET, preset).apply();
        applyActivePresetLocked();
    }

    public synchronized void setHeadsetPreset(String preset) {
        mPrefs.edit().putString(KEY_HEADSET_PRESET, preset).apply();
        applyActivePresetLocked();
    }

    public synchronized void applyAll() {
        ensureEffectLocked();
        if (mEffect == null) {
            return;
        }
        boolean enabled = isEnabled();
        setFloatParamLocked(PARAM_ENABLE, enabled ? 1.0f : 0.0f);
        try {
            mEffect.setEnabled(enabled);
        } catch (RuntimeException e) {
            Log.e(TAG, "Failed to toggle Dirac effect", e);
        }
        if (enabled) {
            applyActivePresetLocked();
            updateVolumeLocked(true);
            updateRotationLocked();
        } else {
            mLastVolume = -1;
        }
    }

    public synchronized void updateRouting() {
        if (isEnabled()) {
            applyActivePresetLocked();
        }
    }

    public synchronized void updateVolume() {
        if (isEnabled()) {
            updateVolumeLocked(false);
        }
    }

    public synchronized void updateRotation() {
        if (isEnabled()) {
            updateRotationLocked();
        }
    }

    private void applyActivePresetLocked() {
        ensureEffectLocked();
        if (mEffect == null) {
            return;
        }
        String preset = isWiredOrUsbHeadsetConnected()
                ? mPrefs.getString(KEY_HEADSET_PRESET, "EXT_1")
                : mPrefs.getString(KEY_SPEAKER_PRESET, "MUSIC");
        setConfigLocked(preset);
    }

    private void updateVolumeLocked(boolean force) {
        ensureEffectLocked();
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
        ensureEffectLocked();
        if (mEffect == null || mDisplayManager == null) {
            return;
        }
        Display display = mDisplayManager.getDisplay(Display.DEFAULT_DISPLAY);
        int rot = display != null ? display.getRotation() : 0;
        setFloatParamLocked(PARAM_ROTATION, (float) rot);
    }

    private boolean isWiredOrUsbHeadsetConnected() {
        if (mAudioManager == null) {
            return false;
        }
        AudioDeviceInfo[] devices = mAudioManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS);
        for (AudioDeviceInfo dev : devices) {
            int type = dev.getType();
            if (type == AudioDeviceInfo.TYPE_WIRED_HEADSET
                    || type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES
                    || type == AudioDeviceInfo.TYPE_USB_HEADSET
                    || type == AudioDeviceInfo.TYPE_USB_DEVICE) {
                return true;
            }
        }
        return false;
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
