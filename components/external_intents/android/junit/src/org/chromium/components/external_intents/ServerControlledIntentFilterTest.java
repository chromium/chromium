// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.external_intents;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.net.Uri;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.Collections;
import java.util.List;

/** Unit tests for {@link ServerControlledIntentFilter}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class ServerControlledIntentFilterTest {

    @Test
    public void testStripBlockedExtras_RemovesMatchingKeysAndKeepsOthers() {
        FeatureOverrides.newBuilder()
                .enable(ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME)
                .param(
                        ServerControlledIntentFilter.PARAM_STRIP_EXTRAS,
                        "CUSTOM_PLUGIN_PATH, SECOND_DANGEROUS_KEY")
                .apply();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com/doc.pdf"));
        intent.putExtra("CUSTOM_PLUGIN_PATH", "/sdcard/Download/payload.jar");
        intent.putExtra("SECOND_DANGEROUS_KEY", true);
        intent.putExtra("SAFE_DOCUMENT_TITLE", "Quarterly Report");

        ServerControlledIntentFilter.stripBlockedExtras(intent);
        assertFalse(intent.hasExtra("CUSTOM_PLUGIN_PATH"));
        assertFalse(intent.hasExtra("SECOND_DANGEROUS_KEY"));
        assertEquals("Quarterly Report", intent.getStringExtra("SAFE_DOCUMENT_TITLE"));
    }

    @Test
    public void testStripBlockedExtras_NoExtras_DoesNotCallNative() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        ServerControlledIntentFilter.stripBlockedExtras(intent);
        assertFalse(intent.hasExtra("ANY_KEY"));
    }

    @Test
    public void testIsPackageBlocked_MatchesConfiguredPackages() {
        FeatureOverrides.newBuilder()
                .enable(ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME)
                .param(
                        ServerControlledIntentFilter.PARAM_BLOCK_PACKAGES,
                        "com.example.vulnerable, org.example.other")
                .apply();

        assertTrue(ServerControlledIntentFilter.isPackageBlocked("com.example.vulnerable"));
        assertTrue(ServerControlledIntentFilter.isPackageBlocked("org.example.other"));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked("com.example.safe"));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked(null));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked(""));
    }

    @Test
    public void testIsPackageBlocked_NullOrEmpty_DoesNotCallNative() {
        assertFalse(ServerControlledIntentFilter.isPackageBlocked(null));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked(""));
    }

    @Test
    public void testContainsBlockedPackage_MatchesAndHandlesNullActivityInfo() {
        FeatureOverrides.newBuilder()
                .enable(ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME)
                .param(ServerControlledIntentFilter.PARAM_BLOCK_PACKAGES, "com.example.blocked.app")
                .apply();

        ResolveInfo nullActivityInfo = new ResolveInfo();
        ResolveInfo nullPackageName = new ResolveInfo();
        nullPackageName.activityInfo = new ActivityInfo();
        ResolveInfo safeInfo = createResolveInfo("com.example.allowed.app");
        ResolveInfo blockedInfo = createResolveInfo("com.example.blocked.app");

        assertFalse(
                ServerControlledIntentFilter.containsBlockedPackage(
                        List.of(nullActivityInfo, nullPackageName, safeInfo)));
        assertTrue(
                ServerControlledIntentFilter.containsBlockedPackage(
                        List.of(nullActivityInfo, nullPackageName, safeInfo, blockedInfo)));
        assertFalse(ServerControlledIntentFilter.containsBlockedPackage(Collections.emptyList()));
    }

    @Test
    public void testCommaSeparatedParsing_TrimsWhitespaceIgnoresEmptyAndAcceptsLiteralTokens() {
        FeatureOverrides.newBuilder()
                .enable(ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME)
                .param(
                        ServerControlledIntentFilter.PARAM_BLOCK_PACKAGES,
                        " , singleword , com.bad-dash.app , , com.valid.package_1 ")
                .param(
                        ServerControlledIntentFilter.PARAM_STRIP_EXTRAS,
                        " , KEY WITH SPACE , , VALID_KEY ")
                .apply();

        assertTrue(ServerControlledIntentFilter.isPackageBlocked("singleword"));
        assertTrue(ServerControlledIntentFilter.isPackageBlocked("com.bad-dash.app"));
        assertTrue(ServerControlledIntentFilter.isPackageBlocked("com.valid.package_1"));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked(""));

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.putExtra("KEY WITH SPACE", "strip");
        intent.putExtra("VALID_KEY", "strip");
        intent.putExtra("OTHER_KEY", "keep");

        ServerControlledIntentFilter.stripBlockedExtras(intent);
        assertFalse(intent.hasExtra("KEY WITH SPACE"));
        assertFalse(intent.hasExtra("VALID_KEY"));
        assertEquals("keep", intent.getStringExtra("OTHER_KEY"));
    }

    @Test
    public void testFeatureDisabled_NoOp() {
        FeatureOverrides.newBuilder()
                .disable(ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME)
                .param(
                        ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME,
                        ServerControlledIntentFilter.PARAM_BLOCK_PACKAGES,
                        "com.example.blocked.app")
                .param(
                        ExternalIntentsFeatures.EXTERNAL_INTENT_FILTER_NAME,
                        ServerControlledIntentFilter.PARAM_STRIP_EXTRAS,
                        "DANGEROUS_EXTRA_KEY")
                .apply();

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setPackage("com.example.blocked.app");
        intent.putExtra("DANGEROUS_EXTRA_KEY", "value");

        ServerControlledIntentFilter.stripBlockedExtras(intent);
        assertEquals("value", intent.getStringExtra("DANGEROUS_EXTRA_KEY"));
        assertFalse(ServerControlledIntentFilter.isPackageBlocked("com.example.blocked.app"));
        assertFalse(
                ServerControlledIntentFilter.containsBlockedPackage(
                        List.of(createResolveInfo("com.example.blocked.app"))));
    }

    private static ResolveInfo createResolveInfo(String packageName) {
        ResolveInfo info = new ResolveInfo();
        info.activityInfo = new ActivityInfo();
        info.activityInfo.packageName = packageName;
        return info;
    }
}
