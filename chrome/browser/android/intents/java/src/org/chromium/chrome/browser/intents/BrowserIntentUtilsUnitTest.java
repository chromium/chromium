// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.intents;

import android.app.Activity;
import android.app.Application;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.SystemClock;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

@RunWith(BaseRobolectricTestRunner.class)
public class BrowserIntentUtilsUnitTest {
    @Test
    public void testAddTimestampToIntent() {
        Intent intent = new Intent();
        Assert.assertEquals(-1, BrowserIntentUtils.getLaunchedRealtimeMillis(intent));
        Assert.assertEquals(-1, BrowserIntentUtils.getLaunchedUptimeMillis(intent));
        // Check both before and after to make sure that the returned value is
        // really from {@link SystemClock#elapsedRealtime()}.
        long before = SystemClock.elapsedRealtime();
        BrowserIntentUtils.addLauncherTimestampsToIntent(intent);
        long after = SystemClock.elapsedRealtime();
        Assert.assertTrue(
                "Time should be increasing",
                before <= BrowserIntentUtils.getLaunchedRealtimeMillis(intent));
        Assert.assertTrue(
                "Time should be increasing",
                BrowserIntentUtils.getLaunchedRealtimeMillis(intent) <= after);

        // Check both before and after to make sure that the returned value is
        // really from {@link SystemClock#uptimeMillis()}.
        before = SystemClock.uptimeMillis();
        BrowserIntentUtils.addLauncherTimestampsToIntent(intent);
        after = SystemClock.uptimeMillis();
        Assert.assertTrue(
                "Time should be increasing",
                before <= BrowserIntentUtils.getLaunchedUptimeMillis(intent));
        Assert.assertTrue(
                "Time should be increasing",
                BrowserIntentUtils.getLaunchedUptimeMillis(intent) <= after);
    }

    @Test
    public void testStartActivityForTrustedIntent_withContext() {
        Activity activity = Robolectric.buildActivity(Activity.class).get();
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setPackage(activity.getPackageName());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        BrowserIntentUtils.startActivityForTrustedIntent(activity, intent);

        Intent startedIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        Assert.assertNotNull(startedIntent);
        Assert.assertTrue(IntentUtils.isTrustedIntentFromSelf(startedIntent));
        Assert.assertFalse(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    public void testStartActivityForTrustedIntent_nullContext() {
        Application application = ApplicationProvider.getApplicationContext();
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setPackage(application.getPackageName());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        BrowserIntentUtils.startActivityForTrustedIntent(/* context= */ null, intent);

        Intent startedIntent = Shadows.shadowOf(application).getNextStartedActivity();
        Assert.assertNotNull(startedIntent);
        Assert.assertTrue(IntentUtils.isTrustedIntentFromSelf(startedIntent));
        Assert.assertFalse(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    public void testStartActivityForTrustedIntentWithComponent_setsComponent() {
        Application application = ApplicationProvider.getApplicationContext();
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setPackage(application.getPackageName());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        BrowserIntentUtils.startActivityForTrustedIntentWithComponent(
                /* context= */ null,
                intent,
                BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME);

        Intent startedIntent = Shadows.shadowOf(application).getNextStartedActivity();
        Assert.assertNotNull(startedIntent);
        Assert.assertEquals(
                new ComponentName(
                        application.getPackageName(),
                        BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME),
                startedIntent.getComponent());
        Assert.assertTrue(IntentUtils.isTrustedIntentFromSelf(startedIntent));
        Assert.assertNull(intent.getComponent());
        Assert.assertFalse(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    public void testStartActivityForTrustedIntentWithComponent_existingComponentAsserts() {
        Application application = ApplicationProvider.getApplicationContext();
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setClassName(application, BrowserIntentUtils.CHROME_TABBED_ACTIVITY_CLASS_NAME);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        Assert.assertThrows(
                AssertionError.class,
                () ->
                        BrowserIntentUtils.startActivityForTrustedIntentWithComponent(
                                /* context= */ null,
                                intent,
                                BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME));
    }

    @Test
    public void testSetNonAliasedComponentForMainBrowsingActivity_mainAlias() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = new Intent();
        ComponentName mainAlias =
                new ComponentName(
                        context.getPackageName(), BrowserIntentUtils.MAIN_LAUNCHER_ACTIVITY_NAME);

        BrowserIntentUtils.setNonAliasedComponentForMainBrowsingActivity(intent, mainAlias);

        Assert.assertEquals(
                new ComponentName(
                        context.getPackageName(),
                        BrowserIntentUtils.CHROME_TABBED_ACTIVITY_CLASS_NAME),
                intent.getComponent());
    }

    @Test
    public void testSetNonAliasedComponentForMainBrowsingActivity_otherComponent() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = new Intent();
        ComponentName component =
                new ComponentName(
                        context.getPackageName(),
                        "org.chromium.chrome.browser.customtabs.CustomTabActivity");

        BrowserIntentUtils.setNonAliasedComponentForMainBrowsingActivity(intent, component);

        Assert.assertEquals(component, intent.getComponent());
    }

    @Test
    public void testSetNonAliasedComponentForMainBrowsingActivity_foreignPackage() {
        Intent intent = new Intent();
        ComponentName foreignComponent =
                new ComponentName(
                        "com.example.other", BrowserIntentUtils.MAIN_LAUNCHER_ACTIVITY_NAME);

        BrowserIntentUtils.setNonAliasedComponentForMainBrowsingActivity(intent, foreignComponent);

        Assert.assertNull(intent.getComponent());
    }
}
