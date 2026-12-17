// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.View;
import android.view.View.MeasureSpec;

import androidx.browser.customtabs.CustomTabsIntent;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowApplication;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunUtils.SafetyFrePromoArm;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.searchwidget.SearchActivity;
import org.chromium.chrome.browser.webapps.WebApkIntentDataProviderFactory;
import org.chromium.chrome.browser.webapps.WebappActivity;
import org.chromium.chrome.browser.webapps.WebappLauncherActivity;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.test.WebApkTestHelper;

import java.util.ArrayList;
import java.util.List;

/** JUnit tests for first run triggering code. */
@RunWith(BaseRobolectricTestRunner.class)
public final class FirstRunIntegrationUnitTest {

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;

    private final List<ActivityController> mActivityControllerList = new ArrayList<>();

    private Context mContext;
    private ShadowApplication mShadowApplication;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        mShadowApplication = shadowOf((Application) ApplicationProvider.getApplicationContext());

        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);

        FeatureOverrides.newBuilder()
                .enable(UiAndroidFeatures.ANDROID_UPDATE_DISPLAY_FOR_CONTEXT)
                .apply();

        FirstRunStatus.setFirstRunFlowComplete(false);
        WebApkValidator.setDisableValidationForTesting(true);
    }

    @After
    public void tearDown() {
        for (ActivityController activityController : mActivityControllerList) {
            activityController.destroy();
        }
    }

    /** Checks that the intent component targets the passed-in class. */
    private boolean checkIntentComponentClass(Intent intent, Class componentClass) {
        if (intent == null || intent.getComponent() == null) return false;

        String intentClassName = intent.getComponent().getClassName();
        return componentClass.getName().equals(intentClassName);
    }

    /** Builds activity using the component class name from the provided intent. */
    @SuppressWarnings("unchecked")
    private void buildActivityWithClassNameFromIntent(Intent intent) {
        Class<? extends Activity> activityClass = null;
        try {
            activityClass =
                    (Class<? extends Activity>) Class.forName(intent.getComponent().getClassName());
        } catch (ClassNotFoundException e) {
            throw new RuntimeException(e);
        }
        createActivity(activityClass, intent);
    }

    /**
     * Launches {@link WebappLauncherActivity}. If WebappLauncherActivity is relaunched, waits for
     * the relaunch to occur.
     */
    private void launchWebappLauncherActivityProcessRelaunch(Intent intent) {
        createActivity(WebappLauncherActivity.class, intent);
        Intent launchedIntent = mShadowApplication.peekNextStartedActivity();
        if (checkIntentComponentClass(launchedIntent, WebappLauncherActivity.class)) {
            // Pop the WebappLauncherActivity from the 'started activities' list.
            mShadowApplication.getNextStartedActivity();
            buildActivityWithClassNameFromIntent(launchedIntent);
        }
    }

    /** Checks that {@link FirstRunActivity} was launched. */
    private void assertFirstRunActivityLaunched() {
        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);

        Assert.assertTrue(checkIntentComponentClass(launchedIntent, FirstRunActivity.class));
    }

    private <T extends Activity> Activity createActivity(Class<T> clazz, Intent intent) {
        ActivityController<T> activityController = Robolectric.buildActivity(clazz, intent);
        activityController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        activityController.create();
        T activity = activityController.get();
        mActivityControllerList.add(activityController);
        RobolectricUtil.runAllBackgroundAndUi();
        return activity;
    }

    /** Measures the content view that holds the dialog as if it filled the screen. */
    private static void measureInFullScreenParent(View dialog) {
        DisplayMetrics metrics = dialog.getResources().getDisplayMetrics();
        ((View) dialog.getParent())
                .measure(
                        MeasureSpec.makeMeasureSpec(metrics.widthPixels, MeasureSpec.EXACTLY),
                        MeasureSpec.makeMeasureSpec(metrics.heightPixels, MeasureSpec.EXACTLY));
    }

    @Test
    public void testGenericViewIntentGoesToFirstRun() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("http://test.com"));
        intent.setPackage(mContext.getPackageName());
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity launcherActivity = createActivity(ChromeLauncherActivity.class, intent);
        assertFirstRunActivityLaunched();
        Assert.assertTrue(launcherActivity.isFinishing());
    }

    @Test
    public void testRedirectCustomTabActivityToFirstRun() {
        CustomTabsIntent customTabIntent = new CustomTabsIntent.Builder().build();
        customTabIntent.intent.setPackage(mContext.getPackageName());
        customTabIntent.intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        customTabIntent.launchUrl(mContext, Uri.parse("http://test.com"));
        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertNotNull(launchedIntent);

        Activity launcherActivity = createActivity(ChromeLauncherActivity.class, launchedIntent);
        assertFirstRunActivityLaunched();
        Assert.assertTrue(launcherActivity.isFinishing());
    }

    @Test
    public void testRedirectChromeTabbedActivityToFirstRun() {
        Intent intent = new Intent();
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity tabbedActivity = createActivity(ChromeTabbedActivity.class, intent);
        assertFirstRunActivityLaunched();
        Assert.assertTrue(tabbedActivity.isFinishing());
    }

    @Test
    public void testRedirectSearchActivityToFirstRun() {
        Intent intent = new Intent();
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity searchActivity = createActivity(SearchActivity.class, intent);
        assertFirstRunActivityLaunched();
        Assert.assertTrue(searchActivity.isFinishing());
    }

    /**
     * Tests that when the first run experience is shown by a WebAPK that the WebAPK is launched
     * when the user finishes the first run experience. In the case where the WebAPK (as opposed
     * to WebappActivity) displays the splash screen this is necessary for correct behaviour when
     * the user taps the app icon and the WebAPK is still running.
     */
    @Test
    public void testFreRelaunchesWebApkNotWebApkActivity() {
        String webApkPackageName = "org.chromium.webapk.name";
        String startUrl = "https://pwa.rocks/";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackageName, bundle, /* shareTargetMetaData= */ null);
        WebApkTestHelper.addIntentFilterForUrl(webApkPackageName, startUrl);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(webApkPackageName, startUrl);
        intent.putExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, true);

        launchWebappLauncherActivityProcessRelaunch(intent);

        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertTrue(checkIntentComponentClass(launchedIntent, FirstRunActivity.class));
        PendingIntent freCompleteLaunchIntent =
                launchedIntent.getParcelableExtra(
                        FirstRunActivityBase.EXTRA_FRE_COMPLETE_LAUNCH_INTENT);
        Assert.assertNotNull(freCompleteLaunchIntent);
        Assert.assertEquals(
                webApkPackageName, shadowOf(freCompleteLaunchIntent).getSavedIntent().getPackage());
    }

    /**
     * Test that if a WebAPK only requires the lightweight FRE and a user has gone through the
     * lightweight FRE that the WebAPK launches and no FRE is shown to the user.
     */
    @Test
    public void testUserAcceptedLightweightFreLaunch() {
        FirstRunStatus.setLightweightFirstRunFlowComplete(true);

        String webApkPackageName = "unbound.webapk";
        String startUrl = "https://pwa.rocks/";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackageName, bundle, /* shareTargetMetaData= */ null);
        WebApkTestHelper.addIntentFilterForUrl(webApkPackageName, startUrl);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(webApkPackageName, startUrl);

        launchWebappLauncherActivityProcessRelaunch(intent);

        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertTrue(checkIntentComponentClass(launchedIntent, WebappActivity.class));
        buildActivityWithClassNameFromIntent(launchedIntent);

        // No FRE should have been launched.
        Assert.assertNull(mShadowApplication.getNextStartedActivity());
    }

    /** Test that the lightweight first run experience is used for unbound WebAPKs. */
    @Test
    public void testLightweightFre() {
        String webApkPackageName = "unbound.webapk";
        String startUrl = "https://pwa.rocks/";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackageName, bundle, /* shareTargetMetaData= */ null);
        WebApkTestHelper.addIntentFilterForUrl(webApkPackageName, startUrl);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(webApkPackageName, startUrl);

        launchWebappLauncherActivityProcessRelaunch(intent);

        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertTrue(
                checkIntentComponentClass(launchedIntent, LightweightFirstRunActivity.class));
    }

    /**
     * Test that {@link WebappLauncherActivity} shows the regular full first run experience when it
     * is launched with an intent which both:
     *
     * <pre>
     * - Has a WebAPK package extra which meets the lightweight first run activity requirements
     * - Refers to an invalid WebAPK
     * </pre>
     */
    @Test
    public void testFullFreIfWebApkInvalid() {
        String webApkPackageName = "unbound.webapk";
        String startUrl = "https://pwa.rocks/";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, startUrl);
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackageName, bundle, /* shareTargetMetaData= */ null);
        // Cause WebApkValidator#canWebApkHandleUrl() to fail (but not
        // WebApkIntentDataProviderFactory#create()) by not registering the intent handlers for the
        // WebAPK.

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(webApkPackageName, startUrl);
        Assert.assertNotNull(WebApkIntentDataProviderFactory.create(intent));

        launchWebappLauncherActivityProcessRelaunch(intent);

        Intent launchedIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertTrue(checkIntentComponentClass(launchedIntent, FirstRunActivity.class));

        // WebappLauncherActivity (not the WebAPK) should be launched when the WebAPK completes.
        PendingIntent freCompleteLaunchIntent =
                launchedIntent.getParcelableExtra(
                        FirstRunActivityBase.EXTRA_FRE_COMPLETE_LAUNCH_INTENT);
        Assert.assertNotNull(freCompleteLaunchIntent);
        Assert.assertEquals(
                mContext.getPackageName(),
                shadowOf(freCompleteLaunchIntent).getSavedIntent().getPackage());
    }

    @Test
    @Config(sdk = 29, qualifiers = "large")
    public void testFirstRunActivityScreenLayoutLarge_Legacy() {
        Activity firstRunActivity = createActivity(FirstRunActivity.class, new Intent());
        Assert.assertEquals(Color.BLACK, firstRunActivity.getWindow().getStatusBarColor());
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp-large-land-mdpi")
    @Features.EnableFeatures(ChromeFeatureList.SAFETY_FRE_PROMO)
    public void testDialogMaxSize_LargeScreen_LimitedOnlyForCardBasedArm() {
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());
        View pager = activity.createContentView().findViewById(R.id.fre_pager);
        View dialog = (View) pager.getParent();
        Resources resources = activity.getResources();
        int maxWidth = resources.getDimensionPixelSize(R.dimen.fre_dialog_max_width);
        int maxHeight = resources.getDimensionPixelSize(R.dimen.fre_dialog_max_height);
        Assert.assertTrue(maxWidth > 0);
        Assert.assertTrue(maxHeight > 0);

        // Without the limit, the dialog takes a fraction of the screen that exceeds the max size.
        ChromeFeatureList.sSafetyFrePromoArm.setForTesting(SafetyFrePromoArm.ANIMATED_ILLUSTRATION);
        activity.maybeLimitDialogSize();
        measureInFullScreenParent(dialog);
        Assert.assertTrue(dialog.getMeasuredWidth() > maxWidth);
        Assert.assertTrue(dialog.getMeasuredHeight() > maxHeight);

        ChromeFeatureList.sSafetyFrePromoArm.setForTesting(SafetyFrePromoArm.PASSWORD_MANAGER);
        activity.maybeLimitDialogSize();
        measureInFullScreenParent(dialog);
        Assert.assertEquals(maxWidth, dialog.getMeasuredWidth());
        Assert.assertEquals(maxHeight, dialog.getMeasuredHeight());
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp-large-land-mdpi")
    @Features.DisableFeatures(ChromeFeatureList.SAFETY_FRE_PROMO)
    public void testDialogMaxSize_LargeScreen_FlagDisabled_NotLimited() {
        ChromeFeatureList.sSafetyFrePromoArm.setForTesting(SafetyFrePromoArm.PASSWORD_MANAGER);
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());
        View pager = activity.createContentView().findViewById(R.id.fre_pager);
        View dialog = (View) pager.getParent();
        Resources resources = activity.getResources();
        int maxWidth = resources.getDimensionPixelSize(R.dimen.fre_dialog_max_width);
        int maxHeight = resources.getDimensionPixelSize(R.dimen.fre_dialog_max_height);

        activity.maybeLimitDialogSize();
        measureInFullScreenParent(dialog);
        Assert.assertTrue(dialog.getMeasuredWidth() > maxWidth);
        Assert.assertTrue(dialog.getMeasuredHeight() > maxHeight);
    }

    @Test
    @Config(qualifiers = "w800dp-h360dp-normal-land-mdpi")
    @Features.EnableFeatures(ChromeFeatureList.SAFETY_FRE_PROMO)
    public void testDialogMaxSize_NormalScreen_NotLimited() {
        ChromeFeatureList.sSafetyFrePromoArm.setForTesting(SafetyFrePromoArm.PASSWORD_MANAGER);
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());
        View pager = activity.createContentView().findViewById(R.id.fre_pager);
        View dialog = (View) pager.getParent();
        DisplayMetrics metrics = activity.getResources().getDisplayMetrics();

        activity.maybeLimitDialogSize();
        measureInFullScreenParent(dialog);
        Assert.assertEquals(metrics.widthPixels, dialog.getMeasuredWidth());
        Assert.assertEquals(metrics.heightPixels, dialog.getMeasuredHeight());
    }

    @Test
    public void testDefaultBrowserPromoStatePersistence() {
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());

        // Initialize mPager.
        activity.setContentView(activity.createContentView());

        activity.setPromoRoleManagerDialogTriggered(true);

        Assert.assertTrue(
                "Getter failed for RMD shown", activity.getPromoRoleManagerDialogTriggered());

        Bundle outState = new Bundle();
        activity.onSaveInstanceState(outState);

        Assert.assertTrue(
                "onSaveInstanceState failed to save RMD state",
                outState.getBoolean("DEFAULT_BROWSER_ROLE_MANAGER_DIALOG_TRIGGERED"));

        Assert.assertEquals(
                "Pager index should be saved", 0, outState.getInt("LAST_PAGER_INDEX", -1));
    }

    @Test
    public void testHistorySyncStepPersistence() {
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());

        // Initialize mPager by inflating the content view.
        activity.setContentView(activity.createContentView());

        Assert.assertFalse(
                "History sync step should not be completed initially",
                activity.getHistorySyncStepCompleted());

        // Simulate the user completing the history sync step.
        activity.setHistorySyncStepCompleted(true);
        Assert.assertTrue(
                "Getter failed for History Sync step completed",
                activity.getHistorySyncStepCompleted());

        // Trigger onSaveInstanceState to simulate activity destruction & recreation.
        Bundle outState = new Bundle();
        activity.onSaveInstanceState(outState);

        // Verify the state was saved into the Bundle with the correct key.
        Assert.assertTrue(
                "onSaveInstanceState failed to save History Sync step state",
                outState.getBoolean("HISTORY_SYNC_STEP_COMPLETED"));

        // Verify the key actually exists in the bundle.
        Assert.assertTrue(
                "Bundle should contain the completion key",
                outState.containsKey("HISTORY_SYNC_STEP_COMPLETED"));
    }

    @Test
    public void testExitFirstRunSkipsCctFreOnly() {
        FirstRunActivity activity =
                (FirstRunActivity) createActivity(FirstRunActivity.class, new Intent());
        Assert.assertFalse(FirstRunStatus.isFirstRunSkippedByPolicy());
        Assert.assertFalse(FirstRunStatus.shouldSkipWelcomePage());
        Assert.assertFalse(FirstRunStatus.getFirstRunFlowComplete());

        activity.exitFirstRun();

        Assert.assertTrue(FirstRunStatus.isFirstRunSkippedByPolicy());
        Assert.assertFalse(FirstRunStatus.shouldSkipWelcomePage());
        Assert.assertFalse(FirstRunStatus.getFirstRunFlowComplete());

        // Subsequent CCT launches should skip the FRE.
        CustomTabsIntent customTabIntent = new CustomTabsIntent.Builder().build();
        customTabIntent.intent.setPackage(mContext.getPackageName());
        customTabIntent.intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        customTabIntent.launchUrl(mContext, Uri.parse("http://test.com"));
        Intent cctIntent = mShadowApplication.getNextStartedActivity();
        Assert.assertNotNull(cctIntent);
        IntentUtils.addTrustedIntentExtras(cctIntent);
        createActivity(ChromeLauncherActivity.class, cctIntent);
        Intent launchedForCct = mShadowApplication.getNextStartedActivity();
        Assert.assertNotNull(launchedForCct);
        Assert.assertTrue(checkIntentComponentClass(launchedForCct, CustomTabActivity.class));

        // Subsequent non-CCT launches should still trigger the normal FRE.
        Intent tabbedIntent = new Intent();
        tabbedIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity tabbedActivity = createActivity(ChromeTabbedActivity.class, tabbedIntent);
        assertFirstRunActivityLaunched();
        Assert.assertTrue(tabbedActivity.isFinishing());
    }
}
