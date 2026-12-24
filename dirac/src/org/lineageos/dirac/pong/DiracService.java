/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.dirac.pong;

import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.res.Configuration;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.media.AudioPlaybackConfiguration;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;

import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class DiracService extends Service {
    private static final String VOLUME_CHANGED_ACTION = "android.media.VOLUME_CHANGED_ACTION";
    private static final String EXTRA_VOLUME_STREAM_TYPE =
            "android.media.EXTRA_VOLUME_STREAM_TYPE";

    private ExecutorService mExecutor;
    private AudioManager mAudioManager;
    private boolean mInitialApplyPending;

    private final AudioDeviceCallback mDeviceCallback = new AudioDeviceCallback() {
        @Override
        public void onAudioDevicesAdded(AudioDeviceInfo[] addedDevices) {
            runAsync(() -> DiracController.getInstance(DiracService.this).updateRouting());
        }

        @Override
        public void onAudioDevicesRemoved(AudioDeviceInfo[] removedDevices) {
            runAsync(() -> DiracController.getInstance(DiracService.this).updateRouting());
        }
    };

    private final AudioManager.AudioPlaybackCallback mPlaybackCallback =
            new AudioManager.AudioPlaybackCallback() {
                @Override
                public void onPlaybackConfigChanged(List<AudioPlaybackConfiguration> configs) {
                    runAsync(() -> DiracController.getInstance(DiracService.this).updateRouting());
                }
            };

    private final BroadcastReceiver mVolumeReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (intent != null && VOLUME_CHANGED_ACTION.equals(intent.getAction())) {
                int stream = intent.getIntExtra(EXTRA_VOLUME_STREAM_TYPE, -1);
                if (stream == AudioManager.STREAM_MUSIC) {
                    runAsync(() -> DiracController.getInstance(DiracService.this).updateVolume());
                }
            }
        }
    };

    private void runAsync(Runnable action) {
        if (mExecutor != null && !mExecutor.isShutdown()) {
            mExecutor.execute(action);
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        mExecutor = Executors.newSingleThreadExecutor();
        mInitialApplyPending = true;
        runAsync(() -> DiracController.getInstance(this).applyAll());

        mAudioManager = getSystemService(AudioManager.class);
        if (mAudioManager != null) {
            Handler mainHandler = new Handler(Looper.getMainLooper());
            mAudioManager.registerAudioDeviceCallback(mDeviceCallback, mainHandler);
            mAudioManager.registerAudioPlaybackCallback(mPlaybackCallback, mainHandler);
        }

        IntentFilter filter = new IntentFilter(VOLUME_CHANGED_ACTION);
        registerReceiver(mVolumeReceiver, filter, Context.RECEIVER_EXPORTED);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (mInitialApplyPending) {
            mInitialApplyPending = false;
        } else {
            runAsync(() -> DiracController.getInstance(this).applyAll());
        }
        return START_STICKY;
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        runAsync(() -> DiracController.getInstance(this).updateRotation());
    }

    @Override
    public void onDestroy() {
        unregisterReceiver(mVolumeReceiver);
        if (mAudioManager != null) {
            mAudioManager.unregisterAudioDeviceCallback(mDeviceCallback);
            mAudioManager.unregisterAudioPlaybackCallback(mPlaybackCallback);
        }
        if (mExecutor != null) {
            mExecutor.shutdown();
            mExecutor = null;
        }
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
