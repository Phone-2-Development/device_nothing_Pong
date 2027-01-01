/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.wifilowlatency.pong;

import android.os.Bundle;

import com.android.settingslib.collapsingtoolbar.CollapsingToolbarBaseActivity;

public class WifiLowLatencySettingsActivity extends CollapsingToolbarBaseActivity {
    private static final String TAG_FRAGMENT = "wifi_low_latency";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (savedInstanceState == null) {
            getSupportFragmentManager()
                    .beginTransaction()
                    .replace(com.android.settingslib.collapsingtoolbar.R.id.content_frame,
                            new WifiLowLatencySettingsFragment(), TAG_FRAGMENT)
                    .commit();
        }
    }
}
