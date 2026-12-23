// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.multiwindow.MultiWindowUtils.HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION;
import static org.chromium.chrome.browser.multiwindow.MultiWindowUtils.INVALID_TASK_ID;
import static org.chromium.chrome.browser.multiwindow.MultiWindowUtils.PERSISTENT_STATE_ID;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.res.Resources;
import android.os.Build.VERSION_CODES;
import android.os.PersistableBundle;
import android.widget.TextView;
import android.widget.Toast;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowBuild;
import org.robolectric.shadows.ShadowContextImpl;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.SysUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.TestChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils.PersistentStateIdVerification;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.components.browser_ui.util.ConversionUtils;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link MultiWindowUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = 31)
public class MultiWindowUtilsUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public OverrideContextWrapperTestRule mOverrideContextWrapperTestRule =
            new OverrideContextWrapperTestRule();

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private static final int INSTANCE_ID_0 = 0;
    private static final int INSTANCE_ID_1 = 1;
    private static final int INSTANCE_ID_2 = 2;
    private static final int TASK_ID_5 = 5;
    private static final int TASK_ID_6 = 6;
    private static final int TASK_ID_7 = 7;
    private static final String URL_1 = "url1";
    private static final String URL_2 = "url2";
    private static final String URL_3 = "url3";
    private static final GURL NTP_GURL = new GURL(getOriginalNativeNtpUrl());
    private static final GURL TEST_GURL = new GURL("https://youtube.com/");

    private MultiWindowUtils mUtils;
    private boolean mIsInMultiDisplayMode;

    @Mock TabModelSelector mTabModelSelector;
    @Mock TabModelSelectorBase mTabModelSelectorBase;
    @Mock TabModel mNormalTabModel;
    @Mock TabModel mIncognitoTabModel;
    @Mock Tab mTab1;
    @Mock Tab mTab2;
    @Mock Tab mTab3;
    @Mock TabWindowManager mTabWindowManager;

    private SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier;

    @Before
    public void setUp() {
        MultiInstancePersistentStore.resetForTesting();
        MultiInstancePersistentStore.ensureInitialized();
        mTabModelSupplier = ObservableSuppliers.createMonotonic(mNormalTabModel);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        mUtils =
                new MultiWindowUtils() {
                    @Override
                    public boolean isInMultiDisplayMode(Activity activity) {
                        return mIsInMultiDisplayMode;
                    }
                };

        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mTabModelSupplier);

        SysUtils.setAmountOfPhysicalMemoryKbForTesting(
                7000 * ConversionUtils.KILOBYTES_PER_MEGABYTE);
    }

    @After
    public void tearDown() {
        ApplicationStatus.destroyForJUnitTests();
    }

    private TestChromeTabbedActivity addRunningTabbedActivity(int windowId) {
        return (TestChromeTabbedActivity) addActivity(windowId, /* tabbedActivity= */ true);
    }

    private TestChromeTabbedActivity addTabbedActivityWithTabState(
            int windowId, boolean tabModelsInitialized, boolean tabStateInitialized) {
        return addTabbedActivityWithTabState(
                windowId,
                tabModelsInitialized,
                tabModelsInitialized ? mTabModelSelectorBase : null,
                tabStateInitialized);
    }

    private TestChromeTabbedActivity addTabbedActivityWithTabState(
            int windowId,
            boolean tabModelsInitialized,
            TabModelSelectorBase selector,
            boolean tabStateInitialized) {
        TestChromeTabbedActivity activity = addRunningTabbedActivity(windowId);
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        when(orchestrator.areTabModelsInitialized()).thenReturn(tabModelsInitialized);
        when(orchestrator.getTabModelSelector()).thenReturn(selector);
        activity.setTabModelOrchestratorForTesting(orchestrator);
        when(mTabModelSelectorBase.isTabStateInitialized()).thenReturn(tabStateInitialized);
        return activity;
    }

    private Activity addActivity(int windowId, boolean tabbedActivity) {
        Activity activity;
        if (tabbedActivity) {
            TestChromeTabbedActivity cta = createActivity();
            cta.setWindowId(windowId);
            cta.setTaskId(windowId);
            activity = cta;
        } else {
            activity = Robolectric.buildActivity(Activity.class).get();
        }
        when(mTabWindowManager.getIdForWindow(activity)).thenReturn(windowId);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
        return activity;
    }

    private TestChromeTabbedActivity createActivity() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setInitializedForTesting(true);
        return activity;
    }

    @Test
    public void testCreateNewWindowIntent_incognito_addsIncognitoIntentExtra() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Activity activity = createActivity();
        Intent intent =
                MultiWindowUtils.createNewWindowIntent(
                        activity,
                        /* isIncognito= */ true,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        assertNotNull(intent);
        assertTrue(
                intent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW,
                        /* defaultValue= */ false));
    }

    @Test
    public void testCreateNewWindowIntent_notIncognito_skipsIncognitoIntentExtra() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Activity activity = createActivity();
        Intent intent =
                MultiWindowUtils.createNewWindowIntent(
                        activity,
                        /* isIncognito= */ false,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);
        assertNotNull(intent);
        assertFalse(
                intent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW,
                        /* defaultValue= */ true));
    }

    @Test
    @Config(sdk = 32)
    public void testCreateNewWindowIntent_nonMultiWindowMode_opensAdjacently() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Activity activity = createActivity();
        Shadows.shadowOf(activity).setInMultiWindowMode(false);

        Intent intent =
                MultiWindowUtils.createNewWindowIntent(
                        activity,
                        /* isIncognito= */ false,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        assertNotNull(intent);
        assertTrue((intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testCreateNewWindowIntent_multiWindowMode_opensAdjacently() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Activity activity = createActivity();
        Shadows.shadowOf(activity).setInMultiWindowMode(true);

        Intent intent =
                MultiWindowUtils.createNewWindowIntent(
                        activity,
                        /* isIncognito= */ false,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        assertNotNull(intent);
        assertTrue((intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testCreateNewWindowIntent_incognito_throwsException_preApi31() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Activity activity = createActivity();
        assertThrows(
                AssertionError.class,
                () ->
                        MultiWindowUtils.createNewWindowIntent(
                                activity, /* isIncognito= */ true, NewWindowAppSource.MENU));
    }

    @Test
    public void testCreateNewWindowIntent_unsupportedWindowingMode_throwsException_preApi31() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Activity activity = createActivity();
        Shadows.shadowOf(activity).setInMultiWindowMode(false);
        mIsInMultiDisplayMode = false;

        assertThrows(
                AssertionError.class,
                () ->
                        MultiWindowUtils.createNewWindowIntent(
                                activity, /* isIncognito= */ false, NewWindowAppSource.MENU));
    }

    @Test
    public void testCreateNewWindowIntent_multiWindowMode_launchesAdjacently_preApi31() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Activity activity = createActivity();

        // Multi-window mode.
        Shadows.shadowOf(activity).setInMultiWindowMode(true);

        Intent intent =
                MultiWindowUtils.createNewWindowIntent(
                        activity, /* isIncognito= */ false, NewWindowAppSource.MENU);

        assertNotNull(intent);
        assertTrue((intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testGetExtraPreferNewFromIntent_IntentExtraValue() {
        // EXTRA_PREFER_NEW is present and true.
        Intent intent = new Intent();
        intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, true);
        assertTrue(
                "Should be true when EXTRA_PREFER_NEW is true.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));

        // EXTRA_PREFER_NEW is present and false.
        intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false);
        assertFalse(
                "Should be false when EXTRA_PREFER_NEW is false.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));
    }

    @Test
    @Config(sdk = 35)
    public void testGetExtraPreferNewFromIntent_DefaultValue_BelowThresholdSDK() {
        // EXTRA_PREFER_NEW is not present, conditions for preferNew are met but SDK is too low.
        Intent intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertFalse(
                "Should be false when SDK is not high enough.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));
    }

    @Test
    @Config(sdk = 37)
    public void testGetExtraPreferNewFromIntent_UpdatedDefaultValue() {
        // EXTRA_PREFER_NEW is not present, conditions for preferNew are met.
        Intent intent = new Intent();
        intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertTrue(
                "Should be true when conditions are met.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));

        // Test with different conditions not being met.
        // Wrong action.
        intent = new Intent(Intent.ACTION_VIEW);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertFalse(
                "Should be false for wrong action.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));

        // No NEW_TASK flag.
        intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertFalse(
                "Should be false without NEW_TASK.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));

        // No MULTIPLE_TASK flag.
        intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        assertFalse(
                "Should be false without MULTIPLE_TASK.",
                MultiWindowUtils.getExtraPreferNewFromIntent(intent));
    }

    @Test
    public void testCanEnterMultiWindowMode_isAutomotive_returnsFalse() {
        mOverrideContextWrapperTestRule.setIsAutomotive(true);
        assertFalse(MultiWindowUtils.canEnterMultiWindowMode());
    }

    @Test
    @Config(sdk = VERSION_CODES.R)
    public void testCanEnterMultiWindowMode_withCustomOemSupport_returnsTrue() {
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        ShadowBuild.setManufacturer("samsung");
        assertTrue(MultiWindowUtils.canEnterMultiWindowMode());
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    public void testCanEnterMultiWindowMode_withoutAutoSplitSupport_returnsFalse() {
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        assertFalse(MultiWindowUtils.canEnterMultiWindowMode());
    }

    @Test
    @Config(sdk = VERSION_CODES.S_V2)
    public void testCanEnterMultiWindowMode_withAutoSplitSupport_returnsTrue() {
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        assertTrue(MultiWindowUtils.canEnterMultiWindowMode());
    }

    @Test
    public void testIsLinkNavigationToNewWindowSupported_invalidParams() {
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);

        // No support on automotive devices.
        mOverrideContextWrapperTestRule.setIsAutomotive(true);
        assertFalse(MultiWindowUtils.isLinkNavigationToNewWindowSupported());

        // No support when multi-instance Api31 feature is disabled.
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        assertFalse(MultiWindowUtils.isLinkNavigationToNewWindowSupported());

        verify(mockActivityManager, never()).getAppTasks();
    }

    @Test
    public void testIsLinkNavigationToNewWindowSupported_withinInstanceLimit() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 1 active regular window, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_1);

        assertTrue(MultiWindowUtils.isLinkNavigationToNewWindowSupported());
    }

    @Test
    public void testIsLinkNavigationToNewWindowSupported_atInstanceLimit() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(2);
        // Create 1 active regular window, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_1);

        assertFalse(MultiWindowUtils.isLinkNavigationToNewWindowSupported());
    }

    @Test
    public void testIsLinkNavigationToIncognitoWindowSupported_invalidParams() {
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);

        // No support on automotive devices.
        mOverrideContextWrapperTestRule.setIsAutomotive(true);
        assertFalse(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());

        // No support when incognito windowing is disabled.
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        assertFalse(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());

        // No support when multi-instance Api31 feature is disabled.
        mOverrideContextWrapperTestRule.setIsAutomotive(false);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        assertFalse(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());

        verify(mockActivityManager, never()).getAppTasks();
    }

    @Test
    public void testIsLinkNavigationToIncognitoWindowSupported_withinInstanceLimit() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 1 active regular window, 1 inactive regular window, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 1,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_2);

        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
    }

    @Test
    public void
            testIsLinkNavigationToIncognitoWindowSupported_atInstanceLimitWithOtherActiveIncognitoWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 2 active regular windows, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 2,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_2);

        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
    }

    @Test
    public void
            testIsLinkNavigationToIncognitoWindowSupported_atInstanceLimitWithNoOtherActiveIncognitoWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(2);
        // Create 2 active regular windows, and 1 inactive incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 2,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 0,
                /* numInactive= */ 1,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_2);

        assertFalse(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_automotiveDevice() {
        Activity activity = addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ true);
        mOverrideContextWrapperTestRule.setIsAutomotive(true);
        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(activity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_withinInstanceLimit() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Activity activity = addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 1 active regular window, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_1);

        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(activity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_atInstanceLimit_regularWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        Activity activity = addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 2 active regular windows, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 2,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_2);

        assertTrue(mUtils.isLinkNavigationToOtherWindowSupported(activity));
    }

    @Test
    public void
            testIsLinkNavigationToOtherWindowSupported_atInstanceLimit_regularWindow_noOtherWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        Activity activity = addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ true);
        MultiWindowUtils.setMaxInstancesForTesting(2);
        // Create 1 active regular window, and 1 active incognito window.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_1);

        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(activity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_atInstanceLimit_incognitoWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        var activity = addRunningTabbedActivity(/* windowId= */ INSTANCE_ID_0);
        activity.setIsIncognitoWindow(true);
        MultiWindowUtils.setMaxInstancesForTesting(3);
        // Create 1 active regular window, and 2 active incognito windows.
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 2,
                /* numInactive= */ 0,
                SupportedProfileType.OFF_THE_RECORD,
                /* startId= */ INSTANCE_ID_0);
        MultiWindowTestUtils.createInstances(
                /* numActive= */ 1,
                /* numInactive= */ 0,
                SupportedProfileType.REGULAR,
                /* startId= */ INSTANCE_ID_2);

        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(activity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_preApi31_invalidParams() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        ChromeTabbedActivity tabbedActivity = createActivity();

        // No support when not in multi-window or multi-display mode.
        Shadows.shadowOf(tabbedActivity).setInMultiWindowMode(false);
        mIsInMultiDisplayMode = false;
        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(tabbedActivity));

        // No support when other window activity is null.
        Activity nonTabbedActivity = Robolectric.buildActivity(Activity.class).get();
        Shadows.shadowOf(nonTabbedActivity).setInMultiWindowMode(true);
        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(nonTabbedActivity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_preApi31_inMultiWindowMode() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        ChromeTabbedActivity tabbedActivity = createActivity();
        Shadows.shadowOf(tabbedActivity).setInMultiWindowMode(true);
        assertTrue(mUtils.isLinkNavigationToOtherWindowSupported(tabbedActivity));
    }

    @Test
    public void testIsLinkNavigationToOtherWindowSupported_preApi31_inMultiDisplayMode() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        ChromeTabbedActivity tabbedActivity = createActivity();
        Shadows.shadowOf(tabbedActivity).setInMultiWindowMode(false);
        mIsInMultiDisplayMode = true;
        assertTrue(mUtils.isLinkNavigationToOtherWindowSupported(tabbedActivity));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    public void testIsMoveOtherWindowSupported_InstanceSwitcherEnabled_ReturnsTrue() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);

        // Instance with no tabs (ID_1) still counts as long as it is alive.
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 2,
                TASK_ID_5,
                /* profileType= */ SupportedProfileType.MIXED);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 0,
                TASK_ID_6,
                /* profileType= */ SupportedProfileType.MIXED);

        // Mock that the tasks for the 2 active instances are running.
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        assertTrue(
                "Should return true on Android R+ with multiple tabs.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testIsMoveOtherWindowSupported_SingleActiveRegularWindow_ReturnsFalse() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);

        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                /* profileType= */ SupportedProfileType.REGULAR);

        // Mock that the tasks for the active instance is running.
        MultiWindowUtils.setAppTaskIdsForTesting(new HashSet<>(List.of(TASK_ID_5)));

        assertFalse(
                "Should return false since there is only one regular window.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testIsMoveOtherWindowSupported_MultipleActiveRegularWindow_ReturnsTrue() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);

        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                /* profileType= */ SupportedProfileType.REGULAR);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 0,
                TASK_ID_6,
                /* profileType= */ SupportedProfileType.REGULAR);

        // Mock that the tasks for the 2 active instances are running.
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        assertTrue(
                "Should return true since there are multiple regular windows.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testIsMoveOtherWindowSupported_SingleActiveIncognitoWindow_ReturnsFalse() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);

        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 2,
                TASK_ID_5,
                /* profileType= */ SupportedProfileType.OFF_THE_RECORD);

        // Mock that the task for the active instance is running.
        MultiWindowUtils.setAppTaskIdsForTesting(new HashSet<>(List.of(TASK_ID_5)));

        assertFalse(
                "Should return false since there is only one incognito window.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testIsMoveOtherWindowSupported_MultipleActiveIncognitoWindow_ReturnsTrue() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);

        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 2,
                TASK_ID_5,
                /* profileType= */ SupportedProfileType.OFF_THE_RECORD);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 2,
                TASK_ID_6,
                /* profileType= */ SupportedProfileType.OFF_THE_RECORD);

        // Mock that the tasks for the 2 active instances are running.
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        assertTrue(
                "Should return true since there are multiple incognito windows.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void
            testIsMoveOtherWindowSupported_InstanceSwitcherDisabledAndInMultiWindowMode_ReturnsTrue() {
        ChromeTabbedActivity tabbedActivity = createActivity();
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        Shadows.shadowOf(tabbedActivity).setInMultiWindowMode(true);
        assertTrue(
                "Should return true on Android Q with multiple tabs.",
                mUtils.isMoveToOtherWindowSupported(tabbedActivity, mTabModelSelector));
    }

    @Test
    public void testIsMoveOtherWindowSupported_HasOneTab_ReturnsTrue() {
        ChromeTabbedActivity tabbedActivity = createActivity();
        when(mTabModelSelector.getTotalTabCount()).thenReturn(1);
        Shadows.shadowOf(tabbedActivity).setInMultiWindowMode(true);
        assertTrue(
                "Should return true when called for last tab in multi-window mode.",
                mUtils.isMoveToOtherWindowSupported(tabbedActivity, mTabModelSelector));
    }

    @Test
    public void testIsMoveOtherWindowSupported_OnAutomotive_ReturnsFalse() {
        mOverrideContextWrapperTestRule.setIsAutomotive(true);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        assertFalse(
                "Should return false for automotive.",
                mUtils.isMoveToOtherWindowSupported(null, mTabModelSelector));
    }

    @Test
    public void testGetRunningTabbedActivityCount() {
        // Create 1 activity that is not a ChromeTabbedActivity and 2 ChromeTabbedActivity's.
        Activity activity1 =
                addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ false);
        Activity activity2 = addActivity(/* windowId= */ INSTANCE_ID_1, /* tabbedActivity= */ true);
        Activity activity3 = addActivity(/* windowId= */ INSTANCE_ID_2, /* tabbedActivity= */ true);

        // Remove activity2, this will be considered a non-running activity subsequently.
        ApplicationStatus.onStateChangeForTesting(activity2, ActivityState.DESTROYED);

        int runningTabbedActivityCount = MultiWindowUtils.getRunningTabbedActivityCount();
        assertEquals(
                "There should be only 1 running ChromeTabbedActivity.",
                1,
                runningTabbedActivityCount);
    }

    @Test
    public void testGetVisibleTabbedTaskCount() {
        addActivity(/* windowId= */ INSTANCE_ID_0, /* tabbedActivity= */ false);
        TestChromeTabbedActivity activity1 =
                addRunningTabbedActivity(/* windowId= */ INSTANCE_ID_1);
        TestChromeTabbedActivity activity2 =
                addRunningTabbedActivity(/* windowId= */ INSTANCE_ID_2);
        activity1.setSupportedProfileType(SupportedProfileType.REGULAR);
        activity2.setSupportedProfileType(SupportedProfileType.OFF_THE_RECORD);
        ApplicationStatus.onStateChangeForTesting(activity2, ActivityState.PAUSED);

        TestChromeTabbedActivity stoppedActivity =
                addRunningTabbedActivity(/* windowId= */ TASK_ID_5);
        stoppedActivity.setSupportedProfileType(SupportedProfileType.REGULAR);
        ApplicationStatus.onStateChangeForTesting(stoppedActivity, ActivityState.STOPPED);

        assertEquals(
                "Expected 2 visible ChromeTabbedActivity tasks.",
                2,
                MultiWindowUtils.getVisibleTabbedTaskCount());
        assertEquals(
                "Expected 1 visible regular ChromeTabbedActivity task.",
                1,
                MultiWindowUtils.getVisibleTabbedTaskCount(SupportedProfileType.REGULAR));
        assertEquals(
                "Expected 1 visible incognito ChromeTabbedActivity task.",
                1,
                MultiWindowUtils.getVisibleTabbedTaskCount(SupportedProfileType.OFF_THE_RECORD));
        assertEquals(
                "Expected 0 visible mixed ChromeTabbedActivity tasks.",
                0,
                MultiWindowUtils.getVisibleTabbedTaskCount(SupportedProfileType.MIXED));
    }

    @Test
    public void launchIntentInMaybeClosedWindow_NewWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        Intent intent = new Intent();
        ChromeTabbedActivity activity = createActivity();
        MultiWindowUtils.launchIntentInMaybeClosedWindow(activity, intent, INSTANCE_ID_0);
        assertEquals(intent, Shadows.shadowOf(activity).getNextStartedActivity());
        assertEquals(
                INSTANCE_ID_0,
                intent.getIntExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, INVALID_WINDOW_ID));
    }

    @Test
    public void launchIntentInMaybeClosedWindow_ExistingWindow() {
        MultiWindowTestUtils.enableMultiInstance();
        TestChromeTabbedActivity activity1 =
                addRunningTabbedActivity(/* windowId= */ INSTANCE_ID_0);

        Intent intent = new Intent();
        ChromeTabbedActivity activity2 = createActivity();
        MultiWindowUtils.launchIntentInMaybeClosedWindow(activity2, intent, INSTANCE_ID_0);
        assertEquals(intent, activity1.getLastNewIntent());
    }

    @Test
    public void testGetInstanceCount() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        // Create 2 active instances.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);

        // Create 1 inactive instance. This instance is restorable because it has tabs, but it is
        // not active because it does not have a valid task ID.
        writeInstanceInfo(
                INSTANCE_ID_2,
                URL_3,
                /* tabCount= */ 5,
                /* incognitoTabCount= */ 0,
                MultiWindowUtils.INVALID_TASK_ID);

        // Mock that the tasks for the 2 active instances are running.
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        assertEquals(
                "getInstanceCount should only count active instances.",
                2,
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ACTIVE));

        assertEquals(
                "getInstanceCount should count all instances.",
                3,
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ANY));

        // Mark the inactive instance for deletion.
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_2, true);
        assertEquals(
                "getInstanceCount should exclude instances marked for deletion.",
                2,
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ANY));
    }

    @Test
    public void testGetInstanceCount_WithPreFetchedAppTaskIds() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        // Create 2 active instances and 1 inactive instance.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        writeInstanceInfo(
                INSTANCE_ID_2,
                URL_3,
                /* tabCount= */ 5,
                /* incognitoTabCount= */ 0,
                MultiWindowUtils.INVALID_TASK_ID);

        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        // Pre-fetch appTaskIds.
        Set<Integer> appTaskIds = new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6));

        // Verify the overload with pre-fetched appTaskIds matches the no-arg version.
        assertEquals(
                "getInstanceCount overload should match no-arg version for ACTIVE type.",
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ACTIVE),
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ACTIVE, appTaskIds));

        assertEquals(
                "getInstanceCount overload should match no-arg version for ANY type.",
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ANY),
                MultiWindowUtils.getInstanceCount(
                        MultiInstanceManagerApi31.PersistedInstanceType.ANY, appTaskIds));

        MultiWindowUtils.setMaxInstancesForTesting(3);
        assertTrue(MultiWindowUtils.isWithinInstanceLimit(appTaskIds));
        MultiWindowUtils.setMaxInstancesForTesting(2);
        assertFalse(MultiWindowUtils.isWithinInstanceLimit(appTaskIds));
    }

    @Test
    public void testGetPersistedInstanceIds_WithPreFetchedAppTaskIds() {
        MultiWindowTestUtils.enableMultiInstance();

        // Create 2 active instances and 1 inactive instance.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        writeInstanceInfo(
                INSTANCE_ID_2,
                URL_3,
                /* tabCount= */ 5,
                /* incognitoTabCount= */ 0,
                MultiWindowUtils.INVALID_TASK_ID);

        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6)));

        Set<Integer> appTaskIds = new HashSet<>(Arrays.asList(TASK_ID_5, TASK_ID_6));

        // Verify ACTIVE type returns same result with both overloads.
        assertEquals(
                "getPersistedInstanceIds overload should match no-arg version for ACTIVE type.",
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ACTIVE),
                MultiWindowUtils.getPersistedInstanceIds(
                        PersistedInstanceType.ACTIVE, appTaskIds));

        // Verify ANY type returns same result with both overloads.
        assertEquals(
                "getPersistedInstanceIds overload should match no-arg version for ANY type.",
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ANY),
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ANY, appTaskIds));

        // Verify INACTIVE type returns same result with both overloads.
        assertEquals(
                "getPersistedInstanceIds overload should match no-arg version for INACTIVE type.",
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.INACTIVE),
                MultiWindowUtils.getPersistedInstanceIds(
                        PersistedInstanceType.INACTIVE, appTaskIds));
    }

    @Test
    public void testGetPersistedInstanceIds_AnyTypeSkipsIpc() {
        MultiWindowTestUtils.enableMultiInstance();

        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);

        // Do not set appTaskIds for testing - this means getAllAppTaskIds() would return empty set.
        // If getPersistedInstanceIds(ANY) correctly skips the IPC call, it should still return
        // all persisted instance IDs regardless.
        MultiWindowUtils.setAppTaskIdsForTesting(new HashSet<>());

        Set<Integer> ids = MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ANY);
        assertEquals(
                "ANY type should return all persisted IDs without needing appTaskIds.",
                2,
                ids.size());
        assertTrue("Should contain INSTANCE_ID_0.", ids.contains(INSTANCE_ID_0));
        assertTrue("Should contain INSTANCE_ID_1.", ids.contains(INSTANCE_ID_1));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowInstanceSwitcherIph_NonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        MultiWindowTestUtils.enableMultiInstance();

        // 0 instances -> should return false
        assertFalse(MultiWindowUtils.shouldShowInstanceSwitcherIph());

        // 1 instance -> should return false
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        assertFalse(MultiWindowUtils.shouldShowInstanceSwitcherIph());

        // 2 instances -> should return true
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        assertTrue(MultiWindowUtils.shouldShowInstanceSwitcherIph());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowInstanceSwitcherIph_DeprecationEnabled() {
        MultiWindowTestUtils.enableMultiInstance();

        // 2 instances, flag enabled -> should return false.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        assertFalse(MultiWindowUtils.shouldShowInstanceSwitcherIph());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowRecentTabsIph_DeprecationDisabled() {
        MultiWindowTestUtils.enableMultiInstance();

        // Inactive instances present, but flag disabled -> should return false.
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 2,
                INVALID_TASK_ID);
        assertFalse(MultiWindowUtils.shouldShowRecentTabsIph());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowRecentTabsIph_DeprecationEnabled() {
        MultiWindowUtils.setAppTaskIdsForTesting(new HashSet<>());
        MultiWindowTestUtils.enableMultiInstance();

        // 0 inactive instances -> should return false
        assertFalse(MultiWindowUtils.shouldShowRecentTabsIph());

        // 1 active instance (TASK_ID_5 is in appTaskIds, so active) -> should return false
        Set<Integer> appTaskIds = new HashSet<>();
        appTaskIds.add(TASK_ID_5);
        MultiWindowUtils.setAppTaskIdsForTesting(appTaskIds);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        assertFalse(MultiWindowUtils.shouldShowRecentTabsIph());

        // 1 active instance + 1 inactive instance (INVALID_TASK_ID is NOT in appTaskIds, so
        // inactive) -> should return true
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                INVALID_TASK_ID);
        assertTrue(MultiWindowUtils.shouldShowRecentTabsIph());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowManageWindowsMenu_FlagEnabled() {
        MultiWindowTestUtils.enableMultiInstance();

        // 2 instances, flag enabled -> should return false.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        assertFalse(MultiWindowUtils.shouldShowManageWindowsMenu());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShouldShowManageWindowsMenu_FlagDisabled() {
        MultiWindowTestUtils.enableMultiInstance();

        // 2 instances, flag disabled -> should return true.
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_6);
        assertTrue(MultiWindowUtils.shouldShowManageWindowsMenu());
    }

    @Test
    public void getInstanceCount_ExceedsLimit() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        int maxInstances = 3;
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances);

        // Simulate persistence of instance state for max instances = 3.
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(List.of(TASK_ID_5, TASK_ID_6, TASK_ID_7)));
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 2, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_2, /* tabCount= */ 0, /* incognitoTabCount= */ 0, TASK_ID_6);
        writeInstanceInfo(
                INSTANCE_ID_2, URL_3, /* tabCount= */ 6, /* incognitoTabCount= */ 2, TASK_ID_7);

        // Simulate downgrade of instance limit.
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances - 1);

        // Verify instance count.
        assertEquals(3, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
    }

    @Test
    @Config(sdk = 31)
    public void testGetInstanceIdForViewIntent_LessThanMaxInstancesOpen() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);

        int maxInstances = MultiWindowUtils.getMaxInstances();
        // Simulate opening of 1 less than the max number of instances. #writeInstanceInfo will
        // update the access time for IDs 0 -> |maxInstances - 2| in increasing order of recency.
        for (int i = 0; i < maxInstances - 1; i++) {
            addRunningTabbedActivity(i);
            writeInstanceInfo(i, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, i);
        }

        int instanceId = MultiWindowUtils.getInstanceIdForViewIntent();
        assertEquals(
                "The last accessed instance ID should be returned when an existing instance is"
                        + " preferred.",
                maxInstances - 2,
                instanceId);
    }

    @Test
    @Config(sdk = 31)
    public void testGetInstanceIdForViewIntent_MaxInstancesOpen_MaxRunningActivities() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);

        int maxInstances = MultiWindowUtils.getMaxInstances();
        // Simulate opening of max number of instances. #writeInstanceInfo will update the access
        // time for IDs 0 -> |maxInstances - 1| in increasing order of recency.
        for (int i = 0; i < maxInstances; i++) {
            addRunningTabbedActivity(i);
            writeInstanceInfo(i, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, i);
        }

        // Simulate last access of instance ID 0.
        writeInstanceInfo(0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, 0);

        int instanceId = MultiWindowUtils.getInstanceIdForViewIntent();
        assertEquals("The last accessed instance ID should be returned.", 0, instanceId);
    }

    @Test
    @Config(sdk = 31)
    public void testGetInstanceIdForViewIntent_MaxInstancesOpen_LessThanMaxRunningActivities() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);

        int maxInstances = MultiWindowUtils.getMaxInstances();
        // Simulate opening of max number of instances. #writeInstanceInfo will update the access
        // time for IDs 0 -> |maxInstances - 1| in increasing order of recency.
        Activity firstActivity = null;
        for (int i = 0; i < maxInstances; i++) {
            Activity activity = addRunningTabbedActivity(i);
            if (i == 0) {
                firstActivity = activity;
            }
            writeInstanceInfo(i, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, i);
        }

        // Simulate last access of instance ID 0.
        writeInstanceInfo(0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, 0);
        // Simulate destruction of the activity represented by instance ID 0.
        ApplicationStatus.onStateChangeForTesting(firstActivity, ActivityState.DESTROYED);

        int instanceId = MultiWindowUtils.getInstanceIdForViewIntent();
        assertEquals(
                "The instance ID of a running activity that was last accessed should be returned.",
                maxInstances - 1,
                instanceId);
    }

    @Test
    @Config(sdk = 31)
    public void testGetInstanceIdForLinkIntent_OnlyConsidersActiveInstances() {
        MultiWindowTestUtils.enableMultiInstance();
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);

        int maxInstances = MultiWindowUtils.getMaxInstances();
        // Simulate opening of 1 less than the max number of instances. #writeInstanceInfo will
        // update the access time for IDs 0 -> |maxInstances - 2| in increasing order of recency.
        for (int i = 0; i < maxInstances - 1; i++) {
            writeInstanceInfo(i, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, i);
            addRunningTabbedActivity(i);
        }

        // Create inactive instances to exceed max instances.
        writeInstanceInfo(
                maxInstances - 1,
                URL_2,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                MultiWindowUtils.INVALID_TASK_ID);
        writeInstanceInfo(
                maxInstances,
                URL_3,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                MultiWindowUtils.INVALID_TASK_ID);

        // Total instances is maxInstances + 1. Active instances is maxInstances - 1. Returns
        // INVALID_WINDOW_ID to allow for new window creation.
        int instanceId =
                MultiWindowUtils.getInstanceIdForLinkIntent(
                        Robolectric.buildActivity(Activity.class).get());
        assertEquals(
                "Should return INVALID_WINDOW_ID to allow for new window creation.",
                TabWindowManager.INVALID_WINDOW_ID,
                instanceId);
    }

    @Test
    public void testGetTabCountForRelaunchFromSharedPrefs() {
        int windowId1 = 0;
        int windowId2 = 1;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId1);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId2);
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(windowId1, /* tabCount= */ 10);
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(windowId2, /* tabCount= */ 15);
        assertEquals(
                10, MultiWindowUtils.getTabCountForRelaunchFromPersistentStore(windowId1), 0.01);
        assertEquals(
                15, MultiWindowUtils.getTabCountForRelaunchFromPersistentStore(windowId2), 0.01);
    }

    @Test
    public void testRecordTabCountForRelaunchWhenActivityPaused_MultiInstanceApi31Enabled() {
        MultiWindowTestUtils.enableMultiInstance();
        int windowId = 1;
        testRecordTabCountForRelaunchWhenActivityPausedImpl(windowId);
    }

    @Test
    public void testRecordTabCountForRelaunchWhenActivityPaused_MultiInstanceApi31Disabled() {
        testRecordTabCountForRelaunchWhenActivityPausedImpl(/* windowId= */ 0);
    }

    @Test
    public void testGetLastAccessedWindowId() {
        MultiWindowTestUtils.enableMultiInstance();

        final int oldestId = 10;
        final int midId = 20;
        final int newestId = 30;

        writeInstanceInfo(oldestId, URL_1, 3, 0, TASK_ID_5);
        writeInstanceInfo(midId, URL_3, 1, 0, TASK_ID_6);
        writeInstanceInfo(newestId, "", 0, 0, INVALID_TASK_ID);

        Assert.assertEquals(
                "The last accessed window ID should be returned.",
                newestId,
                MultiWindowUtils.getLastAccessedWindowId());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testGetUsableInstanceIdsAndLastAccessedFromCandidateIds() {
        MultiWindowTestUtils.enableMultiInstance();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.REGULAR);
        mFakeTimeTestRule.advanceMillis(1);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                TASK_ID_6,
                SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_1, true);

        Set<Integer> usableIds =
                MultiWindowUtils.getUsableInstanceIds(
                        PersistedInstanceType.ACTIVE | PersistedInstanceType.REGULAR,
                        new MultiWindowUtils.LiveTaskLookup());
        Assert.assertEquals(Set.of(INSTANCE_ID_0), usableIds);
        Assert.assertEquals(INSTANCE_ID_0, MultiWindowUtils.getLastAccessedWindowId(usableIds));
        Assert.assertEquals(
                INVALID_WINDOW_ID,
                MultiWindowUtils.getLastAccessedWindowId(Collections.emptySet()));
    }

    @Test
    public void testGetLastAccessedWindowIdExcludingSelf() {
        MultiWindowTestUtils.enableMultiInstance();
        writeInstanceInfo(INSTANCE_ID_0, URL_1, 3, 0, TASK_ID_5);
        writeInstanceInfo(INSTANCE_ID_1, URL_2, 2, 0, TASK_ID_6);
        writeInstanceInfo(INSTANCE_ID_2, URL_3, 1, 0, INVALID_TASK_ID);

        Assert.assertEquals(
                "The last accessed active window ID excluding the current id should be returned.",
                INSTANCE_ID_1,
                MultiWindowUtils.getLastAccessedWindowIdExcludingSelf(
                        INSTANCE_ID_0, PersistedInstanceType.ACTIVE));
    }

    @Test
    @Config(shadows = {ShadowToast.class})
    public void testShowInstanceCreationLimitToast() {
        MultiWindowUtils.setMaxInstancesForTesting(3);
        Context context = ApplicationProvider.getApplicationContext();
        MultiWindowUtils.showInstanceCreationLimitToast(context);

        Toast toast = ShadowToast.getLatestToast();
        Assert.assertNotNull("Toast should have been shown.", toast);
        TextView textView = (TextView) toast.getView();

        String expectedText =
                context.getString(R.string.multi_instance_creation_limit_message_toast, 3);
        Assert.assertEquals(
                "Toast text should match.", expectedText, textView.getText().toString());
    }

    @Test
    public void testInstanceCreationLimitMessage() {
        MultiWindowUtils.setMaxInstancesForTesting(3);
        MessageDispatcher messageDispatcher = mock(MessageDispatcher.class);
        Context context = ApplicationProvider.getApplicationContext();
        CallbackHelper primaryActionCallbackHelper = new CallbackHelper();
        int primaryActionClickCount = primaryActionCallbackHelper.getCallCount();
        CallbackHelper dismissCallbackHelper = new CallbackHelper();
        int dismissClickCount = dismissCallbackHelper.getCallCount();

        MultiWindowUtils.showInstanceCreationLimitMessage(
                messageDispatcher,
                context,
                primaryActionCallbackHelper::notifyCalled,
                dismissCallbackHelper::notifyCalled);

        ArgumentCaptor<PropertyModel> message = ArgumentCaptor.forClass(PropertyModel.class);
        verify(messageDispatcher).enqueueWindowScopedMessage(message.capture(), eq(false));

        Resources resources = context.getResources();
        Assert.assertEquals(
                "Message identifier should match.",
                MessageIdentifier.MULTI_INSTANCE_CREATION_LIMIT,
                message.getValue().get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        Assert.assertEquals(
                "Message title should match.",
                resources.getString(R.string.multi_instance_creation_limit_message_title, 3),
                message.getValue().get(MessageBannerProperties.TITLE));
        Assert.assertEquals(
                "Message description should match.",
                resources.getString(R.string.multi_instance_creation_limit_message_description),
                message.getValue().get(MessageBannerProperties.DESCRIPTION));
        Assert.assertEquals(
                "Message primary button text should match.",
                resources.getString(R.string.multi_instance_message_button),
                message.getValue().get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));
        Assert.assertEquals(
                "Message icon resource ID should match.",
                R.drawable.ic_chrome,
                message.getValue().get(MessageBannerProperties.ICON_RESOURCE_ID));

        // Simulate and verify primary button click.
        var _ = message.getValue().get(MessageBannerProperties.ON_PRIMARY_ACTION).get();
        assertEquals(
                "Primary action callback was not called.",
                primaryActionClickCount + 1,
                primaryActionCallbackHelper.getCallCount());

        // Simulate and verify dismiss.
        message.getValue()
                .get(MessageBannerProperties.ON_DISMISSED)
                .onResult(DismissReason.GESTURE);
        assertEquals(
                "Dismiss callback was not called.",
                dismissClickCount + 1,
                dismissCallbackHelper.getCallCount());
    }

    @Test
    public void testMaxInstances_DefaultValues() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);

        // Verify default instance limit for low-memory device, using default memory threshold.
        SysUtils.setAmountOfPhysicalMemoryKbForTesting(
                4000 * ConversionUtils.KILOBYTES_PER_MEGABYTE);
        assertEquals(
                "Instance limit on low-memory device is incorrect.",
                5,
                MultiWindowUtils.getMaxInstances());

        // Verify default instance limit for high-memory device, using default memory threshold.
        SysUtils.setAmountOfPhysicalMemoryKbForTesting(
                7000 * ConversionUtils.KILOBYTES_PER_MEGABYTE);
        assertEquals(
                "Instance limit on high-memory device is incorrect.",
                20,
                MultiWindowUtils.getMaxInstances());
    }

    @Test
    public void testMaxInstances_DesktopDevice() {
        mOverrideContextWrapperTestRule.setIsDesktop(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        assertEquals(
                "Instance limit on desktop device is incorrect.",
                1000,
                MultiWindowUtils.getMaxInstances());
    }

    @Test
    public void testVerifyLatestPersistentStateId_InvalidWindowId() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.NO_PERSISTENT_STATE_NOR_ID);
        MultiWindowUtils.verifyLatestPersistentStateId(TabWindowManager.INVALID_WINDOW_ID, null);
        watcher.assertExpected();
    }

    @Test
    public void testVerifyLatestPersistentStateId_NoPersistentStateNorId() {
        int windowId = INSTANCE_ID_0;
        // Ensure no id is stored.
        ChromeMultiInstancePersistentStore.deleteInstanceState(windowId);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.NO_PERSISTENT_STATE_NOR_ID);
        MultiWindowUtils.verifyLatestPersistentStateId(windowId, null);
        watcher.assertExpected();
    }

    @Test
    public void testVerifyLatestPersistentStateId_MissingPersistentState() {
        int windowId = INSTANCE_ID_0;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId);
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(windowId, 123);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.MISSING_PERSISTENT_STATE);
        MultiWindowUtils.verifyLatestPersistentStateId(windowId, null);
        watcher.assertExpected();
    }

    @Test
    public void testVerifyLatestPersistentStateId_MissingPersistentStateId() {
        int windowId = INSTANCE_ID_0;
        ChromeMultiInstancePersistentStore.deleteInstanceState(windowId);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.MISSING_PERSISTENT_STATE_ID);
        MultiWindowUtils.verifyLatestPersistentStateId(windowId, new PersistableBundle());
        watcher.assertExpected();
    }

    @Test
    public void testVerifyLatestPersistentStateId_Match() {
        int windowId = INSTANCE_ID_0;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId);
        PersistableBundle bundle = new PersistableBundle();
        int persistentStateId = bundle.hashCode();
        bundle.putInt(PERSISTENT_STATE_ID, persistentStateId);
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(
                windowId, persistentStateId);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.PERSISTENT_STATE_MATCH);
        MultiWindowUtils.verifyLatestPersistentStateId(windowId, bundle);
        watcher.assertExpected();
    }

    @Test
    public void testVerifyLatestPersistentStateId_Mismatch() {
        int windowId = INSTANCE_ID_0;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId);
        PersistableBundle bundle = new PersistableBundle();
        int persistentStateId = bundle.hashCode();
        bundle.putInt(PERSISTENT_STATE_ID, persistentStateId + 1);
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(
                windowId, persistentStateId);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_PERSISTENT_STATE_ID_VERIFICATION,
                        PersistentStateIdVerification.PERSISTENT_STATE_MISMATCH);
        MultiWindowUtils.verifyLatestPersistentStateId(windowId, bundle);
        watcher.assertExpected();
    }

    @Test
    public void testGetForegroundWindowActivity() {
        // Create running tabbed activities. A larger instance id is for an instance with a more
        // recent lastAccessedTime.
        ChromeTabbedActivity activity0 = addRunningTabbedActivity(INSTANCE_ID_0);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, INSTANCE_ID_0);
        ChromeTabbedActivity activity1 = addRunningTabbedActivity(INSTANCE_ID_1);
        writeInstanceInfo(
                INSTANCE_ID_1, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, INSTANCE_ID_1);
        ChromeTabbedActivity activity2 = addRunningTabbedActivity(INSTANCE_ID_2);
        writeInstanceInfo(
                INSTANCE_ID_2, URL_1, /* tabCount= */ 3, /* incognitoTabCount= */ 0, INSTANCE_ID_2);

        assertEquals(
                "Expected activity with more recent lastAccessedTime.",
                activity2,
                MultiWindowUtils.getForegroundWindowActivity(activity0));
    }

    @Test
    public void testIsOnStartupWindowPolicySupported_Desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertTrue(MultiWindowUtils.isOnStartupWindowPolicySupported());
    }

    @Test
    public void testIsOnStartupWindowPolicySupported_NonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        assertFalse(MultiWindowUtils.isOnStartupWindowPolicySupported());
    }

    @Test
    public void testFinishPersistedAppTask_FinishesStaleTaskWhenNoActivity() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_5);
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INSTANCE_ID_0);

        verify(appTask).finishAndRemoveTask();
        assertEquals(INVALID_TASK_ID, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));
    }

    @Test
    public void testFinishPersistedAppTask_SkipsWhenActivityAlive() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_5);
        addRunningTabbedActivity(INSTANCE_ID_0);
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INSTANCE_ID_0);

        verify(appTask, never()).finishAndRemoveTask();
        assertEquals(TASK_ID_5, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));
    }

    @Test
    public void testFinishPersistedAppTask_SkipsWhenTaskNotActive() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_5);
        MultiWindowUtils.setAppTaskIdsForTesting(Collections.emptySet());
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INSTANCE_ID_0);

        verify(appTask, never()).finishAndRemoveTask();
        assertEquals(TASK_ID_5, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));
    }

    @Test
    public void testFinishPersistedAppTask_SkipsWhenCallerOwnsTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_5);
        TestChromeTabbedActivity caller = createActivity();
        caller.setWindowId(TASK_ID_5);
        caller.setTaskId(TASK_ID_5);
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        MultiWindowUtils.finishPersistedAppTask(caller, INSTANCE_ID_0);
        MultiWindowUtils.finishPersistedAppTask(new ContextWrapper(caller), INSTANCE_ID_0);

        verify(appTask, never()).finishAndRemoveTask();
        assertEquals(TASK_ID_5, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));
    }

    @Test
    public void testFinishPersistedAppTask_SkipsWhenDisabledOrInvalidIds() {
        writeInstanceInfo(
                INSTANCE_ID_0, URL_1, /* tabCount= */ 1, /* incognitoTabCount= */ 0, TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                INVALID_TASK_ID);
        AppTask appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INSTANCE_ID_0);

        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INVALID_WINDOW_ID);
        MultiWindowUtils.finishPersistedAppTask(
                ApplicationProvider.getApplicationContext(), INSTANCE_ID_1);

        verify(appTask, never()).finishAndRemoveTask();
    }

    @Test
    public void testGetAllAppTaskInfos_usesCachedTaskIdFromApplicationStatus() {
        // Set up a running tabbed activity and reset the Activity#getTaskId() call counter after
        // ApplicationStatus caches its task ID during registration.
        TestChromeTabbedActivity activity = addRunningTabbedActivity(TASK_ID_5);
        activity.resetTaskIdCallCount();

        // Verify repeated UI-thread lookups return the task using ApplicationStatus's cached ID
        // without invoking Activity#getTaskId().
        assertTrue(
                MultiWindowUtils.getAllAppTaskInfos(ApplicationProvider.getApplicationContext())
                        .containsKey(TASK_ID_5));
        assertTrue(
                MultiWindowUtils.getAllAppTaskInfos(ApplicationProvider.getApplicationContext())
                        .containsKey(TASK_ID_5));
        assertEquals(0, activity.getTaskIdCallCount());
    }

    @Test
    public void testGetAllAppTaskInfos_offUiThreadFallsBackToActivityGetTaskId() throws Exception {
        // Set up a running tabbed activity with an empty Recents list and reset the
        // Activity#getTaskId() call counter after registration.
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);
        TestChromeTabbedActivity activity = addRunningTabbedActivity(TASK_ID_5);
        activity.resetTaskIdCallCount();

        // Run getAllAppTaskInfos() on a background thread.
        Context context = ApplicationProvider.getApplicationContext();
        AtomicBoolean containsTask = new AtomicBoolean();
        AtomicReference<Throwable> failure = new AtomicReference<>();
        Thread backgroundThread =
                new Thread(
                        () -> {
                            try {
                                containsTask.set(
                                        MultiWindowUtils.getAllAppTaskInfos(context)
                                                .containsKey(TASK_ID_5));
                            } catch (Throwable t) {
                                failure.set(t);
                            }
                        });
        backgroundThread.start();
        backgroundThread.join();

        // Verify the off-UI-thread lookup succeeds by falling back to Activity#getTaskId().
        assertNull(failure.get());
        assertTrue(containsTask.get());
        assertEquals(1, activity.getTaskIdCallCount());
    }

    @Test
    public void testAppTaskMaps_excludeInvalidTaskId() {
        // Set up Recents with one live AppTask and one AppTask reporting INVALID_TASK_ID.
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);
        AppTask liveAppTask = mock(AppTask.class);
        RecentTaskInfo liveInfo = new RecentTaskInfo();
        liveInfo.taskId = TASK_ID_6;
        AppTask invalidAppTask = mock(AppTask.class);
        RecentTaskInfo invalidInfo = new RecentTaskInfo();
        invalidInfo.taskId = INVALID_TASK_ID;
        when(mockActivityManager.getAppTasks()).thenReturn(List.of(liveAppTask, invalidAppTask));
        AndroidTaskUtils.setTaskInfosForTesting(
                Map.of(liveAppTask, liveInfo, invalidAppTask, invalidInfo));

        // Verify getAllAppTaskInfos() includes only the valid task ID.
        Context context = ApplicationProvider.getApplicationContext();
        var taskInfos = MultiWindowUtils.getAllAppTaskInfos(context);
        assertTrue(taskInfos.containsKey(TASK_ID_6));
        assertFalse(taskInfos.containsKey(INVALID_TASK_ID));

        // Verify getAppTasksById() includes only the valid task ID.
        var appTasksById = MultiWindowUtils.getAppTasksById(context);
        assertEquals(liveAppTask, appTasksById.get(TASK_ID_6));
        assertFalse(appTasksById.containsKey(INVALID_TASK_ID));
    }

    @Test
    public void testIsLinkNavigation_avoidsUnnecessaryGetAppTasks() {
        MultiWindowTestUtils.enableMultiInstance();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(2);
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);

        // Below active limit (1 running + 1 closed window).
        TestChromeTabbedActivity firstActivity = addRunningTabbedActivity(TASK_ID_5);
        writePersistedInstance(INSTANCE_ID_0, 2, TASK_ID_5, SupportedProfileType.REGULAR);
        writePersistedInstance(INSTANCE_ID_1, 2, INVALID_TASK_ID, SupportedProfileType.REGULAR);
        assertTrue(MultiWindowUtils.isLinkNavigationToNewWindowSupported());
        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(firstActivity));

        // At limit with 2 running regular windows, then 1 regular + 1 incognito window.
        TestChromeTabbedActivity secondActivity = addRunningTabbedActivity(TASK_ID_6);
        writePersistedInstance(INSTANCE_ID_1, 2, TASK_ID_6, SupportedProfileType.REGULAR);
        assertFalse(MultiWindowUtils.isLinkNavigationToNewWindowSupported());
        assertFalse(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
        assertTrue(mUtils.isLinkNavigationToOtherWindowSupported(firstActivity));

        writePersistedInstance(INSTANCE_ID_1, 0, TASK_ID_6, SupportedProfileType.OFF_THE_RECORD);
        assertFalse(MultiWindowUtils.isLinkNavigationToNewWindowSupported());
        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
        verify(mockActivityManager, never()).getAppTasks();

        // At limit with a non-running Recents task: incognito source returns early without
        // getAppTasks(), while fallback queries getAppTasks() once per link-navigation check.
        secondActivity.setIsIncognitoWindow(true);
        secondActivity.finish();
        setRecentsTaskForTesting(mockActivityManager, TASK_ID_6);
        assertFalse(mUtils.isLinkNavigationToOtherWindowSupported(secondActivity));
        verify(mockActivityManager, never()).getAppTasks();

        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
        verify(mockActivityManager, times(1)).getAppTasks();

        // Rewrite INSTANCE_ID_1 to REGULAR in Recents so firstActivity has another active regular
        // window and must share one getAppTasks() lookup across limit and profile checks.
        writePersistedInstance(INSTANCE_ID_1, 2, TASK_ID_6, SupportedProfileType.REGULAR);
        assertTrue(mUtils.isLinkNavigationToOtherWindowSupported(firstActivity));
        verify(mockActivityManager, times(2)).getAppTasks();

        // With a running incognito window and a non-running regular Recents task, incognito link
        // navigation short-circuits without calling getAppTasks().
        writePersistedInstance(INSTANCE_ID_0, 0, TASK_ID_5, SupportedProfileType.OFF_THE_RECORD);
        assertTrue(MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported());
        verify(mockActivityManager, times(2)).getAppTasks();
    }

    @Test
    public void testGetInstanceCount_skipsGetAppTasksWhenResolvedWithoutRecents() {
        MultiWindowTestUtils.enableMultiInstance();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);

        // Empty store.
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE));
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ACTIVE));
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Running tabbed activity (plus an INVALID_TASK_ID activity that must be ignored),
        // deleted instance with a non-running task ID, and zero-normal-tab closed instance.
        addRunningTabbedActivity(TASK_ID_5);
        addRunningTabbedActivity(INVALID_TASK_ID);
        writePersistedInstance(INSTANCE_ID_0, 3, TASK_ID_5, SupportedProfileType.REGULAR);
        writePersistedInstance(INSTANCE_ID_1, 2, TASK_ID_7, SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_1, true);
        writePersistedInstance(
                INSTANCE_ID_2, 0, INVALID_TASK_ID, SupportedProfileType.OFF_THE_RECORD);
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE));
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ACTIVE));
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Closed REGULAR instance resolves INACTIVE and ANY without Recents.
        writePersistedInstance(INSTANCE_ID_2, 2, INVALID_TASK_ID, SupportedProfileType.REGULAR);
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE));
        assertEquals(2, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Non-running valid task ID still resolves ANY (with normal tabs), INACTIVE (0 tabs),
        // and opposite-profile queries without Recents.
        writePersistedInstance(INSTANCE_ID_2, 2, TASK_ID_6, SupportedProfileType.REGULAR);
        assertEquals(2, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        assertEquals(
                0,
                MultiWindowUtils.getInstanceCount(
                        PersistedInstanceType.ACTIVE | PersistedInstanceType.OFF_THE_RECORD));

        writePersistedInstance(INSTANCE_ID_2, 0, TASK_ID_6, SupportedProfileType.OFF_THE_RECORD);
        assertEquals(0, MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE));
        assertEquals(
                1,
                MultiWindowUtils.getInstanceCount(
                        PersistedInstanceType.ACTIVE | PersistedInstanceType.REGULAR));

        verify(mockActivityManager, never()).getAppTasks();
    }

    @Test
    public void testGetInstanceCount_queriesGetAppTasksWhenRecentsCanChangeCount() {
        MultiWindowTestUtils.enableMultiInstance();
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);
        setRecentsTaskForTesting(mockActivityManager, TASK_ID_6);

        // TASK_ID_6 is live only in Recents: it decides ACTIVE, ANY without normal tabs, and
        // INACTIVE with normal tabs.
        writePersistedInstance(INSTANCE_ID_0, 0, TASK_ID_6, SupportedProfileType.UNSET);
        writePersistedInstance(INSTANCE_ID_1, 1, INVALID_TASK_ID, SupportedProfileType.UNSET);
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ACTIVE));
        assertEquals(2, MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        writePersistedInstance(INSTANCE_ID_0, 2, TASK_ID_6, SupportedProfileType.UNSET);
        assertEquals(1, MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE));
        verify(mockActivityManager, times(3)).getAppTasks();
    }

    @Test
    public void testGetPersistedInstanceIds_avoidsUnnecessaryGetAppTasks() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        setActivityManagerForTesting(mockActivityManager);

        // Running tabbed activity and closed instance resolve ACTIVE and INACTIVE without Recents.
        addRunningTabbedActivity(TASK_ID_5);
        writePersistedInstance(INSTANCE_ID_0, 2, TASK_ID_5, SupportedProfileType.REGULAR);
        writePersistedInstance(INSTANCE_ID_1, 2, INVALID_TASK_ID, SupportedProfileType.REGULAR);
        assertEquals(
                Set.of(INSTANCE_ID_0),
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ACTIVE));
        assertEquals(
                Set.of(INSTANCE_ID_1),
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.INACTIVE));
        verify(mockActivityManager, never()).getAppTasks();

        // Profile-only query skips Recents even with non-running task IDs; ACTIVE queries
        // getAppTasks() once and caches it across multiple non-running task IDs (TASK_ID_6 live
        // in Recents, TASK_ID_7 stale).
        setRecentsTaskForTesting(mockActivityManager, TASK_ID_6);
        writePersistedInstance(INSTANCE_ID_1, 2, TASK_ID_6, SupportedProfileType.REGULAR);
        writePersistedInstance(INSTANCE_ID_2, 2, TASK_ID_7, SupportedProfileType.OFF_THE_RECORD);
        assertEquals(
                Set.of(INSTANCE_ID_0, INSTANCE_ID_1),
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.REGULAR));
        verify(mockActivityManager, never()).getAppTasks();

        assertEquals(
                Set.of(INSTANCE_ID_0, INSTANCE_ID_1),
                MultiWindowUtils.getPersistedInstanceIds(PersistedInstanceType.ACTIVE));
        verify(mockActivityManager, times(1)).getAppTasks();
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_noTasks() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks();
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_onlyRunningTasks() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ true, /* tabStateInitialized= */ true);
        setRecentTabbedTasks(TASK_ID_5);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveTaskWithUninitializedTabModels() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a ChromeTabbedActivity mid-startup that has not yet created its tab models.
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ false, /* tabStateInitialized= */ false);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveTaskWithInitializedTabModelsButNoSelector() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a ChromeTabbedActivity whose createTabModels() failed at the window limit: tab
        // models are marked initialized with a null selector while it awaits async destruction.
        addTabbedActivityWithTabState(
                TASK_ID_5,
                /* tabModelsInitialized= */ true,
                /* selector= */ null,
                /* tabStateInitialized= */ false);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_checksEveryInstanceMappedToTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        // Stale data maps two instances to the same unloaded task; only the second one may hold
        // incognito tabs.
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.REGULAR);
        writeInstanceInfo(
                INSTANCE_ID_1,
                URL_2,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveTaskWithUninitializedTabState() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a ChromeTabbedActivity whose persisted incognito tabs are still being restored.
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ true, /* tabStateInitialized= */ false);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));

        // Once tab state is restored, the live IncognitoTabHost covers the task.
        when(mTabModelSelectorBase.isTabStateInitialized()).thenReturn(true);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveTaskWithUninitializedTabStateNoIncognito() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ true, /* tabStateInitialized= */ false);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveUninitializedTaskNotInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a ChromeTabbedActivity just launched into split-screen that getAppTasks() omits.
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ true, /* tabStateInitialized= */ false);
        setRecentTabbedTasks();
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));

        // Once tab state is restored, the live IncognitoTabHost covers the task.
        when(mTabModelSelectorBase.isTabStateInitialized()).thenReturn(true);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_liveUninitializedUnmappedTaskNotInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a new window that has not persisted its instance-task mapping yet.
        addTabbedActivityWithTabState(
                TASK_ID_5, /* tabModelsInitialized= */ false, /* tabStateInitialized= */ false);
        setRecentTabbedTasks();
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_finishingUninitializedTaskNotInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        TestChromeTabbedActivity activity =
                addTabbedActivityWithTabState(
                        TASK_ID_5,
                        /* tabModelsInitialized= */ true,
                        /* tabStateInitialized= */ false);
        activity.finish();
        setRecentTabbedTasks();
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_onlyNonTabbedActivityRunningInTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. Settings left on top of a task whose ChromeTabbedActivity was reclaimed.
        Activity nonTabbedActivity =
                new Activity() {
                    @Override
                    public int getTaskId() {
                        return TASK_ID_5;
                    }
                };
        ApplicationStatus.onStateChangeForTesting(nonTabbedActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(nonTabbedActivity, ActivityState.RESUMED);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedWithIncognitoTabs() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 2,
                /* incognitoTabCount= */ 1,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedOtrZeroTabs() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.OFF_THE_RECORD);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedMixedZeroTabs() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedUninitializedOtr() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfoWithoutTabCount(
                INSTANCE_ID_0, TASK_ID_5, SupportedProfileType.OFF_THE_RECORD);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedUninitializedMixed() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfoWithoutTabCount(INSTANCE_ID_0, TASK_ID_5, SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedUninitializedRegular() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfoWithoutTabCount(INSTANCE_ID_0, TASK_ID_5, SupportedProfileType.REGULAR);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unmappedUnloadedTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_invalidTaskIdFailsSafe() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(INVALID_TASK_ID);
        // An inactive regular instance without a task ID must not be matched to the task.
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 1,
                /* incognitoTabCount= */ 0,
                INVALID_TASK_ID,
                SupportedProfileType.REGULAR);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_closedTaskLingeringInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a prior window closed back-to-back whose task has not yet left Recents.
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfoWithoutTabCount(INSTANCE_ID_0, TASK_ID_5, SupportedProfileType.MIXED);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of(TASK_ID_5)));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_closedUnmappedTaskLingeringInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // E.g. a regular window whose persisted task ID was cleared by closeWindow().
        setRecentTabbedTasks(TASK_ID_5);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of(TASK_ID_5)));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_preApi31ClosedTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        setRecentTabbedTasks(TASK_ID_5);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of(TASK_ID_5)));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedRegularOnlyTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 0,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.REGULAR);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_unloadedMixedOnlyNormalTabs() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertFalse(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_preApi31UnloadedTask() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        setRecentTabbedTasks(TASK_ID_5);
        writeInstanceInfo(
                INSTANCE_ID_0,
                URL_1,
                /* tabCount= */ 3,
                /* incognitoTabCount= */ 0,
                TASK_ID_5,
                SupportedProfileType.MIXED);
        assertTrue(mayHaveUnloadedIncognitoTabs(Set.of()));
    }

    @Test
    public void testGetRecentTabbedTaskIds_keepsInvalidTaskId() {
        setRecentTabbedTasks(TASK_ID_5, INVALID_TASK_ID);
        assertEquals(
                Set.of(TASK_ID_5, INVALID_TASK_ID),
                MultiWindowUtils.getRecentTabbedTaskIds(
                        ApplicationProvider.getApplicationContext()));
    }

    private static boolean mayHaveUnloadedIncognitoTabs(Set<Integer> closedTabbedTaskIds) {
        return MultiWindowUtils.mayHaveUnloadedIncognitoTabs(
                MultiWindowUtils.getRecentTabbedTaskIds(
                        ApplicationProvider.getApplicationContext()),
                closedTabbedTaskIds);
    }

    private static void writeInstanceInfoWithoutTabCount(
            int instanceId, int taskId, @SupportedProfileType int profileType) {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
        ChromeMultiInstancePersistentStore.writeTaskId(instanceId, taskId);
        ChromeMultiInstancePersistentStore.writeProfileType(instanceId, profileType);
    }

    private static void setRecentTabbedTasks(int... taskIds) {
        Context context = ApplicationProvider.getApplicationContext();
        List<AppTask> appTasks = new ArrayList<>();
        for (int taskId : taskIds) {
            RecentTaskInfo info = new RecentTaskInfo();
            info.taskId = taskId;
            // Background-reclaimed tasks have id == -1 while preserving taskId.
            info.id = INVALID_TASK_ID;
            info.baseIntent =
                    new Intent()
                            .setComponent(
                                    new ComponentName(
                                            context, ChromeTabbedActivity.class.getName()));
            AppTask appTask = mock(AppTask.class);
            when(appTask.getTaskInfo()).thenReturn(info);
            appTasks.add(appTask);
        }
        ActivityManager activityManager =
                (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        Shadows.shadowOf(activityManager).setAppTasks(appTasks);
    }

    private void testRecordTabCountForRelaunchWhenActivityPausedImpl(int windowId) {
        List<TabModel> models = Arrays.asList(mNormalTabModel, mIncognitoTabModel);
        when(mTabModelSelector.getModels()).thenReturn(models);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(windowId);

        // Test if recordTabCountForRelaunchWhenActivityPaused() returns the correct value for
        // standard tabs.
        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(mTab1);
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(mTab2);
        when(mTab1.isNativePage()).thenReturn(false);
        when(mTab1.getUrl()).thenReturn(TEST_GURL);
        when(mTab2.isNativePage()).thenReturn(false);
        when(mTab2.getUrl()).thenReturn(TEST_GURL);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(mTab1, mTab2).iterator());
        MultiWindowUtils.recordTabCountForRelaunchWhenActivityPaused(
                mTabModelSelector, windowId, /* isRecreating= */ false);
        Assert.assertEquals(
                /* expected= */ 2,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(windowId));

        // Test the case of adding a non-NTP tab to the tab model.
        when(mNormalTabModel.getCount()).thenReturn(3);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(mTab1, mTab2, mTab3).iterator());
        when(mNormalTabModel.getTabAtChecked(2)).thenReturn(mTab3);
        when(mTab3.isNativePage()).thenReturn(false);
        when(mTab3.getUrl()).thenReturn(TEST_GURL);
        MultiWindowUtils.recordTabCountForRelaunchWhenActivityPaused(
                mTabModelSelector, windowId, /* isRecreating= */ false);
        Assert.assertEquals(
                /* expected= */ 3,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(windowId));

        // Test the case of adding a NTP tab to the tab model.
        when(mTab3.isNativePage()).thenReturn(true);
        when(mTab3.getUrl()).thenReturn(NTP_GURL);
        MultiWindowUtils.recordTabCountForRelaunchWhenActivityPaused(
                mTabModelSelector, windowId, /* isRecreating= */ false);
        Assert.assertEquals(
                /* expected= */ 2,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(windowId));

        // Test the case of adding a NTP tab to the tab model when the activity is recreating.
        when(mTab3.isNativePage()).thenReturn(true);
        when(mTab3.getUrl()).thenReturn(NTP_GURL);
        MultiWindowUtils.recordTabCountForRelaunchWhenActivityPaused(
                mTabModelSelector, windowId, /* isRecreating= */ true);
        Assert.assertEquals(
                /* expected= */ 3,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(windowId));
    }

    private static void setActivityManagerForTesting(ActivityManager activityManager) {
        ShadowContextImpl shadowAppContext =
                Shadow.extract(RuntimeEnvironment.getApplication().getBaseContext());
        Object originalActivityManager =
                RuntimeEnvironment.getApplication().getSystemService(Context.ACTIVITY_SERVICE);
        shadowAppContext.setSystemService(Context.ACTIVITY_SERVICE, activityManager);
        ResettersForTesting.register(
                () ->
                        shadowAppContext.setSystemService(
                                Context.ACTIVITY_SERVICE, originalActivityManager));
    }

    private static void setRecentsTaskForTesting(ActivityManager mockActivityManager, int taskId) {
        AppTask liveAppTask = mock(AppTask.class);
        RecentTaskInfo liveInfo = new RecentTaskInfo();
        liveInfo.taskId = taskId;
        when(mockActivityManager.getAppTasks()).thenReturn(List.of(liveAppTask));
        AndroidTaskUtils.setTaskInfosForTesting(Map.of(liveAppTask, liveInfo));
    }

    // Unlike writeInstanceInfo(), intentionally skips addAppTaskIdForTesting() so LiveTaskLookup
    // uses its lazy running-task fast path.
    private void writePersistedInstance(
            int instanceId, int tabCount, int taskId, @SupportedProfileType int profileType) {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(instanceId, URL_1);
        int incognitoTabCount = profileType == SupportedProfileType.OFF_THE_RECORD ? 2 : 0;
        ChromeMultiInstancePersistentStore.writeTabCount(instanceId, tabCount, incognitoTabCount);
        ChromeMultiInstancePersistentStore.writeTaskId(instanceId, taskId);
        ChromeMultiInstancePersistentStore.writeProfileType(instanceId, profileType);
    }

    private void writeInstanceInfo(
            int instanceId,
            String url,
            int tabCount,
            int incognitoTabCount,
            int taskId,
            @SupportedProfileType int profileType) {
        // Advance the timestamp for each instance to update its last-accessed time, so the instance
        // list is in chronological order.
        mFakeTimeTestRule.advanceMillis(1);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(instanceId, url);
        ChromeMultiInstancePersistentStore.writeTabCount(instanceId, tabCount, incognitoTabCount);
        ChromeMultiInstancePersistentStore.writeTaskId(instanceId, taskId);
        if (taskId != -1) MultiWindowUtils.addAppTaskIdForTesting(taskId);
        ChromeMultiInstancePersistentStore.writeProfileType(instanceId, profileType);
    }

    private void writeInstanceInfo(
            int instanceId, String url, int tabCount, int incognitoTabCount, int taskId) {
        writeInstanceInfo(
                instanceId, url, tabCount, incognitoTabCount, taskId, SupportedProfileType.MIXED);
    }
}
