/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.dirac.pong;

import android.os.Bundle;
import android.widget.CompoundButton;

import androidx.preference.ListPreference;
import androidx.preference.Preference;
import androidx.preference.SwitchPreferenceCompat;

import com.android.settingslib.widget.MainSwitchPreference;
import com.android.settingslib.widget.SettingsBasePreferenceFragment;

public class DiracSettingsFragment extends SettingsBasePreferenceFragment
        implements Preference.OnPreferenceChangeListener,
                CompoundButton.OnCheckedChangeListener {

    private DiracController mController;

    @Override
    public void onCreatePreferences(Bundle savedInstanceState, String rootKey) {
        getPreferenceManager().setStorageDeviceProtected();
        setPreferencesFromResource(R.xml.dirac_settings, rootKey);

        mController = DiracController.getInstance(requireContext());

        MainSwitchPreference enablePref = findPreference(DiracController.KEY_ENABLED);
        if (enablePref != null) {
            enablePref.setChecked(mController.isEnabled());
            enablePref.addOnSwitchChangeListener(this);
        }

        ListPreference speakerPref = findPreference(DiracController.KEY_SPEAKER_PRESET);
        if (speakerPref != null) {
            speakerPref.setOnPreferenceChangeListener(this);
        }

        ListPreference headsetPref = findPreference(DiracController.KEY_HEADSET_PRESET);
        if (headsetPref != null) {
            headsetPref.setOnPreferenceChangeListener(this);
        }

        SwitchPreferenceCompat bluetoothPref = findPreference(DiracController.KEY_BLUETOOTH_ENABLED);
        if (bluetoothPref != null) {
            bluetoothPref.setChecked(mController.isBluetoothEnabled());
            bluetoothPref.setOnPreferenceChangeListener(this);
        }
    }

    @Override
    public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
        mController.setEnabled(isChecked);
    }

    @Override
    public boolean onPreferenceChange(Preference preference, Object newValue) {
        String key = preference.getKey();
        String value = String.valueOf(newValue);
        if (DiracController.KEY_SPEAKER_PRESET.equals(key)) {
            mController.setSpeakerPreset(value);
            return true;
        }
        if (DiracController.KEY_HEADSET_PRESET.equals(key)) {
            mController.setHeadsetPreset(value);
            return true;
        }
        if (DiracController.KEY_BLUETOOTH_ENABLED.equals(key)) {
            mController.setBluetoothEnabled(Boolean.TRUE.equals(newValue));
            return true;
        }
        return false;
    }
}
