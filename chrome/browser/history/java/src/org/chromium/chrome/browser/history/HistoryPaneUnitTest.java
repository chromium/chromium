// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import org.jni_zero.JniUniquePtr;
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
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.hub.LoadHint;
import org.chromium.chrome.browser.hub.PaneHubController;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.Arrays;
import java.util.Collection;
import java.util.function.DoubleConsumer;
import java.util.function.Supplier;

/**
 * Unit tests for {@link HistoryPane}.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_HISTORY_LAYOUT)
@EnableFeatures({
    ChromeFeatureList.HISTORY_PANE_ANDROID,
    ChromeFeatureList.ANDROID_HISTORY_CLUSTERING
})
public class HistoryPaneUnitTest {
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
    @Mock private Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private Tab mCurrentTab;
    @Mock private PaneHubController mPaneHubController;
    @Mock private BrowsingHistoryBridge.Natives mBrowsingHistoryBridgeNatives;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private UserPrefs.Natives mUserPrefsNatives;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeNatives;
    @Mock private SigninManager mSigninManager;
    @Mock private IdentityServicesProvider mIdentityService;
    @Mock private IdentityManager mIdentityManager;
    @Mock private SyncService mSyncService;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsNatives;
    @Mock private AsyncTabLauncher mRegularAsyncTabLauncher;
    @Mock private AsyncTabLauncher mIncognitoAsyncTabLauncher;
    @Mock private HistoryUrlOpener mUrlOpener;
    @Mock private CriticalActionLinkoutLauncher.Factory mCriticalActionLinkoutLauncherFactory;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninAndHistorySyncActivityLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    private final boolean mIsIdentityManagerSourceOfAccounts;

    private HistoryPane mHistoryPane;

    public HistoryPaneUnitTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);
        doReturn(mProfile).when(mProfileProvider).getOriginalProfile();
        mProfileProviderSupplier.set(mProfileProvider);
        BrowsingHistoryBridgeJni.setInstanceForTesting(mBrowsingHistoryBridgeNatives);
        doAnswer(inv -> JniUniquePtr.createForTesting(1L))
                .when(mBrowsingHistoryBridgeNatives)
                .init(any(), any());
        doReturn(mPrefService).when(mUserPrefsNatives).get(any());
        doReturn(mPrefChangeRegistrar).when(mPrefService).createPrefChangeRegistrar();
        UserPrefsJni.setInstanceForTesting(mUserPrefsNatives);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeNatives);
        IdentityServicesProvider.setInstanceForTests(mIdentityService);
        doReturn(mSigninManager).when(mIdentityService).getSigninManager(mProfile);
        doReturn(mIdentityManager).when(mIdentityService).getIdentityManager(mProfile);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsNatives);
        // The actor filter consults GlicEnabling; keep it off so no native call is made.
        GlicEnabling.setEnabledForTesting(false);
        doReturn(mSigninCoordinator)
                .when(mSigninAndHistorySyncActivityLauncher)
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        any(), any(), any(), any(), any(), any(), any(), any(), any(), anyInt());
        mHistoryPane =
                new HistoryPane(
                        mProfileProviderSupplier,
                        mOnToolbarAlphaChange,
                        mWindowAndroid,
                        Robolectric.buildActivity(TestActivity.class).setup().get(),
                        mSnackbarManager,
                        () -> mBottomSheetController,
                        mModalDialogManagerSupplier,
                        mActivityResultTracker,
                        () -> mCurrentTab,
                        mRegularAsyncTabLauncher,
                        mIncognitoAsyncTabLauncher,
                        mUrlOpener,
                        mCriticalActionLinkoutLauncherFactory,
                        mSigninAndHistorySyncActivityLauncher,
                        mDeviceLockActivityLauncher);
    }

    @Test
    public void testNotifyLoadHint() {
        assertEquals(0, mHistoryPane.getRootView().getChildCount());

        mHistoryPane.notifyLoadHint(LoadHint.HOT);
        assertNotEquals(0, mHistoryPane.getRootView().getChildCount());

        mHistoryPane.notifyLoadHint(LoadHint.COLD);
        assertEquals(0, mHistoryPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileHot() {
        mHistoryPane.notifyLoadHint(LoadHint.HOT);
        mHistoryPane.destroy();
        assertEquals(0, mHistoryPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileCold() {
        mHistoryPane.notifyLoadHint(LoadHint.HOT);
        mHistoryPane.notifyLoadHint(LoadHint.COLD);
        mHistoryPane.destroy();
        assertEquals(0, mHistoryPane.getRootView().getChildCount());
    }

    @Test
    public void testHistoryItemOpened_HidesHub() {
        mHistoryPane.setPaneHubController(mPaneHubController);
        mHistoryPane.onHistoryItemOpenedForTesting();
        verify(mPaneHubController).selectTabAndHideHub(Tab.INVALID_TAB_ID);
    }

    @Test
    public void testHistoryItemOpened_AfterPaneHubControllerCleared() {
        mHistoryPane.setPaneHubController(mPaneHubController);
        // E.g. the pane lost focus, or the Hub was hidden, while a Gemini conversation was being
        // opened.
        mHistoryPane.setPaneHubController(null);
        mHistoryPane.onHistoryItemOpenedForTesting();
        verify(mPaneHubController, never()).selectTabAndHideHub(anyInt());
    }

    @Test
    public void testDestroy_NoLoadHint() {
        mHistoryPane.destroy();
        assertEquals(0, mHistoryPane.getRootView().getChildCount());
    }
}
