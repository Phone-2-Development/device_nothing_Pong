/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.wifilowlatency.pong;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.UserHandle;

import androidx.preference.PreferenceManager;

import java.util.Collections;
import java.util.HashSet;
import java.util.Set;

public class WifiLowLatencyController {
    public static final String KEY_ENABLED = "wifi_low_latency_enabled";
    public static final String KEY_SELECTED_APPS = "wifi_low_latency_apps";
    public static final String ACTION_UPDATE =
            "org.lineageos.wifilowlatency.pong.ACTION_UPDATE";

    private static WifiLowLatencyController sInstance;

    private final Context mContext;
    private final SharedPreferences mPrefs;

    private WifiLowLatencyController(Context context) {
        mContext = context.createDeviceProtectedStorageContext().getApplicationContext();
        mPrefs = PreferenceManager.getDefaultSharedPreferences(mContext);
    }

    public static synchronized WifiLowLatencyController getInstance(Context context) {
        if (sInstance == null) {
            sInstance = new WifiLowLatencyController(context);
        }
        return sInstance;
    }

    public boolean isEnabled() {
        return mPrefs.getBoolean(KEY_ENABLED, false);
    }

    public void setEnabled(boolean enabled) {
        mPrefs.edit().putBoolean(KEY_ENABLED, enabled).apply();
        Intent intent = new Intent(mContext, WifiLowLatencyService.class);
        if (enabled) {
            intent.setAction(ACTION_UPDATE);
            mContext.startServiceAsUser(intent, UserHandle.CURRENT);
        } else {
            mContext.stopServiceAsUser(intent, UserHandle.CURRENT);
        }
    }

    public Set<String> getSelectedApps() {
        Set<String> stored = mPrefs.getStringSet(KEY_SELECTED_APPS, Collections.emptySet());
        return stored != null ? new HashSet<>(stored) : new HashSet<>();
    }

    public void setAppSelected(String packageName, boolean selected) {
        Set<String> apps = getSelectedApps();
        if (selected) {
            apps.add(packageName);
        } else {
            apps.remove(packageName);
        }
        mPrefs.edit().putStringSet(KEY_SELECTED_APPS, apps).apply();
        if (isEnabled()) {
            Intent intent = new Intent(mContext, WifiLowLatencyService.class);
            intent.setAction(ACTION_UPDATE);
            mContext.startServiceAsUser(intent, UserHandle.CURRENT);
        }
    }
}
