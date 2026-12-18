// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_ADJUSTABLE;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_FIXED;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_END;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_START;
import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_DARK;
import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_LIGHT;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_TOOLBAR_CORNER_RADIUS_DP;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.app.tab_activity_glue.PopupCreatorImpl.EXTRA_REQUESTED_WINDOW_FEATURES;
import static org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.ACTIVITY_SIDE_SHEET_SLIDE_IN_FROM_SIDE;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.net.Network;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.view.ContextThemeWrapper;
import android.view.WindowManager;

import androidx.annotation.Nullable;
import androidx.browser.auth.AuthTabIntent;
import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabColorSchemeParams;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsSession;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.FileHandlingData;
import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.ScreenOrientation;
import androidx.browser.trusted.TrustedWebActivityDisplayMode;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.browser.trusted.sharing.ShareData;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.ColorProvider;
import org.chromium.chrome.browser.browserservices.intents.CustomButtonParams;
import org.chromium.chrome.browser.browserservices.intents.CustomButtonParams.ButtonType;
import org.chromium.chrome.browser.browserservices.intents.CustomTabIntentDataHolder;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider.BackgroundInteractBehavior;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.content.CustomTabIntentHandler;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbarCoordinator;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.google_bottom_bar.proto.IntentParams.GoogleBottomBarIntentParams;
import org.chromium.chrome.browser.ui.google_bottom_bar.proto.IntentParams.GoogleBottomBarIntentParams.VariantLayoutType;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.components.browser_ui.widget.TintedDrawable;
import org.chromium.device.mojom.ScreenOrientationLockType;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/** Tests for {@link CustomTabIntentDataProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabIntentDataProviderTest {

    private static final String BUTTON_DESCRIPTION = "buttonDescription";
    private static final String PACKAGE = "com.example.package.app";

    private Context mContext;

    @Before
    public void setUp() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
    }

    @Test
    public void testInternalExtras_extractedAndPreservedAcrossRecreation() {
        Bundle internalExtras = new Bundle();
        internalExtras.putString("internal_key", "internal_value");
        CustomTabsConnection connection = mock(CustomTabsConnection.class);
        when(connection.extractInternalExtras(any())).thenReturn(internalExtras);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent regularIntent = new CustomTabsIntent.Builder().build().intent;
        CustomTabIntentDataProvider regularOriginal =
                new CustomTabIntentDataProvider(regularIntent, mContext, COLOR_SCHEME_LIGHT);
        assertNotNull(regularOriginal.getInternalExtras());
        assertEquals(
                "internal_value", regularOriginal.getInternalExtras().getString("internal_key"));

        Intent incognitoIntent = new CustomTabsIntent.Builder().build().intent;
        IncognitoCustomTabIntentDataProvider incognitoOriginal =
                new IncognitoCustomTabIntentDataProvider(
                        incognitoIntent, mContext, COLOR_SCHEME_LIGHT);
        assertNotNull(incognitoOriginal.getInternalExtras());
        assertEquals(
                "internal_value", incognitoOriginal.getInternalExtras().getString("internal_key"));

        Intent authIntent = new AuthTabIntent.Builder().build().intent;
        AuthTabIntentDataProvider authOriginal =
                new AuthTabIntentDataProvider(authIntent, mContext, COLOR_SCHEME_LIGHT);
        assertNotNull(authOriginal.getInternalExtras());
        assertEquals("internal_value", authOriginal.getInternalExtras().getString("internal_key"));

        Mockito.verify(connection).extractInternalExtras(regularIntent);
        Mockito.verify(connection).extractInternalExtras(incognitoIntent);
        Mockito.verify(connection).extractInternalExtras(authIntent);

        Mockito.clearInvocations(connection);

        CustomTabIntentDataHolder regularRestoredHolder =
                roundTripHolder(regularOriginal.getCustomTabIntentDataHolder());
        CustomTabIntentDataHolder incognitoRestoredHolder =
                roundTripHolder(incognitoOriginal.getCustomTabIntentDataHolder());
        CustomTabIntentDataHolder authRestoredHolder =
                roundTripHolder(authOriginal.getCustomTabIntentDataHolder());

        CustomTabIntentDataProvider regularRestored =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, regularRestoredHolder);
        IncognitoCustomTabIntentDataProvider incognitoRestored =
                new IncognitoCustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, incognitoRestoredHolder);
        AuthTabIntentDataProvider authRestored =
                new AuthTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, authRestoredHolder);

        assertNotNull(regularRestored.getInternalExtras());
        assertEquals(
                "internal_value", regularRestored.getInternalExtras().getString("internal_key"));
        assertNotNull(incognitoRestored.getInternalExtras());
        assertEquals(
                "internal_value", incognitoRestored.getInternalExtras().getString("internal_key"));
        assertNotNull(authRestored.getInternalExtras());
        assertEquals("internal_value", authRestored.getInternalExtras().getString("internal_key"));
        Mockito.verify(connection, never()).extractInternalExtras(any());
    }

    private static CustomTabIntentDataHolder roundTripHolder(CustomTabIntentDataHolder holder) {
        Parcel parcel = Parcel.obtain();
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            return CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }
    }

    @Test
    public void testReconstructFromSavedDataHolder_newPersistedExtrasAndUmaGating() {
        PendingIntent timeoutPi =
                PendingIntent.getBroadcast(
                        mContext,
                        11,
                        new Intent("cct_timeout"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://www.example.com/regular"));
        setIsTrustedCustomTab(intent);
        intent.putExtra(CustomTabsIntent.EXTRA_COLOR_SCHEME, COLOR_SCHEME_DARK);
        intent.putExtra(CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_MINUTES, 15);
        intent.putExtra(CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_PENDING_INTENT, timeoutPi);
        intent.putExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID, "embedder-tab-123");
        intent.putExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB, true);
        intent.putExtra(CustomTabResumeManager.EXTRA_MAX_RESUMPTION_TABS, 12);
        intent.putExtra(CustomTabResumeManager.EXTRA_RESUMPTION_TAB_TTL_MS, 86_400_000L);
        intent.putExtra(IntentHandler.EXTRA_FEDCM_ID, 77);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLUCENT_BACKGROUND, 0x99112233);

        int countBeforeLaunch =
                RecordHistogram.getHistogramTotalCountForTesting(
                        CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM);
        CustomTabIntentDataProvider originalProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_DARK);
        int countAfterLaunch =
                RecordHistogram.getHistogramTotalCountForTesting(
                        CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM);
        assertTrue(
                "Expected CustomTabs.FeatureUsage samples on initial launch",
                countAfterLaunch > countBeforeLaunch);

        CustomTabIntentDataHolder holder = originalProvider.getCustomTabIntentDataHolder();
        assertNotNull(holder);
        assertEquals(COLOR_SCHEME_DARK, holder.mColorScheme);
        assertEquals(Integer.valueOf(15), originalProvider.getTimeoutMinutes());
        assertEquals(timeoutPi, originalProvider.getTimeoutPendingIntent());
        assertEquals("embedder-tab-123", originalProvider.getEmbedderTabId());
        assertTrue(originalProvider.isRestoreTabRequested());
        assertEquals(Integer.valueOf(12), originalProvider.getMaxResumptionTabs());
        assertEquals(Long.valueOf(86_400_000L), originalProvider.getResumptionTabTtlMs());
        assertEquals(Integer.valueOf(77), originalProvider.getFedCmId());
        assertTrue(originalProvider.hasTranslucentBackgroundColor());

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        HistogramWatcher noUmaOnRestore =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM)
                        .build();
        CustomTabIntentDataProvider restoredProvider =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_DARK, restoredHolder);
        noUmaOnRestore.assertExpected();

        assertEquals(
                COLOR_SCHEME_DARK, restoredProvider.getCustomTabIntentDataHolder().mColorScheme);
        assertEquals(Integer.valueOf(15), restoredProvider.getTimeoutMinutes());
        assertEquals(timeoutPi, restoredProvider.getTimeoutPendingIntent());
        assertEquals("embedder-tab-123", restoredProvider.getEmbedderTabId());
        assertTrue(restoredProvider.isRestoreTabRequested());
        assertEquals(Integer.valueOf(12), restoredProvider.getMaxResumptionTabs());
        assertEquals(Long.valueOf(86_400_000L), restoredProvider.getResumptionTabTtlMs());
        assertEquals(Integer.valueOf(77), restoredProvider.getFedCmId());
        assertTrue(restoredProvider.hasTranslucentBackgroundColor());

        CustomTabIntentDataProvider defaultProvider =
                new CustomTabIntentDataProvider(new Intent(), mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                CustomTabsIntent.COLOR_SCHEME_SYSTEM,
                defaultProvider.getCustomTabIntentDataHolder().mColorScheme);
        assertNull(defaultProvider.getTimeoutMinutes());
        assertNull(defaultProvider.getTimeoutPendingIntent());
        assertNull(defaultProvider.getEmbedderTabId());
        assertFalse(defaultProvider.isRestoreTabRequested());
        assertNull(defaultProvider.getMaxResumptionTabs());
        assertNull(defaultProvider.getResumptionTabTtlMs());
        assertNull(defaultProvider.getFedCmId());
        assertFalse(defaultProvider.hasTranslucentBackgroundColor());
    }

    @Test
    public void testEphemeralCct_ignoresResumptionExtras() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        intent.putExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID, "ephemeral-tab-id");
        intent.putExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB, true);
        intent.putExtra(CustomTabResumeManager.EXTRA_MAX_RESUMPTION_TABS, 10);
        intent.putExtra(CustomTabResumeManager.EXTRA_RESUMPTION_TAB_TTL_MS, 60_000L);

        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(CustomTabProfileType.EPHEMERAL, provider.getCustomTabMode());
        assertNull(provider.getEmbedderTabId());
        assertFalse(provider.isRestoreTabRequested());
        assertNull(provider.getMaxResumptionTabs());
        assertNull(provider.getResumptionTabTtlMs());

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            provider.getCustomTabIntentDataHolder().writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        CustomTabIntentDataProvider restoredProvider =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        assertNull(restoredProvider.getEmbedderTabId());
        assertFalse(restoredProvider.isRestoreTabRequested());
        assertNull(restoredProvider.getMaxResumptionTabs());
        assertNull(restoredProvider.getResumptionTabTtlMs());
    }

    @Test
    public void testIncognitoReconstructFromSavedDataHolder_timeoutColorSchemeAndUmaGating() {
        PendingIntent timeoutPi =
                PendingIntent.getBroadcast(
                        mContext,
                        12,
                        new Intent("incognito_timeout"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://www.example.com/incognito"));
        IncognitoCustomTabIntentDataProvider.addIncognitoExtrasForChromeFeatures(
                intent, BrowserServicesIntentDataProvider.IncognitoCctCallerId.READ_LATER);
        intent.setPackage(mContext.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(CustomTabsIntent.EXTRA_COLOR_SCHEME, COLOR_SCHEME_DARK);
        intent.putExtra(CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_MINUTES, 25);
        intent.putExtra(CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_PENDING_INTENT, timeoutPi);
        intent.putExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID, "incognito-tab-id");
        intent.putExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB, true);
        intent.putExtra(CustomTabResumeManager.EXTRA_MAX_RESUMPTION_TABS, 5);
        intent.putExtra(CustomTabResumeManager.EXTRA_RESUMPTION_TAB_TTL_MS, 30_000L);

        int countBeforeLaunch =
                RecordHistogram.getHistogramTotalCountForTesting(
                        CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM);
        IncognitoCustomTabIntentDataProvider originalProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_DARK);
        int countAfterLaunch =
                RecordHistogram.getHistogramTotalCountForTesting(
                        CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM);
        assertTrue(
                "Expected CustomTabs.FeatureUsage samples on initial incognito launch",
                countAfterLaunch > countBeforeLaunch);

        CustomTabIntentDataHolder holder = originalProvider.getCustomTabIntentDataHolder();
        assertNotNull(holder);
        assertEquals(COLOR_SCHEME_DARK, holder.mColorScheme);
        assertEquals(Integer.valueOf(25), originalProvider.getTimeoutMinutes());
        assertEquals(timeoutPi, originalProvider.getTimeoutPendingIntent());
        assertNull(originalProvider.getEmbedderTabId());
        assertFalse(originalProvider.isRestoreTabRequested());
        assertNull(originalProvider.getMaxResumptionTabs());
        assertNull(originalProvider.getResumptionTabTtlMs());

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        HistogramWatcher noUmaOnRestore =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(CustomTabsFeatureUsage.CUSTOM_TABS_FEATURE_USAGE_HISTOGRAM)
                        .build();
        IncognitoCustomTabIntentDataProvider restoredProvider =
                new IncognitoCustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_DARK, restoredHolder);
        noUmaOnRestore.assertExpected();

        assertEquals(
                COLOR_SCHEME_DARK, restoredProvider.getCustomTabIntentDataHolder().mColorScheme);
        assertEquals(Integer.valueOf(25), restoredProvider.getTimeoutMinutes());
        assertEquals(timeoutPi, restoredProvider.getTimeoutPendingIntent());
        assertNull(restoredProvider.getEmbedderTabId());
        assertFalse(restoredProvider.isRestoreTabRequested());
        assertNull(restoredProvider.getMaxResumptionTabs());
        assertNull(restoredProvider.getResumptionTabTtlMs());
    }

    @Test
    public void colorSchemeParametersAreRetrieved() {
        CustomTabColorSchemeParams lightParams =
                new CustomTabColorSchemeParams.Builder()
                        .setToolbarColor(0xff0000ff)
                        .setSecondaryToolbarColor(0xff00aaff)
                        .setNavigationBarColor(0xff112233)
                        .build();
        CustomTabColorSchemeParams darkParams =
                new CustomTabColorSchemeParams.Builder()
                        .setToolbarColor(0xffff0000)
                        .setSecondaryToolbarColor(0xffff8800)
                        .setNavigationBarColor(0xff332211)
                        .build();
        Intent intent =
                new CustomTabsIntent.Builder()
                        .setColorSchemeParams(COLOR_SCHEME_LIGHT, lightParams)
                        .setColorSchemeParams(COLOR_SCHEME_DARK, darkParams)
                        .build()
                        .intent;

        ColorProvider lightProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT)
                        .getColorProvider();
        ColorProvider darkProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_DARK)
                        .getColorProvider();

        assertEquals((int) lightParams.toolbarColor, lightProvider.getToolbarColor());
        assertEquals((int) darkParams.toolbarColor, darkProvider.getToolbarColor());

        assertEquals((int) lightParams.secondaryToolbarColor, lightProvider.getBottomBarColor());
        assertEquals((int) darkParams.secondaryToolbarColor, darkProvider.getBottomBarColor());

        assertEquals(lightParams.navigationBarColor, lightProvider.getNavigationBarColor());
        assertEquals(darkParams.navigationBarColor, darkProvider.getNavigationBarColor());
    }

    /* Test the setting the default orientation for Trusted Web Activity and getting the default
     * orientation.
     */
    @Test
    public void defaultOrientationIsSet() {
        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));

        TrustedWebActivityIntentBuilder twaBuilder =
                new TrustedWebActivityIntentBuilder(getLaunchingUrl())
                        .setScreenOrientation(ScreenOrientation.LANDSCAPE);
        Intent intent = twaBuilder.build(session).getIntent();
        CustomTabIntentDataProvider customTabIntentDataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                ScreenOrientationLockType.LANDSCAPE,
                customTabIntentDataProvider.getDefaultOrientation());

        twaBuilder =
                new TrustedWebActivityIntentBuilder(getLaunchingUrl())
                        .setScreenOrientation(ScreenOrientation.PORTRAIT);
        intent = twaBuilder.build(session).getIntent();
        customTabIntentDataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                ScreenOrientationLockType.PORTRAIT,
                customTabIntentDataProvider.getDefaultOrientation());
    }

    @Test
    public void shareStateDefault_noButtonInToolbar_hasShareInToolbar() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE,
                                CustomTabsIntent.SHARE_STATE_DEFAULT);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                mContext.getString(R.string.share),
                dataProvider.getCustomButtonsOnToolbar().get(0).getDescription());
    }

    @Test
    public void shareStateDefault_buttonInToolbar_hasShareItemInMenu() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE,
                                CustomTabsIntent.SHARE_STATE_DEFAULT)
                        .putExtra(
                                CustomTabsIntent.EXTRA_ACTION_BUTTON_BUNDLE,
                                createActionButtonInToolbarBundle());

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                BUTTON_DESCRIPTION,
                dataProvider.getCustomButtonsOnToolbar().get(0).getDescription());
        assertTrue(dataProvider.shouldShowShareMenuItem());
    }

    @Test
    public void shareStateDefault_buttonInToolbarAndCustomMenuItems_hasNoShare() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE,
                                CustomTabsIntent.SHARE_STATE_DEFAULT)
                        .putExtra(
                                CustomTabsIntent.EXTRA_ACTION_BUTTON_BUNDLE,
                                createActionButtonInToolbarBundle())
                        .putExtra(
                                CustomTabsIntent.EXTRA_MENU_ITEMS,
                                new ArrayList<>(Collections.singletonList(createMenuItemBundle())));

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                BUTTON_DESCRIPTION,
                dataProvider.getCustomButtonsOnToolbar().get(0).getDescription());
        assertFalse(dataProvider.shouldShowShareMenuItem());
    }

    @Test
    public void shareStateOn_buttonInToolbar_hasShareItemInMenu() {
        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(1),
                                createCustomActionButtonBundleWithId(2)));
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                BUTTON_DESCRIPTION,
                dataProvider.getCustomButtonsOnToolbar().get(0).getDescription());
        assertTrue(dataProvider.shouldShowShareMenuItem());
    }

    @Test
    public void googleBottomBarFlagsOff_customButtonWithSupportedId_hasItemsInToolbar() {
        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100),
                                createCustomActionButtonBundleWithId(1)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(0, dataProvider.getCustomButtonsOnGoogleBottomBar().size());
        assertEquals(2, dataProvider.getCustomButtonsOnToolbar().size());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR})
    public void googleBottomBarFlagsOn_customButtonWithSupportedId_hasItemInGoogleBottomBar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100),
                                createCustomActionButtonBundleWithId(1)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(1, dataProvider.getCustomButtonsOnGoogleBottomBar().size());
        assertEquals(1, dataProvider.getCustomButtonsOnToolbar().size());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR})
    public void googleBottomBarFlagsOn_customButtonWithNonSupportedId_hasItemsInToolbar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(1),
                                createCustomActionButtonBundleWithId(2)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(0, dataProvider.getCustomButtonsOnGoogleBottomBar().size());
        assertEquals(2, dataProvider.getCustomButtonsOnToolbar().size());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR})
    public void
            googleBottomBarFlagsOn_hasExtraGoogleBottomBarButtons_hasSupportedItemsInGoogleBottomBar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(103),
                                createCustomGoogleBottomBarItemBundleWithId(2)));

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100),
                                createCustomActionButtonBundleWithId(1)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(2, dataProvider.getCustomButtonsOnGoogleBottomBar().size());
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(1, dataProvider.getCustomButtonsOnToolbar().size());
        assertEquals(3, dataProvider.getAllCustomButtons().size());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR,
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS
    })
    public void googleBottomBarFlagsOn_withNoVariantLayout_hasItemsInGoogleBottomBar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(105), // CUSTOM
                                createCustomGoogleBottomBarItemBundleWithId(2)) // UNSUPPORTED
                        );

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        when(connection.getGoogleBottomBarIntentParams(any()))
                .thenReturn(
                        GoogleBottomBarIntentParams.newBuilder()
                                .setVariantLayoutType(VariantLayoutType.NO_VARIANT)
                                .addAllEncodedButton(
                                        // PIH_BASIC, CUSTOM, SEARCH  Not checked for this layout
                                        // type
                                        List.of(0, 1, 8, 9))
                                .build());
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100), // SAVE
                                createCustomActionButtonBundleWithId(101), // SHARE
                                createCustomActionButtonBundleWithId(1)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                3, dataProvider.getCustomButtonsOnGoogleBottomBar().size()); // SAVE, SHARE, CUSTOM
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(1, dataProvider.getCustomButtonsOnToolbar().size()); // 1
        assertEquals(4, dataProvider.getAllCustomButtons().size());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR,
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS
    })
    public void googleBottomBarFlagsOn_withDoubleDeckerLayout_hasItemsInGoogleBottomBar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(105), // CUSTOM
                                createCustomGoogleBottomBarItemBundleWithId(2)) // UNSUPPORTED
                        );

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        when(connection.getGoogleBottomBarIntentParams(any()))
                .thenReturn(
                        GoogleBottomBarIntentParams.newBuilder()
                                .setVariantLayoutType(VariantLayoutType.DOUBLE_DECKER)
                                .addAllEncodedButton(
                                        // PIH_BASIC, CUSTOM, SEARCH  Not checked for this layout
                                        // type
                                        List.of(0, 1, 8, 9))
                                .build());
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100), // SAVE
                                createCustomActionButtonBundleWithId(101), // SHARE
                                createCustomActionButtonBundleWithId(1)));

        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                3, dataProvider.getCustomButtonsOnGoogleBottomBar().size()); // SAVE, SHARE, CUSTOM
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(1, dataProvider.getCustomButtonsOnToolbar().size()); // 1
        assertEquals(4, dataProvider.getAllCustomButtons().size());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR,
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS
    })
    public void googleBottomBarFlagsOn_withSingleDeckerLayout_hasItemsInToolbar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(105), // CUSTOM
                                createCustomGoogleBottomBarItemBundleWithId(2)) // UNSUPPORTED
                        );

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        when(connection.getGoogleBottomBarIntentParams(any()))
                .thenReturn(
                        GoogleBottomBarIntentParams.newBuilder()
                                .setVariantLayoutType(VariantLayoutType.SINGLE_DECKER)
                                .addAllEncodedButton(List.of())
                                .build());
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100), // SAVE
                                createCustomActionButtonBundleWithId(101))); // SHARE

        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(1, dataProvider.getCustomButtonsOnGoogleBottomBar().size()); // CUSTOM
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(2, dataProvider.getCustomButtonsOnToolbar().size()); // SAVE, SHARE
        assertEquals(3, dataProvider.getAllCustomButtons().size());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR,
        ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS
    })
    public void googleBottomBarFlagsOn_withSingleDeckerWithRightButtonsLayout_hasItemsInToolbar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(105), // CUSTOM
                                createCustomGoogleBottomBarItemBundleWithId(2)) // UNSUPPORTED
                        );

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        when(connection.getGoogleBottomBarIntentParams(any()))
                .thenReturn(
                        GoogleBottomBarIntentParams.newBuilder()
                                .setVariantLayoutType(
                                        VariantLayoutType.SINGLE_DECKER_WITH_RIGHT_BUTTONS)
                                .addAllEncodedButton(List.of(0, 2)) // SHARE
                                .build());
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100), // SAVE
                                createCustomActionButtonBundleWithId(101), // SHARE
                                createCustomActionButtonBundleWithId(1)));

        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(2, dataProvider.getCustomButtonsOnGoogleBottomBar().size()); // SHARE, CUSTOM
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(2, dataProvider.getCustomButtonsOnToolbar().size()); // 1, SAVE
        assertEquals(4, dataProvider.getAllCustomButtons().size());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR})
    public void googleBottomBarFlagsOff_hasExtraGoogleBottomBarButtons_hasItemsInToolbar() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        when(connection.hasExtraGoogleBottomBarButtons(any())).thenReturn(true);

        ArrayList<Bundle> googleBottomBarButtons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomGoogleBottomBarItemBundleWithId(103),
                                createCustomGoogleBottomBarItemBundleWithId(2)));

        when(connection.getGoogleBottomBarButtons(any())).thenReturn(googleBottomBarButtons);
        CustomTabsConnection.setInstanceForTesting(connection);

        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100),
                                createCustomActionButtonBundleWithId(1)));

        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(0, dataProvider.getCustomButtonsOnGoogleBottomBar().size());
        assertEquals(0, dataProvider.getCustomButtonsOnBottombar().size());
        assertEquals(2, dataProvider.getCustomButtonsOnToolbar().size());
        assertEquals(2, dataProvider.getAllCustomButtons().size());
    }

    @Test
    public void shareStateOn_buttonInToolbarAndCustomMenuItems_hasShareItemInMenu() {
        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(1),
                                createCustomActionButtonBundleWithId(2)));
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons)
                        .putExtra(
                                CustomTabsIntent.EXTRA_MENU_ITEMS,
                                new ArrayList<>(Collections.singletonList(createMenuItemBundle())));

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                BUTTON_DESCRIPTION,
                dataProvider.getCustomButtonsOnToolbar().get(0).getDescription());
        assertTrue(dataProvider.shouldShowShareMenuItem());
    }

    @Test
    public void shareStateOff_noShareItems() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE,
                                CustomTabsIntent.SHARE_STATE_OFF);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertTrue(dataProvider.getCustomButtonsOnToolbar().isEmpty());
        assertFalse(dataProvider.shouldShowShareMenuItem());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES)
    public void isAllowedThirdParty_noDefaultPolicy() {
        ChromeFeatures.CCTResizableForThirdPartiesDenylistEntries.setValueForTesting(
                "com.dc.joker|com.marvel.thanos");
        // If no default-policy is present, it defaults to use-denylist.
        assertFalse(
                "Entry in denylist should be rejected",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.dc.joker"));
        assertFalse(
                "Entry in denylist should be rejected",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.marvel.thanos"));
        assertTrue(
                "Entry NOT in denylist should be accepted",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.dc.batman"));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES
                    + ":default_policy/use-denylist"
                    + "/denylist_entries/com.dc.joker|com.marvel.thanos")
    public void isAllowedThirdParty_denylist() {
        ChromeFeatures.CCTResizableForThirdPartiesDefaultPolicy.setValueForTesting("use-denylist");
        ChromeFeatures.CCTResizableForThirdPartiesDenylistEntries.setValueForTesting(
                "com.dc.joker|com.marvel.thanos");
        assertFalse(
                "Entry in denylist should be rejected",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.dc.joker"));
        assertFalse(
                "Entry in denylist should be rejected",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.marvel.thanos"));
        assertTrue(
                "Entry NOT in denylist should be accepted",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.dc.batman"));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.CCT_RESIZABLE_FOR_THIRD_PARTIES
                    + ":default_policy/use-allowlist"
                    + "/allowlist_entries/com.pixar.woody|com.disney.ariel")
    public void isAllowedThirdParty_allowlist() {
        ChromeFeatures.CCTResizableForThirdPartiesDefaultPolicy.setValueForTesting("use-allowlist");
        ChromeFeatures.CCTResizableForThirdPartiesAllowlistEntries.setValueForTesting(
                "com.pixar.woody|com.disney.ariel");
        assertTrue(
                "Entry in allowlist should be accepted",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.pixar.woody"));
        assertTrue(
                "Entry in allowlist should be accepted",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.disney.ariel"));
        assertFalse(
                "Entry NOT in allowlist should be rejected",
                CustomTabIntentDataProvider.isAllowedThirdParty("com.pixar.syndrome"));
    }

    @Test
    public void testActivityBreakPoint_Default() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals("Break points do not match", 840, dataProvider.getActivityBreakPoint());
    }

    @Test
    public void testActivityBreakPoint_Custom() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, 300);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals("Break points do not match", 300, dataProvider.getActivityBreakPoint());
    }

    @Test
    public void testActivityBreakPoint_Negative() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, -500);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals("Break points do not match", 840, dataProvider.getActivityBreakPoint());
    }

    @Test
    public void testInitialActivityHeight_1stParty() {
        var intent = new Intent().putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 50);
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.isFirstParty(any())).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(50, dataProvider.getInitialActivityHeight());
    }

    @Test
    public void testInitialActivityWidth_3P_notdenied() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 50);
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.pixar.woody");
        CustomTabsConnection.setInstanceForTesting(connection);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals("Width should be 50", 50, dataProvider.getInitialActivityWidth());
    }

    @Test
    public void testInitialActivityWidth_3P_denied() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 50);
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.dc.joker");
        CustomTabsConnection.setInstanceForTesting(connection);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        ChromeFeatures.CCTResizableForThirdPartiesDenylistEntries.setValueForTesting(
                "com.dc.joker|com.marvel.thanos");
        assertEquals("Width should be 0", 0, dataProvider.getInitialActivityWidth());
    }

    @Test
    public void partialCustomTabHeightResizeBehavior_Default() {
        Intent intent =
                new Intent()
                        .putExtra(EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR, ACTIVITY_HEIGHT_DEFAULT);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertFalse(
                "The default height resize behavior should return false",
                dataProvider.isPartialCustomTabFixedHeight());
    }

    @Test
    public void partialCustomTabHeightResizeBehavior_Adjustable() {
        Intent intent =
                new Intent()
                        .putExtra(
                                EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR, ACTIVITY_HEIGHT_ADJUSTABLE);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertFalse(
                "The adjustable height resize behavior should return false",
                dataProvider.isPartialCustomTabFixedHeight());
    }

    @Test
    public void partialCustomTabHeightResizeBehavior_Fixed() {
        Intent intent =
                new Intent().putExtra(EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR, ACTIVITY_HEIGHT_FIXED);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertTrue(
                "The fixed height resize behavior should return true",
                dataProvider.isPartialCustomTabFixedHeight());
    }

    @Test
    public void partialCustomTabHeight_cornerRadius_defaultValue() {
        Intent intent = new Intent();

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        int defaultRadius =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.custom_tabs_default_corner_radius);
        assertEquals(
                "Intent without the extra should have the default value.",
                defaultRadius,
                dataProvider.getPartialTabToolbarCornerRadius());
    }

    @Test
    public void partialCustomTabHeight_cornerRadius_intentExtra() {
        Intent intent = new Intent().putExtra(EXTRA_TOOLBAR_CORNER_RADIUS_DP, 0);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "The value from the extra should be returned.",
                0,
                dataProvider.getPartialTabToolbarCornerRadius());
    }

    @Test
    public void sideSheetSlideInBehavior() {
        // No extra
        var dataProvider =
                new CustomTabIntentDataProvider(new Intent(), mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should return ..SLIDE_IN_FROM_SIDE for the default slide-in behavior",
                ACTIVITY_SIDE_SHEET_SLIDE_IN_FROM_SIDE,
                dataProvider.getSideSheetSlideInBehavior());
    }

    @Test
    public void sideSheetPosition() {
        // No extra
        var dataProvider =
                new CustomTabIntentDataProvider(new Intent(), mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should return ..POSITION_END for the default side sheet position",
                ACTIVITY_SIDE_SHEET_POSITION_END,
                dataProvider.getSideSheetPosition());

        // Default
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION,
                                ACTIVITY_SIDE_SHEET_POSITION_DEFAULT);
        dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should return ..POSITION_END for the default side sheet position",
                ACTIVITY_SIDE_SHEET_POSITION_END,
                dataProvider.getSideSheetPosition());

        // Start
        intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION,
                                ACTIVITY_SIDE_SHEET_POSITION_START);
        dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should return ..POSITION_START",
                ACTIVITY_SIDE_SHEET_POSITION_START,
                dataProvider.getSideSheetPosition());

        // End
        intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION,
                                ACTIVITY_SIDE_SHEET_POSITION_END);
        dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should return ..POSITION_END",
                ACTIVITY_SIDE_SHEET_POSITION_END,
                dataProvider.getSideSheetPosition());
    }

    @Test
    public void testGetAppIdFromReferrer() {
        assertEquals(
                "extra.activity.referrer",
                CustomTabIntentDataProvider.getAppIdFromReferrer(
                        buildActivityWithReferrer("android-app://extra.activity.referrer")));
        assertEquals(
                "co.abc.xyz",
                CustomTabIntentDataProvider.getAppIdFromReferrer(
                        buildActivityWithReferrer("android-app://co.abc.xyz")));

        assertNonPackageUriReferrer("");
        assertNonPackageUriReferrer("invalid");
        assertNonPackageUriReferrer("android-app://"); // empty host name is invalid.
        assertNonPackageUriReferrer(Uri.parse("https://www.one.com").toString());
    }

    @Test
    public void testGetClientPackageName_Session() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.foo.bar");
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.baz.qux");
        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        Assert.assertEquals("com.foo.bar", dataProvider.getClientPackageName());
    }

    @Test
    public void testGetClientPackageName_Intent() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn(null);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.foo.bar");
        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        Assert.assertEquals("com.foo.bar", dataProvider.getClientPackageName());
    }

    @Test
    public void testGetClientPackageName_None() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn(null);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertNull(dataProvider.getClientPackageName());
    }

    @Test
    public void testGetClientPackageNameIdentitySharing() {
        Intent intent = new Intent();
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        Assert.assertNull(dataProvider.getClientPackageNameIdentitySharing());

        intent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, "com.foo.bar");
        var dataProvider2 = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        Assert.assertEquals("com.foo.bar", dataProvider2.getClientPackageNameIdentitySharing());
    }

    @Test
    public void testIsTrustedCustomTab_NoServiceConnection() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn(null);
        when(connection.isFirstParty(eq("com.foo.bar"))).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        Assert.assertFalse(CustomTabIntentDataProvider.isTrustedCustomTab(intent, null));

        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, "com.foo.bar");
        Assert.assertTrue(CustomTabIntentDataProvider.isTrustedCustomTab(intent, null));
    }

    @Test
    public void testConfigureIntentForResizableCustomTab_regularCCT_transparentTheme() {
        Intent intent = Mockito.mock(Intent.class);

        // Regular CCT won't get the transparent activity theme.
        CustomTabIntentDataProvider.configureIntentForResizableCustomTab(mContext, intent);
        Mockito.verify(intent, never())
                .setClassName(eq(mContext), eq(TranslucentCustomTabActivity.class.getName()));
        Mockito.clearInvocations(intent);

        // Regular CCT with translucency extra gets the transparent activity theme.
        when(intent.hasExtra(eq(CustomTabIntentDataProvider.EXTRA_TRANSLUCENT_BACKGROUND)))
                .thenReturn(true);
        CustomTabIntentDataProvider.configureIntentForResizableCustomTab(mContext, intent);
        Mockito.verify(intent)
                .setClassName(eq(mContext), eq(TranslucentCustomTabActivity.class.getName()));
    }

    @Test
    public void testConfigureIntentForResizableCustomTab_partialCCT_transparentTheme() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn(null);
        when(connection.isFirstParty(eq("com.foo.bar"))).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);
        Intent intent = Mockito.mock(Intent.class);

        // Partial CCT gets the transparent activity theme.
        when(intent.getStringExtra(eq(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE)))
                .thenReturn("com.foo.bar");
        when(intent.getIntExtra(eq(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX), eq(0)))
                .thenReturn(50);

        // Partial CCT with translucency extra also gets the transparent activity theme.
        when(intent.hasExtra(eq(CustomTabIntentDataProvider.EXTRA_TRANSLUCENT_BACKGROUND)))
                .thenReturn(true);
        CustomTabIntentDataProvider.configureIntentForResizableCustomTab(mContext, intent);
        Mockito.verify(intent)
                .setClassName(eq(mContext), eq(TranslucentCustomTabActivity.class.getName()));
        Mockito.clearInvocations(intent);
    }

    private static void setAutoTranslateParams(
            boolean allowAllFirstParties, String packageNamesAllowlist) {
        FeatureOverrides.newBuilder()
                .param(
                        ChromeFeatures.CctAutoTranslate.NAME,
                        ChromeFeatures.CctAutoTranslateAllowAllFirstParties.NAME,
                        allowAllFirstParties)
                .param(
                        ChromeFeatures.CctAutoTranslate.NAME,
                        ChromeFeatures.CctAutoTranslatePackageNamesAllowlist.NAME,
                        packageNamesAllowlist)
                .apply();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateFeatureDisabled() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.example.foo");
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_AUTO_TRANSLATE_LANGUAGE, "es");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("fr", provider.getTranslateLanguage());
        assertFalse(provider.shouldAutoTranslate());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateExtraMissing() {
        setAutoTranslateParams(
                /* allowAllFirstParties= */ false, "com.example.foo|com.example.bar");

        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.example.foo");
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("fr", provider.getTranslateLanguage());
        assertFalse(provider.shouldAutoTranslate());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateWithAllowedPackageName() {
        setAutoTranslateParams(
                /* allowAllFirstParties= */ false, "com.example.foo|com.example.bar");

        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.example.foo");
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_AUTO_TRANSLATE_LANGUAGE, "es");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("es", provider.getTranslateLanguage());
        assertTrue(provider.shouldAutoTranslate());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateWithoutAllowedPackageName() {
        setAutoTranslateParams(
                /* allowAllFirstParties= */ false, "com.example.foo|com.example.bar");

        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.not.in.allowlist");
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_AUTO_TRANSLATE_LANGUAGE, "es");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("fr", provider.getTranslateLanguage());
        assertFalse(provider.shouldAutoTranslate());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateWithFirstPartyAllowed() {
        setAutoTranslateParams(/* allowAllFirstParties= */ true, "com.example.foo|com.example.bar");

        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.not.in.allowlist");
        when(connection.isFirstParty(eq("com.not.in.allowlist"))).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_AUTO_TRANSLATE_LANGUAGE, "es");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("es", provider.getTranslateLanguage());
        assertTrue(provider.shouldAutoTranslate());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_AUTO_TRANSLATE)
    public void getTranslateLanguage_autoTranslateWithThirdPartyPackageName() {
        setAutoTranslateParams(/* allowAllFirstParties= */ true, "com.example.foo|com.example.bar");

        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.not.in.allowlist");
        when(connection.isFirstParty(eq("com.not.in.allowlist"))).thenReturn(false);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new Intent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLATE_LANGUAGE, "fr");
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_AUTO_TRANSLATE_LANGUAGE, "es");
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals("fr", provider.getTranslateLanguage());
        assertFalse(provider.shouldAutoTranslate());
    }

    @Test
    public void getSecondaryToolbarSwipeUpPendingIntent() {
        Intent intent = new Intent();
        var pendingIntent = mock(PendingIntent.class);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION, pendingIntent);
        var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(pendingIntent, provider.getSecondaryToolbarSwipeUpPendingIntent());
    }

    @Test
    public void testCanInteractWithBackground() {
        Intent intent = new Intent();
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertTrue(
                "Background interaction should be enabled by default",
                provider.canInteractWithBackground());

        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_ENABLE_BACKGROUND_INTERACTION,
                BackgroundInteractBehavior.OFF);
        provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(
                "Background interaction should be overridden by the legacy extra",
                provider.canInteractWithBackground());
    }

    @Test
    public void testActivityDecorationType_Default() {
        // Decoration not set
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Decoration types do not match",
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW,
                dataProvider.getActivitySideSheetDecorationType());

        // Decoration set higher than max
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE,
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER + 1);
        var dataProvider2 = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Decoration types do not match",
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW,
                dataProvider2.getActivitySideSheetDecorationType());
    }

    @Test
    public void testActivityDecorationType_Shadow() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE,
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Decoration types do not match",
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW,
                dataProvider.getActivitySideSheetDecorationType());
    }

    @Test
    public void testActivityDecorationType_DividerLine() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE,
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Decoration types do not match",
                ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER,
                dataProvider.getActivitySideSheetDecorationType());
    }

    @Test
    public void testActivityDecorationType_None() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE,
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_NONE);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Decoration types do not match",
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_NONE,
                dataProvider.getActivitySideSheetDecorationType());
    }

    @Test
    public void testActivityRoundedCornersPosition_Default() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION,
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_DEFAULT);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Rounded corners positions do not match",
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_NONE,
                dataProvider.getActivitySideSheetRoundedCornersPosition());
    }

    @Test
    public void testActivityRoundedCornersPosition_None() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION,
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_NONE);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Rounded corners positions do not match",
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_NONE,
                dataProvider.getActivitySideSheetRoundedCornersPosition());
    }

    @Test
    public void testActivityRoundedCornersPosition_Top() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION,
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Rounded corners positions do not match",
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP,
                dataProvider.getActivitySideSheetRoundedCornersPosition());
    }

    @Test
    public void testActivityScrollContentResize() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_ACTIVITY_SCROLL_CONTENT_RESIZE, true);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue("scroll-content-resize was not set", dataProvider.contentScrollMayResizeTab());
    }

    @Test
    public void addShareOption_conventionalCct_defaultState() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.a.b.c");

        Intent intent = new CustomTabsIntent.Builder().build().intent;

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the share button to be created.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        var button = buttons.get(0);
        assertEquals(CustomButtonParams.ButtonType.CCT_SHARE_BUTTON, button.getType());
    }

    @Test
    public void addShareOption_conventionalCct_disabledState() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.a.b.c");

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_OFF);

        // Buttons are initialized as part of the Constructor logic.
        // Expect no toolbar buttons.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(0, buttons.size());
    }

    @Test
    public void addOpenInBrowserOption_conventionalCct_enabledState() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.getClientPackageNameForSession(any())).thenReturn("com.a.b.c");

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the Open in Browser button, as the Share button is gated by empty Toolbar.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(
                CustomButtonParams.ButtonType.CCT_OPEN_IN_BROWSER_BUTTON, buttons.get(0).getType());
    }

    /**
     * A Trusted Web Activity is not an open-in-browser eligible UI type, so the state requested by
     * the embedder is overridden.
     *
     * <p>Regression test: the UI type used to be resolved twice, and the open-in-browser state was
     * derived from the first value, which was computed before the Trusted Web Activity state was
     * known. A TWA was therefore evaluated as if it were a {@link CustomTabsUiType#DEFAULT} Custom
     * Tab and kept the embedder's state.
     */
    @Test
    public void openInBrowserState_trustedWebActivity_isDisabled() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));
        Intent intent =
                new TrustedWebActivityIntentBuilder(getLaunchingUrl()).build(session).getIntent();
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);

        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(CustomTabsUiType.TRUSTED_WEB_ACTIVITY, dataProvider.getUiType());
        assertEquals(
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_OFF,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void openInBrowserStateExtraTrue_enabledByEmbedderTrue_openInBrowserButtonAdded() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the Open in Browser button, as the Share button is gated by empty Toolbar.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(
                CustomButtonParams.ButtonType.CCT_OPEN_IN_BROWSER_BUTTON, buttons.get(0).getType());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ENABLED_BY_EMBEDDER})
    @EnableFeatures({ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ALLOWED_BY_EMBEDDER})
    public void
            openInBrowserStateExtraTrue_enabledByEmbedderFalse_allowedByEmbedderTrue_openInBrowserButtonAllowedExtraTrue_openInBrowserButtonAdded() {
        Intent intent = addExtrasForOpenInBrowserButton(true);

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the Open in Browser button, as the Share button is gated by empty Toolbar.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(
                CustomButtonParams.ButtonType.CCT_OPEN_IN_BROWSER_BUTTON, buttons.get(0).getType());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ENABLED_BY_EMBEDDER})
    public void
            openInBrowserStateExtraTrue_enabledByEmbedderFalse_allowedByEmbedderFalse_openInBrowserButtonAllowedExtraTrue_openInBrowserButtonNotAdded() {
        Intent intent = addExtrasForOpenInBrowserButton(true);

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the Open in Browser button, as the Share button is gated by empty Toolbar.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(CustomButtonParams.ButtonType.CCT_SHARE_BUTTON, buttons.get(0).getType());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ENABLED_BY_EMBEDDER})
    @EnableFeatures({ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ALLOWED_BY_EMBEDDER})
    public void
            openInBrowserStateExtraTrue_enabledByEmbedderFalse_allowedByEmbedderTrue_openInBrowserButtonAllowedExtraFalse_openInBrowserButtonNotAdded() {
        Intent intent = addExtrasForOpenInBrowserButton(false);

        // Buttons are initialized as part of the Constructor logic.
        // Expect only the Open in Browser button, as the Share button is gated by empty Toolbar.
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(CustomButtonParams.ButtonType.CCT_SHARE_BUTTON, buttons.get(0).getType());
    }

    private Intent addExtrasForOpenInBrowserButton(boolean openInBrowserButtonAllowedExtra) {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_BUTTON_ALLOWED,
                openInBrowserButtonAllowedExtra);
        return intent;
    }

    private Bundle createActionButtonInToolbarBundle() {
        Bundle bundle = new Bundle();
        bundle.putInt(CustomTabsIntent.KEY_ID, CustomTabsIntent.TOOLBAR_ACTION_BUTTON_ID);
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        bundle.putParcelable(
                CustomTabsIntent.KEY_ICON,
                Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ALPHA_8));
        bundle.putString(CustomTabsIntent.KEY_DESCRIPTION, BUTTON_DESCRIPTION);
        bundle.putParcelable(
                CustomTabsIntent.KEY_PENDING_INTENT,
                PendingIntent.getBroadcast(
                        mContext,
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(true)));
        bundle.putBoolean(CustomButtonParamsImpl.SHOW_ON_TOOLBAR, true);
        return bundle;
    }

    private Bundle createCustomActionButtonBundleWithId(int id) {
        Bundle bundle = new Bundle();
        bundle.putInt(CustomTabsIntent.KEY_ID, id);
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        bundle.putParcelable(
                CustomTabsIntent.KEY_ICON,
                Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ALPHA_8));
        bundle.putString(CustomTabsIntent.KEY_DESCRIPTION, BUTTON_DESCRIPTION);
        bundle.putParcelable(
                CustomTabsIntent.KEY_PENDING_INTENT,
                PendingIntent.getBroadcast(
                        mContext,
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(true)));
        bundle.putBoolean(CustomButtonParamsImpl.SHOW_ON_TOOLBAR, true);
        return bundle;
    }

    private Bundle createCustomGoogleBottomBarItemBundleWithId(int id) {
        Bundle bundle = new Bundle();
        bundle.putInt(CustomTabsIntent.KEY_ID, id);
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        bundle.putParcelable(
                CustomTabsIntent.KEY_ICON,
                Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ALPHA_8));
        bundle.putString(CustomTabsIntent.KEY_DESCRIPTION, BUTTON_DESCRIPTION);
        bundle.putParcelable(
                CustomTabsIntent.KEY_PENDING_INTENT,
                PendingIntent.getBroadcast(
                        mContext,
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(true)));
        bundle.putBoolean(CustomButtonParamsImpl.SHOW_ON_TOOLBAR, false);
        return bundle;
    }

    private Bundle createMenuItemBundle() {
        Bundle bundle = new Bundle();
        bundle.putString(CustomTabsIntent.KEY_MENU_ITEM_TITLE, "title");
        bundle.putParcelable(
                CustomTabsIntent.KEY_PENDING_INTENT,
                PendingIntent.getBroadcast(
                        mContext,
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(true)));
        return bundle;
    }

    private ArrayList<Uri> getSampleUriList() {
        return new ArrayList<>(
                Arrays.asList(
                        Uri.parse("content://com.a.b.c/a"), Uri.parse("content://com.a.b.c/b")));
    }

    private Bundle createFileHandlingDataBundle() {
        Bundle bundle = new Bundle();
        bundle.putParcelableArrayList(FileHandlingData.KEY_URIS, getSampleUriList());
        return bundle;
    }

    protected Uri getLaunchingUrl() {
        return Uri.parse("https://www.example.com/");
    }

    private void assertNonPackageUriReferrer(String referrerStr) {
        assertEquals(
                referrerStr,
                CustomTabIntentDataProvider.getAppIdFromReferrer(
                        buildActivityWithReferrer(referrerStr)));
    }

    private Activity buildActivityWithReferrer(String referrer) {
        Intent intent = new Intent().putExtra(Intent.EXTRA_REFERRER, Uri.parse(referrer));
        return Robolectric.buildActivity(Activity.class, intent).get();
    }

    @Test
    public void requestUiType_withTargetNetwork() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        Network network = Mockito.mock(Network.class);
        when(connection.extractTargetNetwork(any(), any())).thenReturn(network);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.NETWORK_BOUND_TAB);

        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(dataProvider.hasTargetNetwork());
        assertEquals(CustomTabsUiType.NETWORK_BOUND_TAB, dataProvider.getUiType());
    }

    @Test
    public void requestUiType_withoutTargetNetwork() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_UI_TYPE,
                CustomTabsUiType.NETWORK_BOUND_TAB);

        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(CustomTabsUiType.DEFAULT, dataProvider.getUiType());
    }

    @Test
    public void targetNetwork_strippedWhenCallerLacksPermission() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.extractTargetNetwork(any(), any())).thenReturn(null);

        Network network = Mockito.mock(Network.class);
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.NETWORK_BOUND_TAB);

        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(dataProvider.hasTargetNetwork());
        assertEquals(CustomTabsUiType.DEFAULT, dataProvider.getUiType());
    }

    @Test
    public void targetNetwork_strippedWhenNoSession() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.extractTargetNetwork(any(), any())).thenReturn(null);

        Network network = Mockito.mock(Network.class);
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);

        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(dataProvider.hasTargetNetwork());
    }

    @Test
    public void setCloseButtonDisabled() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED, false);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(dataProvider.isCloseButtonEnabled());
    }

    @Test
    public void setCloseButtonEnabled() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED, true);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(dataProvider.isCloseButtonEnabled());
    }

    @Test
    public void testCloseButtonDisabled_disablesCloseButtonCustomization() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        Bitmap icon =
                Bitmap.createBitmap(/* width= */ 16, /* height= */ 16, Bitmap.Config.ARGB_8888);
        intent.putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED, false);
        intent.putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ICON, icon);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(dataProvider.isCloseButtonEnabled());
        assertNull(dataProvider.getCloseButtonDrawable());
        assertEquals(
                CustomTabsIntent.CLOSE_BUTTON_POSITION_DEFAULT,
                dataProvider.getCloseButtonPosition());
    }

    @Test
    public void testCloseButtonEnabledByDefault_enablesCloseButtonCustomization() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        Bitmap icon =
                Bitmap.createBitmap(/* width= */ 16, /* height= */ 16, Bitmap.Config.ARGB_8888);
        intent.putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ICON, icon);
        intent.putExtra(
                CustomTabsIntent.EXTRA_CLOSE_BUTTON_POSITION,
                CustomTabsIntent.CLOSE_BUTTON_POSITION_END);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(dataProvider.isCloseButtonEnabled());
        assertNotNull(dataProvider.getCloseButtonDrawable());
        assertEquals(
                CustomTabsIntent.CLOSE_BUTTON_POSITION_END, dataProvider.getCloseButtonPosition());
    }

    @Test
    public void launchHandlerClientMode() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_LAUNCH_HANDLER_CLIENT_MODE,
                LaunchHandlerClientMode.FOCUS_EXISTING);

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                LaunchHandlerClientMode.FOCUS_EXISTING, dataProvider.getLaunchHandlerClientMode());
    }

    @Test
    public void launchHandlerClientMode_noValue() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(LaunchHandlerClientMode.AUTO, dataProvider.getLaunchHandlerClientMode());
    }

    @Test
    public void launchHandlerClientMode_wrongValue() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_LAUNCH_HANDLER_CLIENT_MODE, 45);

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(LaunchHandlerClientMode.AUTO, dataProvider.getLaunchHandlerClientMode());
    }

    @Test
    public void launchHandlerFileHandlingData() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA,
                createFileHandlingDataBundle());

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        FileHandlingData data = dataProvider.getFileHandlingData();
        assertEquals(getSampleUriList(), data.uris);
    }

    @Test
    public void testTwaFullscreenDisplayMode_ResolveToFullscreen() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.ImmersiveMode(
                        false, WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT),
                null,
                DisplayMode.FULLSCREEN);
    }

    @Test
    public void testTwaStandaloneDisplayMode_ResolveToStandalone() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.DefaultMode(), null, DisplayMode.STANDALONE);
    }

    @Test
    public void testTwaStandaloneDisplayOverride_ResolveToImmersive() {
        checkResolvedDisplayMode(
                null,
                Collections.singletonList(
                        new TrustedWebActivityDisplayMode.ImmersiveMode(
                                false,
                                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT)),
                DisplayMode.FULLSCREEN);
    }

    @Test
    public void testTwaStandaloneDisplayOverride_BrowserIgnored() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.DefaultMode(),
                Collections.singletonList(new TrustedWebActivityDisplayMode.BrowserMode()),
                DisplayMode.STANDALONE);
    }

    @Test
    public void testTwaStandaloneDisplayOverride_OverridePrioritized() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.DefaultMode(),
                Collections.singletonList(
                        new TrustedWebActivityDisplayMode.ImmersiveMode(
                                false,
                                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT)),
                DisplayMode.FULLSCREEN);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testTwaMinUiEnabledDisplayMode_ResolveToMinimalUi() {
        // on sdk < 35 min ui is not supported
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.MinimalUiMode(), null, DisplayMode.STANDALONE);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MAX_SDK})
    public void testTwaBrowserModeWithEnabledMinUI_ResolveToMinimalUi() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.BrowserMode(), null, DisplayMode.MINIMAL_UI);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MAX_SDK})
    public void testTwaBrowserModeWithEnabledMinUI_ResolveDisplayOverrideToMinimalUi() {
        checkResolvedDisplayMode(
                null,
                Collections.singletonList(new TrustedWebActivityDisplayMode.MinimalUiMode()),
                DisplayMode.MINIMAL_UI);
    }

    // Pinned to SDK 29 and 34 because it tests behavior specific to < SDK 35.
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 34})
    @Test
    public void testTwaBrowserModeWithEnabledMinUiPreSdk35_ResolveToMinimalUi() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.BrowserMode(), null, DisplayMode.STANDALONE);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MAX_SDK})
    public void testTwaBrowserMode_ResolveToWindowControlsOverlay() {
        checkResolvedDisplayMode(
                null,
                Collections.singletonList(
                        new TrustedWebActivityDisplayMode.WindowControlsOverlayMode()),
                DisplayMode.WINDOW_CONTROLS_OVERLAY);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MAX_SDK})
    public void testTwaBrowserMode_IgnoreWindowControlsOverlayNotInDisplayOverride() {
        checkResolvedDisplayMode(
                new TrustedWebActivityDisplayMode.WindowControlsOverlayMode(),
                null,
                DisplayMode.STANDALONE);
    }

    private void checkResolvedDisplayMode(
            @Nullable TrustedWebActivityDisplayMode displayMode,
            @Nullable List<TrustedWebActivityDisplayMode> displayOverrides,
            @DisplayMode.EnumType int expectedDisplayMode) {
        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));
        Intent intent = new CustomTabsIntent.Builder(session).build().intent;
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);

        if (displayMode != null) {
            intent.putExtra(
                    TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_MODE, displayMode.toBundle());
        }
        if (displayOverrides != null) {
            ArrayList<Bundle> bundles = new ArrayList<>();
            for (TrustedWebActivityDisplayMode mode : displayOverrides) {
                bundles.add(mode.toBundle());
            }
            intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_OVERRIDE, bundles);
        }

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Display mode resolution mismatch",
                expectedDisplayMode,
                dataProvider.getResolvedDisplayMode());
    }

    @Test
    public void testResolveTwaDisplayModeNotForTwa_ResolveToUndefined() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should resolve to undefined display mode",
                DisplayMode.UNDEFINED,
                dataProvider.getResolvedDisplayMode());
    }

    @Test
    public void uiTypePopup_hasNoToolbarButtons() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED, true)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        // If there are no custom buttons defined, then the share button is added to the set of
        // custom toolbar buttons. Otherwise it gets punted to menu.
        // The open in browser button can be presented only by being added to the set of custom
        // toolbar buttons.
        assertEquals(
                "There should be no buttons on toolbar",
                0,
                dataProvider.getCustomButtonsOnToolbar().size());

        assertTrue("The close button should be enabled", dataProvider.isCloseButtonEnabled());
        assertNotNull(
                "The close button icon should be present", dataProvider.getCloseButtonDrawable());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypePopup_hasNoToolbarButtons_incognitoCct() {
        final Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED, true)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        final IncognitoCustomTabIntentDataProvider dataProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        // If there are no custom buttons defined, then the share button is added to the set of
        // custom toolbar buttons. Otherwise it gets punted to menu.
        // The open in browser button can be presented only by being added to the set of custom
        // toolbar buttons.
        assertEquals(
                "There should be no buttons on toolbar",
                0,
                dataProvider.getCustomButtonsOnToolbar().size());

        assertTrue("The close button should be enabled", dataProvider.isCloseButtonEnabled());
        assertNotNull(
                "The close button icon should be present", dataProvider.getCloseButtonDrawable());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    @Config(sdk = {BaseRobolectricTestRunner.MAX_SDK})
    public void uiTypeTwa_withExperimentFlag_returnsWebAppMenu() {
        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));
        Intent intent = new CustomTabsIntent.Builder(session).build().intent;
        intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);
        intent.putExtra(
                TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_MODE,
                new TrustedWebActivityDisplayMode.MinimalUiMode().toBundle());

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should resolve to minimal ui display mode",
                DisplayMode.MINIMAL_UI,
                dataProvider.getResolvedDisplayMode());
        assertEquals(
                "Should resolve to TRUSTED_WEB_ACTIVITY",
                CustomTabsUiType.TRUSTED_WEB_ACTIVITY,
                dataProvider.getUiType());
    }

    @Test
    public void testGetOpenInBrowserButtonState_defaultState() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT);

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should resolve to the default state",
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void testGetOpenInBrowserButtonState_notSet() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "Should resolve to the default state",
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void testGetOpenInBrowserButtonState_offState() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF);

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should resolve to the off state",
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void testGetOpenInBrowserButtonState_onState() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_ON);

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "Should resolve to the on state",
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_ON,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void testOpenInBrowser_customButtonsOverOIBOn() {
        // 2 Custom buttons + OIB on -> 2 custom buttons, OIB ignored.
        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100),
                                createCustomActionButtonBundleWithId(1)));
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be 2 actions.", 2, actionButtons.size());
        assertEquals("Custom action ID (100).", 100, actionButtons.get(0).getId());
        assertEquals("Custom action ID (1).", 1, actionButtons.get(1).getId());
    }

    @Test
    public void testGetCustomConentActions_noneDefined() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue("Should return an empty list", dataProvider.getCustomContentActions().isEmpty());
    }

    @Test
    public void testGetCustomContentActions_returnsListOfCustomContentAction_whenDefined() {
        int id = 1;
        String label = "Pin Image";
        var pendingIntent = mock(PendingIntent.class);
        @CustomTabsIntent.ContentTargetType
        int targetType = CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE;

        CustomContentAction action =
                new CustomContentAction.Builder(id, label, pendingIntent, targetType).build();

        Intent intent =
                new CustomTabsIntent.Builder().addCustomContentAction(action).build().intent;

        BrowserServicesIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(
                "There should be one custom content action in the returned list.",
                1,
                dataProvider.getCustomContentActions().size());
        assertEquals(
                "The id of the one and only custom content action should be == id (1).",
                id,
                dataProvider.getCustomContentActions().get(0).getId());
    }

    @Test
    public void testIsOptionalButtonSupported_normalCct() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(
                "Normal CCT should support optional button",
                dataProvider.isOptionalButtonSupported());
    }

    @Test
    public void testIsOptionalButtonSupported_trustedWebActivity() {
        CustomTabsSession session =
                CustomTabsSession.createMockSessionForTesting(
                        new ComponentName(mContext, ChromeLauncherActivity.class));
        var twaBuilder = new TrustedWebActivityIntentBuilder(getLaunchingUrl());
        Intent intent = twaBuilder.build(session).getIntent();
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue("IntentDataProvider should be for TWA", dataProvider.isTrustedWebActivity());
        assertFalse(
                "TWA should NOT support optional button", dataProvider.isOptionalButtonSupported());
    }

    @Test
    public void testIsOptionalButtonSupported_ephemeralCct() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(
                "eCCT should NOT support optional button",
                dataProvider.isOptionalButtonSupported());
    }

    @Test
    public void testEphemeralTabIntentData() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        intent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, "com.example.app");
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(CustomTabIntentDataProvider.isValidEphemeralTabIntent(intent));
        assertEquals(CustomTabProfileType.EPHEMERAL, dataProvider.getCustomTabMode());
        assertTrue(dataProvider.isOffTheRecord());
        assertEquals(
                BrowserServicesIntentDataProvider.IncognitoCctCallerId.EPHEMERAL_TAB,
                dataProvider.getFeatureIdForMetricsCollection());
        assertNull(dataProvider.getClientPackageNameIdentitySharing());
        assertTrue(dataProvider.getCustomButtonsOnGoogleBottomBar().isEmpty());
    }

    @Test
    public void testIsOptionalButtonSupported_incognitoCct() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("http://www.example.com"));
        var dataProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(
                "iCCT should NOT support optional button",
                dataProvider.isOptionalButtonSupported());
    }

    @Test
    public void testCustomActionButtonsLimitUpTo2() {
        ArrayList<Bundle> buttons =
                new ArrayList<>(
                        Arrays.asList(
                                createCustomActionButtonBundleWithId(100), // SAVE
                                createCustomActionButtonBundleWithId(101), // SHARE
                                createCustomActionButtonBundleWithId(1)));
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_OFF)
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertTrue(
                "Custom/Chrome action button count should not exceed 2",
                dataProvider.getCustomButtonsOnToolbar().size() <= 2);
    }

    @Test
    public void testMtbCct_otherConfig_customAction() {
        // Custom -> Custom
        // The other slot available for MTB/CPA
        int customId = 100;
        var buttons = new ArrayList<Bundle>();
        buttons.add(createCustomActionButtonBundleWithId(customId)); // One custom action.
        Intent intent = new Intent().putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be a single action.", 1, actionButtons.size());
        assertEquals("Custom action ID (100).", customId, actionButtons.get(0).getId());
    }

    @Test
    public void testMtbCct_otherConfig_customAction_Oib() {
        // Custom action + OIB on -> custom action + OIB
        // No MTB/CPA
        int customId = 100;
        var buttons = new ArrayList<Bundle>();
        buttons.add(createCustomActionButtonBundleWithId(customId));
        Intent intent =
                new Intent()
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be 2 actions.", 2, actionButtons.size());
        assertEquals("Custom action ID (100).", customId, actionButtons.get(0).getId());
        assertEquals(
                "Chrome OIB.",
                ButtonType.CCT_OPEN_IN_BROWSER_BUTTON,
                actionButtons.get(1).getType());
    }

    @Test
    public void testMtbCct_otherConfig_customAction_Share() {
        // Custom action + share on -> custom action + share
        // No MTB/CPA
        int customId = 100;
        var buttons = new ArrayList<Bundle>();
        buttons.add(createCustomActionButtonBundleWithId(customId));
        Intent intent =
                new Intent()
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons)
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE,
                                CustomTabsIntent.SHARE_STATE_ON);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be 2 actions.", 2, actionButtons.size());
        assertEquals("Chrome Share.", ButtonType.CCT_SHARE_BUTTON, actionButtons.get(1).getType());
    }

    @Test
    public void testMtbCct_otherConfig_customAction_Share_Oib() {
        // Custom action + share on + OIB on -> custom action + share
        // No MTB/CPA
        int customId = 100;
        var buttons = new ArrayList<Bundle>();
        buttons.add(createCustomActionButtonBundleWithId(customId));
        Intent intent =
                new Intent()
                        .putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, buttons)
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be 2 actions.", 2, actionButtons.size());
        assertEquals("Custom action ID (100).", customId, actionButtons.get(0).getId());
        assertEquals("Chrome Share.", ButtonType.CCT_SHARE_BUTTON, actionButtons.get(1).getType());
    }

    @Test
    public void testMtbCct_otherConfig_Share_Oib() {
        // Share on + OIB on -> share + OIB
        // No MTB/CPA
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON)
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        var dataProvider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var actionButtons = dataProvider.getCustomButtonsOnToolbar();
        assertEquals("There should be 2 actions.", 2, actionButtons.size());
        assertEquals(
                "Chrome OIB.",
                ButtonType.CCT_OPEN_IN_BROWSER_BUTTON,
                actionButtons.get(0).getType());
        assertEquals("Chrome Share.", ButtonType.CCT_SHARE_BUTTON, actionButtons.get(1).getType());
    }

    @Test
    public void uiTypePopup_returnsRequestedWindowFeatures() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        Intent intent =
                new Intent()
                        .putExtra(EXTRA_REQUESTED_WINDOW_FEATURES, windowFeatures.toBundle())
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "The data provider has not returned the window features specified in the intent",
                windowFeatures,
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypePopup_returnsRequestedWindowFeatures_incognitoCct() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        final Intent intent =
                new Intent()
                        .putExtra(EXTRA_REQUESTED_WINDOW_FEATURES, windowFeatures.toBundle())
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        final IncognitoCustomTabIntentDataProvider dataProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "The data provider has not returned the window features specified in the intent",
                windowFeatures,
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypePopup_returnsEmptyWindowFeaturesWhenNotSpecifiedInIntent() {
        Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "The data provider has not returned empty window features",
                new WindowFeatures(),
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypePopup_returnsEmptyWindowFeaturesWhenNotSpecifiedInIntent_incognitoCct() {
        final Intent intent =
                new Intent()
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        final IncognitoCustomTabIntentDataProvider dataProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(
                "The data provider has not returned empty window features",
                new WindowFeatures(),
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypeDefault_returnsNullRequestedWindowFeatures() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        Intent intent =
                new Intent()
                        .putExtra(EXTRA_REQUESTED_WINDOW_FEATURES, windowFeatures.toBundle())
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE,
                                CustomTabsUiType.DEFAULT);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertNull(
                "The data provider has returned the window features specified in the intent even if"
                        + " the UI type is not popup",
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void uiTypeDefault_returnsNullRequestedWindowFeatures_incognitoCct() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        final Intent intent =
                new Intent()
                        .putExtra(EXTRA_REQUESTED_WINDOW_FEATURES, windowFeatures.toBundle())
                        .putExtra(
                                CustomTabIntentDataProvider.EXTRA_UI_TYPE,
                                CustomTabsUiType.DEFAULT);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        final IncognitoCustomTabIntentDataProvider dataProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertNull(
                "The data provider has returned the window features specified in the intent even if"
                        + " the UI type is not popup",
                dataProvider.getRequestedWindowFeatures());

        IntentUtils.setForceIsTrustedIntentForTesting(false);
    }

    @Test
    public void minimalUiWebapp_properties() {
        Intent intent = new Intent();
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.MINIMAL_UI_WEBAPP);
        setIsTrustedCustomTab(intent);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        assertEquals(CustomTabsUiType.MINIMAL_UI_WEBAPP, dataProvider.getUiType());
        assertFalse(
                "Minimal UI Webapp should NOT support optional button",
                dataProvider.isOptionalButtonSupported());
        assertEquals(
                "Minimal UI Webapp should allow Open in Browser",
                CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT,
                dataProvider.getOpenInBrowserButtonState());
    }

    @Test
    public void uiTypes_openInBrowserButtonState() {
        final int stateDefault = CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT;
        final int stateOff = CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF;

        assertEquals(stateDefault, getOibStateForType(CustomTabsUiType.DEFAULT));
        assertEquals(stateDefault, getOibStateForType(CustomTabsUiType.MINIMAL_UI_WEBAPP));

        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.NETWORK_BOUND_TAB));
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.AUTH_TAB));
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.MEDIA_VIEWER));
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.POPUP));
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.OFFLINE_PAGE));
    }

    @Test
    public void uiTypes_openInBrowserButtonState_firstRunStatus() {
        FirstRunStatus.setFirstRunFlowComplete(false);
        final int stateOff = CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF;

        // Without completing first run, OIB won't be shown.
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.DEFAULT));
    }

    @Test
    public void uiTypes_openInBrowserButtonState_twa() {
        final int stateOff = CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF;
        assertEquals(stateOff, getOibStateForType(CustomTabsUiType.TRUSTED_WEB_ACTIVITY));
    }

    @Test
    public void testMaybeAddAdditionalContentExtrasToOutboundIntent() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        Intent intent = new CustomTabsIntent.Builder().build().intent;
        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        Intent outboundIntent = new Intent();
        Supplier<Tab> tabProvider = SupplierUtils.ofNull();
        int viewId = 123;

        dataProvider.maybeAddAdditionalContentExtrasToOutboundIntent(
                tabProvider, outboundIntent, viewId);

        Mockito.verify(connection)
                .maybeAddAdditionalContentExtrasToOutboundIntent(
                        eq(tabProvider), eq(dataProvider), eq(outboundIntent), eq(viewId));
    }

    private Intent createTabbedCctIntent() {
        Intent intent = new Intent();
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, PACKAGE);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "account_1");
        return intent;
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void isTabbedCctEnabled_bothFlagsDisabled_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER)
    public void isTabbedCctEnabled_embedderFlagEnabled_intentExtraEnabled_returnsTrue() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(provider.isTabbedCctEnabled());
        assertEquals("account_1", provider.getTabbedCctAccountId());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER)
    public void isTabbedCctEnabled_embedderFlagEnabled_intentExtraDisabled_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, false);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER)
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctEnabled_chromeFlagEnabled_intentExtraEnabled_returnsTrue() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER)
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctEnabled_chromeFlagEnabled_intentExtraDisabled_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, false);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void isTabbedCctEnabled_bothFlagsEnabled_eitherExtraEnabled_returnsTrue() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, false);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void isTabbedCctEnabled_bothFlagsEnabled_bothExtrasDisabled_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, false);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, false);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctEnabled_missingAccountIdStillReturnsTrue_missingPackageReturnsFalse() {
        Intent missingAccountIntent = new Intent();
        missingAccountIntent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, PACKAGE);
        missingAccountIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider providerWithoutAccount =
                new CustomTabIntentDataProvider(missingAccountIntent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(providerWithoutAccount.isTabbedCctEnabled());
        assertNull(providerWithoutAccount.getTabbedCctAccountId());

        Intent missingPackageIntent = new Intent();
        missingPackageIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "account_1");
        missingPackageIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        CustomTabIntentDataProvider providerWithoutPackage =
                new CustomTabIntentDataProvider(missingPackageIntent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(providerWithoutPackage.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void isTabbedCctEnabled_disableAppTabRetentionExtra_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_DISABLE_APP_TAB_RETENTION, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctEnabled_partialCustomTab_returnsFalse() {
        Intent intent = createTabbedCctIntent();
        setIsTrustedCustomTab(intent);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 400);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(provider.isPartialCustomTab());
        assertFalse(provider.isTabbedCctEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void shouldOpenTabSwitcherOnLaunch_gatedByTabbedCctEligibilityAndSurvivesParcel() {
        Intent enabledIntent = createTabbedCctIntent();
        enabledIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        enabledIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(enabledIntent, mContext, COLOR_SCHEME_LIGHT);
        assertTrue(provider.shouldOpenTabSwitcherOnLaunch());

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            provider.getCustomTabIntentDataHolder().writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }
        CustomTabIntentDataProvider restoredProvider =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        assertTrue(restoredProvider.shouldOpenTabSwitcherOnLaunch());

        Intent optedOutIntent = createTabbedCctIntent();
        optedOutIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        optedOutIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        optedOutIntent.putExtra(CustomTabIntentDataProvider.EXTRA_DISABLE_APP_TAB_RETENTION, true);
        CustomTabIntentDataProvider optedOutProvider =
                new CustomTabIntentDataProvider(optedOutIntent, mContext, COLOR_SCHEME_LIGHT);
        assertFalse(optedOutProvider.shouldOpenTabSwitcherOnLaunch());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER)
    public void shouldOpenTabSwitcherOnLaunch_staticHelperMatchesProvider() {
        assertTabSwitcherLaunchParity(createTabSwitcherIntent(), /* expected= */ true);

        Intent noSwitcherExtra = createTabSwitcherIntent();
        noSwitcherExtra.removeExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER);
        assertTabSwitcherLaunchParity(noSwitcherExtra, /* expected= */ false);

        Intent notEnabledByEmbedder = createTabSwitcherIntent();
        notEnabledByEmbedder.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, false);
        assertTabSwitcherLaunchParity(notEnabledByEmbedder, /* expected= */ false);

        Intent optedOut = createTabSwitcherIntent();
        optedOut.putExtra(CustomTabIntentDataProvider.EXTRA_DISABLE_APP_TAB_RETENTION, true);
        assertTabSwitcherLaunchParity(optedOut, /* expected= */ false);

        Intent noClientPackage = createTabSwitcherIntent();
        noClientPackage.removeExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE);
        assertTabSwitcherLaunchParity(noClientPackage, /* expected= */ false);

        Intent ephemeral = createTabSwitcherIntent();
        ephemeral.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        assertTabSwitcherLaunchParity(ephemeral, /* expected= */ false);

        // Partial Custom Tab sizes only apply to trusted callers, so mark the caller as trusted.
        Intent partialCustomTab = createTabSwitcherIntent();
        partialCustomTab.putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 50);
        setIsTrustedCustomTab(partialCustomTab);
        assertTabSwitcherLaunchParity(partialCustomTab, /* expected= */ false);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void shouldOpenTabSwitcherOnLaunch_staticHelperMatchesProvider_featureDisabled() {
        assertTabSwitcherLaunchParity(createTabSwitcherIntent(), /* expected= */ false);
    }

    private Intent createTabSwitcherIntent() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        return intent;
    }

    /**
     * Asserts that the static intent-only helper used before the activity starts agrees with the
     * provider used by the activity.
     */
    private void assertTabSwitcherLaunchParity(Intent intent, boolean expected) {
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(expected, provider.shouldOpenTabSwitcherOnLaunch());
        assertEquals(
                expected,
                CustomTabIntentDataProvider.shouldOpenTabSwitcherOnLaunch(
                        intent, /* session= */ null));
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER
    })
    public void maybeAddTabSwitcherOption_tabbedCctDisabled_notAdded() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = provider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(ButtonType.CCT_SHARE_BUTTON, buttons.get(0).getType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_tabbedCctEnabled_addedWithDefaultShare() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = provider.getCustomButtonsOnToolbar();
        assertEquals(2, buttons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, buttons.get(0).getType());
        assertEquals(ButtonType.CCT_SHARE_BUTTON, buttons.get(1).getType());
        assertEquals(
                mContext.getString(R.string.custom_tabs_tab_switcher_button),
                buttons.get(0).getDescription());
        assertTrue(buttons.get(0).doesIconFitToolbar(mContext));
        int expectedSize =
                mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        var icon = buttons.get(0).getIcon(mContext);
        assertTrue(icon instanceof TintedDrawable);
        Bitmap iconBitmap = ((TintedDrawable) icon).getBitmap();
        assertEquals(expectedSize, iconBitmap.getWidth());
        assertEquals(expectedSize, iconBitmap.getHeight());
        assertEquals(
                mContext.getResources().getDisplayMetrics().densityDpi, iconBitmap.getDensity());
        assertFalse(provider.shouldShowShareMenuItem());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_tabbedCctEnabledWithCustomMenuItems_keepsDefaultShare() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(
                CustomTabsIntent.EXTRA_MENU_ITEMS,
                new ArrayList<>(Collections.singletonList(createMenuItemBundle())));
        var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = provider.getCustomButtonsOnToolbar();
        assertEquals(2, buttons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, buttons.get(0).getType());
        assertEquals(ButtonType.CCT_SHARE_BUTTON, buttons.get(1).getType());
        assertFalse(provider.shouldShowShareMenuItem());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_tabbedCctEnabledShareOff_onlyTabSwitcher() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_OFF);
        var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = provider.getCustomButtonsOnToolbar();
        assertEquals(1, buttons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, buttons.get(0).getType());
        assertFalse(provider.shouldShowShareMenuItem());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_preservedAcrossDataHolderRecreation() {
        Intent intent = createTabbedCctIntent();
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        var original = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        var restored =
                new CustomTabIntentDataProvider(
                        intent,
                        mContext,
                        COLOR_SCHEME_LIGHT,
                        original.getCustomTabIntentDataHolder());
        var buttons = restored.getCustomButtonsOnToolbar();
        assertEquals(2, buttons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, buttons.get(0).getType());
        assertEquals(ButtonType.CCT_SHARE_BUTTON, buttons.get(1).getType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_higherPriorityThanOpenInBrowserAndShare() {
        // Tab Switcher + OIB ON (Share DEFAULT) -> [TAB_SWITCHER, OIB].
        Intent oibIntent = createTabbedCctIntent();
        oibIntent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        oibIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        var oibProvider = new CustomTabIntentDataProvider(oibIntent, mContext, COLOR_SCHEME_LIGHT);
        var oibButtons = oibProvider.getCustomButtonsOnToolbar();
        assertEquals(2, oibButtons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, oibButtons.get(0).getType());
        assertEquals(ButtonType.CCT_OPEN_IN_BROWSER_BUTTON, oibButtons.get(1).getType());

        // Tab Switcher + OIB ON + Share ON -> [TAB_SWITCHER, SHARE].
        Intent shareAndOibIntent = createTabbedCctIntent();
        shareAndOibIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        shareAndOibIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        shareAndOibIntent.putExtra(
                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON);
        var shareAndOibProvider =
                new CustomTabIntentDataProvider(shareAndOibIntent, mContext, COLOR_SCHEME_LIGHT);
        var shareAndOibButtons = shareAndOibProvider.getCustomButtonsOnToolbar();
        assertEquals(2, shareAndOibButtons.size());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, shareAndOibButtons.get(0).getType());
        assertEquals(ButtonType.CCT_SHARE_BUTTON, shareAndOibButtons.get(1).getType());

        // 1 custom button + Tab Switcher + OIB ON + Share ON -> [CUSTOM, TAB_SWITCHER].
        int customId = 100;
        var customBundles = new ArrayList<Bundle>();
        customBundles.add(createCustomActionButtonBundleWithId(customId));
        Intent oneCustomIntent = createTabbedCctIntent();
        oneCustomIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        oneCustomIntent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, customBundles);
        oneCustomIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        oneCustomIntent.putExtra(
                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON);
        var oneCustomProvider =
                new CustomTabIntentDataProvider(oneCustomIntent, mContext, COLOR_SCHEME_LIGHT);
        var oneCustomButtons = oneCustomProvider.getCustomButtonsOnToolbar();
        assertEquals(2, oneCustomButtons.size());
        assertEquals(customId, oneCustomButtons.get(0).getId());
        assertEquals(ButtonType.CCT_TAB_SWITCHER_BUTTON, oneCustomButtons.get(1).getType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void maybeAddTabSwitcherOption_lowerPriorityThanTwoCustomButtons() {
        int customId1 = 100;
        int customId2 = 101;
        var customBundles = new ArrayList<Bundle>();
        customBundles.add(createCustomActionButtonBundleWithId(customId1));
        customBundles.add(createCustomActionButtonBundleWithId(customId2));
        Intent twoCustomIntent = createTabbedCctIntent();
        twoCustomIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        twoCustomIntent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_ITEMS, customBundles);
        twoCustomIntent.putExtra(
                CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_STATE,
                CustomTabIntentDataProvider.CustomTabsButtonState.BUTTON_STATE_ON);
        twoCustomIntent.putExtra(
                CustomTabsIntent.EXTRA_SHARE_STATE, CustomTabsIntent.SHARE_STATE_ON);

        var provider =
                new CustomTabIntentDataProvider(twoCustomIntent, mContext, COLOR_SCHEME_LIGHT);
        var buttons = provider.getCustomButtonsOnToolbar();
        assertEquals(2, buttons.size());
        assertEquals(customId1, buttons.get(0).getId());
        assertEquals(customId2, buttons.get(1).getId());
    }

    private int getOibStateForType(int type) {
        if (type == CustomTabsUiType.AUTH_TAB) {
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.setData(Uri.parse("https://www.google.com"));
            intent.putExtra(AuthTabIntent.EXTRA_LAUNCH_AUTH_TAB, true);
            intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, PACKAGE);
            Bundle bundle = new Bundle();
            bundle.putBinder(CustomTabsIntent.EXTRA_SESSION, null);
            intent.putExtras(bundle);

            var provider = new AuthTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
            return provider.getOpenInBrowserButtonState();

        } else {
            Intent intent = new Intent().putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, type);
            if (type == CustomTabsUiType.NETWORK_BOUND_TAB) {
                Network network = Mockito.mock(Network.class);
                intent.putExtra(CustomTabsIntent.EXTRA_NETWORK, network);
            }
            setIsTrustedCustomTab(intent);
            var provider = new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
            return provider.getOpenInBrowserButtonState();
        }
    }

    private static void setIsTrustedCustomTab(Intent intent) {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        when(connection.getClientPackageNameForSession(any())).thenReturn(null);
        when(connection.isFirstParty(eq(PACKAGE))).thenReturn(true);
        CustomTabsConnection.setInstanceForTesting(connection);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, PACKAGE);
    }

    @Test
    public void testGetShareData() {
        Intent intent = new Intent();
        Uri fileUri = Uri.parse("content://com.example/file.jpg");
        ShareData rawData = new ShareData("title", "text", Arrays.asList(fileUri));
        intent.putExtra(TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA, rawData.toBundle());

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);

        ShareData result = dataProvider.getShareData();
        assertNotNull(result);
        assertEquals("title", result.title);
        assertEquals(fileUri, result.uris.get(0));
    }

    @Test
    public void testGetShareData_NullWhenMissing() {
        Intent intent = new Intent();
        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertNull(dataProvider.getShareData());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_OPEN_IN_BROWSER_BUTTON_IF_ALLOWED_BY_EMBEDDER)
    public void testReconstructFromSavedDataHolder() {
        CustomTabColorSchemeParams light =
                new CustomTabColorSchemeParams.Builder()
                        .setToolbarColor(0xFF112233)
                        .setSecondaryToolbarColor(0xFF445566)
                        .setNavigationBarColor(0xFF778899)
                        .setNavigationBarDividerColor(0xFFAABBCC)
                        .build();
        CustomTabColorSchemeParams dark =
                new CustomTabColorSchemeParams.Builder().setToolbarColor(0xFF000001).build();
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        Bitmap iconFittingToolbar =
                Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ARGB_8888);
        PendingIntent actionPi =
                PendingIntent.getBroadcast(
                        mContext,
                        1,
                        new Intent("action"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        PendingIntent menuPi1 =
                PendingIntent.getBroadcast(
                        mContext,
                        2,
                        new Intent("menu_1"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        PendingIntent menuPi2 =
                PendingIntent.getBroadcast(
                        mContext,
                        3,
                        new Intent("menu_2"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        CustomContentAction customAction =
                new CustomContentAction.Builder(
                                9,
                                "Custom Action",
                                menuPi1,
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build();

        Intent intent =
                new CustomTabsIntent.Builder()
                        .setDefaultColorSchemeParams(light)
                        .setColorSchemeParams(COLOR_SCHEME_DARK, dark)
                        .setActionButton(
                                iconFittingToolbar, "action", actionPi, /* shouldTint= */ true)
                        .addMenuItem("Menu 1", menuPi1)
                        .addMenuItem("Menu 2", menuPi2)
                        .addCustomContentAction(customAction)
                        .setShareState(CustomTabsIntent.SHARE_STATE_OFF)
                        .build()
                        .intent;
        intent.setData(Uri.parse("https://www.example.com/cct"));
        setIsTrustedCustomTab(intent);
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        intent.putExtra(
                CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE, CustomTabsIntent.SHOW_PAGE_TITLE);
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_URLBAR_HIDING, false);
        intent.putExtra(CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 300);
        intent.putExtra(CustomTabsIntent.EXTRA_DEFAULT_SHARE_MENU_ITEM, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_OPEN_IN_BROWSER_BUTTON_ALLOWED, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_INITIAL_BACKGROUND_COLOR, 0xFF123456);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TRANSLUCENT_BACKGROUND, 0x99112233);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_TWA_DISCLOSURE_UI,
                BrowserServicesIntentDataProvider.TwaDisclosureUi.V1_INFOBAR);
        intent.putExtra(
                CustomTabsIntent.EXTRA_CLOSE_BUTTON_POSITION,
                CustomTabsIntent.CLOSE_BUTTON_POSITION_END);
        intent.putExtra(CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION, true);
        intent.putExtra(
                CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION,
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_START);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_ANDROID_BROWSER_HELPER_VERSION, 77);

        CustomTabIntentDataProvider originalProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        CustomTabIntentDataHolder holder = originalProvider.getCustomTabIntentDataHolder();
        assertNotNull(holder);

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        // Reconstruct with an empty Intent to verify values come from restoredHolder.
        CustomTabIntentDataProvider restoredProvider =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        CustomTabIntentDataProvider restoredLight = restoredProvider;
        CustomTabIntentDataProvider restoredDark =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_DARK, restoredHolder);
        assertEquals(originalProvider.getSession(), restoredProvider.getSession());
        assertEquals(
                originalProvider.getClientPackageName(), restoredProvider.getClientPackageName());
        assertEquals(originalProvider.isTrustedIntent(), restoredProvider.isTrustedIntent());
        assertEquals(originalProvider.getCustomTabMode(), restoredProvider.getCustomTabMode());
        assertEquals(
                originalProvider.getTitleVisibilityState(),
                restoredProvider.getTitleVisibilityState());
        assertEquals(
                originalProvider.shouldEnableUrlBarHiding(),
                restoredProvider.shouldEnableUrlBarHiding());
        assertEquals(
                originalProvider.getInitialActivityHeight(),
                restoredProvider.getInitialActivityHeight());

        // Colors (LIGHT + DARK + initial background).
        assertEquals(0xFF112233, restoredLight.getColorProvider().getToolbarColor());
        assertEquals(0xFF445566, restoredLight.getColorProvider().getBottomBarColor());
        assertEquals(
                Integer.valueOf(0xFF778899),
                restoredLight.getColorProvider().getNavigationBarColor());
        assertEquals(
                Integer.valueOf(0xFFAABBCC),
                restoredLight.getColorProvider().getNavigationBarDividerColor());
        assertTrue(restoredLight.getColorProvider().hasCustomToolbarColor());
        assertEquals(0xFF123456, restoredLight.getColorProvider().getInitialBackgroundColor());
        assertEquals(0xFF000001, restoredDark.getColorProvider().getToolbarColor());
        assertEquals(0xFF123456, restoredDark.getColorProvider().getInitialBackgroundColor());
        assertEquals(
                originalProvider.getColorProvider().getToolbarColor(),
                restoredLight.getColorProvider().getToolbarColor());
        assertEquals(
                originalProvider.getColorProvider().getBottomBarColor(),
                restoredLight.getColorProvider().getBottomBarColor());
        assertEquals(
                originalProvider.getColorProvider().getInitialBackgroundColor(),
                restoredLight.getColorProvider().getInitialBackgroundColor());

        // Share state, share menu item, menu entries, and OIB-allowed.
        assertEquals(CustomTabsIntent.SHARE_STATE_OFF, restoredLight.getShareButtonState());
        assertTrue(restoredLight.shouldShowShareMenuItem());
        assertEquals(List.of("Menu 1", "Menu 2"), restoredLight.getMenuTitles());
        assertTrue(restoredHolder.mOpenInBrowserButtonAllowed);
        assertEquals(CustomTabsIntent.SHARE_STATE_OFF, restoredHolder.mShareState);
        assertTrue(restoredHolder.mDefaultShareMenuItem);

        // Custom buttons.
        assertEquals(1, originalProvider.getAllCustomButtons().size());
        assertEquals(
                originalProvider.getAllCustomButtons().size(),
                restoredLight.getAllCustomButtons().size());
        CustomButtonParams restoredButton = restoredLight.getAllCustomButtons().get(0);
        assertEquals(CustomTabsIntent.TOOLBAR_ACTION_BUTTON_ID, restoredButton.getId());
        assertEquals("action", restoredButton.getDescription());
        assertEquals(actionPi, restoredButton.getPendingIntent());
        assertTrue(restoredButton.showOnToolbar());
        assertEquals(ButtonType.OTHER, restoredButton.getType());
        assertTrue(restoredButton.getIcon(mContext) instanceof TintedDrawable);
        Bitmap originalIconBitmap =
                ((BitmapDrawable) originalProvider.getAllCustomButtons().get(0).getIcon(mContext))
                        .getBitmap();
        Bitmap restoredIconBitmap = ((BitmapDrawable) restoredButton.getIcon(mContext)).getBitmap();
        assertEquals(originalIconBitmap.getWidth(), restoredIconBitmap.getWidth());
        assertEquals(originalIconBitmap.getHeight(), restoredIconBitmap.getHeight());
        assertEquals(
                originalProvider.getCustomButtonsOnToolbar().size(),
                restoredLight.getCustomButtonsOnToolbar().size());
        assertEquals(2, restoredLight.getCustomButtonsOnToolbar().size());
        assertEquals(
                ButtonType.CCT_OPEN_IN_BROWSER_BUTTON,
                restoredLight.getCustomButtonsOnToolbar().get(1).getType());
        assertTrue(restoredHolder.mCustomButtonParams.get(0) instanceof CustomButtonParamsImpl);
        assertEquals("https://www.example.com/cct", restoredLight.getUrlToLoad());
        assertEquals(
                originalProvider.getTranslucentBackgroundColor(mContext),
                restoredLight.getTranslucentBackgroundColor(mContext));
        assertEquals(
                BrowserServicesIntentDataProvider.TwaDisclosureUi.V1_INFOBAR,
                restoredLight.getTwaDisclosureUi());
        assertEquals(
                CustomTabsIntent.CLOSE_BUTTON_POSITION_END, restoredLight.getCloseButtonPosition());
        assertTrue(restoredLight.showSideSheetMaximizeButton());
        assertEquals(
                CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_START,
                restoredLight.getSideSheetPosition());
        assertEquals(1, restoredLight.getCustomContentActions().size());
        assertEquals(9, restoredLight.getCustomContentActions().get(0).getId());
        assertEquals(77, restoredLight.getAndroidBrowserHelperVersion());

        // Verify regular/popup CCT fields masked by ephemeral mode above.
        Intent popupIntent = new CustomTabsIntent.Builder().build().intent;
        setIsTrustedCustomTab(popupIntent);
        popupIntent.putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        popupIntent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, "com.example.identity");
        popupIntent.putExtra(
                EXTRA_REQUESTED_WINDOW_FEATURES, new WindowFeatures(1, 2, 300, 400).toBundle());
        CustomTabIntentDataProvider popupProvider =
                new CustomTabIntentDataProvider(popupIntent, mContext, COLOR_SCHEME_LIGHT);
        Parcel popupParcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredPopupHolder;
        try {
            popupProvider.getCustomTabIntentDataHolder().writeToParcel(popupParcel, 0);
            popupParcel.setDataPosition(0);
            restoredPopupHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(popupParcel);
        } finally {
            popupParcel.recycle();
        }
        CustomTabIntentDataProvider restoredPopup =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredPopupHolder);
        assertEquals("com.example.identity", restoredPopup.getClientPackageNameIdentitySharing());
        assertEquals(
                new WindowFeatures(1, 2, 300, 400), restoredPopup.getRequestedWindowFeatures());
    }

    @Test
    public void testReconstructFromSavedDataHolder_customButtonUpdateSurvives() {
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        Bitmap initialIcon = Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ARGB_8888);
        Bitmap updatedIcon =
                Bitmap.createBitmap(iconHeight * 2, iconHeight, Bitmap.Config.ARGB_8888);
        PendingIntent actionPi =
                PendingIntent.getBroadcast(
                        mContext,
                        1,
                        new Intent("action"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        Intent intent =
                new CustomTabsIntent.Builder()
                        .setActionButton(initialIcon, "initial", actionPi, /* shouldTint= */ false)
                        .build()
                        .intent;

        CustomTabIntentDataProvider originalProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        originalProvider.getAllCustomButtons().get(0).update(updatedIcon, "updated");

        CustomTabIntentDataHolder holder = originalProvider.getCustomTabIntentDataHolder();
        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        CustomTabIntentDataProvider restoredProvider =
                new CustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        CustomButtonParams restoredButton = restoredProvider.getAllCustomButtons().get(0);
        assertEquals("updated", restoredButton.getDescription());
        assertTrue(restoredButton.showOnToolbar());
        assertEquals(1, restoredProvider.getCustomButtonsOnToolbar().size());
        assertFalse(restoredButton.getIcon(mContext) instanceof TintedDrawable);
        Bitmap restoredBitmap = ((BitmapDrawable) restoredButton.getIcon(mContext)).getBitmap();
        assertEquals(iconHeight * 2, restoredBitmap.getWidth());
        assertEquals(iconHeight, restoredBitmap.getHeight());

        // An oversized/undersized icon rejected by the toolbar is demoted on restore.
        restoredButton.update(Bitmap.createBitmap(2, 2, Bitmap.Config.ARGB_8888), "too_small");
        CustomTabIntentDataProvider restoredAfterSmallIcon =
                new CustomTabIntentDataProvider(
                        new Intent(),
                        mContext,
                        COLOR_SCHEME_LIGHT,
                        restoredProvider.getCustomTabIntentDataHolder());
        assertFalse(restoredAfterSmallIcon.getAllCustomButtons().get(0).showOnToolbar());
        assertEquals(1, restoredAfterSmallIcon.getCustomButtonsOnBottombar().size());
        assertEquals(
                "too_small",
                restoredAfterSmallIcon.getCustomButtonsOnBottombar().get(0).getDescription());
        assertEquals(
                ButtonType.CCT_SHARE_BUTTON,
                restoredAfterSmallIcon.getCustomButtonsOnToolbar().get(0).getType());
    }

    @Test
    public void testSessionHandlerUpdateCustomButton_invalidToolbarIconDoesNotMutateParams() {
        int iconHeight = mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        Bitmap validIcon = Bitmap.createBitmap(iconHeight, iconHeight, Bitmap.Config.ARGB_8888);
        Bitmap invalidIcon = Bitmap.createBitmap(2, 2, Bitmap.Config.ARGB_8888);
        PendingIntent actionPi =
                PendingIntent.getBroadcast(
                        mContext,
                        1,
                        new Intent("action"),
                        IntentUtils.getPendingIntentMutabilityFlag(true));
        Intent intent =
                new CustomTabsIntent.Builder()
                        .setActionButton(validIcon, "initial", actionPi, /* shouldTint= */ false)
                        .build()
                        .intent;

        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        CustomTabIntentDataProvider provider =
                new CustomTabIntentDataProvider(intent, activity, COLOR_SCHEME_LIGHT);
        CustomTabToolbarCoordinator toolbarCoordinator =
                Mockito.mock(CustomTabToolbarCoordinator.class);
        when(toolbarCoordinator.updateCustomButton(any())).thenReturn(true);
        CustomTabBottomBarDelegate bottomBarDelegate =
                Mockito.mock(CustomTabBottomBarDelegate.class);
        CustomTabSessionHandler sessionHandler =
                new CustomTabSessionHandler(
                        provider,
                        Mockito.mock(CustomTabActivityTabProvider.class),
                        () -> toolbarCoordinator,
                        () -> bottomBarDelegate,
                        Mockito.mock(CustomTabIntentHandler.class),
                        activity,
                        Mockito.mock(ActivityLifecycleDispatcher.class));

        assertFalse(
                sessionHandler.updateCustomButton(
                        CustomTabsIntent.TOOLBAR_ACTION_BUTTON_ID, invalidIcon, "rejected"));
        CustomButtonParams button = provider.getAllCustomButtons().get(0);
        assertEquals("initial", button.getDescription());
        assertTrue(button.doesIconFitToolbar(activity));

        Bitmap validUpdatedIcon =
                Bitmap.createBitmap(iconHeight * 2, iconHeight, Bitmap.Config.ARGB_8888);
        assertTrue(
                sessionHandler.updateCustomButton(
                        CustomTabsIntent.TOOLBAR_ACTION_BUTTON_ID, validUpdatedIcon, "accepted"));
        assertEquals("accepted", button.getDescription());
    }

    @Test
    public void testReconstructIncognitoFromSavedDataHolder() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://www.example.com/incognito"));
        IncognitoCustomTabIntentDataProvider.addIncognitoExtrasForChromeFeatures(
                intent, BrowserServicesIntentDataProvider.IncognitoCctCallerId.READ_LATER);
        intent.setPackage(mContext.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.POPUP);
        intent.putExtra(
                EXTRA_REQUESTED_WINDOW_FEATURES, new WindowFeatures(5, 10, 200, 300).toBundle());
        intent.putExtra(
                CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE, CustomTabsIntent.SHOW_PAGE_TITLE);
        intent.putExtra(CustomTabsIntent.EXTRA_DEFAULT_SHARE_MENU_ITEM, true);

        IncognitoCustomTabIntentDataProvider originalProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        CustomTabIntentDataHolder holder = originalProvider.getCustomTabIntentDataHolder();
        assertNotNull(holder);

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            holder.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        IncognitoCustomTabIntentDataProvider restoredProvider =
                new IncognitoCustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        assertEquals(originalProvider.getSession(), restoredProvider.getSession());
        assertEquals(
                originalProvider.getClientPackageName(), restoredProvider.getClientPackageName());
        assertEquals(originalProvider.isTrustedIntent(), restoredProvider.isTrustedIntent());
        assertEquals(originalProvider.getCustomTabMode(), restoredProvider.getCustomTabMode());
        assertEquals(
                originalProvider.getTitleVisibilityState(),
                restoredProvider.getTitleVisibilityState());
        assertTrue(originalProvider.shouldShowShareMenuItem());
        assertTrue(restoredProvider.shouldShowShareMenuItem());
        assertTrue(restoredHolder.mDefaultShareMenuItem);
        assertEquals("https://www.example.com/incognito", restoredProvider.getUrlToLoad());
        assertEquals(
                BrowserServicesIntentDataProvider.IncognitoCctCallerId.READ_LATER,
                restoredProvider.getFeatureIdForMetricsCollection());
        assertEquals(
                new WindowFeatures(5, 10, 200, 300), restoredProvider.getRequestedWindowFeatures());
    }

    @Test
    public void testGsaExperimentIds_TrustedRegularIntent() {
        int[] experimentIds = {101, 202};
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabIntentDataProvider.EXPERIMENT_IDS, experimentIds);
        setIsTrustedCustomTab(intent);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertArrayEquals(experimentIds, dataProvider.getGsaExperimentIds());
    }

    @Test
    public void testGsaExperimentIds_UntrustedIntentIgnored() {
        int[] experimentIds = {101, 202};
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabIntentDataProvider.EXPERIMENT_IDS, experimentIds);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertNull(dataProvider.getGsaExperimentIds());
    }

    @Test
    public void testGsaExperimentIds_TrustedEphemeralIntentIgnored() {
        int[] experimentIds = {101, 202};
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.putExtra(CustomTabIntentDataProvider.EXPERIMENT_IDS, experimentIds);
        intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        setIsTrustedCustomTab(intent);

        CustomTabIntentDataProvider dataProvider =
                new CustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertNull(dataProvider.getGsaExperimentIds());
    }

    @Test
    public void testIncognitoFedCmModal_usesPrimaryOtrProfileAndPersistsFedCmId() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://idp.example/login"));
        IncognitoCustomTabIntentDataProvider.addIncognitoExtrasForChromeFeatures(
                intent, BrowserServicesIntentDataProvider.IncognitoCctCallerId.FEDCM);
        intent.setPackage(mContext.getPackageName());
        intent.putExtra(IntentHandler.EXTRA_FEDCM_ID, 42);
        IntentUtils.addTrustedIntentExtras(intent);

        IncognitoCustomTabIntentDataProvider originalProvider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertEquals(Integer.valueOf(42), originalProvider.getFedCmId());
        assertTrue(originalProvider.usesPrimaryOtrProfile());
        assertEquals(
                BrowserServicesIntentDataProvider.IncognitoCctCallerId.FEDCM,
                originalProvider.getFeatureIdForMetricsCollection());

        Parcel parcel = Parcel.obtain();
        CustomTabIntentDataHolder restoredHolder;
        try {
            originalProvider.getCustomTabIntentDataHolder().writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            restoredHolder = CustomTabIntentDataHolder.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }

        IncognitoCustomTabIntentDataProvider restoredProvider =
                new IncognitoCustomTabIntentDataProvider(
                        new Intent(), mContext, COLOR_SCHEME_LIGHT, restoredHolder);
        assertEquals(Integer.valueOf(42), restoredProvider.getFedCmId());
        assertTrue(restoredProvider.usesPrimaryOtrProfile());
        assertEquals(
                BrowserServicesIntentDataProvider.IncognitoCctCallerId.FEDCM,
                restoredProvider.getFeatureIdForMetricsCollection());
    }

    @Test
    public void testIncognitoFedCmModal_untrustedIntentIgnoresFedCmId() {
        Intent intent = new CustomTabsIntent.Builder().build().intent;
        intent.setData(Uri.parse("https://idp.example/login"));
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        intent.putExtra(IntentHandler.EXTRA_FEDCM_ID, 42);

        IncognitoCustomTabIntentDataProvider provider =
                new IncognitoCustomTabIntentDataProvider(intent, mContext, COLOR_SCHEME_LIGHT);
        assertNull(provider.getFedCmId());
        assertFalse(provider.usesPrimaryOtrProfile());
    }
}
