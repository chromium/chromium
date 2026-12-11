// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.flags.ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.USE_WEB_UI_NTP_ANDROID;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.FEED;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.MAIN;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.NTP_CARDS;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.SINGLE_THEME_COLLECTION;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME_COLLECTIONS;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME_TIP;

import android.content.Context;
import android.os.Build;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ViewFlipper;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.feed.FeedFeatures;
import org.chromium.chrome.browser.feed.FeedServiceBridge;
import org.chromium.chrome.browser.feed.FeedServiceBridgeJni;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.ntp_customization.ntp_cards.NtpCardsCoordinator;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpThemeCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridge;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridge.NativeNtpThemeCollectionBridge;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.NtpThemeCollectionBridgeJni;
import org.chromium.chrome.browser.ntp_customization.theme.tip.NtpThemeTipCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme_sync.CrossDeviceThemeTracker;
import org.chromium.chrome.browser.ntp_customization.theme_sync.NtpThemeSyncHistoryCoordinator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;

/** Unit tests for {@link NtpCustomizationCoordinator} */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.R)
public class NtpCustomizationCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private NtpThemeCollectionBridge.Natives mNtpThemeCollectionBridgeJni;
    @Mock private CrossDeviceThemeTracker.Natives mCrossDeviceThemeTrackerJni;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private NtpCustomizationMediator mMediator;
    @Mock private NtpThemeCoordinator mNtpThemeCoordinator;
    @Mock private Profile mMockProfile;
    @Mock private TemplateUrlService mMockTemplateUrlService;
    @Mock private PrefService mMockPrefService;
    @Mock private FeedServiceBridge.Natives mMockFeedServiceBridgeJni;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModuleRegistry mModuleRegistry;
    @Mock private SnackbarManager mSnackbarManager;

    private Context mContext;
    private NtpCustomizationCoordinator mNtpCustomizationCoordinator;
    private ViewFlipper mViewFlipper;
    private View mContentView;
    private EdgeToEdgeStateProvider mEdgeToEdgeStateProvider;
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();

    private JniUniquePtr<NativeNtpThemeCollectionBridge> mNativeNtpThemeCollectionBridge;

    @Before
    public void setUp() {
        NtpCustomizationMediator.setPrefChangeRegistrarForTesting(mPrefChangeRegistrar);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mViewFlipper =
                (ViewFlipper)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.ntp_customization_bottom_sheet, /* root= */ null);
        mContentView =
                LayoutInflater.from(mContext)
                        .inflate(
                                R.layout.ntp_customization_ntp_cards_bottom_sheet,
                                /* root= */ null);

        mProfileSupplier.set(mMockProfile);
        when(mMockProfile.getOriginalProfile()).thenReturn(mMockProfile);
        TemplateUrlServiceFactory.setInstanceForTesting(mMockTemplateUrlService);
        UserPrefs.setPrefServiceForTesting(mMockProfile, mMockPrefService);
        FeedFeatures.setFakePrefsForTest(mMockPrefService);
        FeedServiceBridgeJni.setInstanceForTesting(mMockFeedServiceBridgeJni);
        when(mMockFeedServiceBridgeJni.isEnabled(mMockProfile)).thenReturn(true);
        NtpThemeCollectionBridgeJni.setInstanceForTesting(mNtpThemeCollectionBridgeJni);
        mNativeNtpThemeCollectionBridge = JniUniquePtr.createForTesting(1L);
        when(mNtpThemeCollectionBridgeJni.init(any(), any()))
                .thenReturn(mNativeNtpThemeCollectionBridge);
        CrossDeviceThemeTracker.setInstanceForTesting(mCrossDeviceThemeTrackerJni);
        mEdgeToEdgeStateProvider = NtpCustomizationTestHelper.setupEdgeToEdge(mWindowAndroid);

        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        MAIN,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setViewFlipperForTesting(mViewFlipper);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
    }

    @After
    public void tearDown() {
        mNativeNtpThemeCollectionBridge.destroy();
        mEdgeToEdgeStateProvider.detach();
    }

    @Test
    public void testShowBottomSheet() {
        mNtpCustomizationCoordinator.showBottomSheet();
        verify(mMediator).showBottomSheet(eq(MAIN));
    }

    @Test
    public void testShowThemeTipBottomSheet() {
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        THEME_TIP,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
        mNtpCustomizationCoordinator.showBottomSheet();
        verify(mMediator).showBottomSheet(eq(THEME_TIP));
    }

    @Test
    public void testBottomSheetDelegateImplementation() {
        BottomSheetDelegate delegate =
                mNtpCustomizationCoordinator.getBottomSheetDelegateForTesting();

        // Verifies each implementation calls the corresponding method of the mediator.
        delegate.registerBottomSheetLayout(11, mContentView);
        assertEquals(mViewFlipper, mContentView.getParent());
        verify(mMediator).registerBottomSheetLayout(11);

        delegate.backPressOnCurrentBottomSheet();
        verify(mMediator).backPressOnCurrentBottomSheet();
    }

    @Test
    public void testShouldShowAloneInBottomSheetDelegate() {
        // Verifies that if being requested to show the main bottom sheet with its full navigation
        // flow, shouldShowAlone() should return False.
        assertFalse(
                mNtpCustomizationCoordinator.getBottomSheetDelegateForTesting().shouldShowAlone());

        // Verifies that if being requested to show the NTP Cards bottom sheet alone,
        // shouldShowAlone returns True.
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        NTP_CARDS,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        assertTrue(
                mNtpCustomizationCoordinator.getBottomSheetDelegateForTesting().shouldShowAlone());

        // Verifies that if being requested to show the Feed settings bottom sheet alone,
        // shouldShowAlone return True.
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        FEED,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        assertTrue(
                mNtpCustomizationCoordinator.getBottomSheetDelegateForTesting().shouldShowAlone());
    }

    @Test
    public void testInitBottomSheetContent() {
        // Verifies that if the bottom sheet type is MAIN, backPressOnCurrentBottomSheet() is called
        // to handle back presses.
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        MAIN,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
        BottomSheetContent bottomSheetContent =
                mNtpCustomizationCoordinator.initBottomSheetContent(mContentView);
        bottomSheetContent.handleBackPress();
        verify(mMediator).backPressOnCurrentBottomSheet();

        // Verifies that if the bottom sheet type is THEME_TIP, backPressOnCurrentBottomSheet() is
        // called to handle back presses.
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        THEME_TIP,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
        bottomSheetContent = mNtpCustomizationCoordinator.initBottomSheetContent(mContentView);
        bottomSheetContent.handleBackPress();
        verify(mMediator, times(2)).backPressOnCurrentBottomSheet();

        // Verifies that if the bottom sheet type is not MAIN or THEME_TIP, dismissBottomSheet() is
        // called to handle back presses.
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        NTP_CARDS,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
        bottomSheetContent = mNtpCustomizationCoordinator.initBottomSheetContent(mContentView);
        bottomSheetContent.handleBackPress();
        verify(mMediator).dismissBottomSheet(/* animate= */ eq(true));

        clearInvocations(mMediator);
        mNtpCustomizationCoordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        FEED,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        mNtpCustomizationCoordinator.setMediatorForTesting(mMediator);
        bottomSheetContent = mNtpCustomizationCoordinator.initBottomSheetContent(mContentView);
        bottomSheetContent.handleBackPress();
        verify(mMediator).dismissBottomSheet(/* animate= */ eq(true));
    }

    @Test
    public void testGetOptionClickListener() {
        View.OnClickListener listener =
                mNtpCustomizationCoordinator.getOptionClickListener(NTP_CARDS);

        listener.onClick(new View(mContext));
        assertNotNull(mNtpCustomizationCoordinator.getNtpCardsCoordinatorForTesting());
        verify(mMediator).showBottomSheet(eq(NTP_CARDS));
    }

    @Test
    public void testDestroy() {
        NtpCardsCoordinator ntpCardsCoordinator = mock(NtpCardsCoordinator.class);
        mNtpCustomizationCoordinator.setNtpCardsCoordinatorForTesting(ntpCardsCoordinator);
        NtpThemeTipCoordinator ntpThemeTipCoordinator = mock(NtpThemeTipCoordinator.class);
        mNtpCustomizationCoordinator.setNtpThemeTipCoordinatorForTesting(ntpThemeTipCoordinator);
        NtpThemeSyncHistoryCoordinator ntpThemeSyncHistoryCoordinator =
                mock(NtpThemeSyncHistoryCoordinator.class);
        mNtpCustomizationCoordinator.setNtpThemeSyncHistoryCoordinatorForTesting(
                ntpThemeSyncHistoryCoordinator);

        mNtpCustomizationCoordinator.destroy();

        assertEquals(0, mViewFlipper.getChildCount());
        verify(mMediator).destroy();
        verify(ntpCardsCoordinator).destroy();
        verify(ntpThemeTipCoordinator).destroy();
        verify(ntpThemeSyncHistoryCoordinator).destroy();
    }

    @Test
    public void testBottomSheetDelegateImplementation_showBottomSheetForTheme() {
        BottomSheetDelegate delegate =
                mNtpCustomizationCoordinator.getBottomSheetDelegateForTesting();
        mNtpCustomizationCoordinator.setNtpThemeCoordinatorForTesting(mNtpThemeCoordinator);

        delegate.showBottomSheet(THEME_COLLECTIONS);
        verify(mMediator).showBottomSheet(eq(THEME_COLLECTIONS));
        verify(mNtpThemeCoordinator).initializeBottomSheetContent(eq(THEME_COLLECTIONS));

        delegate.showBottomSheet(SINGLE_THEME_COLLECTION);
        verify(mMediator).showBottomSheet(eq(SINGLE_THEME_COLLECTION));
        verify(mNtpThemeCoordinator).initializeBottomSheetContent(eq(SINGLE_THEME_COLLECTION));
    }

    @Test
    @EnableFeatures({NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testShowBottomSheet_SyncEnabled() {
        mNtpCustomizationCoordinator.showBottomSheet();
        assertNotNull(mNtpCustomizationCoordinator.getNtpThemeSyncHistoryCoordinatorForTesting());
    }

    @Test
    @EnableFeatures({NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testThemeSyncHistoryPreparedEachTimeMainBottomSheetIsShown() {
        // Uses the real mediator so that back navigation to the main bottom sheet goes through
        // the coordinator's showMainBottomSheet().
        NtpCustomizationCoordinator coordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        MAIN,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        coordinator.setViewFlipperForTesting(mViewFlipper);
        NtpThemeSyncHistoryCoordinator ntpThemeSyncHistoryCoordinator =
                mock(NtpThemeSyncHistoryCoordinator.class);
        coordinator.setNtpThemeSyncHistoryCoordinatorForTesting(ntpThemeSyncHistoryCoordinator);

        // Opens the main bottom sheet.
        coordinator.showBottomSheet();
        verify(ntpThemeSyncHistoryCoordinator).prepareToShow();

        // Navigates to a sub bottom sheet and back to the main bottom sheet.
        BottomSheetDelegate delegate = coordinator.getBottomSheetDelegateForTesting();
        delegate.registerBottomSheetLayout(FEED, mContentView);
        delegate.showBottomSheet(FEED);
        delegate.backPressOnCurrentBottomSheet();
        verify(ntpThemeSyncHistoryCoordinator, times(2)).prepareToShow();
    }

    @Test
    @DisableFeatures({NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testShowBottomSheet_SyncDisabled() {
        testShowBottomSheetDoesNotCreateThemeSyncHistoryImpl(/* isDesktop= */ false);
    }

    @Test
    @EnableFeatures({NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC, USE_WEB_UI_NTP_ANDROID})
    public void testShowBottomSheet_webUiNtpEnabled_doesNotCreateThemeSyncHistory() {
        testShowBottomSheetDoesNotCreateThemeSyncHistoryImpl(/* isDesktop= */ true);
    }

    @Test
    @EnableFeatures({NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testShowBottomSheet_policyThemeColorSet_doesNotCreateThemeSyncHistory() {
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(policyManager.getPolicyThemeColor()).thenReturn(0xFF1A73E8);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);

        testShowBottomSheetDoesNotCreateThemeSyncHistoryImpl(/* isDesktop= */ false);
    }

    /**
     * Verifies that {@link NtpThemeSyncHistoryCoordinator} is not created when showing the main
     * bottom sheet.
     */
    private void testShowBottomSheetDoesNotCreateThemeSyncHistoryImpl(boolean isDesktop) {
        DeviceInfo.setIsDesktopForTesting(isDesktop);
        NtpCustomizationCoordinator coordinator =
                new NtpCustomizationCoordinator(
                        mContext,
                        mBottomSheetController,
                        mProfileSupplier,
                        MAIN,
                        mWindowAndroid,
                        mModuleRegistry,
                        mSnackbarManager);
        coordinator.setViewFlipperForTesting(mViewFlipper);
        coordinator.setMediatorForTesting(mMediator);
        coordinator.showBottomSheet();
        assertNull(coordinator.getNtpThemeSyncHistoryCoordinatorForTesting());
    }
}
