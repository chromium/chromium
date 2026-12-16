// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.tests.support;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.StrictMode;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;

/**
 * Trampoline activity running in org.chromium.chrome.tests.support's UID to initiate cross-UID
 * activity launches with transient ClipData URI grants and without background activity start (BAL)
 * restrictions.
 */
@NullMarked
public class TestCrossUidLaunchActivity extends Activity {
    public static final String EXTRA_TARGET_INTENT = "targetIntent";
    public static final String EXTRA_CLIP_URI = "clipUri";
    public static final String EXTRA_CLIP_URIS = "clipUris";
    public static final String EXTRA_MODE_FLAGS = "modeFlags";

    @Override
    @SuppressWarnings("deprecation")
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        Intent intent = getIntent();
        Intent targetIntent =
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                        ? intent.getParcelableExtra(EXTRA_TARGET_INTENT, Intent.class)
                        : intent.getParcelableExtra(EXTRA_TARGET_INTENT);
        String clipUri = intent.getStringExtra(EXTRA_CLIP_URI);
        ArrayList<String> clipUris = intent.getStringArrayListExtra(EXTRA_CLIP_URIS);
        int modeFlags = intent.getIntExtra(EXTRA_MODE_FLAGS, 0);

        if (clipUri != null && clipUris != null) {
            throw new IllegalArgumentException(
                    "Cannot specify both " + EXTRA_CLIP_URI + " and " + EXTRA_CLIP_URIS);
        }

        if (targetIntent != null) {
            // Intent Redirect Hardening (INTENT_REDIRECT_EXCEPTION_GRANT_URI_PERMISSION) rejects
            // URI grants attached to targetIntent by the caller's UID, so apply EXTRA_CLIP_URI /
            // EXTRA_CLIP_URIS and EXTRA_MODE_FLAGS from the trampoline's own UID across all SDK
            // levels.
            if (clipUris != null && !clipUris.isEmpty()) {
                ClipData clipData =
                        ClipData.newRawUri("shared", parseNonEmptyClipUri(clipUris.get(0)));
                for (int i = 1; i < clipUris.size(); i++) {
                    clipData.addItem(new ClipData.Item(parseNonEmptyClipUri(clipUris.get(i))));
                }
                targetIntent.setClipData(clipData);
            } else if (clipUri != null && !clipUri.isEmpty()) {
                targetIntent.setClipData(ClipData.newRawUri("shared", Uri.parse(clipUri)));
            }
            if (modeFlags != 0) {
                targetIntent.addFlags(modeFlags);
            }
            targetIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

            // Lets negative security tests pass file:// URIs (FileUriExposedException, SDK 24+).
            StrictMode.VmPolicy oldPolicy = StrictMode.getVmPolicy();
            StrictMode.setVmPolicy(StrictMode.VmPolicy.LAX);
            try {
                startActivity(targetIntent);
            } finally {
                StrictMode.setVmPolicy(oldPolicy);
            }
        }

        finish();
    }

    private static Uri parseNonEmptyClipUri(@Nullable String uriString) {
        if (uriString == null || uriString.isEmpty()) {
            throw new IllegalArgumentException(
                    EXTRA_CLIP_URIS + " entries must be non-null and non-empty");
        }
        return Uri.parse(uriString);
    }
}
