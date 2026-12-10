// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.device_reauth.ReauthenticatorBridge;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.LoadHint;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridge;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridgeJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProviderJni;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;

import java.util.Arrays;
import java.util.Collection;
import java.util.function.DoubleConsumer;

/**
 * Unit tests for {@link BookmarkPane}.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.BOOKMARK_PANE_ANDROID)
@DisableFeatures({
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG
})
public class BookmarkPaneUnitTest {
    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameters(name = "{index}_isIdentityMgr={0}")
    public static Collection parameters() {
        return Arrays.asList(false, true);
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();

    @Mock private DoubleConsumer mOnToolbarAlphaChange;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private BookmarkBridge.Natives mBookmarkBridgeNatives;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryNatives;
    @Mock private SigninManager mSigninManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private IdentityServicesProvider.Natives mIdentityServicesProvider;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private BookmarkOpener mBookmarkOpener;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    @Mock private ImageServiceBridge.Natives mImageServiceBridgeNatives;
    @Mock private FaviconHelper.Natives mFaviconHelperNatives;
    @Mock private SyncService mSyncService;
    @Mock private ReauthenticatorBridge mReauthenticatorBridge;

    private BookmarkPane mBookmarkPane;
    private final boolean mIsIdentityManagerSourceOfAccounts;

    public BookmarkPaneUnitTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() {
        PrefService prefService = PrefService.createForTesting();
        prefService.setInteger(
                Pref.BOOKMARKS_ROW_DISPLAY, BookmarkUiPrefs.BookmarkRowDisplayPref.VISUAL);
        prefService.setInteger(
                Pref.BOOKMARKS_ROW_SORT_ORDER, BookmarkUiPrefs.BookmarkRowSortOrder.MANUAL);
        UserPrefs.setPrefServiceForTesting(mProfile, prefService);
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        mProfileProviderSupplier.set(mProfileProvider);
        when(mBookmarkBridgeNatives.nativeGetForProfile(any())).thenReturn(mBookmarkModel);
        BookmarkBridgeJni.setInstanceForTesting(mBookmarkBridgeNatives);
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryNatives);
        when(mIdentityServicesProvider.getSigninManager(any())).thenReturn(mSigninManager);
        when(mSigninManager.getIdentityManager()).thenReturn(mIdentityManager);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        IdentityServicesProviderJni.setInstanceForTesting(mIdentityServicesProvider);
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeNatives);
        when(mFaviconHelperNatives.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperNatives);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        ReauthenticatorBridge.setInstanceForTesting(mReauthenticatorBridge);

        // The promo coordinator is now assigned unconditionally, so the factory must not
        // return null.
        when(mSigninAndHistorySyncActivityLauncher
                        .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                                any(), any(), any(), any(), any(), any(), any(), any(), any(),
                                anyInt()))
                .thenReturn(mSigninCoordinator);

        mBookmarkPane =
                new BookmarkPane(
                        mOnToolbarAlphaChange,
                        mWindowAndroid,
                        Robolectric.buildActivity(TestActivity.class).setup().get(),
                        mSnackbarManager,
                        () -> mBottomSheetController,
                        mActivityResultTracker,
                        mProfileProviderSupplier,
                        (profile) -> mBookmarkOpener,
                        mBookmarkManagerOpener,
                        (profile) -> mPriceDropNotificationManager,
                        mSigninAndHistorySyncActivityLauncher,
                        mDeviceLockActivityLauncher);
    }

    @Test
    public void testNotifyLoadHint() {
        assertEquals(0, mBookmarkPane.getRootView().getChildCount());

        mBookmarkPane.notifyLoadHint(LoadHint.HOT);
        assertNotEquals(0, mBookmarkPane.getRootView().getChildCount());

        mBookmarkPane.notifyLoadHint(LoadHint.COLD);
        assertEquals(0, mBookmarkPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileHot() {
        mBookmarkPane.notifyLoadHint(LoadHint.HOT);
        mBookmarkPane.destroy();
        assertEquals(0, mBookmarkPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileCold() {
        mBookmarkPane.notifyLoadHint(LoadHint.HOT);
        mBookmarkPane.notifyLoadHint(LoadHint.COLD);
        mBookmarkPane.destroy();
        assertEquals(0, mBookmarkPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_NoLoadHint() {
        mBookmarkPane.destroy();
        assertEquals(0, mBookmarkPane.getRootView().getChildCount());
    }
}
