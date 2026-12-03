// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Build.VERSION_CODES;
import android.view.View;

import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.util.Features;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.history.FilterSheetCoordinator.FilterItem;
import org.chromium.chrome.browser.history.HistoryProvider.TimePeriodOption;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProviderJni;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.prefs.PrefChangeRegistrarJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.FakeIdentityManager;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * Unit tests for {@link HistoryContentManager}.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class HistoryContentManagerUnitTest {
    private static final long FAKE_LARGE_ICON_BRIDGE_NATIVE_PTR = 1L;
    private static final long FAKE_PREF_CHANGE_REGISTRAR_NATIVE_PTR = 2L;

    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameters(name = "{index}_isIdentityMgr={0}")
    public static Collection parameters() {
        return Arrays.asList(false, true);
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private Activity mActivity;
    private final IdentityManager mIdentityManager = new FakeIdentityManager();
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private HistoryContentManager.Observer mObserver;
    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private SelectionDelegate<HistoryItem> mSelectionDelegate;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private Tab mTab;
    @Mock private Supplier<Tab> mTabSupplier;
    @Mock private HistoryUmaRecorder mUmaRecorder;
    @Mock private HistoryProvider mHistoryProvider;
    @Mock private HistoryProvider mUnusedHistoryProvider;
    @Mock private AsyncTabLauncher mRegularAsyncTabLauncher;
    @Mock private AsyncTabLauncher mIncognitoAsyncTabLauncher;
    @Mock private HistoryUrlOpener mUrlOpener;
    @Mock private CriticalActionLinkoutLauncher mCriticalActionLinkoutLauncher;
    private final CriticalActionLinkoutLauncher.Factory mCriticalActionLinkoutLauncherFactory =
            (activity, profile, modalDialogManagerSupplier, tabSupplier) ->
                    mCriticalActionLinkoutLauncher;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    @Mock private LargeIconBridgeJni mLargeIconBridgeJni;
    @Mock private IdentityServicesProviderJni mIdentityServicesProviderJni;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private UserPrefsJni mUserPrefsJni;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrarJni mPrefChangeRegistrarJni;
    @Mock private BrowsingHistoryBridge.Natives mBrowsingHistoryBridgeJni;
    @Captor private ArgumentCaptor<SyncService.SyncStateChangedListener> mSyncListenerCaptor;
    private final boolean mIsIdentityManagerSourceOfAccounts;

    private HistoryContentManager mHistoryContentManager;

    public HistoryContentManagerUnitTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeJni);
        when(mLargeIconBridgeJni.init()).thenReturn(FAKE_LARGE_ICON_BRIDGE_NATIVE_PTR);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIdentityServicesProviderJni.getSigninManager(any())).thenReturn(mSigninManager);
        when(mIdentityServicesProviderJni.getIdentityManager(any())).thenReturn(mIdentityManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        IdentityServicesProviderJni.setInstanceForTesting(mIdentityServicesProviderJni);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);
        PrefChangeRegistrarJni.setInstanceForTesting(mPrefChangeRegistrarJni);
        when(mPrefChangeRegistrarJni.init(any(), eq(mPrefService)))
                .thenReturn(FAKE_PREF_CHANGE_REGISTRAR_NATIVE_PTR);
        BrowsingHistoryBridgeJni.setInstanceForTesting(mBrowsingHistoryBridgeJni);
        when(mSigninAndHistorySyncActivityLauncher
                        .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                                any(), any(), any(), any(), any(), any(), any(), any(), any(),
                                anyInt()))
                .thenReturn(mSigninCoordinator);
        // The actor filter consults GlicEnabling; keep it off so no native call is made.
        GlicEnabling.setEnabledForTesting(false);

        mHistoryContentManager =
                HistoryContentManager.create(
                        mWindowAndroid,
                        mActivity,
                        mObserver,
                        /* isSeparateActivity= */ false,
                        mProfile,
                        /* shouldShowPrivacyDisclaimers= */ false,
                        /* shouldShowClearDataIfAvailable= */ false,
                        mSelectionDelegate,
                        SupplierUtils.of(mBottomSheetController),
                        mModalDialogManagerSupplier,
                        mSnackbarManager,
                        mActivityResultTracker,
                        mTabSupplier,
                        () -> {},
                        mUmaRecorder,
                        mHistoryProvider,
                        null,
                        false,
                        false,
                        /* shouldClusterByDomain= */ false,
                        null,
                        mRegularAsyncTabLauncher,
                        mIncognitoAsyncTabLauncher,
                        mUrlOpener,
                        mCriticalActionLinkoutLauncherFactory,
                        mSigninAndHistorySyncActivityLauncher,
                        mDeviceLockActivityLauncher);
    }

    @Test
    public void testOpenUrlInSameTab() {
        when(mTabSupplier.get()).thenReturn(mTab);
        mHistoryContentManager.openUrl(
                new GURL("https://test.com"),
                /* isIncognito= */ false,
                /* createNewTab= */ false,
                /* runCallback= */ false);
        verify(mTab).loadUrl(any());
    }

    @Test
    public void testOpenUrlInSameTab_CurrentTabIsNullFallsBackToNewTab() {
        when(mTabSupplier.get()).thenReturn(null);
        mHistoryContentManager.openUrl(
                new GURL("https://test.com"),
                /* isIncognito= */ false,
                /* createNewTab= */ false,
                /* runCallback= */ false);
        verify(mRegularAsyncTabLauncher).launchNewTab(any(), anyInt(), any());
    }

    @Test
    public void testOpenUrlInNewTab_Regular() {
        mHistoryContentManager.openUrl(
                new GURL("https://test.com"),
                /* isIncognito= */ false,
                /* createNewTab= */ true,
                /* runCallback= */ false);
        verify(mRegularAsyncTabLauncher).launchNewTab(any(), anyInt(), any());
    }

    @Test
    public void testOpenUrlInNewTab_Incognito() {
        mHistoryContentManager.openUrl(
                new GURL("https://test.com"),
                /* isIncognito= */ true,
                /* createNewTab= */ true,
                /* runCallback= */ false);
        verify(mIncognitoAsyncTabLauncher).launchNewTab(any(), anyInt(), any());
    }

    @Test
    public void testOpenUrl_SeparateActivityDelegatesToUrlOpener() {
        HistoryContentManager separateActivityManager =
                HistoryContentManager.create(
                        mWindowAndroid,
                        mActivity,
                        mObserver,
                        /* isSeparateActivity= */ true,
                        mProfile,
                        /* shouldShowPrivacyDisclaimers= */ false,
                        /* shouldShowClearDataIfAvailable= */ false,
                        mSelectionDelegate,
                        SupplierUtils.of(mBottomSheetController),
                        mModalDialogManagerSupplier,
                        mSnackbarManager,
                        mActivityResultTracker,
                        /* tabSupplier= */ null,
                        () -> {},
                        mUmaRecorder,
                        mHistoryProvider,
                        /* appId= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ false,
                        /* shouldClusterByDomain= */ false,
                        /* openHistoryItemCallback= */ null,
                        mRegularAsyncTabLauncher,
                        mIncognitoAsyncTabLauncher,
                        mUrlOpener,
                        mCriticalActionLinkoutLauncherFactory,
                        mSigninAndHistorySyncActivityLauncher,
                        mDeviceLockActivityLauncher);
        GURL url = new GURL("https://test.com");
        separateActivityManager.openUrl(
                url, /* isIncognito= */ false, /* createNewTab= */ true, /* runCallback= */ false);
        verify(mUrlOpener).openUrl(url, /* isIncognito= */ false, /* createNewTab= */ true);
    }

    @Test
    public void testOpenItemsInNewTab_MultipleIncognitoDelegatesToUrlOpener() {
        GURL url1 = new GURL("https://test1.com");
        GURL url2 = new GURL("https://test2.com");
        HistoryItem item1 =
                new HistoryItem(
                        url1,
                        "test1.com",
                        "Test 1",
                        /* appId= */ null,
                        /* mostRecentJavaTimestamp= */ 0L,
                        Collections.emptyMap(),
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ false);
        HistoryItem item2 =
                new HistoryItem(
                        url2,
                        "test2.com",
                        "Test 2",
                        /* appId= */ null,
                        /* mostRecentJavaTimestamp= */ 0L,
                        Collections.emptyMap(),
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ false);
        mHistoryContentManager.openItemsInNewTab(
                Arrays.asList(item1, item2), /* isIncognito= */ true);
        verify(mUrlOpener).openUrlsInNewTabs(Arrays.asList(url1, url2), /* isIncognito= */ true);
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_TIME)
    public void testTimePeriodFilterSelectionRecordsHistogram() {
        HistoryFilterChip<TimePeriodOption> chip =
                mHistoryContentManager.getTimePeriodFilterForTesting();
        TimePeriodOption yesterday =
                new TimePeriodOption(
                        TimePeriodOptionId.YESTERDAY,
                        "Yesterday",
                        /* beginTimeMs= */ 1000L,
                        /* endTimeMs= */ 2000L);

        // Selecting an option records its id.
        chip.onItemSelected(new FilterItem<>(yesterday, /* icon= */ null, yesterday.label));
        verify(mUmaRecorder).recordTimePeriodFilterSelected(TimePeriodOptionId.YESTERDAY);

        // Deselecting the option is recorded as "All time".
        chip.onItemSelected(null);
        verify(mUmaRecorder).recordTimePeriodFilterSelected(TimePeriodOptionId.ALL_TIME);

        // "Clear all" resets the filter without recording a time period selection.
        chip.onItemSelected(new FilterItem<>(yesterday, /* icon= */ null, yesterday.label));
        clearInvocations(mUmaRecorder);
        mHistoryContentManager.getResetFiltersButtonForTesting().performClick();
        assertFalse(chip.isSelected());
        verify(mUmaRecorder).recordClearAllFilters();
        verify(mUmaRecorder, never()).recordTimePeriodFilterSelected(anyInt());
    }

    @Test
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Features.EnableFeatures({
        ChromeFeatureList.APP_SPECIFIC_HISTORY,
        ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_ACTOR,
        ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2
    })
    public void testCreateForPageInfo_FilterChipsDisabled() {
        when(mBrowsingHistoryBridgeJni.isBrowsingHistoryFilterByDeviceEnabled()).thenReturn(true);
        HistoryContentManager pageInfoContentManager =
                HistoryContentManager.createForPageInfo(
                        mActivity,
                        mObserver,
                        mProfile,
                        "www.example.com",
                        mTabSupplier,
                        mUmaRecorder,
                        mHistoryProvider,
                        mRegularAsyncTabLauncher,
                        mIncognitoAsyncTabLauncher,
                        mCriticalActionLinkoutLauncherFactory);
        pageInfoContentManager.startLoadingItems();

        assertFalse(pageInfoContentManager.showAppFilter());
        assertFalse(pageInfoContentManager.showHostFilter());
        assertFalse(pageInfoContentManager.showClientFilter());
        assertFalse(pageInfoContentManager.showActorFilter());
        assertFalse(pageInfoContentManager.hasFilterList());
        assertEquals("www.example.com", pageInfoContentManager.getAdapter().getHostNameForTest());
        assertFalse(pageInfoContentManager.getAdapter().hasListHeader());
        assertEquals(
                View.GONE,
                pageInfoContentManager
                        .getAppFilterForTesting()
                        .getChipViewForTesting()
                        .getVisibility());
        assertEquals(
                View.GONE,
                pageInfoContentManager
                        .getHostFilterForTesting()
                        .getChipViewForTesting()
                        .getVisibility());
        assertEquals(
                View.GONE,
                pageInfoContentManager
                        .getClientFilterForTesting()
                        .getChipViewForTesting()
                        .getVisibility());
        assertEquals(
                View.GONE,
                pageInfoContentManager
                        .getActorFilterForTesting()
                        .getChipViewForTesting()
                        .getVisibility());
    }

    @Test
    public void testCreate_offTheRecordProfile_asserts() {
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);
        Supplier<BottomSheetController> bottomSheetController =
                SupplierUtils.of(mBottomSheetController);
        Runnable hideSoftKeyboard = () -> {};
        clearInvocations(mSigninManager, mLargeIconBridgeJni, mPrefChangeRegistrarJni);

        assertThrows(
                AssertionError.class,
                () ->
                        HistoryContentManager.create(
                                mWindowAndroid,
                                mActivity,
                                mObserver,
                                /* isSeparateActivity= */ false,
                                mOtrProfile,
                                /* shouldShowPrivacyDisclaimers= */ false,
                                /* shouldShowClearDataIfAvailable= */ false,
                                mSelectionDelegate,
                                bottomSheetController,
                                mModalDialogManagerSupplier,
                                mSnackbarManager,
                                mActivityResultTracker,
                                mTabSupplier,
                                hideSoftKeyboard,
                                mUmaRecorder,
                                mUnusedHistoryProvider,
                                /* appId= */ null,
                                /* launchedForApp= */ false,
                                /* showAppFilter= */ false,
                                /* shouldClusterByDomain= */ false,
                                /* openHistoryItemCallback= */ null,
                                mRegularAsyncTabLauncher,
                                mIncognitoAsyncTabLauncher,
                                mUrlOpener,
                                mCriticalActionLinkoutLauncherFactory,
                                mSigninAndHistorySyncActivityLauncher,
                                mDeviceLockActivityLauncher));

        verify(mUnusedHistoryProvider, never()).setObserver(any());
        verify(mSigninManager, never()).addSignInStateObserver(any());
        verify(mLargeIconBridgeJni, never()).init();
        verify(mPrefChangeRegistrarJni, never()).init(any(), any());
    }

    @Test
    public void testCreateForPageInfo_offTheRecordProfile_asserts() {
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);
        clearInvocations(mSigninManager, mLargeIconBridgeJni, mPrefChangeRegistrarJni);

        assertThrows(
                AssertionError.class,
                () ->
                        HistoryContentManager.createForPageInfo(
                                mActivity,
                                mObserver,
                                mOtrProfile,
                                "www.example.com",
                                mTabSupplier,
                                mUmaRecorder,
                                mUnusedHistoryProvider,
                                mRegularAsyncTabLauncher,
                                mIncognitoAsyncTabLauncher,
                                mCriticalActionLinkoutLauncherFactory));

        verify(mUnusedHistoryProvider, never()).setObserver(any());
        verify(mSigninManager, never()).addSignInStateObserver(any());
        verify(mLargeIconBridgeJni, never()).init();
        verify(mPrefChangeRegistrarJni, never()).init(any(), any());
    }

    @Test
    public void testOnDestroyed_cleansUpObserversAndProvider() {
        verify(mSigninManager).addSignInStateObserver(mHistoryContentManager);
        verify(mHistoryProvider).setObserver(mHistoryContentManager.getAdapter());
        verify(mSyncService).addSyncStateChangedListener(mSyncListenerCaptor.capture());

        mHistoryContentManager.onDestroyed();

        verify(mHistoryProvider).destroy();
        verify(mLargeIconBridgeJni).destroy(FAKE_LARGE_ICON_BRIDGE_NATIVE_PTR);
        assertNull(mHistoryContentManager.getLargeIconBridge());
        verify(mSigninManager).removeSignInStateObserver(mHistoryContentManager);
        verify(mPrefChangeRegistrarJni).destroy(FAKE_PREF_CHANGE_REGISTRAR_NATIVE_PTR);
        verify(mSyncService).removeSyncStateChangedListener(mSyncListenerCaptor.getValue());
    }

    private static HistoryItem createHistoryItem(int index) {
        GURL url = new GURL("https://example.com/" + index);
        long timestamp = 1_000_000L - index * 1_000L;
        return new HistoryItem(
                url,
                "example.com",
                "Title " + index,
                /* appId= */ null,
                timestamp,
                Map.of(url, new long[] {timestamp}),
                /* blockedVisit= */ false,
                /* isActorVisit= */ false);
    }

    @Test
    public void testScrollNearBottomWhileLoadingRetriesPendingWebHistory() {
        HistoryContentManager.setScrollToLoadDisabledForTesting(false);
        HistoryAdapter adapter = mHistoryContentManager.getAdapter();
        RecyclerView recyclerView = mHistoryContentManager.getRecyclerView();

        int[] lastVisiblePosition = {0};
        recyclerView.setLayoutManager(
                new LinearLayoutManager(mActivity) {
                    @Override
                    public int findLastVisibleItemPosition() {
                        return lastVisiblePosition[0];
                    }
                });

        // Populate enough items that position 0 is not within the 25-item bottom threshold.
        List<HistoryItem> items = new ArrayList<>();
        for (int i = 0; i < 30; i++) {
            items.add(createHistoryItem(i));
        }

        mHistoryContentManager.startLoadingItems();
        adapter.onQueryHistoryComplete(items, /* hasMorePotentialMatches= */ true);
        adapter.loadMoreItems();
        verify(mHistoryProvider).queryHistoryContinuation();

        // Downward scroll far from the bottom does not retry.
        lastVisiblePosition[0] = 0;
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 10);
        verify(mHistoryProvider, never()).retryPendingWebHistoryNow();

        // Layout-driven onScrolled(0, 0) near the bottom does not retry.
        lastVisiblePosition[0] = adapter.getItemCount() - 1;
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 0);
        verify(mHistoryProvider, never()).retryPendingWebHistoryNow();

        // Upward scroll near the bottom does not retry.
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ -10);
        verify(mHistoryProvider, never()).retryPendingWebHistoryNow();

        // Downward scroll near the bottom while loading retries immediately.
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 10);
        verify(mHistoryProvider).retryPendingWebHistoryNow();

        // Additional scroll frames within the cooldown do not trigger another retry.
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 10);
        verify(mHistoryProvider, times(1)).retryPendingWebHistoryNow();

        // After the cooldown elapses, a subsequent downward scroll can retry again.
        mFakeTimeTestRule.advanceMillis(
                HistoryContentManager.RETRY_PENDING_WEB_HISTORY_COOLDOWN_MS);
        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 10);
        verify(mHistoryProvider, times(2)).retryPendingWebHistoryNow();
    }

    @Test
    public void testScrollWhileLoadingDoesNotRetryWhenScrollToLoadDisabled() {
        HistoryContentManager.setScrollToLoadDisabledForTesting(true);
        HistoryAdapter adapter = mHistoryContentManager.getAdapter();
        RecyclerView recyclerView = mHistoryContentManager.getRecyclerView();

        recyclerView.setLayoutManager(
                new LinearLayoutManager(mActivity) {
                    @Override
                    public int findLastVisibleItemPosition() {
                        return adapter.getItemCount() - 1;
                    }
                });

        mHistoryContentManager.startLoadingItems();
        adapter.onQueryHistoryComplete(
                List.of(createHistoryItem(0)), /* hasMorePotentialMatches= */ true);
        adapter.loadMoreItems();

        mHistoryContentManager.onRecyclerViewScrolled(/* dy= */ 10);
        verify(mHistoryProvider, never()).retryPendingWebHistoryNow();
    }
}
