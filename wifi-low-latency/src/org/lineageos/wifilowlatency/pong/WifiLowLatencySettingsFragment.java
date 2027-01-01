/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.wifilowlatency.pong;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.CompoundButton;

import androidx.preference.PreferenceCategory;
import androidx.preference.SwitchPreferenceCompat;

import com.android.settingslib.widget.MainSwitchPreference;
import com.android.settingslib.widget.SettingsBasePreferenceFragment;

import java.text.Collator;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class WifiLowLatencySettingsFragment extends SettingsBasePreferenceFragment
        implements CompoundButton.OnCheckedChangeListener {

    private static final String KEY_APPS_CATEGORY = "wifi_low_latency_apps_category";

    private WifiLowLatencyController mController;
    private PreferenceCategory mAppsCategory;
    private final ExecutorService mExecutor = Executors.newSingleThreadExecutor();
    private final Handler mMainHandler = new Handler(Looper.getMainLooper());

    private static final class AppEntry {
        final String packageName;
        final String label;
        final Drawable icon;
        final boolean selected;

        AppEntry(String packageName, String label, Drawable icon, boolean selected) {
            this.packageName = packageName;
            this.label = label;
            this.icon = icon;
            this.selected = selected;
        }
    }

    @Override
    public void onCreatePreferences(Bundle savedInstanceState, String rootKey) {
        getPreferenceManager().setStorageDeviceProtected();
        setPreferencesFromResource(R.xml.wifi_low_latency_settings, rootKey);

        mController = WifiLowLatencyController.getInstance(requireContext());
        mAppsCategory = findPreference(KEY_APPS_CATEGORY);

        MainSwitchPreference enablePref = findPreference(WifiLowLatencyController.KEY_ENABLED);
        if (enablePref != null) {
            enablePref.setChecked(mController.isEnabled());
            enablePref.addOnSwitchChangeListener(this);
        }

        if (mAppsCategory != null) {
            mAppsCategory.setEnabled(mController.isEnabled());
        }

        loadApps();
    }

    @Override
    public void onDestroy() {
        mExecutor.shutdownNow();
        super.onDestroy();
    }

    @Override
    public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
        mController.setEnabled(isChecked);
        if (mAppsCategory != null) {
            mAppsCategory.setEnabled(isChecked);
        }
    }

    private void loadApps() {
        final Context context = requireContext().getApplicationContext();
        final Set<String> selectedApps = mController.getSelectedApps();
        final String selfPkg = context.getPackageName();

        mExecutor.execute(() -> {
            PackageManager pm = context.getPackageManager();
            Intent launcherIntent = new Intent(Intent.ACTION_MAIN);
            launcherIntent.addCategory(Intent.CATEGORY_LAUNCHER);
            List<ResolveInfo> resolved = pm.queryIntentActivities(launcherIntent, 0);

            Map<String, AppEntry> unique = new HashMap<>();
            for (ResolveInfo info : resolved) {
                if (info.activityInfo == null) {
                    continue;
                }
                String pkg = info.activityInfo.packageName;
                if (pkg == null || pkg.equals(selfPkg) || unique.containsKey(pkg)) {
                    continue;
                }
                CharSequence labelCs = info.loadLabel(pm);
                String label = labelCs != null ? labelCs.toString() : pkg;
                Drawable icon = info.loadIcon(pm);
                unique.put(pkg, new AppEntry(pkg, label, icon, selectedApps.contains(pkg)));
            }

            List<AppEntry> entries = new ArrayList<>(unique.values());
            Collator collator = Collator.getInstance();
            entries.sort((a, b) -> {
                if (a.selected != b.selected) {
                    return a.selected ? -1 : 1;
                }
                int cmp = collator.compare(a.label, b.label);
                return cmp != 0 ? cmp : a.packageName.compareTo(b.packageName);
            });

            mMainHandler.post(() -> {
                if (!isAdded() || mAppsCategory == null) {
                    return;
                }
                mAppsCategory.removeAll();
                Context prefContext = getPreferenceManager().getContext();
                for (AppEntry entry : entries) {
                    SwitchPreferenceCompat pref = new SwitchPreferenceCompat(prefContext);
                    pref.setKey("app_" + entry.packageName);
                    pref.setTitle(entry.label);
                    pref.setSummary(entry.packageName);
                    pref.setIcon(entry.icon);
                    pref.setPersistent(false);
                    pref.setChecked(entry.selected);
                    pref.setOnPreferenceChangeListener((p, newValue) -> {
                        mController.setAppSelected(
                                entry.packageName, Boolean.TRUE.equals(newValue));
                        return true;
                    });
                    mAppsCategory.addPreference(pref);
                }
            });
        });
    }
}
