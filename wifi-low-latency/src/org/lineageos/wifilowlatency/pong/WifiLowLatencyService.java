/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.wifilowlatency.pong;

import android.app.ActivityTaskManager;
import android.app.Service;
import android.app.TaskStackListener;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.hardware.display.DisplayManager;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.WorkSource;
import android.util.Log;
import android.view.Display;

import java.util.Set;

public class WifiLowLatencyService extends Service {
    private static final String TAG = "PongWifiLowLatency";

    private Handler mHandler;
    private WifiLowLatencyController mController;
    private WifiManager mWifiManager;
    private WifiManager.WifiLock mWifiLock;
    private String mActivePackage;
    private volatile boolean mInteractive = true;

    private final Runnable mUpdateRunnable = this::updateLockState;

    private final TaskStackListener mTaskStackListener = new TaskStackListener() {
        @Override
        public void onTaskStackChanged() {
            scheduleUpdate();
        }

        @Override
        public void onTaskFocusChanged(int taskId, boolean focused) {
            scheduleUpdate();
        }
    };

    private final BroadcastReceiver mScreenReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (intent == null) {
                return;
            }
            if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction())) {
                mInteractive = false;
                releaseLock();
            } else if (Intent.ACTION_SCREEN_ON.equals(intent.getAction())) {
                mInteractive = true;
                scheduleUpdate();
            }
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        mHandler = new Handler(Looper.getMainLooper());
        mController = WifiLowLatencyController.getInstance(this);
        mWifiManager = getSystemService(WifiManager.class);

        DisplayManager dm = getSystemService(DisplayManager.class);
        Display display = dm != null ? dm.getDisplay(Display.DEFAULT_DISPLAY) : null;
        mInteractive = display == null || display.getState() == Display.STATE_ON;

        IntentFilter filter = new IntentFilter();
        filter.addAction(Intent.ACTION_SCREEN_ON);
        filter.addAction(Intent.ACTION_SCREEN_OFF);
        registerReceiver(mScreenReceiver, filter, Context.RECEIVER_NOT_EXPORTED);

        try {
            ActivityTaskManager.getService().registerTaskStackListener(mTaskStackListener);
        } catch (Exception e) {
            Log.e(TAG, "Failed to register TaskStackListener", e);
        }

        scheduleUpdate();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (!mController.isEnabled()) {
            stopSelf();
            return START_NOT_STICKY;
        }
        scheduleUpdate();
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        mHandler.removeCallbacks(mUpdateRunnable);
        try {
            ActivityTaskManager.getService().unregisterTaskStackListener(mTaskStackListener);
        } catch (Exception e) {
            Log.w(TAG, "Failed to unregister TaskStackListener", e);
        }
        try {
            unregisterReceiver(mScreenReceiver);
        } catch (IllegalArgumentException ignored) {
        }
        releaseLock();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    private void scheduleUpdate() {
        mHandler.removeCallbacks(mUpdateRunnable);
        mHandler.post(mUpdateRunnable);
    }

    private String getForegroundPackage() {
        try {
            ActivityTaskManager.RootTaskInfo info =
                    ActivityTaskManager.getService().getFocusedRootTaskInfo();
            if (info != null && info.topActivity != null) {
                return info.topActivity.getPackageName();
            }
        } catch (Exception e) {
            Log.w(TAG, "Failed to query focused task", e);
        }
        return null;
    }

    private void updateLockState() {
        if (!mController.isEnabled() || !mInteractive || mWifiManager == null) {
            releaseLock();
            return;
        }

        String foreground = getForegroundPackage();
        Set<String> selected = mController.getSelectedApps();
        if (foreground == null || !selected.contains(foreground)) {
            releaseLock();
            return;
        }

        if (foreground.equals(mActivePackage) && mWifiLock != null && mWifiLock.isHeld()) {
            return;
        }

        acquireLockForPackage(foreground);
    }

    private void acquireLockForPackage(String packageName) {
        releaseLock();
        try {
            ApplicationInfo appInfo = getPackageManager().getApplicationInfo(packageName, 0);
            WifiManager.WifiLock lock = mWifiManager.createWifiLock(
                    WifiManager.WIFI_MODE_FULL_LOW_LATENCY, TAG + ":" + packageName);
            lock.setReferenceCounted(false);
            lock.setWorkSource(new WorkSource(appInfo.uid, packageName));
            lock.acquire();
            mWifiLock = lock;
            mActivePackage = packageName;
            Log.i(TAG, "Acquired low-latency Wi-Fi lock for " + packageName);
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "Package not found: " + packageName, e);
        } catch (Exception e) {
            Log.e(TAG, "Failed to acquire low-latency Wi-Fi lock for " + packageName, e);
        }
    }

    private void releaseLock() {
        if (mWifiLock != null) {
            try {
                if (mWifiLock.isHeld()) {
                    mWifiLock.release();
                }
            } catch (Exception e) {
                Log.w(TAG, "Failed to release low-latency Wi-Fi lock", e);
            }
            Log.i(TAG, "Released low-latency Wi-Fi lock for " + mActivePackage);
            mWifiLock = null;
        }
        mActivePackage = null;
    }
}
