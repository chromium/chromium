// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.intents;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.annotation.SuppressLint;
import android.content.Intent;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;
import android.provider.Browser;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Tests for {@link WebappIntentUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebappIntentUtilsTest {
    /** Parcelable that counts {@link Creator#createFromParcel(Parcel)} invocations. */
    public static class CountingParcelable implements Parcelable {
        static int sCreateCount;

        @Override
        public int describeContents() {
            return 0;
        }

        @Override
        public void writeToParcel(Parcel dest, int flags) {}

        public static final Creator<CountingParcelable> CREATOR =
                new Creator<>() {
                    @Override
                    public CountingParcelable createFromParcel(Parcel in) {
                        sCreateCount++;
                        return new CountingParcelable();
                    }

                    @Override
                    public CountingParcelable[] newArray(int size) {
                        return new CountingParcelable[size];
                    }
                };
    }

    /** Parcelable that always throws during unparceling. */
    public static class ThrowingParcelable implements Parcelable {
        @Override
        public int describeContents() {
            return 0;
        }

        @Override
        public void writeToParcel(Parcel dest, int flags) {}

        public static final Creator<ThrowingParcelable> CREATOR =
                new Creator<>() {
                    @Override
                    public ThrowingParcelable createFromParcel(Parcel in) {
                        throw new BadParcelableException("Simulated unparcel failure");
                    }

                    @Override
                    public ThrowingParcelable[] newArray(int size) {
                        return new ThrowingParcelable[size];
                    }
                };
    }

    private static Intent roundTripThroughParcel(Intent intent) {
        Parcel parcel = Parcel.obtain();
        try {
            intent.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            Intent result = Intent.CREATOR.createFromParcel(parcel);
            result.setExtrasClassLoader(WebappIntentUtilsTest.class.getClassLoader());
            return result;
        } finally {
            parcel.recycle();
        }
    }

    private static Intent copyWebappExtras(Intent fromIntent) {
        Intent toIntent = new Intent();
        WebappIntentUtils.copyWebappLaunchIntentExtras(fromIntent, toIntent);
        return toIntent;
    }

    private static Intent copyWebApkExtras(Intent fromIntent) {
        Intent toIntent = new Intent();
        WebappIntentUtils.copyWebApkLaunchIntentExtras(fromIntent, toIntent);
        return toIntent;
    }

    private static void assertStreamExtraRejected(Intent intent) {
        assertNull(WebappIntentUtils.safeGetStreamUris(intent));
        assertFalse(copyWebApkExtras(intent).hasExtra(Intent.EXTRA_STREAM));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebappLaunchIntentExtras()} does not set intent extras
     * on the destination intent if they are not present in the source intent.
     */
    @Test
    public void testCopyWebappLaunchIntentExtrasMissingKeys() {
        Intent toIntent = copyWebappExtras(new Intent());
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_NAME));
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_IS_ICON_ADAPTIVE));
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_DISPLAY_MODE));
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_BACKGROUND_COLOR));
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_DARK_THEME_COLOR));
        assertFalse(toIntent.hasExtra(WebappConstants.EXTRA_DARK_BACKGROUND_COLOR));
        assertFalse(toIntent.hasExtra(Intent.EXTRA_STREAM));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebappLaunchIntentExtras()} properly copies all
     * allowlisted intent extras of each type, including falsy and zero edge values.
     */
    @Test
    public void testCopyWebappLaunchIntentExtras() {
        Intent fromIntent = new Intent();
        fromIntent.putExtra(WebappConstants.EXTRA_ID, "webapp-id");
        fromIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/");
        fromIntent.putExtra(WebappConstants.EXTRA_SCOPE, "https://example.com/");
        fromIntent.putExtra(WebappConstants.EXTRA_ICON, "encoded-icon");
        fromIntent.putExtra(WebappConstants.EXTRA_NAME, "name");
        fromIntent.putExtra(WebappConstants.EXTRA_SHORT_NAME, "");
        fromIntent.putExtra(WebappConstants.EXTRA_FORCE_NAVIGATION, false);
        fromIntent.putExtra(WebappConstants.EXTRA_IS_ICON_ADAPTIVE, false);
        fromIntent.putExtra(WebappConstants.EXTRA_IS_ICON_GENERATED, true);
        fromIntent.putExtra(WebappConstants.EXTRA_SOURCE, 0);
        fromIntent.putExtra(WebappConstants.EXTRA_VERSION, 3);
        fromIntent.putExtra(WebappConstants.EXTRA_DISPLAY_MODE, 1);
        fromIntent.putExtra(WebappConstants.EXTRA_ORIENTATION, 0);
        fromIntent.putExtra(WebappConstants.EXTRA_THEME_COLOR, 0L);
        fromIntent.putExtra(WebappConstants.EXTRA_BACKGROUND_COLOR, 1L);
        fromIntent.putExtra(WebappConstants.EXTRA_DARK_THEME_COLOR, 2L);
        fromIntent.putExtra(WebappConstants.EXTRA_DARK_BACKGROUND_COLOR, 3L);
        BrowserIntentUtils.addLauncherTimestampsToIntent(fromIntent);

        Intent toIntent = copyWebappExtras(fromIntent);
        assertEquals("webapp-id", toIntent.getStringExtra(WebappConstants.EXTRA_ID));
        assertEquals("https://example.com/", toIntent.getStringExtra(WebappConstants.EXTRA_URL));
        assertEquals("https://example.com/", toIntent.getStringExtra(WebappConstants.EXTRA_SCOPE));
        assertEquals("encoded-icon", toIntent.getStringExtra(WebappConstants.EXTRA_ICON));
        assertEquals("name", toIntent.getStringExtra(WebappConstants.EXTRA_NAME));
        assertEquals("", toIntent.getStringExtra(WebappConstants.EXTRA_SHORT_NAME));
        assertFalse(toIntent.getBooleanExtra(WebappConstants.EXTRA_FORCE_NAVIGATION, true));
        assertFalse(toIntent.getBooleanExtra(WebappConstants.EXTRA_IS_ICON_ADAPTIVE, true));
        assertTrue(toIntent.getBooleanExtra(WebappConstants.EXTRA_IS_ICON_GENERATED, false));
        assertEquals(0, toIntent.getIntExtra(WebappConstants.EXTRA_SOURCE, -1));
        assertEquals(3, toIntent.getIntExtra(WebappConstants.EXTRA_VERSION, -1));
        assertEquals(1, toIntent.getIntExtra(WebappConstants.EXTRA_DISPLAY_MODE, 0));
        assertEquals(0, toIntent.getIntExtra(WebappConstants.EXTRA_ORIENTATION, -1));
        assertEquals(0L, toIntent.getLongExtra(WebappConstants.EXTRA_THEME_COLOR, -1L));
        assertEquals(1L, toIntent.getLongExtra(WebappConstants.EXTRA_BACKGROUND_COLOR, 0L));
        assertEquals(2L, toIntent.getLongExtra(WebappConstants.EXTRA_DARK_THEME_COLOR, 0L));
        assertEquals(3L, toIntent.getLongExtra(WebappConstants.EXTRA_DARK_BACKGROUND_COLOR, 0L));
        assertNotEquals(-1L, BrowserIntentUtils.getLaunchedRealtimeMillis(toIntent));
        assertNotEquals(-1L, BrowserIntentUtils.getLaunchedUptimeMillis(toIntent));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebApkLaunchIntentExtras()} properly copies all
     * allowlisted WebAPK extras of each type, including falsy and zero edge values.
     */
    @Test
    public void testCopyWebApkLaunchIntentExtrasAllKeys() {
        Uri streamUri = Uri.parse("content://example/file.png");
        Intent fromIntent = new Intent();
        fromIntent.putExtra(WebappConstants.EXTRA_ID, "webapk-org.chromium.webapk.test");
        fromIntent.putExtra(WebappConstants.EXTRA_URL, "https://example.com/start");
        fromIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "org.chromium.webapk.test");
        fromIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        fromIntent.putExtra(Intent.EXTRA_SUBJECT, "subject");
        fromIntent.putExtra(Intent.EXTRA_TEXT, "");
        fromIntent.putExtra(Browser.EXTRA_APPLICATION_ID, "org.chromium.webapk.test");
        fromIntent.putExtra(WebappConstants.EXTRA_FORCE_NAVIGATION, false);
        fromIntent.putExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, true);
        fromIntent.putExtra(WebappConstants.EXTRA_SOURCE, 0);
        fromIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, 0L);
        fromIntent.putExtra(WebApkConstants.EXTRA_NEW_STYLE_SPLASH_SHOWN_TIME, 42L);
        fromIntent.putExtra(BrowserIntentUtils.EXTRA_STARTUP_UPTIME_MS, 100L);
        fromIntent.putExtra(BrowserIntentUtils.EXTRA_STARTUP_REALTIME_MS, 200L);
        fromIntent.putExtra(Intent.EXTRA_STREAM, streamUri);

        Intent toIntent = copyWebApkExtras(fromIntent);
        assertEquals(
                "webapk-org.chromium.webapk.test",
                toIntent.getStringExtra(WebappConstants.EXTRA_ID));
        assertEquals(
                "https://example.com/start", toIntent.getStringExtra(WebappConstants.EXTRA_URL));
        assertEquals(
                "org.chromium.webapk.test",
                toIntent.getStringExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
        assertEquals(
                "ShareActivity",
                toIntent.getStringExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
        assertEquals("subject", toIntent.getStringExtra(Intent.EXTRA_SUBJECT));
        assertEquals("", toIntent.getStringExtra(Intent.EXTRA_TEXT));
        assertEquals(
                "org.chromium.webapk.test", toIntent.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertFalse(toIntent.getBooleanExtra(WebappConstants.EXTRA_FORCE_NAVIGATION, true));
        assertTrue(
                toIntent.getBooleanExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, false));
        assertEquals(0, toIntent.getIntExtra(WebappConstants.EXTRA_SOURCE, -1));
        assertEquals(0L, WebappIntentUtils.getWebApkShellLaunchTime(toIntent));
        assertEquals(42L, WebappIntentUtils.getNewStyleWebApkSplashShownTime(toIntent));
        assertEquals(100L, BrowserIntentUtils.getLaunchedUptimeMillis(toIntent));
        assertEquals(200L, BrowserIntentUtils.getLaunchedRealtimeMillis(toIntent));
        assertEquals(
                Collections.singletonList(streamUri),
                WebappIntentUtils.safeGetStreamUris(toIntent));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebApkLaunchIntentExtras()} properly copies all valid
     * forms of {@link Intent#EXTRA_STREAM}, including empty lists.
     */
    @Test
    public void testCopyStream() {
        Uri uri1 = Uri.parse("https://www.google.com/");
        Uri uri2 = Uri.parse("https://www.blogspot.com/");

        ArrayList<Uri> fromList = new ArrayList<>(Arrays.asList(uri1, uri2));
        Intent copiedListIntent =
                copyWebApkExtras(new Intent().putExtra(Intent.EXTRA_STREAM, fromList));
        ArrayList<Uri> copiedList =
                copiedListIntent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
        assertEquals(fromList, copiedList);
        assertNotSame(fromList, copiedList);

        ArrayList<Uri> emptyList = new ArrayList<>();
        Intent copiedEmptyIntent =
                copyWebApkExtras(
                        new Intent().putParcelableArrayListExtra(Intent.EXTRA_STREAM, emptyList));
        ArrayList<Uri> copiedEmpty =
                copiedEmptyIntent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
        assertNotNull(copiedEmpty);
        assertTrue(copiedEmpty.isEmpty());
        assertNotSame(emptyList, copiedEmpty);

        Intent copiedSingleIntent =
                copyWebApkExtras(new Intent().putExtra(Intent.EXTRA_STREAM, uri1));
        assertEquals(uri1, copiedSingleIntent.getParcelableExtra(Intent.EXTRA_STREAM));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebappLaunchIntentExtras()} does not copy non allow
     * listed intent extras.
     */
    @Test
    public void testCopyWebappLaunchIntentExtrasAllowlist() {
        final String extraKey = "not_in_allowlist";
        Intent fromIntent = new Intent().putExtra(extraKey, "random");
        Intent toIntent = copyWebappExtras(fromIntent);
        assertNull(toIntent.getStringExtra(extraKey));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebappLaunchIntentExtras()} does not modify the source
     * intent.
     */
    @Test
    public void testCopyWebappLaunchIntentExtrasDoesNotModifyFromIntent() {
        final String notInAllowlistKey = "not_in_allowlist";
        Intent fromIntent = new Intent();
        fromIntent.putExtra(WebappConstants.EXTRA_NAME, "name");
        fromIntent.putExtra(notInAllowlistKey, "random");
        Intent toIntent = copyWebappExtras(fromIntent);
        assertEquals("name", fromIntent.getStringExtra(WebappConstants.EXTRA_NAME));
        assertEquals("random", fromIntent.getStringExtra(notInAllowlistKey));
        assertEquals("name", toIntent.getStringExtra(WebappConstants.EXTRA_NAME));
    }

    /**
     * Test that {@link WebappIntentUtils#copyWebappLaunchIntentExtras()} and {@link
     * WebappIntentUtils#copyWebApkLaunchIntentExtras()} drop allowlisted keys with mismatched types
     * and non-allowlisted extras.
     */
    @Test
    public void testCopyExtrasDropsMismatchedTypes() {
        Intent webappFrom = new Intent();
        webappFrom.putExtra(WebappConstants.EXTRA_URL, "https://example.com/");
        webappFrom.putParcelableArrayListExtra(
                WebappConstants.EXTRA_NAME,
                new ArrayList<>(Collections.singletonList(new CountingParcelable())));
        webappFrom.putExtra(WebappConstants.EXTRA_SCOPE, new Bundle());
        webappFrom.putExtra(WebappConstants.EXTRA_THEME_COLOR, new int[] {1, 2, 3});
        webappFrom.putExtra(WebappConstants.EXTRA_BACKGROUND_COLOR, "not_a_long");
        webappFrom.putExtra(WebappConstants.EXTRA_IS_ICON_ADAPTIVE, "true");
        webappFrom.putExtra(WebappConstants.EXTRA_DISPLAY_MODE, "fullscreen");
        webappFrom.putExtra(WebappConstants.EXTRA_VERSION, 1L);
        webappFrom.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);

        Intent webappTo = copyWebappExtras(webappFrom);
        assertEquals("https://example.com/", webappTo.getStringExtra(WebappConstants.EXTRA_URL));
        assertEquals(
                Collections.singleton(WebappConstants.EXTRA_URL), webappTo.getExtras().keySet());

        Intent webApkFrom = new Intent();
        webApkFrom.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "org.chromium.webapk.test");
        webApkFrom.putParcelableArrayListExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                new ArrayList<>(Collections.singletonList(new CountingParcelable())));
        webApkFrom.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, new int[] {1, 2, 3});
        webApkFrom.putExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, "true");
        webApkFrom.putExtra(WebappConstants.EXTRA_SOURCE, "invalid_int");
        webApkFrom.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        webApkFrom.putExtra(WebappConstants.EXTRA_ICON, "forged_icon");

        Intent webApkTo = copyWebApkExtras(webApkFrom);
        assertEquals(
                "org.chromium.webapk.test",
                webApkTo.getStringExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
        assertEquals(
                Collections.singleton(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME),
                webApkTo.getExtras().keySet());

        Intent aliased = new Intent();
        assertThrows(
                AssertionError.class,
                () -> WebappIntentUtils.copyWebappLaunchIntentExtras(aliased, aliased));
        assertThrows(
                AssertionError.class,
                () -> WebappIntentUtils.copyWebApkLaunchIntentExtras(aliased, aliased));
    }

    /** Test {@link Intent#EXTRA_STREAM} validation on the default SDK. */
    @Test
    public void testCopyStreamAndSafeGetStreamUrisEdgeCases() {
        verifyStreamEdgeCases();
    }

    /**
     * Test {@link Intent#EXTRA_STREAM} validation on pre-Tiramisu SDKs (legacy untyped getters).
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testCopyStreamAndSafeGetStreamUrisEdgeCases_PreTiramisu() {
        verifyStreamEdgeCases();
    }

    private void verifyStreamEdgeCases() {
        Uri uri1 = Uri.parse("content://example/a.png");
        Uri uri2 = Uri.parse("content://example/b.png");

        assertNull(WebappIntentUtils.safeGetStreamUris(new Intent()));
        assertEquals(
                Collections.singletonList(uri1),
                WebappIntentUtils.safeGetStreamUris(
                        new Intent().putExtra(Intent.EXTRA_STREAM, uri1)));

        ArrayList<Uri> validList = new ArrayList<>(Arrays.asList(uri1, uri2));
        ArrayList<Uri> extracted =
                WebappIntentUtils.safeGetStreamUris(
                        new Intent().putParcelableArrayListExtra(Intent.EXTRA_STREAM, validList));
        assertEquals(validList, extracted);
        assertNotSame(validList, extracted);

        ArrayList<Uri> extractedEmpty =
                WebappIntentUtils.safeGetStreamUris(
                        new Intent()
                                .putParcelableArrayListExtra(
                                        Intent.EXTRA_STREAM, new ArrayList<>()));
        assertNotNull(extractedEmpty);
        assertTrue(extractedEmpty.isEmpty());

        assertEquals(
                Arrays.asList(uri1, uri2),
                WebappIntentUtils.safeGetStreamUris(
                        new Intent()
                                .putParcelableArrayListExtra(
                                        Intent.EXTRA_STREAM,
                                        new ArrayList<>(Arrays.asList(uri1, null, uri2)))));

        // Reject non-Uri Parcelables, mixed lists, String lists, null-only lists, and Strings.
        assertStreamExtraRejected(
                new Intent().putExtra(Intent.EXTRA_STREAM, new CountingParcelable()));
        assertStreamExtraRejected(
                new Intent()
                        .putParcelableArrayListExtra(
                                Intent.EXTRA_STREAM,
                                new ArrayList<>(Arrays.asList(uri1, new CountingParcelable()))));
        assertStreamExtraRejected(
                new Intent()
                        .putStringArrayListExtra(
                                Intent.EXTRA_STREAM,
                                new ArrayList<>(
                                        Collections.singletonList("https://example.com/"))));
        assertStreamExtraRejected(
                new Intent()
                        .putParcelableArrayListExtra(
                                Intent.EXTRA_STREAM,
                                new ArrayList<>(Collections.singletonList((Uri) null))));
        assertStreamExtraRejected(new Intent().putExtra(Intent.EXTRA_STREAM, "not_a_uri"));
    }

    /**
     * Test that on API 33+, mismatched Parcelables under allowlisted keys and inside {@link
     * Intent#EXTRA_STREAM} lists are rejected without instantiating them.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    @SuppressLint("NewApi")
    public void testCopyWebApkLaunchIntentExtrasDoesNotInstantiateMismatchedParcelablesOnApi33() {
        Intent fromIntent = new Intent();
        fromIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "org.chromium.webapk.test");
        fromIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                new CountingParcelable());
        fromIntent.putExtra(
                WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, new CountingParcelable());
        fromIntent.putExtra(WebappConstants.EXTRA_SOURCE, new CountingParcelable());
        fromIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, new CountingParcelable());
        fromIntent.putExtra(Intent.EXTRA_STREAM, new CountingParcelable());

        Intent parceledIntent = roundTripThroughParcel(fromIntent);
        CountingParcelable.sCreateCount = 0;

        Intent toIntent = copyWebApkExtras(parceledIntent);
        assertNull(WebappIntentUtils.safeGetStreamUris(parceledIntent));
        assertEquals(0, CountingParcelable.sCreateCount);
        assertEquals(
                Collections.singleton(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME),
                toIntent.getExtras().keySet());

        // Mismatched Parcelables inside an EXTRA_STREAM ArrayList are also never instantiated.
        Uri validUri = Uri.parse("content://example/valid.png");
        Intent parceledListIntent =
                roundTripThroughParcel(
                        new Intent()
                                .putParcelableArrayListExtra(
                                        Intent.EXTRA_STREAM,
                                        new ArrayList<>(
                                                Arrays.asList(
                                                        validUri, new CountingParcelable()))));
        CountingParcelable.sCreateCount = 0;
        assertStreamExtraRejected(parceledListIntent);
        assertEquals(0, CountingParcelable.sCreateCount);

        // Valid single Uri and ArrayList<Uri> survive Parcel roundtrip on API 33+.
        assertEquals(
                Collections.singletonList(validUri),
                WebappIntentUtils.safeGetStreamUris(
                        copyWebApkExtras(
                                roundTripThroughParcel(
                                        new Intent().putExtra(Intent.EXTRA_STREAM, validUri)))));
        List<Uri> validUris = Arrays.asList(validUri, Uri.parse("content://example/valid2.png"));
        assertEquals(
                validUris,
                WebappIntentUtils.safeGetStreamUris(
                        copyWebApkExtras(
                                roundTripThroughParcel(
                                        new Intent()
                                                .putParcelableArrayListExtra(
                                                        Intent.EXTRA_STREAM,
                                                        new ArrayList<>(validUris))))));

        // Confidence check that explicitly reading CountingParcelable invokes its CREATOR.
        assertNotNull(
                parceledIntent.getParcelableExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                        CountingParcelable.class));
        assertEquals(1, CountingParcelable.sCreateCount);
    }

    /** Test that unparcel errors are caught safely on the default SDK. */
    @Test
    public void testUnparcelErrorSafety() {
        verifyUnparcelErrorSafety();
    }

    /** Test that eager unparcel errors on pre-Tiramisu SDKs are caught safely. */
    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testUnparcelErrorSafety_PreTiramisu() {
        verifyUnparcelErrorSafety();
    }

    private void verifyUnparcelErrorSafety() {
        Intent fromIntent = new Intent();
        fromIntent.putExtra("malformed_extra", new ThrowingParcelable());
        fromIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, new ThrowingParcelable());
        fromIntent.putExtra(
                WebApkConstants.EXTRA_NEW_STYLE_SPLASH_SHOWN_TIME, new ThrowingParcelable());
        fromIntent.putExtra(Intent.EXTRA_STREAM, new ThrowingParcelable());
        Intent parceledIntent = roundTripThroughParcel(fromIntent);

        assertFalse(copyWebappExtras(parceledIntent).hasExtra("malformed_extra"));
        Intent webApkTarget = copyWebApkExtras(parceledIntent);
        assertFalse(webApkTarget.hasExtra("malformed_extra"));
        assertFalse(webApkTarget.hasExtra(Intent.EXTRA_STREAM));
        assertEquals(-1L, WebappIntentUtils.getWebApkShellLaunchTime(parceledIntent));
        assertEquals(-1L, WebappIntentUtils.getNewStyleWebApkSplashShownTime(parceledIntent));
        assertNull(WebappIntentUtils.safeGetStreamUris(parceledIntent));
    }
}
