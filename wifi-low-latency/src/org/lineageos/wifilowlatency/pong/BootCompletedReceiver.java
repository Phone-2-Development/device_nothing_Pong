/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.wifilowlatency.pong;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.UserHandle;

public class BootCompletedReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null) {
            return;
        }
        String action = intent.getAction();
        if (Intent.ACTION_LOCKED_BOOT_COMPLETED.equals(action)
                || Intent.ACTION_BOOT_COMPLETED.equals(action)) {
            WifiLowLatencyController controller = WifiLowLatencyController.getInstance(context);
            if (controller.isEnabled()) {
                context.startServiceAsUser(
                        new Intent(context, WifiLowLatencyService.class), UserHandle.CURRENT);
            }
        }
    }
}
