/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.camerareviewproxy.pong;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.os.Bundle;

public class ReviewProxyActivity extends Activity {
    private static final String CAMERA_REVIEW_SECURE = "com.android.camera.action.REVIEW_SECURE";
    private static final String PROVIDER_REVIEW = "android.provider.action.REVIEW";
    private static final String PROVIDER_REVIEW_SECURE = "android.provider.action.REVIEW_SECURE";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        try {
            Intent src = getIntent();
            if (src == null) {
                return;
            }
            Intent dst = new Intent(src);
            dst.setAction(CAMERA_REVIEW_SECURE.equals(src.getAction())
                    ? PROVIDER_REVIEW_SECURE
                    : PROVIDER_REVIEW);
            dst.setComponent(null);
            dst.setPackage(null);
            dst.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(dst);
        } catch (ActivityNotFoundException ignored) {
        } finally {
            finish();
        }
    }
}
