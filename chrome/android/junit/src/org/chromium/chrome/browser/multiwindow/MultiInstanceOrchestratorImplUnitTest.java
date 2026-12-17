// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowContextImpl;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.IntentUtils;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.TestChromeTabbedActivity;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTabsTask;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.SessionStartupPolicy;
import org.chromium.chrome.browser.multiwindow.MultiWindowMetricsUtils.MoveToWindowResult;
import org.chromium.chrome.browser.multiwindow.TabbedStartupWindowPolicyDelegate.StartupMode;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.profiles.TestProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Base64;
import java.util.List;

/** Unit tests for {@link MultiInstanceOrchestratorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = 31)
@EnableFeatures({
    ChromeFeatureList.SESSION_RESTORE_AFTER_CRASH,
    ChromeFeatureList.INCOGNITO_AS_WINDOW_FULL_SCREEN
})
public class MultiInstanceOrchestratorImplUnitTest {
    private static final int SOURCE_WINDOW_ID = 0;
    private static final int DEST_WINDOW_ID = 1;
    private static final int NONEXISTENT_INSTANCE_ID = 14;
    private static final int PARENT_TAB_ID_1 = 1;
    private static final String MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX =
            "Android.MultiWindowMode.MoveToWindow.Result";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private ActivityManager mActivityManager;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsJniMock;
    @Mock private MultiInstanceManagerApi31 mMultiInstanceManager1;
    @Mock private MultiInstanceManagerApi31 mMultiInstanceManager2;
    @Mock private TabReparentingDelegate mTabReparentingDelegate;
    @Mock private TabbedCrashRecoveryDelegate mTabbedCrashRecoveryDelegate;
    @Mock private TabbedStartupWindowPolicyDelegate mTabbedStartupWindowPolicyDelegate;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private TabModel mTabModel;
    @Mock private TabModelSelector mTabModelSelector1;

    @Spy private MultiWindowUtils mMultiWindowUtils;

    private Activity mActivity;
    private TestChromeTabbedActivity mTabbedActivity1;
    private TestChromeTabbedActivity mTabbedActivity2;
    private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    private TabGroupMetadata mTabGroupMetadata;
    private LoadUrlParams mUrlParams;
    private UserActionTester mUserActionTester;

    @Before
    public void setup() {
        mUserActionTester = new UserActionTester();
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowUtils.setInstanceForTesting(mMultiWindowUtils);
        MultiInstanceOrchestratorImpl.setTabReparentingDelegateForTesting(mTabReparentingDelegate);
        TabbedCrashRecoveryDelegate.setInstanceForTesting(mTabbedCrashRecoveryDelegate);
        TabbedStartupWindowPolicyDelegate.setInstanceForTesting(mTabbedStartupWindowPolicyDelegate);
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mTabbedActivity1 = Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        mTabbedActivity1.setInitializedForTesting(true);
        mTabbedActivity1.setTabModelSelector(mTabModelSelector1);
        mTabbedActivity2 = Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        mTabbedActivity2.setInitializedForTesting(true);
        mMultiInstanceOrchestrator = MultiInstanceOrchestratorImpl.getInstance();
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity2, mMultiInstanceManager2);
        when(mMultiInstanceManager1.getCurrentInstanceId()).thenReturn(SOURCE_WINDOW_ID);
        when(mMultiInstanceManager2.getCurrentInstanceId()).thenReturn(DEST_WINDOW_ID);
        createActiveInstances(
                /* count= */ 2, SupportedProfileType.MIXED, /* startId= */ SOURCE_WINDOW_ID);

        setupActivityForTab(mTab1, mTabbedActivity1);
        setupActivityForTab(mTab2, mTabbedActivity2);
        when(mTab1.getParentId()).thenReturn(PARENT_TAB_ID_1);

        mUrlParams = new LoadUrlParams(JUnitTestGURLs.EXAMPLE_URL);
        setupTabGroupMetadata(/* isIncognito= */ false);

        when(mTabModelSelector1.getTotalTabCount()).thenReturn(5);

        MultiWindowUtils.setActivityByWindowIdForTesting(SOURCE_WINDOW_ID, mTabbedActivity1);
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, mTabbedActivity2);
    }

    @After
    public void teardown() {
        mUserActionTester.tearDown();
        ApplicationStatus.destroyForJUnitTests();
        MultiWindowTestUtils.resetInstanceInfo();
    }

    @Test
    public void testCreateNewWindow_unsupportedSourceActivity_noOp_preApi31() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Shadows.shadowOf(mActivity).setInMultiWindowMode(true);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        /* profile= */ null,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.UNKNOWN);

        // Verify.
        assertFalse(result);
        assertNull(Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testCreateNewWindow_withIntentExtrasBundle_updatesBasicIntent() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Bundle extrasBundle = new Bundle();
        extrasBundle.putInt("my_extra", 1);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        /* profile= */ null,
                        extrasBundle,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertTrue(result);
        ShadowActivity.IntentForResult started =
                Shadows.shadowOf(mActivity).getNextStartedActivityForResult();
        assertNotNull(started);
        assertNull(started.options);
        assertEquals(
                "Intent consumer update failed.", 1, started.intent.getIntExtra("my_extra", 0));
    }

    @Test
    public void testCreateNewWindow_startsActivityWithBundle() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Bundle startActivityBundle = new Bundle();

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        /* profile= */ null,
                        /* additionalIntentExtras= */ null,
                        startActivityBundle,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertTrue(result);
        ShadowActivity.IntentForResult started =
                Shadows.shadowOf(mActivity).getNextStartedActivityForResult();
        assertNotNull(started);
        assertEquals(startActivityBundle, started.options);
    }

    @Test
    public void testCreateNewWindow_startActivityThrows() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Shadows.shadowOf(mActivity.getPackageManager())
                .removeActivity(new ComponentName(mActivity, ChromeTabbedActivity.class));
        Shadows.shadowOf(mActivity.getApplication()).checkActivities(true);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        /* profile= */ null,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertFalse(result);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateNewWindow_withProfile_attachesProfileToken() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Profile profile = mock(Profile.class);
        ProfileResolver.Natives resolverNatives = mock(ProfileResolver.Natives.class);
        ProfileResolverJni.setInstanceForTesting(resolverNatives);
        byte[] tokenBytes = "profile-token".getBytes(StandardCharsets.UTF_8);
        when(resolverNatives.tokenizeProfileToBytes(profile)).thenReturn(tokenBytes);

        assertTrue(
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        profile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU));
        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(
                "profile-token",
                new String(
                        Base64.getUrlDecoder().decode(intent.getIdentifier()),
                        StandardCharsets.UTF_8));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateNewWindow_withOtrProfile_setsIncognito() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Profile originalProfile = mock(Profile.class);
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.isPrimaryOtrProfile()).thenReturn(true);
        when(otrProfile.getOriginalProfile()).thenReturn(originalProfile);
        ProfileResolver.Natives resolverNatives = mock(ProfileResolver.Natives.class);
        ProfileResolverJni.setInstanceForTesting(resolverNatives);
        byte[] tokenBytes = "profile-token".getBytes(StandardCharsets.UTF_8);
        when(resolverNatives.tokenizeProfileToBytes(originalProfile)).thenReturn(tokenBytes);

        assertTrue(
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        otrProfile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU));
        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
        assertEquals(
                "profile-token",
                new String(
                        Base64.getUrlDecoder().decode(intent.getIdentifier()),
                        StandardCharsets.UTF_8));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateNewWindow_withProfile_api31Disabled_omitsProfileToken() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Shadows.shadowOf(mTabbedActivity1).setInMultiWindowMode(true);
        Profile profile = mock(Profile.class);

        assertTrue(
                mMultiInstanceOrchestrator.createNewWindow(
                        mTabbedActivity1,
                        profile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU));
        Intent intent = Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity();
        assertNotNull(intent);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateNewWindow_withProfile_featureDisabled_omitsProfileToken() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Profile profile = mock(Profile.class);

        assertTrue(
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        profile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU));
        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateNewWindow_withOtrProfile_featureDisabled_omitsProfileToken() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.isPrimaryOtrProfile()).thenReturn(true);

        assertTrue(
                mMultiInstanceOrchestrator.createNewWindow(
                        mActivity,
                        otrProfile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU));
        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertFalse(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testFocusExistingWindowOrCreateNewForProfile_focusesExistingRegularWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestProfile profile1 = TestProfile.createRegular("Profile 1");
        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);
        createProfileWindow(1, 20, SupportedProfileType.REGULAR, profile1);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, profile1, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager).moveTaskToFront(/* taskId= */ 20, /* flags= */ 0);
        assertNull(Shadows.shadowOf(sourceWindow).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testFocusExistingWindowOrCreateNewForProfile_picksMostRecentlyAccessedWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestProfile profile1 = TestProfile.createRegular("Profile 1");
        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);
        createProfileWindow(1, 20, SupportedProfileType.REGULAR, profile1);
        createProfileWindow(2, 21, SupportedProfileType.REGULAR, profile1);

        mFakeTimeTestRule.advanceMillis(1000);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(/* instanceId= */ 1);
        mFakeTimeTestRule.advanceMillis(1000);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(/* instanceId= */ 2);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, profile1, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager).moveTaskToFront(/* taskId= */ 21, /* flags= */ 0);
        assertNull(Shadows.shadowOf(sourceWindow).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testFocusExistingWindowOrCreateNewForProfile_noMatchingRegularWindow_createsNew() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestProfile profile1 = TestProfile.createRegular("Profile 1");
        stubProfileToken(profile1, "profile-1-token");
        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);
        // Incognito window for profile1 should not be focused when targeting a regular window.
        createProfileWindow(1, 20, SupportedProfileType.OFF_THE_RECORD, profile1);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, profile1, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
        Intent intent = Shadows.shadowOf(sourceWindow).getNextStartedActivity();
        assertNotNull(intent);
        assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testFocusExistingWindowOrCreateNewForProfile_sameActivity_noOp() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, defaultProfile, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
        assertNull(Shadows.shadowOf(sourceWindow).getNextStartedActivity());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID
    })
    public void
            testFocusExistingWindowOrCreateNewForProfile_forcedIncognito_focusesIncognitoWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJniMock);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestProfile profile1 = TestProfile.createRegular("Profile 1");
        when(mIncognitoUtilsJniMock.getIncognitoModeForced(profile1)).thenReturn(true);

        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);
        createProfileWindow(1, 20, SupportedProfileType.OFF_THE_RECORD, profile1);
        createProfileWindow(2, 21, SupportedProfileType.REGULAR, profile1);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, profile1, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager).moveTaskToFront(/* taskId= */ 20, /* flags= */ 0);
        assertNull(Shadows.shadowOf(sourceWindow).getNextStartedActivity());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID
    })
    public void
            testFocusExistingWindowOrCreateNewForProfile_forcedIncognito_createsIncognitoWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJniMock);
        TestProfile defaultProfile = TestProfile.createRegular("Default");
        TestProfile profile1 = TestProfile.createRegular("Profile 1");
        when(mIncognitoUtilsJniMock.getIncognitoModeForced(profile1)).thenReturn(true);
        stubProfileToken(profile1, "profile-1-token");

        TestChromeTabbedActivity sourceWindow =
                createProfileWindow(0, 10, SupportedProfileType.REGULAR, defaultProfile);
        createProfileWindow(1, 20, SupportedProfileType.REGULAR, profile1);

        assertTrue(
                mMultiInstanceOrchestrator.focusExistingWindowOrCreateNewForProfile(
                        sourceWindow, profile1, NewWindowAppSource.ACCOUNT_MENU));
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
        Intent intent = Shadows.shadowOf(sourceWindow).getNextStartedActivity();
        assertNotNull(intent);
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(ProfileTokenUtils.hasProfileToken(intent));
    }

    @Test
    public void
            testCreateNewWindowFromWebContents_instanceLimit_showsMessageAndDestroysWebContents() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(2);
        Profile profile = mock(Profile.class);
        WebContents webContents = mock(WebContents.class);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindowFromWebContents(
                        mTabbedActivity1,
                        profile,
                        webContents,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertFalse(result);
        verify(mMultiInstanceManager1).showInstanceCreationLimitMessage();
        verify(webContents).destroy();
    }

    @Test
    public void testCreateNewWindowFromWebContents_api31Disabled_destroysWebContents() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        Profile profile = mock(Profile.class);
        WebContents webContents = mock(WebContents.class);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindowFromWebContents(
                        mTabbedActivity1,
                        profile,
                        webContents,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertFalse(result);
        verify(webContents).destroy();
    }

    @Test
    public void testCreateNewWindowFromWebContents() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(5);
        Profile profile = mock(Profile.class);
        WebContents webContents = mock(WebContents.class);
        when(mTabReparentingDelegate.createNewWindowFromWebContents(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenReturn(true);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindowFromWebContents(
                        mTabbedActivity1,
                        profile,
                        webContents,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertTrue(result);
        verify(mMultiInstanceManager1, never()).showInstanceCreationLimitMessage();
        verify(mTabReparentingDelegate)
                .createNewWindowFromWebContents(
                        eq(mTabbedActivity1),
                        eq(profile),
                        eq(webContents),
                        eq(null),
                        eq(null),
                        eq(NewWindowAppSource.BROWSER_WINDOW_CREATOR));
    }

    @Test
    public void testCreateNewWindowFromWebContents_withExtrasAndOptions() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(5);
        Profile profile = mock(Profile.class);
        WebContents webContents = mock(WebContents.class);
        when(mTabReparentingDelegate.createNewWindowFromWebContents(
                        any(), any(), any(), any(), any(), anyInt()))
                .thenReturn(true);

        Bundle extras = new Bundle();
        extras.putInt("extra", 1);
        Bundle options = mock(Bundle.class);

        // Act.
        boolean result =
                mMultiInstanceOrchestrator.createNewWindowFromWebContents(
                        mTabbedActivity1,
                        profile,
                        webContents,
                        extras,
                        options,
                        NewWindowAppSource.BROWSER_WINDOW_CREATOR);

        // Verify.
        assertTrue(result);
        verify(mMultiInstanceManager1, never()).showInstanceCreationLimitMessage();
        verify(mTabReparentingDelegate)
                .createNewWindowFromWebContents(
                        eq(mTabbedActivity1),
                        eq(profile),
                        eq(webContents),
                        eq(extras),
                        eq(options),
                        eq(NewWindowAppSource.BROWSER_WINDOW_CREATOR));
    }

    @Test
    public void testMoveTabsToNewWindow_validInput() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.NEW_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToNewWindow(
                mTabbedActivity1,
                tabs,
                /* finalizeCallback= */ null,
                NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabsToNewWindow(
                        tabs,
                        INVALID_WINDOW_ID,
                        /* openAdjacently= */ true,
                        /* finalizeCallback= */ null,
                        NewWindowAppSource.KEYBOARD_SHORTCUT,
                        /* destGroupTabId= */ Tab.INVALID_TAB_ID);
    }

    @Test
    public void testMoveTabsToNewWindow_sourceWindowEmpty_opensFullScreen() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        when(mTabModelSelector1.getTotalTabCount()).thenReturn(2);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToNewWindow(
                mTabbedActivity1,
                tabs,
                /* finalizeCallback= */ null,
                NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        verify(mTabReparentingDelegate)
                .reparentTabsToNewWindow(
                        tabs,
                        INVALID_WINDOW_ID,
                        /* openAdjacently= */ false,
                        /* finalizeCallback= */ null,
                        NewWindowAppSource.KEYBOARD_SHORTCUT,
                        /* destGroupTabId= */ Tab.INVALID_TAB_ID);
    }

    @Test
    public void testMoveTabsToNewWindow_atInstanceLimit_showsMessageInTabbedActivity() {
        // Setup.
        int maxInstances = 3;
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances);
        MultiWindowUtils.setInstanceCountForTesting(maxInstances);
        List<Tab> tabs = List.of(mTab1, mTab2);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.MAX_INSTANCES_EXCEEDED);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToNewWindow(
                mTabbedActivity1,
                tabs,
                /* finalizeCallback= */ null,
                NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify that tab reparenting is not initiated, and a message is shown.
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabsToNewWindow(any(), anyInt(), anyBoolean(), any(), anyInt(), anyInt());
        verify(mMultiInstanceManager1).showInstanceCreationLimitMessage();
    }

    @Test
    public void testMoveTabsToNewWindow_atInstanceLimit_noMessageShownWithNonTabbedActivity() {
        // Setup.
        int maxInstances = 3;
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances);
        MultiWindowUtils.setInstanceCountForTesting(maxInstances);
        List<Tab> tabs = List.of(mTab1);
        setupActivityForTab(mTab1, mActivity);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".Tab",
                        MoveToWindowResult.MAX_INSTANCES_EXCEEDED);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToNewWindow(
                mActivity,
                tabs,
                /* finalizeCallback= */ null,
                NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify that tab reparenting is not initiated, and a message is shown.
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabsToNewWindow(any(), anyInt(), anyBoolean(), any(), anyInt(), anyInt());
        verify(mMultiInstanceManager1, never()).showInstanceCreationLimitMessage();
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_invalidParams() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);

        // destWindowId should have persisted instance state.
        assertThrows(
                AssertionError.class,
                () ->
                        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                                /* destWindowId= */ NONEXISTENT_INSTANCE_ID,
                                tabs,
                                /* destTabIndex= */ 2,
                                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                                /* bringToFront= */ true));

        // destTabIndex and destGroupTabId should not both be specified when moving tabs to an
        // existing window.
        assertThrows(
                AssertionError.class,
                () ->
                        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                                DEST_WINDOW_ID,
                                tabs,
                                /* destTabIndex= */ 1,
                                /* destGroupTabId= */ 2,
                                /* bringToFront= */ true));
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_toDestTabIndex() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        int destTabIndex = 0;
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.EXISTING_ACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                destTabIndex,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabsToExistingWindow(
                        eq(mTabbedActivity2), eq(tabs), eq(destTabIndex), eq(-1), eq(true));
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_toDestTabIndex_singleTab() {
        // Setup.
        int destTabIndex = 1;
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".Tab",
                        MoveToWindowResult.EXISTING_ACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                List.of(mTab1),
                destTabIndex,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabsToExistingWindow(
                        eq(mTabbedActivity2),
                        eq(List.of(mTab1)),
                        eq(destTabIndex),
                        eq(Tab.INVALID_TAB_ID),
                        eq(true));
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_emptyTabs_noOps() {
        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                List.of(),
                /* destTabIndex= */ 0,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        verify(mTabReparentingDelegate, never())
                .reparentTabsToExistingWindow(any(), any(), anyInt(), anyInt(), anyBoolean());
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_toDestTabGroup() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        when(mTab1.getTabGroupId()).thenReturn(null);
        when(mTab2.getTabGroupId()).thenReturn(null);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                /* destGroupTabId= */ 3,
                /* bringToFront= */ true);

        // Verify.
        verify(mTabReparentingDelegate)
                .reparentTabsToExistingWindow(
                        eq(mTabbedActivity2), eq(tabs), eq(-1), eq(3), eq(true));
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_withFinishingActivity() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        mTabbedActivity2.finish();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.DESTINATION_UNAVAILABLE);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                /* destTabIndex= */ 0,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabsToExistingWindow(any(), any(), anyInt(), anyInt(), anyBoolean());
        verify(mTabReparentingDelegate, never())
                .reparentTabsToNewWindow(any(), anyInt(), anyBoolean(), any(), anyInt(), anyInt());
    }

    @Test
    public void testMoveTabsToWindowByIdChecked_withDestroyedActivity() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.EXISTING_INACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                /* destTabIndex= */ 0,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabsToNewWindow(
                        eq(tabs),
                        eq(DEST_WINDOW_ID),
                        eq(true),
                        eq(null),
                        eq(NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY),
                        eq(Tab.INVALID_TAB_ID));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMoveTabsToWindowByIdChecked_withDestroyedActivity_toDestTabGroup() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        when(mTab1.getTabGroupId()).thenReturn(null);
        when(mTab2.getTabGroupId()).thenReturn(null);
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                /* destGroupTabId= */ 3,
                /* bringToFront= */ true);

        // Verify.
        verify(mTabReparentingDelegate, never())
                .reparentTabsToExistingWindow(any(), any(), anyInt(), anyInt(), anyBoolean());
        verify(mTabReparentingDelegate)
                .reparentTabsToNewWindow(
                        eq(tabs),
                        eq(DEST_WINDOW_ID),
                        eq(true),
                        eq(null),
                        eq(NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY),
                        eq(3));
    }

    @Test
    public void
            testMoveTabsToWindowByIdChecked_withDestroyedActivity_sourceWindowEmpty_opensFullScreen() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);
        when(mTabModelSelector1.getTotalTabCount()).thenReturn(2);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                DEST_WINDOW_ID,
                tabs,
                /* destTabIndex= */ 0,
                /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                /* bringToFront= */ true);

        // Verify.
        verify(mTabReparentingDelegate)
                .reparentTabsToNewWindow(
                        eq(tabs),
                        eq(DEST_WINDOW_ID),
                        eq(false),
                        eq(null),
                        eq(NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY),
                        eq(Tab.INVALID_TAB_ID));
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void testMoveTabsToOtherWindow_showsDialog() {
        // Setup.
        List<Tab> tabs = List.of(mTab1, mTab2);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.EXISTING_ACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToOtherWindow(tabs, NewWindowAppSource.MENU);

        // Verify.
        ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
        verify(mMultiInstanceManager1)
                .showTargetSelectorDialog(
                        callbackCaptor.capture(),
                        eq(PersistedInstanceType.ACTIVE),
                        eq(R.string.menu_move_tab_to_other_window));
        callbackCaptor
                .getValue()
                .onResult(getTestInstanceInfo(DEST_WINDOW_ID, /* isIncognito= */ false));
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabsToExistingWindow(
                        eq(mTabbedActivity2), eq(tabs), eq(-1), eq(-1), eq(true));
        verify(mMultiInstanceManager1).closeChromeWindowIfEmpty(SOURCE_WINDOW_ID);
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void testMoveTabsToOtherWindow_targetSelectorCanceled() {
        // Setup.
        List<Tab> tabs = List.of(mTab1);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".Tab",
                        MoveToWindowResult.TARGET_SELECTOR_CANCELED);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToOtherWindow(tabs, NewWindowAppSource.MENU);

        // Verify.
        ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
        verify(mMultiInstanceManager1)
                .showTargetSelectorDialog(
                        callbackCaptor.capture(),
                        eq(PersistedInstanceType.ACTIVE),
                        eq(R.string.menu_move_tab_to_other_window));
        callbackCaptor.getValue().onResult(null);
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabsToExistingWindow(any(), any(), anyInt(), anyInt(), anyBoolean());
        verify(mTabReparentingDelegate, never())
                .reparentTabsToNewWindow(any(), anyInt(), anyBoolean(), any(), anyInt(), anyInt());
    }

    @Test
    public void testMoveTabsToOtherWindow_regularTabs_noEligibleWindow_createsNewWindow() {
        doTestMoveTabsToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false, /* eligibleOtherWindowExists= */ false);
    }

    @Test
    public void testMoveTabsToOtherWindow_regularTabs_showsDialog() {
        doTestMoveTabsToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false, /* eligibleOtherWindowExists= */ true);
    }

    @Test
    public void testMoveTabsToOtherWindow_incognitoTabs_noEligibleWindow_createsNewWindow() {
        doTestMoveTabsToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true, /* eligibleOtherWindowExists= */ false);
    }

    @Test
    public void testMoveTabsToOtherWindow_incognitoTabs_showsDialog() {
        doTestMoveTabsToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true, /* eligibleOtherWindowExists= */ true);
    }

    @Test
    public void testMoveTabsToOtherWindow_preApi31() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        var reparentingTabsTask = mock(ReparentingTabsTask.class);
        ReparentingTabsTask.setReparentingTabsTaskForTesting(reparentingTabsTask);
        when(reparentingTabsTask.begin(any(), any(), any(), any())).thenReturn(true);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        MoveToWindowResult.PRE_API_31);

        mMultiInstanceOrchestrator.moveTabsToOtherWindow(
                List.of(mTab1, mTab2), NewWindowAppSource.MENU);

        watcher.assertExpected();
        verify(reparentingTabsTask).begin(eq(mTabbedActivity1), any(), eq(null), eq(null));
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuMoveToOtherWindow"));
    }

    @Test
    public void testMoveTabGroupToNewWindow_validInput() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.NEW_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToNewWindow(
                mTabGroupMetadata, NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabGroupToNewWindow(
                        mTabGroupMetadata,
                        INVALID_WINDOW_ID,
                        /* openAdjacently= */ true,
                        NewWindowAppSource.KEYBOARD_SHORTCUT);
    }

    @Test
    public void testMoveTabGroupToNewWindow_sourceWindowEmpty_opensFullScreen() {
        // Setup.
        when(mTabModelSelector1.getTotalTabCount()).thenReturn(2);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToNewWindow(
                mTabGroupMetadata, NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        verify(mTabReparentingDelegate)
                .reparentTabGroupToNewWindow(
                        mTabGroupMetadata,
                        INVALID_WINDOW_ID,
                        /* openAdjacently= */ false,
                        NewWindowAppSource.KEYBOARD_SHORTCUT);
    }

    @Test
    public void testMoveTabGroupToNewWindow_atInstanceLimit_showsMessageInTabbedActivity() {
        // Setup.
        int maxInstances = 3;
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances);
        MultiWindowUtils.setInstanceCountForTesting(maxInstances);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.MAX_INSTANCES_EXCEEDED);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToNewWindow(
                mTabGroupMetadata, NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabGroupToNewWindow(any(), anyInt(), anyBoolean(), anyInt());
        verify(mMultiInstanceManager1).showInstanceCreationLimitMessage();
    }

    @Test
    public void testMoveTabGroupToNewWindow_atInstanceLimit_noMessageShownWithNonTabbedActivity() {
        // Setup.
        int maxInstances = 3;
        MultiWindowUtils.setMaxInstancesForTesting(maxInstances);
        MultiWindowUtils.setInstanceCountForTesting(maxInstances);
        MultiWindowUtils.setActivityByWindowIdForTesting(SOURCE_WINDOW_ID, mActivity);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToNewWindow(
                mTabGroupMetadata, NewWindowAppSource.KEYBOARD_SHORTCUT);

        // Verify.
        verify(mTabReparentingDelegate, never())
                .reparentTabGroupToNewWindow(any(), anyInt(), anyBoolean(), anyInt());
        verify(mMultiInstanceManager1, never()).showInstanceCreationLimitMessage();
    }

    @Test
    public void testMoveTabGroupToWindowByIdChecked_toActiveDestWindow() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.EXISTING_ACTIVE_WINDOW);

        // Act.
        int destTabIndex = 0;
        mMultiInstanceOrchestrator.moveTabGroupToWindowByIdChecked(
                DEST_WINDOW_ID, mTabGroupMetadata, destTabIndex, /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabGroupToExistingWindow(
                        eq(mTabbedActivity2), eq(mTabGroupMetadata), eq(destTabIndex), eq(true));
    }

    @Test
    public void testMoveTabGroupToWindowByIdChecked_withFinishingActivity() {
        // Setup.
        mTabbedActivity2.finish();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.EXISTING_INACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToWindowByIdChecked(
                DEST_WINDOW_ID, mTabGroupMetadata, /* destTabIndex= */ 0, /* bringToFront= */ true);

        // Verify that it falls back to moveTabGroupToNewWindow.
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabGroupToExistingWindow(any(), any(), anyInt(), anyBoolean());
        verify(mTabReparentingDelegate)
                .reparentTabGroupToNewWindow(
                        mTabGroupMetadata,
                        DEST_WINDOW_ID,
                        /* openAdjacently= */ true,
                        NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY);
    }

    @Test
    public void testMoveTabGroupToWindowByIdChecked_withDestroyedActivity() {
        // Setup.
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.EXISTING_INACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToWindowByIdChecked(
                DEST_WINDOW_ID, mTabGroupMetadata, /* destTabIndex= */ 0, /* bringToFront= */ true);

        // Verify.
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabGroupToNewWindow(
                        mTabGroupMetadata,
                        DEST_WINDOW_ID,
                        /* openAdjacently= */ true,
                        NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY);
    }

    @Test
    public void
            testMoveTabGroupToWindowByIdChecked_withDestroyedActivity_sourceWindowEmpty_opensFullScreen() {
        // Setup.
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);
        when(mTabModelSelector1.getTotalTabCount()).thenReturn(2);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToWindowByIdChecked(
                DEST_WINDOW_ID, mTabGroupMetadata, /* destTabIndex= */ 0, /* bringToFront= */ true);

        // Verify.
        verify(mTabReparentingDelegate)
                .reparentTabGroupToNewWindow(
                        mTabGroupMetadata,
                        DEST_WINDOW_ID,
                        /* openAdjacently= */ false,
                        NewWindowAppSource.TAB_REPARENTING_TO_INSTANCE_WITH_NO_ACTIVITY);
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void testMoveTabGroupToOtherWindow_showsDialog() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.EXISTING_ACTIVE_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToOtherWindow(
                mTabGroupMetadata, NewWindowAppSource.MENU);

        // Verify.
        ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
        verify(mMultiInstanceManager1)
                .showTargetSelectorDialog(
                        callbackCaptor.capture(),
                        eq(PersistedInstanceType.ACTIVE),
                        eq(R.string.menu_move_group_to_other_window));
        callbackCaptor
                .getValue()
                .onResult(getTestInstanceInfo(DEST_WINDOW_ID, /* isIncognito= */ false));
        watcher.assertExpected();
        verify(mTabReparentingDelegate)
                .reparentTabGroupToExistingWindow(
                        eq(mTabbedActivity2), eq(mTabGroupMetadata), eq(-1), eq(true));
        verify(mMultiInstanceManager1).closeChromeWindowIfEmpty(SOURCE_WINDOW_ID);
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void testMoveTabGroupToOtherWindow_targetSelectorCanceled() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        MoveToWindowResult.TARGET_SELECTOR_CANCELED);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToOtherWindow(
                mTabGroupMetadata, NewWindowAppSource.MENU);

        // Verify.
        ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
        verify(mMultiInstanceManager1)
                .showTargetSelectorDialog(
                        callbackCaptor.capture(),
                        eq(PersistedInstanceType.ACTIVE),
                        eq(R.string.menu_move_group_to_other_window));
        callbackCaptor.getValue().onResult(null);
        watcher.assertExpected();
        verify(mTabReparentingDelegate, never())
                .reparentTabGroupToExistingWindow(any(), any(), anyInt(), anyBoolean());
        verify(mTabReparentingDelegate, never())
                .reparentTabGroupToNewWindow(any(), anyInt(), anyBoolean(), anyInt());
    }

    @Test
    public void testMoveTabGroupToOtherWindow_regularTabs_noEligibleWindow_createsNewWindow() {
        doTestMoveTabGroupToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false, /* eligibleOtherWindowExists= */ false);
    }

    @Test
    public void testMoveTabGroupToOtherWindow_regularTabs_showsDialog() {
        doTestMoveTabGroupToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false, /* eligibleOtherWindowExists= */ true);
    }

    @Test
    public void testMoveTabGroupToOtherWindow_incognitoTabs_noEligibleWindow_createsNewWindow() {
        doTestMoveTabGroupToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true, /* eligibleOtherWindowExists= */ false);
    }

    @Test
    public void testMoveTabGroupToOtherWindow_incognitoTabs_showsDialog() {
        doTestMoveTabGroupToOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true, /* eligibleOtherWindowExists= */ true);
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_showsDialog() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false,
                /* preferNew= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 2);
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_opensOtherWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false,
                /* preferNew= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_noEligibleWindow_createsNewWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false,
                /* preferNew= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 0);
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_preferNew_createsNewWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false,
                /* preferNew= */ true,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_preferNew_showsMessageAtInstanceLimit() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ false,
                /* preferNew= */ true,
                /* atInstanceLimit= */ true,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void testOpenUrlInOtherWindow_incognitoTab_opensInOtherIncognitoWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true,
                /* preferNew= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void testOpenUrlInOtherWindow_incognitoTab_noEligibleWindow_createsNewWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true,
                /* preferNew= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 0);
    }

    @Test
    public void testOpenUrlInOtherWindow_incognitoTab_preferNew_createsNewWindow() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true,
                /* preferNew= */ true,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void testOpenUrlInOtherWindow_incognitoTab_preferNew_showsMessageAtInstanceLimit() {
        doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
                /* isIncognito= */ true,
                /* preferNew= */ true,
                /* atInstanceLimit= */ true,
                /* numOtherEligibleWindows= */ 1);
    }

    @Test
    public void
            testOpenUrlInOtherWindow_regularTab_sourceNotTabbedActivity_opensLastAccessedWindow() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // Setup: Simulate mTabbedActivity1 to be the last accessed window.
        MultiWindowUtils.setLastAccessedWindowIdForTesting(SOURCE_WINDOW_ID);

        // Act.
        mMultiInstanceOrchestrator.openUrlInOtherWindow(
                mActivity,
                mUrlParams,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ false);

        // Verify.
        Intent intent = mTabbedActivity1.getLastNewIntent();
        assertNotNull(intent);
        assertEquals("Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
    }

    @Test
    public void testOpenUrlsInOtherWindow_withAdditionalUrls() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        configureInstancesForOtherWindowTests(
                /* isIncognito= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
        MultiWindowUtils.setLastAccessedWindowIdForTesting(DEST_WINDOW_ID);
        List<String> additionalUrls = List.of("https://url1.com", "https://url2.com");

        // Act.
        mMultiInstanceOrchestrator.openUrlsInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                additionalUrls,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ false,
                /* openInTabGroup= */ true);

        // Verify.
        Intent intent = mTabbedActivity2.getLastNewIntent();
        assertNotNull(intent);
        assertEquals("Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
        List<String> extraUrls =
                IntentUtils.safeGetSerializableExtra(
                        intent, BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull("Additional URLs extra should not be null", extraUrls);
        assertEquals(2, extraUrls.size());
        assertEquals("https://url1.com", extraUrls.get(0));
        assertEquals("https://url2.com", extraUrls.get(1));
        assertTrue(
                "Tab group extra should be true",
                IntentUtils.safeGetBooleanExtra(
                        intent, BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
    }

    @Test
    public void testOpenUrlsInOtherWindow_withAdditionalUrls_withoutTabGroup() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        configureInstancesForOtherWindowTests(
                /* isIncognito= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
        MultiWindowUtils.setLastAccessedWindowIdForTesting(DEST_WINDOW_ID);
        List<String> additionalUrls = List.of("https://url1.com", "https://url2.com");

        // Act.
        mMultiInstanceOrchestrator.openUrlsInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                additionalUrls,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ false,
                /* openInTabGroup= */ false);

        // Verify.
        Intent intent = mTabbedActivity2.getLastNewIntent();
        assertNotNull(intent);
        assertEquals("Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
        List<String> extraUrls =
                IntentUtils.safeGetSerializableExtra(
                        intent, BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
        assertNotNull("Additional URLs extra should not be null", extraUrls);
        assertEquals(2, extraUrls.size());
        assertFalse(
                "Tab group extra should be false",
                IntentUtils.safeGetBooleanExtra(
                        intent, BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
    }

    @Test
    public void testOpenUrlsInOtherWindow_incognito__withAdditionalUrls() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        configureInstancesForOtherWindowTests(
                /* isIncognito= */ true,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
        MultiWindowUtils.setLastAccessedWindowIdForTesting(DEST_WINDOW_ID);
        List<String> additionalUrls = List.of("https://url1.com", "https://url2.com");

        // Act.
        mMultiInstanceOrchestrator.openUrlsInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                additionalUrls,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ true,
                /* openInTabGroup= */ false);

        // Verify.
        Intent intent = mTabbedActivity2.getLastNewIntent();
        assertNotNull(intent);
        assertEquals("Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
        assertTrue(
                "Incognito extra should be true",
                IntentUtils.safeGetBooleanExtra(
                        intent, BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertFalse(
                "Tab group extra should be false",
                IntentUtils.safeGetBooleanExtra(
                        intent, BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, false));
    }

    @Test
    public void testOpenUrlInOtherWindow_regularTab_destActivityDestroyed_createsNewTask() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        configureInstancesForOtherWindowTests(
                /* isIncognito= */ false,
                /* atInstanceLimit= */ false,
                /* numOtherEligibleWindows= */ 1);
        // Setup: Simulate the last accessed window to have a destroyed activity.
        MultiWindowUtils.setLastAccessedWindowIdForTesting(DEST_WINDOW_ID);
        MultiWindowUtils.setActivityByWindowIdForTesting(DEST_WINDOW_ID, /* activity= */ null);
        var appTask = mock(AppTask.class);
        AndroidTaskUtils.setAppTaskForTesting(appTask);

        // Act.
        mMultiInstanceOrchestrator.openUrlInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ false);

        // Verify.
        verify(appTask).finishAndRemoveTask();
        Intent startedIntent = Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity();
        assertNotNull(startedIntent);
        verifyNewWindowIntentForUrlLaunch(startedIntent, /* isIncognitoWindow= */ false);
        assertEquals(
                "Window id intent extra is not set.",
                DEST_WINDOW_ID,
                startedIntent.getIntExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, INVALID_WINDOW_ID));
    }

    @Test
    public void testOpenUrlInOtherWindow_preApi31() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);

        // Act.
        mMultiInstanceOrchestrator.openUrlInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ false);

        // Verify.
        Intent startedIntent = Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.URL_LAUNCH,
                startedIntent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
    }

    @Test
    public void testOpenUrlInIncognitoWindow_withinInstanceLimit_opensInOtherIncognitoWindow() {
        doTestOpenUrlInIncognitoWindow(
                /* atInstanceLimit= */ false, /* otherIncognitoWindowExists= */ true);
    }

    @Test
    public void testOpenUrlInIncognitoWindow_atInstanceLimit_opensInOtherIncognitoWindow() {
        doTestOpenUrlInIncognitoWindow(
                /* atInstanceLimit= */ true, /* otherIncognitoWindowExists= */ true);
    }

    @Test
    public void testOpenUrlInIncognitoWindow_noOtherIncognitoWindow_createsNewWindow() {
        doTestOpenUrlInIncognitoWindow(
                /* atInstanceLimit= */ false, /* otherIncognitoWindowExists= */ false);
    }

    @Test
    public void testOpenUrlInIncognitoWindow_noOtherIncognitoWindow_showsMessageAtInstanceLimit() {
        doTestOpenUrlInIncognitoWindow(
                /* atInstanceLimit= */ true, /* otherIncognitoWindowExists= */ false);
    }

    @Test
    public void testOnInitialize_firstTabbedActivity_initializesCrashRecoveryMetadata() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedCrashRecoveryDelegate);
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 0, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 0);
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 1, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 1);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(0, true);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(1, true);

        // Act: Initialize the first ChromeTabbedActivity when crash recovery is not eligible.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);

        // Verify: Metadata initialization is triggered and stale recoverable state is cleared.
        verify(mTabbedCrashRecoveryDelegate).initializeCrashRecoveryMetadata();
        assertFalse(ChromeMultiInstancePersistentStore.readIsRecoverable(0));
        assertFalse(ChromeMultiInstancePersistentStore.readIsRecoverable(1));
    }

    @Test
    public void
            testOnInitialize_firstTabbedActivity_crashRecoveryEligible_preservesRecoverableState() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedCrashRecoveryDelegate);
        doReturn(true).when(mTabbedCrashRecoveryDelegate).initializeCrashRecoveryMetadata();
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 0, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 0);
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 1, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 1);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(0, true);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(1, true);

        // Act: Initialize the first ChromeTabbedActivity when crash recovery is eligible.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);

        // Verify: Metadata initialization is triggered and recoverable state is preserved.
        verify(mTabbedCrashRecoveryDelegate).initializeCrashRecoveryMetadata();
        assertTrue(ChromeMultiInstancePersistentStore.readIsRecoverable(0));
        assertTrue(ChromeMultiInstancePersistentStore.readIsRecoverable(1));
    }

    @Test
    public void testOnInitialize_subsequentTabbedActivity_doesNotInitializeMetadata() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedCrashRecoveryDelegate);

        // Act: Initialize the first activity.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);
        verify(mTabbedCrashRecoveryDelegate).initializeCrashRecoveryMetadata();

        // Act: Initialize a second activity.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity2, mMultiInstanceManager2);

        // Verify: Not called a second time.
        verify(mTabbedCrashRecoveryDelegate, times(1)).initializeCrashRecoveryMetadata();
    }

    @Test
    public void testOnInitialize_restoreAll_restoresWindows() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        TabbedStartupWindowPolicyDelegate.setInstanceForTesting(null);
        DeviceInfo.setIsDesktopForTesting(true);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 0, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 0);
        MultiWindowTestUtils.createInstance(
                /* instanceId= */ 1, "https://www.google.com", /* tabCount= */ 1, /* taskId= */ 1);
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.RESTORE_ALL);
        TabbedStartupWindowPolicyDelegate.getInstance()
                .claimStartupPolicy(/* isIncognito= */ false, StartupMode.UNMAPPED_TASK);

        // Act.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);

        // Verify.
        assertNotNull(Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity());
        assertEquals(
                SessionStartupPolicy.DEFAULT,
                ChromeMultiInstancePersistentStore.readSessionStartupPolicy());
        assertFalse(
                "isRecoverable should be cleared when restoring window on launch.",
                ChromeMultiInstancePersistentStore.readIsRecoverable(1));
    }

    @Test
    public void testOnInitialize_firstTabbedActivity_callsApplyPolicy() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Initialize the first ChromeTabbedActivity.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);

        // Verify: Policy application is triggered.
        verify(mTabbedStartupWindowPolicyDelegate).applyPolicy(mTabbedActivity1);
    }

    @Test
    public void testOnInitialize_subsequentTabbedActivity_doesNotCallApplyPolicy() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Initialize the first activity.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);
        verify(mTabbedStartupWindowPolicyDelegate).applyPolicy(mTabbedActivity1);

        // Act: Initialize a second activity.
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity2, mMultiInstanceManager2);

        // Verify: Not called a second time.
        verify(mTabbedStartupWindowPolicyDelegate, times(1)).applyPolicy(mTabbedActivity1);
    }

    @Test
    @Config(sdk = 30)
    public void testOnForegroundBrowserProcessInitialized_withTabbedActivity_noOp() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);

        // Act.
        mMultiInstanceOrchestrator.onForegroundBrowserProcessInitialized();

        // Verify: returns immediately without calling maybeDeferCrashRecovery.
        verify(mTabbedCrashRecoveryDelegate, never()).maybeDeferCrashRecovery();
    }

    @Test
    @Config(sdk = 30)
    public void
            testOnForegroundBrowserProcessInitialized_noTabbedActivity_callsDeferCrashRecovery() {
        // Setup.
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();

        // Act.
        mMultiInstanceOrchestrator.onForegroundBrowserProcessInitialized();

        // Verify: maybeDeferCrashRecovery is called.
        verify(mTabbedCrashRecoveryDelegate).maybeDeferCrashRecovery();
    }

    @Test
    public void testOnActivityStateChange_destroyed_lastTabbedActivity_resetsStartupState() {
        // Setup: Activity 1 is the only registered activity.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        mMultiInstanceOrchestrator.onInitialize(mTabbedActivity1, mMultiInstanceManager1);
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Destroy Activity 1.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        // Verify: Last activity destruction triggers delegate reset.
        verify(mTabbedStartupWindowPolicyDelegate).resetState();
    }

    @Test
    public void testOnActivityStateChange_destroyed_uninitializedActivity_resetsStartupState() {
        // Setup: No activity is registered in the orchestrator.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        ((MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator).clearAssignmentsForTesting();
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: An uninitialized ChromeTabbedActivity is destroyed.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        // Verify: Reset is triggered because no living tabbed activities exist.
        verify(mTabbedStartupWindowPolicyDelegate).resetState();
    }

    @Test
    public void testOnActivityStateChange_destroyed_withOtherLivingTabbedActivity_doesNotReset() {
        // Setup: Two initialized activities.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity2, ActivityState.CREATED);
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Destroy Activity 1 while Activity 2 is still alive.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        // Verify: Reset is not triggered because Activity 2 is still living.
        verify(mTabbedStartupWindowPolicyDelegate, never()).resetState();
    }

    @Test
    public void testOnActivityStateChange_destroyed_finishingTabbedActivity_callsOnWindowClosed() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        DeviceInfo.setIsDesktopForTesting(true);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        mTabbedActivity1.finish();
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Destroy finishing Activity 1.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        // Verify: Delegate is notified of window closure.
        verify(mTabbedStartupWindowPolicyDelegate).onWindowClosed(SOURCE_WINDOW_ID);
    }

    @Test
    public void
            testOnActivityStateChange_destroyed_nonFinishingTabbedActivity_doesNotCallOnWindowClosed() {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        DeviceInfo.setIsDesktopForTesting(true);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        reset(mTabbedStartupWindowPolicyDelegate);

        // Act: Destroy non-finishing Activity 1 (e.g. configuration change recreation).
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        // Verify: Delegate is not notified of window closure.
        verify(mTabbedStartupWindowPolicyDelegate, never()).onWindowClosed(anyInt());
    }

    @Test
    public void
            testOnActivityStateChange_destroyed_finishingLastTabbedActivityInTask_recordsTask() {
        mTabbedActivity1.setTaskId(5);
        mTabbedActivity2.setTaskId(6);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity2, ActivityState.CREATED);
        mTabbedActivity1.finish();

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        assertTrue(isTabbedTaskClosed(5));
        assertFalse(isTabbedTaskClosed(6));
    }

    @Test
    public void testOnActivityStateChange_destroyed_nonFinishingTabbedActivity_doesNotRecordTask() {
        mTabbedActivity1.setTaskId(5);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);

        // Destroy without finishing (e.g. configuration change recreation).
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        assertFalse(isTabbedTaskClosed(5));
    }

    @Test
    public void testOnActivityStateChange_destroyed_otherTabbedActivityInTask_doesNotRecordTask() {
        mTabbedActivity1.setTaskId(5);
        mTabbedActivity2.setTaskId(5);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity2, ActivityState.CREATED);
        mTabbedActivity1.finish();

        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);

        assertFalse(isTabbedTaskClosed(5));
    }

    @Test
    public void testOnActivityStateChange_created_clearsClosedTask() {
        mTabbedActivity1.setTaskId(5);
        mTabbedActivity2.setTaskId(5);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.CREATED);
        mTabbedActivity1.finish();
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity1, ActivityState.DESTROYED);
        assertTrue(isTabbedTaskClosed(5));

        // A new tabbed activity is launched in the lingering task.
        ApplicationStatus.onStateChangeForTesting(mTabbedActivity2, ActivityState.CREATED);

        assertFalse(isTabbedTaskClosed(5));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_prunesClosedTasksNotInRecents() {
        MultiInstanceOrchestratorImpl orchestrator = getOrchestratorImpl();
        orchestrator.onTabbedTaskClosed(5);
        orchestrator.onTabbedTaskClosed(6);
        // Task 6 has already left Recents.
        setRecentTabbedTasks(5);

        assertFalse(mMultiInstanceOrchestrator.mayHaveUnloadedIncognitoTabs());

        assertTrue(isTabbedTaskClosed(5));
        assertFalse(isTabbedTaskClosed(6));
    }

    @Test
    public void testMayHaveUnloadedIncognitoTabs_excludesClosedTaskLingeringInRecents() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        // A tabbed task with no live activity and no persisted state fails safe as unloaded.
        setRecentTabbedTasks(42);
        assertTrue(mMultiInstanceOrchestrator.mayHaveUnloadedIncognitoTabs());

        // Once its last tabbed activity finished in this process, it is no longer unloaded.
        getOrchestratorImpl().onTabbedTaskClosed(42);
        assertFalse(mMultiInstanceOrchestrator.mayHaveUnloadedIncognitoTabs());
    }

    private MultiInstanceOrchestratorImpl getOrchestratorImpl() {
        return (MultiInstanceOrchestratorImpl) mMultiInstanceOrchestrator;
    }

    private boolean isTabbedTaskClosed(int taskId) {
        return getOrchestratorImpl().isTabbedTaskClosedForTesting(taskId);
    }

    private static void setRecentTabbedTasks(int... taskIds) {
        Context context = ApplicationProvider.getApplicationContext();
        List<AppTask> appTasks = new ArrayList<>();
        for (int taskId : taskIds) {
            RecentTaskInfo info = new RecentTaskInfo();
            info.taskId = taskId;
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

    private void doTestOpenUrlInOtherWindowWithIncognitoWindowingEnabled(
            boolean isIncognito,
            boolean preferNew,
            boolean atInstanceLimit,
            int numOtherEligibleWindows) {
        // Setup.
        boolean eligibleOtherWindowExists = numOtherEligibleWindows != 0;
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        configureInstancesForOtherWindowTests(
                isIncognito, atInstanceLimit, numOtherEligibleWindows);
        AdditionalNavigationParams navParams = mock(AdditionalNavigationParams.class);
        mUrlParams.setAdditionalNavigationParams(navParams);

        // Act.
        mMultiInstanceOrchestrator.openUrlInOtherWindow(
                mTabbedActivity1, mUrlParams, PARENT_TAB_ID_1, preferNew, isIncognito);

        // Verify.
        if (preferNew && atInstanceLimit) {
            verify(mMultiInstanceManager1).showInstanceCreationLimitMessage();
            verify(navParams).destroy();
        } else if (preferNew || !eligibleOtherWindowExists) {
            Intent startedIntent = Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity();
            assertNotNull(startedIntent);
            verifyNewWindowIntentForUrlLaunch(startedIntent, isIncognito);
            verify(navParams, never()).destroy();
        } else if (isIncognito || numOtherEligibleWindows == 1) {
            Intent intent = mTabbedActivity2.getLastNewIntent();
            assertNotNull(intent);
            assertEquals(
                    "Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
            verify(navParams, never()).destroy();
        } else {
            ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
            verify(mMultiInstanceManager1)
                    .showTargetSelectorDialog(
                            callbackCaptor.capture(),
                            eq(PersistedInstanceType.ACTIVE | PersistedInstanceType.REGULAR),
                            eq(R.string.contextmenu_open_in_other_window));
            callbackCaptor
                    .getValue()
                    .onResult(getTestInstanceInfo(DEST_WINDOW_ID, /* isIncognito= */ false));
            Intent intent = mTabbedActivity2.getLastNewIntent();
            assertNotNull(intent);
            assertEquals(
                    "Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
            verify(navParams, never()).destroy();

            // Also verify dismissal (null result) destroys AdditionalNavigationParams.
            callbackCaptor.getValue().onResult(null);
            verify(navParams).destroy();
        }
    }

    private void doTestOpenUrlInIncognitoWindow(
            boolean atInstanceLimit, boolean otherIncognitoWindowExists) {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        // Create mTabbedActivity1 as a regular window and mTabbedActivity2 based on
        // otherIncognitoWindowExists.
        createActiveInstances(
                /* count= */ 1, SupportedProfileType.REGULAR, /* startId= */ SOURCE_WINDOW_ID);
        @SupportedProfileType
        int otherWindowType =
                otherIncognitoWindowExists
                        ? SupportedProfileType.OFF_THE_RECORD
                        : SupportedProfileType.REGULAR;
        createActiveInstances(/* count= */ 1, otherWindowType, /* startId= */ DEST_WINDOW_ID);

        if (atInstanceLimit) MultiWindowUtils.setMaxInstancesForTesting(2);

        // Act.
        mMultiInstanceOrchestrator.openUrlInOtherWindow(
                mTabbedActivity1,
                mUrlParams,
                PARENT_TAB_ID_1,
                /* preferNew= */ false,
                /* isIncognito= */ true);

        // Verify.
        if (!otherIncognitoWindowExists && atInstanceLimit) {
            verify(mMultiInstanceManager1).showInstanceCreationLimitMessage();
        } else if (!otherIncognitoWindowExists) {
            Intent startedIntent = Shadows.shadowOf(mTabbedActivity1).getNextStartedActivity();
            assertNotNull(startedIntent);
            verifyNewWindowIntentForUrlLaunch(startedIntent, /* isIncognitoWindow= */ true);
        } else {
            Intent intent = mTabbedActivity2.getLastNewIntent();
            assertNotNull(intent);
            assertEquals(
                    "Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
        }
    }

    private void doTestMoveTabsToOtherWindowWithIncognitoWindowingEnabled(
            boolean isIncognito, boolean eligibleOtherWindowExists) {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        List<Tab> tabs = List.of(mTab1, mTab2);
        when(mTab1.isIncognitoBranded()).thenReturn(isIncognito);
        configureInstancesForOtherWindowTests(
                isIncognito, /* atInstanceLimit= */ false, eligibleOtherWindowExists ? 1 : 0);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".MultiTab",
                        eligibleOtherWindowExists
                                ? MoveToWindowResult.EXISTING_ACTIVE_WINDOW
                                : MoveToWindowResult.NEW_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabsToOtherWindow(tabs, NewWindowAppSource.MENU);

        // Verify.
        if (!eligibleOtherWindowExists) {
            watcher.assertExpected();
            verify(mTabReparentingDelegate)
                    .reparentTabsToNewWindow(
                            tabs,
                            INVALID_WINDOW_ID,
                            /* openAdjacently= */ true,
                            /* finalizeCallback= */ null,
                            NewWindowAppSource.MENU,
                            /* destGroupTabId= */ Tab.INVALID_TAB_ID);
        } else {
            ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
            verify(mMultiInstanceManager1)
                    .showTargetSelectorDialog(
                            callbackCaptor.capture(),
                            eq(
                                    PersistedInstanceType.ACTIVE
                                            | (isIncognito
                                                    ? PersistedInstanceType.OFF_THE_RECORD
                                                    : PersistedInstanceType.REGULAR)),
                            eq(R.string.menu_move_tab_to_other_window));
            callbackCaptor.getValue().onResult(getTestInstanceInfo(DEST_WINDOW_ID, isIncognito));
            watcher.assertExpected();
            verify(mTabReparentingDelegate)
                    .reparentTabsToExistingWindow(
                            eq(mTabbedActivity2), eq(tabs), eq(-1), eq(-1), eq(true));
            verify(mMultiInstanceManager1).closeChromeWindowIfEmpty(SOURCE_WINDOW_ID);
        }
    }

    private void doTestMoveTabGroupToOtherWindowWithIncognitoWindowingEnabled(
            boolean isIncognito, boolean eligibleOtherWindowExists) {
        // Setup.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setupTabGroupMetadata(isIncognito);
        configureInstancesForOtherWindowTests(
                isIncognito, /* atInstanceLimit= */ false, eligibleOtherWindowExists ? 1 : 0);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        MOVE_TO_WINDOW_RESULT_HISTOGRAM_PREFIX + ".TabGroup",
                        eligibleOtherWindowExists
                                ? MoveToWindowResult.EXISTING_ACTIVE_WINDOW
                                : MoveToWindowResult.NEW_WINDOW);

        // Act.
        mMultiInstanceOrchestrator.moveTabGroupToOtherWindow(
                mTabGroupMetadata, NewWindowAppSource.MENU);

        // Verify.
        if (!eligibleOtherWindowExists) {
            watcher.assertExpected();
            verify(mTabReparentingDelegate)
                    .reparentTabGroupToNewWindow(
                            mTabGroupMetadata,
                            INVALID_WINDOW_ID,
                            /* openAdjacently= */ true,
                            NewWindowAppSource.MENU);
        } else {
            ArgumentCaptor<Callback<InstanceInfo>> callbackCaptor = MockitoHelper.callbackCaptor();
            verify(mMultiInstanceManager1)
                    .showTargetSelectorDialog(
                            callbackCaptor.capture(),
                            eq(
                                    PersistedInstanceType.ACTIVE
                                            | (isIncognito
                                                    ? PersistedInstanceType.OFF_THE_RECORD
                                                    : PersistedInstanceType.REGULAR)),
                            eq(R.string.menu_move_group_to_other_window));
            callbackCaptor.getValue().onResult(getTestInstanceInfo(DEST_WINDOW_ID, isIncognito));
            watcher.assertExpected();
            verify(mTabReparentingDelegate)
                    .reparentTabGroupToExistingWindow(
                            eq(mTabbedActivity2), eq(mTabGroupMetadata), eq(-1), eq(true));
            verify(mMultiInstanceManager1).closeChromeWindowIfEmpty(SOURCE_WINDOW_ID);
        }
    }

    private TestChromeTabbedActivity createProfileWindow(
            int windowId,
            int taskId,
            @SupportedProfileType int supportedProfileType,
            Profile regularProfile) {
        OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
        supplier.set(new TestProfileProvider(regularProfile, /* offTheRecordProfile= */ null));
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setWindowId(windowId);
        activity.setTaskId(taskId);
        activity.setSupportedProfileType(supportedProfileType);
        activity.setProfileProviderSupplier(supplier);
        ShadowContextImpl shadowContext = Shadow.extract(activity.getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        return activity;
    }

    private static void stubProfileToken(Profile regularProfile, String token) {
        ProfileResolver.Natives resolverNatives = mock(ProfileResolver.Natives.class);
        ProfileResolverJni.setInstanceForTesting(resolverNatives);
        when(resolverNatives.tokenizeProfileToBytes(regularProfile))
                .thenReturn(token.getBytes(StandardCharsets.UTF_8));
    }

    private static void createActiveInstances(
            int count, @SupportedProfileType int profileType, int startId) {
        for (int i = startId; i < startId + count; i++) {
            MultiWindowTestUtils.createInstance(
                    i, /* url= */ "https://www.google.com", /* tabCount= */ 1, i);
            ChromeMultiInstancePersistentStore.writeProfileType(i, profileType);
        }
    }

    private void setupActivityForTab(Tab tab, Activity activity) {
        WebContents webContents = mock(WebContents.class);
        WindowAndroid windowAndroid = mock(WindowAndroid.class);
        when(tab.getWebContents()).thenReturn(webContents);
        when(tab.getContext()).thenReturn(activity);
        when(webContents.getTopLevelNativeWindow()).thenReturn(windowAndroid);
        when(windowAndroid.getActivity()).thenReturn(new WeakReference<>(activity));
    }

    private void configureInstancesForOtherWindowTests(
            boolean isIncognito, boolean atInstanceLimit, int numOtherEligibleWindows) {
        mTabbedActivity1.setIsIncognitoWindow(isIncognito);

        int numInstances = numOtherEligibleWindows + 1;
        if (atInstanceLimit) {
            MultiWindowUtils.setMaxInstancesForTesting(numInstances);
        } else if (numOtherEligibleWindows == 0) {
            numInstances = 1;
            // Make mTabbedActivity2 an ineligible profile type window.
            createActiveInstances(
                    /* count= */ 1,
                    isIncognito
                            ? SupportedProfileType.REGULAR
                            : SupportedProfileType.OFF_THE_RECORD,
                    /* startId= */ DEST_WINDOW_ID);
            mTabbedActivity2.setIsIncognitoWindow(!isIncognito);
        }

        // This will overwrite instance state for mTabbedActivity1 and mTabbedActivity2.
        createActiveInstances(
                /* count= */ numInstances,
                isIncognito ? SupportedProfileType.OFF_THE_RECORD : SupportedProfileType.REGULAR,
                /* startId= */ SOURCE_WINDOW_ID);
    }

    private InstanceInfo getTestInstanceInfo(int windowId, boolean isIncognito) {
        return new InstanceInfo(
                windowId,
                /* taskId= */ windowId,
                InstanceInfo.Type.CURRENT,
                /* url= */ "www.example.com",
                /* title= */ "Example",
                /* customTitle= */ null,
                isIncognito ? 0 : 2,
                isIncognito ? 2 : 0,
                isIncognito,
                /* lastAccessedTime= */ 0,
                /* closureTime= */ 0);
    }

    private void setupTabGroupMetadata(boolean isIncognito) {
        when(mTab1.isIncognitoBranded()).thenReturn(isIncognito);
        when(mTab1.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        when(mTab2.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        mTabGroupMetadata =
                TabGroupMetadataExtractor.extractTabGroupMetadata(
                        mTabModel, List.of(mTab1, mTab2), SOURCE_WINDOW_ID, PARENT_TAB_ID_1);
    }

    private void verifyNewWindowIntentForUrlLaunch(Intent intent, boolean isIncognitoWindow) {
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.URL_LAUNCH,
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
        assertNotNull("Uri data is missing.", intent.getData());
        assertEquals("Uri data is incorrect.", mUrlParams.getUrl(), intent.getData().toString());
        assertEquals(
                "Target window profile type is incorrect.",
                isIncognitoWindow,
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(
                "FLAG_ACTIVITY_NEW_TASK is not set.",
                (intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
        assertTrue(
                "FLAG_ACTIVITY_MULTIPLE_TASK is not set.",
                (intent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0);
    }
}
