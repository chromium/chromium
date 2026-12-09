// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.Intent;
import android.net.Uri;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.util.UrlConstants;

/** Unit tests for {@link SettingsIntentUtil}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SettingsIntentUtilTest {
    /** Returns an intent with trusted extras, which only Chrome can add, and the given data. */
    private static Intent createTrustedIntent(@Nullable String url) {
        Intent intent = new Intent();
        intent.setPackage(ApplicationProvider.getApplicationContext().getPackageName());
        if (url != null) intent.setData(Uri.parse(url));
        IntentUtils.addTrustedIntentExtras(intent);
        return intent;
    }

    @Test
    public void testIsTrustedSettingsIntent_trustedSettingsUrl() {
        assertTrue(
                SettingsIntentUtil.isTrustedSettingsIntent(
                        createTrustedIntent(UrlConstants.SETTINGS_URL)));
        assertTrue(
                SettingsIntentUtil.isTrustedSettingsIntent(
                        createTrustedIntent("chrome://settings/appearance")));
    }

    @Test
    public void testIsTrustedSettingsIntent_null() {
        assertFalse(SettingsIntentUtil.isTrustedSettingsIntent(null));
    }

    @Test
    public void testIsTrustedSettingsIntent_untrustedSettingsUrl() {
        Intent intent = new Intent();
        intent.setData(Uri.parse(UrlConstants.SETTINGS_URL));
        assertFalse(SettingsIntentUtil.isTrustedSettingsIntent(intent));
    }

    @Test
    public void testIsTrustedSettingsIntent_trustedWithoutData() {
        assertFalse(SettingsIntentUtil.isTrustedSettingsIntent(createTrustedIntent(null)));
    }

    @Test
    public void testIsTrustedSettingsIntent_trustedWebUrl() {
        // For example, an intent from another app that Chrome redirected.
        assertFalse(
                SettingsIntentUtil.isTrustedSettingsIntent(
                        createTrustedIntent("https://example.com")));
    }

    @Test
    public void testIsTrustedSettingsIntent_trustedChromeUrlWithOtherHost() {
        assertFalse(
                SettingsIntentUtil.isTrustedSettingsIntent(
                        createTrustedIntent("chrome://extensions")));
    }

    @Test
    public void testIsTrustedSettingsIntent_trustedSettingsHostWithOtherScheme() {
        assertFalse(
                SettingsIntentUtil.isTrustedSettingsIntent(
                        createTrustedIntent("https://settings/")));
    }
}
