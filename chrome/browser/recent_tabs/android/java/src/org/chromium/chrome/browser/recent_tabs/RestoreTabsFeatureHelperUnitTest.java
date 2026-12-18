// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.NativeForeignSessionHelper;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFREPromoShowResult;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.TransportState;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** Unit tests for RestoreTabsFeatureHelper. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsFeatureHelperUnitTest {
    private static final String RESTORE_TABS_FEATURE = FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock ForeignSessionHelper.Natives mForeignSessionHelperJniMock;
    @Mock private JniUniquePtr<NativeForeignSessionHelper> mNativeForeignSessionHelper;
    @Mock private RestoreTabsControllerDelegate mDelegate;
    @Mock private Profile mProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Tracker mMockTracker;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Supplier<Integer> mGTSTabListModelSizeSupplier;
    @Mock private Callback<Integer> mScrollGTSToRestoredTabsCallback;
    @Mock private SyncService mSyncService;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    private SharedPreferencesManager mSharedPreferencesManager;

    private Activity mActivity;
    private RestoreTabsFeatureHelper mHelper;

    @Before
    public void setUp() {
        ForeignSessionHelperJni.setInstanceForTesting(mForeignSessionHelperJniMock);
        TrackerFactory.setTrackerForTests(mMockTracker);
        when(mMockTracker.wouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET))))
                .thenReturn(true);
        when(mMockTracker.shouldTriggerHelpUi(eq(RESTORE_TABS_FEATURE), any())).thenReturn(true);
        when(mForeignSessionHelperJniMock.init(any(Profile.class)))
                .thenReturn(mNativeForeignSessionHelper);
        when(mForeignSessionHelperJniMock.isTabSyncEnabled(mNativeForeignSessionHelper))
                .thenReturn(true);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mHelper = new RestoreTabsFeatureHelper();
        mHelper.setRestoreTabsControllerDelegateForTesting(mDelegate);

        mSharedPreferencesManager = ChromeSharedPreferences.getInstance();
    }

    @After
    public void tearDown() {
        mHelper.destroy();
    }

    @Test
    public void testRestoreTabsFeatureHelper_noSyncedDevices() {
        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);
        verify(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(mNativeForeignSessionHelper, new ArrayList<>());
    }

    @Test
    public void testRestoreTabsFeatureHelper_tabSyncDisabled() {
        when(mForeignSessionHelperJniMock.isTabSyncEnabled(mNativeForeignSessionHelper))
                .thenReturn(false);
        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);
        verify(mForeignSessionHelperJniMock, never())
                .getMobileAndTabletForeignSessions(any(), any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP)
    public void testRestoreTabsFeatureHelper_hasValidSyncedDevices() {
        // Setup mock data
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);
        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        List<ForeignSession> sessions = new ArrayList<>();
        sessions.add(session);

        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.addAll(sessions);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(mNativeForeignSessionHelper, new ArrayList<>());
        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);
        verify(mMockTracker)
                .wouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET)));
        verify(mMockTracker)
                .shouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET)));
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testRestoreTabsFeatureHelper_hasValidSyncedDevices_cooldownGroupEnabled() {
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);
        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        List<ForeignSession> sessions = new ArrayList<>();
        sessions.add(session);

        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.addAll(sessions);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(mNativeForeignSessionHelper, new ArrayList<>());
        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);
        verify(mMockTracker)
                .wouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET)));
        verify(mMockTracker)
                .shouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET)));
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    public void testRestoreTabsFeatureHelper_firstStartRecent_showsPromo() {
        long recentTimestamp = System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1);
        mSharedPreferencesManager.writeLong(
                ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP, recentTimestamp);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);
        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        List<ForeignSession> sessionsToReturn = new ArrayList<>();
        sessionsToReturn.add(session);
        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.addAll(sessionsToReturn);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(
                        eq(mNativeForeignSessionHelper), eq(new ArrayList<>()));

        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);

        verify(mMockTracker).notifyEvent(eq(EventConstants.RESTORE_TABS_ON_FIRST_RUN_SHOW_PROMO));

        verify(mDelegate).showPromo(anyList());
    }

    @Test
    public void testRestoreTabsFeatureHelper_firstStartTimestampNotSet_showsPromo() {
        mSharedPreferencesManager.removeKey(ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);
        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        List<ForeignSession> sessionsToReturn = new ArrayList<>();
        sessionsToReturn.add(session);
        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.addAll(sessionsToReturn);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(
                        eq(mNativeForeignSessionHelper), eq(new ArrayList<>()));

        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);

        verify(mMockTracker).notifyEvent(eq(EventConstants.RESTORE_TABS_ON_FIRST_RUN_SHOW_PROMO));

        verify(mDelegate).showPromo(anyList());
    }

    @Test
    public void
            testRestoreTabsFeatureHelper_firstStartOld_doesNotShowPromoIfNotOtherwiseEligible() {
        long oldTimestamp = System.currentTimeMillis() - TimeUnit.DAYS.toMillis(8);
        mSharedPreferencesManager.writeLong(
                ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP, oldTimestamp);

        when(mMockTracker.wouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET))))
                .thenReturn(false);
        when(mMockTracker.shouldTriggerHelpUi(eq(RESTORE_TABS_FEATURE), any())).thenReturn(false);

        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);

        verify(mMockTracker, never())
                .notifyEvent(eq(EventConstants.RESTORE_TABS_ON_FIRST_RUN_SHOW_PROMO));

        verify(mDelegate, never()).showPromo(anyList());
        verify(mForeignSessionHelperJniMock, never()).init(any(Profile.class));
    }

    @Test
    public void testOpenForeignSessionTabsAsBackgroundTabs_emptyList() {
        ForeignSessionHelper foreignSessionHelper = new ForeignSessionHelper(mProfile);
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, Collections.emptyList(), FormFactor.PHONE);
        int[] result =
                foreignSessionHelper.openForeignSessionTabsAsBackgroundTabs(
                        Collections.emptyList(), session, mTabCreatorManager);

        Assert.assertArrayEquals(new int[0], result);
        verify(mTabCreatorManager, never()).getTabCreator(/* incognito= */ false);
        verify(mForeignSessionHelperJniMock, never())
                .openForeignSessionTabsAsBackgroundTabs(any(), any(), any(), any());
    }

    @Test
    public void testOpenForeignSessionTabsAsBackgroundTabs_nonEmptyList() {
        ForeignSessionHelper foreignSessionHelper = new ForeignSessionHelper(mProfile);
        TabCreator tabCreator = mock(TabCreator.class);
        Tab newTab = mock(Tab.class);
        when(mTabCreatorManager.getTabCreator(/* incognito= */ false)).thenReturn(tabCreator);
        when(tabCreator.createNewTab(
                        any(LoadUrlParams.class), eq(TabLaunchType.FROM_RESTORE_TABS_UI), isNull()))
                .thenReturn(newTab);

        ForeignSessionTab tab1 =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 101);
        ForeignSessionTab tab2 =
                new ForeignSessionTab(JUnitTestGURLs.URL_2, "title2", 33L, 33L, 102);
        List<ForeignSessionTab> sessionTabs = List.of(tab1, tab2);

        ForeignSession session =
                new ForeignSession(
                        "test_tag",
                        "John's iPhone 6",
                        32L,
                        Collections.emptyList(),
                        FormFactor.PHONE);

        when(mForeignSessionHelperJniMock.openForeignSessionTabsAsBackgroundTabs(
                        eq(mNativeForeignSessionHelper),
                        eq(newTab),
                        eq(new int[] {101, 102}),
                        eq("test_tag")))
                .thenReturn(new int[] {7, Tab.INVALID_TAB_ID});

        var userActionTester = new UserActionTester();
        int[] result =
                foreignSessionHelper.openForeignSessionTabsAsBackgroundTabs(
                        sessionTabs, session, mTabCreatorManager);

        Assert.assertArrayEquals(new int[] {7, Tab.INVALID_TAB_ID}, result);
        Assert.assertEquals(1, userActionTester.getActionCount("MobileCrossDeviceTabJourney"));
        userActionTester.tearDown();

        verify(mForeignSessionHelperJniMock)
                .openForeignSessionTabsAsBackgroundTabs(
                        eq(mNativeForeignSessionHelper),
                        eq(newTab),
                        eq(new int[] {101, 102}),
                        eq("test_tag"));
    }

    @Test
    public void testOpenForeignSessionTabsInBackground_returnsIdsForTabModel() {
        ForeignSessionHelper foreignSessionHelper = new ForeignSessionHelper(mProfile);
        TabModel tabModel = mock(TabModel.class);
        when(tabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        ForeignSessionTab tab1 =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 101);
        ForeignSessionTab tab2 =
                new ForeignSessionTab(JUnitTestGURLs.URL_2, "title2", 33L, 33L, 102);
        ForeignSession session =
                new ForeignSession("test_tag", "iPhone", 32L, List.of(), FormFactor.PHONE);
        when(mForeignSessionHelperJniMock.openForeignSessionTabsInBackground(
                        mNativeForeignSessionHelper, tabModel, new int[] {101, 102}, "test_tag"))
                .thenReturn(new int[] {7, Tab.INVALID_TAB_ID});

        UserActionTester userActionTester = new UserActionTester();
        int[] result =
                foreignSessionHelper.openForeignSessionTabsInBackground(
                        List.of(tab1, tab2), session, tabModel);

        Assert.assertArrayEquals(new int[] {7, Tab.INVALID_TAB_ID}, result);
        Assert.assertEquals(1, userActionTester.getActionCount("MobileCrossDeviceTabJourney"));
        userActionTester.tearDown();
    }

    @Test
    public void testOpenForeignSessionTabsInBackground_skipsNativeForEmptyOrInvalidModel() {
        ForeignSessionHelper foreignSessionHelper = new ForeignSessionHelper(mProfile);
        ForeignSessionTab tab1 =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 101);
        ForeignSession session =
                new ForeignSession("test_tag", "iPhone", 32L, List.of(), FormFactor.PHONE);

        TabModel standardModel = mock(TabModel.class);
        when(standardModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        Assert.assertArrayEquals(
                new int[0],
                foreignSessionHelper.openForeignSessionTabsInBackground(
                        List.of(), session, standardModel));

        TabModel emptyModel = mock(TabModel.class);
        when(emptyModel.getTabModelType()).thenReturn(TabModelType.EMPTY);
        Assert.assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID},
                foreignSessionHelper.openForeignSessionTabsInBackground(
                        List.of(tab1), session, emptyModel));

        TabModel otrModel = mock(TabModel.class);
        when(otrModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(otrModel.isOffTheRecord()).thenReturn(true);
        Assert.assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID},
                foreignSessionHelper.openForeignSessionTabsInBackground(
                        List.of(tab1), session, otrModel));

        verify(mForeignSessionHelperJniMock, never())
                .openForeignSessionTabsInBackground(any(), any(), any(), any());
    }

    @Test
    public void testOpenForeignSessionTabsAsBackgroundTabs_nullTab() {
        ForeignSessionHelper foreignSessionHelper = new ForeignSessionHelper(mProfile);
        TabCreator tabCreator = mock(TabCreator.class);
        when(mTabCreatorManager.getTabCreator(/* incognito= */ false)).thenReturn(tabCreator);
        when(tabCreator.createNewTab(
                        any(LoadUrlParams.class), eq(TabLaunchType.FROM_RESTORE_TABS_UI), isNull()))
                .thenReturn(null);

        ForeignSessionTab tab1 =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 101);
        List<ForeignSessionTab> sessionTabs = List.of(tab1);

        ForeignSession session =
                new ForeignSession(
                        "test_tag",
                        "John's iPhone 6",
                        32L,
                        Collections.emptyList(),
                        FormFactor.PHONE);

        int[] result =
                foreignSessionHelper.openForeignSessionTabsAsBackgroundTabs(
                        sessionTabs, session, mTabCreatorManager);

        Assert.assertArrayEquals(new int[] {Tab.INVALID_TAB_ID}, result);
        verify(mForeignSessionHelperJniMock, never())
                .openForeignSessionTabsAsBackgroundTabs(any(), any(), any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_tabGroupsNotReady_skipsWithoutTrigger() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(false);
        setUpSyncedSession();
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.RestoreTabsOnFRE.PromoShowResult2",
                        RestoreTabsOnFREPromoShowResult.TAB_GROUPS_NOT_READY);

        maybeShowPromo();

        verify(mTabGroupSyncService, never()).isSavedBridgeSyncing();
        verify(mSyncService, never()).getTransportState();
        verify(mMockTracker, never()).shouldTriggerHelpUi(any(), any());
        verify(mDelegate, never()).showPromo(anyList());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_savedBridgeConfiguring_skipsWithoutTrigger() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(false);
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.TABS));
        when(mSyncService.getTransportState()).thenReturn(TransportState.CONFIGURING);
        setUpSyncedSession();
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.RestoreTabsOnFRE.PromoShowResult2",
                        RestoreTabsOnFREPromoShowResult.TAB_GROUPS_NOT_READY);

        maybeShowPromo();

        verify(mMockTracker, never()).shouldTriggerHelpUi(any(), any());
        verify(mDelegate, never()).showPromo(anyList());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_savedBridgeSyncing_showsPromoSkipsTransportState() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(true);
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.TABS));
        when(mSyncService.getTransportState()).thenReturn(TransportState.CONFIGURING);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mSyncService, never()).getTransportState();
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_transportActiveWithoutSavedBridge_showsPromo() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(false);
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.TABS));
        when(mSyncService.getTransportState()).thenReturn(TransportState.ACTIVE);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_syncPausedWithoutSavedBridge_showsPromo() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(false);
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of(UserSelectableType.TABS));
        when(mSyncService.getTransportState()).thenReturn(TransportState.PAUSED);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_tabsNotSelected_showsPromo() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(false);
        when(mSyncService.getSelectedTypes()).thenReturn(Set.of());
        setUpSyncedSession();

        maybeShowPromo();

        verify(mSyncService, never()).getTransportState();
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_nullSyncService_showsPromo() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SyncServiceFactory.setInstanceForTesting(null);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_tabGroupSyncDisabled_showsPromo() {
        setUpTabGroupSync(/* enabled= */ false);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mTabGroupSyncService, never()).isInitialized();
        verify(mSyncService, never()).getTransportState();
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_flagOff_ignoresTabGroupSync() {
        setUpTabGroupSync(/* enabled= */ true);
        setUpSyncedSession();

        maybeShowPromo();

        verify(mTabGroupSyncService, never()).isInitialized();
        verify(mSyncService, never()).getTransportState();
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_allAlreadyOpenGroups_skipsPromoBeforeTrigger() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(true);
        SavedTabGroup openGroup = createAlreadyOpenGroup("g1", "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(openGroup);

        ForeignSession onlyOpenSession =
                createSessionWithTabs(
                        "tag1",
                        32L,
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Open", 1L, 1L, 0, false, "t1"));
        setUpSyncedSessions(List.of(onlyOpenSession));

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.RestoreTabsOnFRE.PromoShowResult2",
                        RestoreTabsOnFREPromoShowResult.NO_RESTORABLE_TABS);
        maybeShowPromo();

        verify(mMockTracker, never()).shouldTriggerHelpUi(eq(RESTORE_TABS_FEATURE), any());
        verify(mDelegate, never()).showPromo(anyList());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreTabsFeatureHelper_secondSessionHasRestorableTabs_showsPromo() {
        setUpTabGroupSync(/* enabled= */ true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.isSavedBridgeSyncing()).thenReturn(true);
        SavedTabGroup openGroup = createAlreadyOpenGroup("g1", "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(openGroup);

        ForeignSession onlyOpenSession =
                createSessionWithTabs(
                        "tag1",
                        40L,
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Open", 1L, 1L, 0, false, "t1"));
        ForeignSession restorableSession =
                createSessionWithTabs(
                        "tag2",
                        32L,
                        new ForeignSessionTab(JUnitTestGURLs.URL_2, "Loose", 2L, 2L, 1));
        setUpSyncedSessions(List.of(onlyOpenSession, restorableSession));

        maybeShowPromo();

        verify(mMockTracker)
                .shouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET)));
        verify(mDelegate).showPromo(anyList());
    }

    @Test
    public void testRestoreTabsFeatureHelper_shutdownStarted_skipsPromo() {
        when(mProfile.shutdownStarted()).thenReturn(true);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.RestoreTabsOnFRE.PromoShowResult2",
                        RestoreTabsOnFREPromoShowResult.NULL_PROFILE);

        maybeShowPromo();

        verify(mMockTracker, never()).wouldTriggerHelpUi(any(), any());
        verify(mForeignSessionHelperJniMock, never()).init(any(Profile.class));
        verify(mDelegate, never()).showPromo(anyList());
        watcher.assertExpected();
    }

    @Test
    public void testRestoreTabsFeatureHelper_onProfileDestroyed_tearsDownHelper() {
        setUpSyncedSession();
        maybeShowPromo();
        verify(mForeignSessionHelperJniMock, times(1)).init(mProfile);
        verify(mDelegate).showPromo(anyList());

        // Destroying an unrelated profile must not tear down `mProfile`'s helper.
        ProfileManager.onProfileDestroyed(mOtherProfile);
        verify(mNativeForeignSessionHelper, never()).destroy();

        // Destroying `mProfile` destroys the active ForeignSessionHelper; subsequent destroy()
        // is a safe no-op.
        when(mProfile.shutdownStarted()).thenReturn(true);
        ProfileManager.onProfileDestroyed(mProfile);
        verify(mNativeForeignSessionHelper).destroy();
        verify(mMockTracker, never()).dismissed(any());
        mHelper.destroy();
        verify(mNativeForeignSessionHelper, times(1)).destroy();
    }

    @Test
    public void testRestoreTabsFeatureHelper_destroyWhilePromoShowing_dismissesTracker() {
        setUpSyncedSession();
        maybeShowPromo();
        verify(mDelegate).showPromo(anyList());

        mHelper.destroy();
        verify(mMockTracker, times(1)).dismissed(RESTORE_TABS_FEATURE);

        mHelper.destroy();
        verify(mMockTracker, times(1)).dismissed(RESTORE_TABS_FEATURE);
    }

    @Test
    public void testRestoreTabsFeatureHelper_maybeShowPromo_destroysPreviousPromoFirst() {
        setUpSyncedSession();
        maybeShowPromo();
        verify(mForeignSessionHelperJniMock, times(1)).init(mProfile);
        verify(mDelegate, times(1)).showPromo(anyList());

        when(mMockTracker.wouldTriggerHelpUi(
                        eq(RESTORE_TABS_FEATURE), eq(new FeatureProperties(UiFormat.BOTTOM_SHEET))))
                .thenReturn(false);
        maybeShowPromo();

        verify(mNativeForeignSessionHelper, times(1)).destroy();
        verify(mMockTracker, times(1)).dismissed(RESTORE_TABS_FEATURE);
        verify(mForeignSessionHelperJniMock, times(1)).init(mProfile);
        verify(mDelegate, times(1)).showPromo(anyList());
    }

    private static SavedTabGroup createAlreadyOpenGroup(String syncId, String... tabGuids) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.title = "Work";
        group.color = TabGroupColorId.BLUE;
        group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1L, 2L)));
        for (String guid : tabGuids) {
            SavedTabGroupTab savedTab = new SavedTabGroupTab();
            savedTab.syncId = guid;
            group.savedTabs.add(savedTab);
        }
        return group;
    }

    private static ForeignSession createSessionWithTabs(
            String tag, long modifiedTime, ForeignSessionTab... tabs) {
        return new ForeignSession(
                tag,
                "Pixel",
                modifiedTime,
                List.of(new ForeignSessionWindow(31L, 1, List.of(tabs))),
                FormFactor.PHONE);
    }

    private void setUpSyncedSessions(List<ForeignSession> sessions) {
        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.addAll(sessions);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(mNativeForeignSessionHelper, new ArrayList<>());
    }

    private void setUpTabGroupSync(boolean enabled) {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(enabled);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
    }

    /** Makes the foreign session helper report one phone with one tab. */
    private void setUpSyncedSession() {
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0));
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(new ForeignSessionWindow(31L, 1, tabs));
        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        doAnswer(
                        invocation -> {
                            List<ForeignSession> invokedSessions = invocation.getArgument(1);
                            invokedSessions.add(session);
                            return true;
                        })
                .when(mForeignSessionHelperJniMock)
                .getMobileAndTabletForeignSessions(mNativeForeignSessionHelper, new ArrayList<>());
    }

    private void maybeShowPromo() {
        mHelper.maybeShowPromo(
                mActivity,
                mProfile,
                mTabCreatorManager,
                /* regularTabModel= */ null,
                /* tabGroupUiActionHandlerSupplier= */ null,
                mBottomSheetController,
                mGTSTabListModelSizeSupplier,
                mScrollGTSToRestoredTabsCallback,
                /* modalDialogManagerSupplier= */ null);
    }
}
