// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isA;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Bundle;
import android.os.SystemClock;
import android.text.format.DateUtils;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.annotation.Nullable;
import androidx.appcompat.app.AppCompatActivity;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.features.branding.MismatchNotificationData;
import org.chromium.chrome.browser.customtabs.features.minimizedcustomtab.CustomTabMinimizeDelegate;
import org.chromium.chrome.browser.customtabs.features.partialcustomtab.PartialCustomTabBaseStrategy.PartialCustomTabType;
import org.chromium.chrome.browser.customtabs.features.partialcustomtab.PartialCustomTabDisplayManager;
import org.chromium.chrome.browser.customtabs.features.toolbar.BrowserServicesThemeColorProvider;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbar;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbarButtonsCoordinator;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbarCoordinator;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbarTestUtils;
import org.chromium.chrome.browser.enterprise.net.EnterpriseProxySigninDelegate;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBlocker;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.google_bottom_bar.GoogleBottomBarCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier.SupplierFlow;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.system.StatusBarColorController.StatusBarColorProvider;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.ref.WeakReference;
import java.util.List;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/** JUnit tests for BaseCustomTabRootUiCoordinator. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF)
public final class BaseCustomTabRootUiCoordinatorUnitTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private CustomTabActivityTabProvider mCustomTabProvider;
    @Mock private BrowserControlsManager mBrowserControlsManager;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private OneshotSupplier<ChromeAndroidTask> mChromeAndroidTask;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private Supplier<Integer> mActivityThemeColorSupplier;
    @Mock private AppMenuBlocker mAppMenuBlocker;
    @Mock private BooleanSupplier mSupportsAppMenuSupplier;
    private final MonotonicObservableSupplier<TabCreatorManager> mTabCreatorManagerSupplier =
            ObservableSuppliers.alwaysNull();
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private Supplier<TabContentManager> mTabContentManagerSupplier;
    private final SettableMonotonicObservableSupplier<SnackbarManager> mSnackbarManagerSupplier =
            ObservableSuppliers.createMonotonic();
    @Mock private Supplier<Boolean> mIsInOverviewModeSupplier;
    @Mock private AppMenuDelegate mAppMenuDelegate;
    @Mock private StatusBarColorProvider mStatusBarColorProvider;
    @Mock private IntentRequestTracker mIntentRequestTracker;
    @Mock private Supplier<CustomTabToolbarCoordinator> mCustomTabToolbarCoordinator;
    @Mock private Supplier<BrowserServicesIntentDataProvider> mIntentDataProvider;
    @Mock private BrowserServicesIntentDataProvider mBrowserServicesIntentDataProvider;
    @Mock private BackPressManager mBackPressManager;
    @Mock private Supplier<CustomTabActivityTabController> mTabController;
    @Mock private Supplier<CustomTabMinimizeDelegate> mMinimizeDelegateSupplier;
    @Mock private Profile mProfile;
    @Mock private GoogleBottomBarCoordinator mGoogleBottomBarCoordinator;
    @Mock private ShoppingService mShoppingService;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJniMock;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;
    @Mock private EdgeToEdgeManager mEdgeToEdgeManager;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private Supplier<BrowserServicesThemeColorProvider> mBrowserServicesColorProviderSupplier;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ManagedMessageDispatcher mManagedMessageDispatcher;
    @Mock private AppMenuCoordinator mAppMenuCoordinator;
    @Mock private AppMenuHandler mAppMenuHandler;
    @Mock private ToolbarManager mToolbarManager;
    @Mock private WebsitePreferenceBridge.Natives mWebsitePreferenceBridgeJniMock;
    @Mock private Tracker mTracker;
    @Mock private CustomTabsConnection mCustomTabsConnection;
    @Mock private Profile mOtrProfile;

    private final PrefService mPrefService = PrefService.createForTesting();
    private final View mMenuButtonView = new View(ContextUtils.getApplicationContext());
    private final SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
            mEphemeralTabCoordinatorSupplier = ObservableSuppliers.createMonotonic();
    private BrowserStateBrowserControlsVisibilityDelegate
            mBrowserStateBrowserControlsVisibilityDelegate;
    private final MonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier =
            ObservableSuppliers.alwaysNull();
    private final MonotonicObservableSupplier<BookmarkModel> mBookmarkModelSupplier =
            ObservableSuppliers.alwaysNull();
    private final MonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier =
            ObservableSuppliers.alwaysNull();
    private final NonNullObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier =
            ObservableSuppliers.createNonNull(mModalDialogManager);
    private final MonotonicObservableSupplier<CompositorViewHolder> mCompositorViewHolderSupplier =
            ObservableSuppliers.alwaysNull();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier = ObservableSuppliers.createMonotonic();
    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private final SettableMonotonicObservableSupplier<LayoutManagerImpl> mLayoutManagerSupplier =
            ObservableSuppliers.createMonotonic();
    private AppCompatActivity mActivity;
    private BaseCustomTabRootUiCoordinator mBaseCustomTabRootUiCoordinator;

    @Before
    public void setup() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);

        // Setup the shopping service.
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);
        IncognitoReauthManager.setIsIncognitoReauthFeatureAvailableForTesting(false);
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());

        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJniMock);
        doReturn(mShoppingService).when(mShoppingServiceFactoryJniMock).getForProfile(any());

        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mIntentDataProvider.get()).thenReturn(mBrowserServicesIntentDataProvider);
        mBrowserStateBrowserControlsVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        ObservableSuppliers.alwaysFalse());
        when(mBrowserControlsManager.getBrowserVisibilityDelegate())
                .thenReturn(mBrowserStateBrowserControlsVisibilityDelegate);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        when(mFullscreenManager.getPersistentFullscreenModeSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());
        when(mAppMenuCoordinator.getAppMenuHandler()).thenReturn(mAppMenuHandler);
        when(mToolbarManager.getMenuButtonView()).thenReturn(mMenuButtonView);
        WebsitePreferenceBridgeJni.setInstanceForTesting(mWebsitePreferenceBridgeJniMock);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        TrackerFactory.setTrackerForTests(mTracker);

        mProfileSupplier = ObservableSuppliers.createMonotonic();
        mSnackbarManagerSupplier.set(mSnackbarManager);

        mBaseCustomTabRootUiCoordinator = createCoordinator(ActivityType.CUSTOM_TAB);
        mBaseCustomTabRootUiCoordinator.onPreInflationStartup();
    }

    private BaseCustomTabRootUiCoordinator createCoordinator(@ActivityType int activityType) {
        return createCoordinator(activityType, /* savedInstanceState= */ null);
    }

    private BaseCustomTabRootUiCoordinator createCoordinator(
            @ActivityType int activityType, @Nullable Bundle savedInstanceState) {
        return new BaseCustomTabRootUiCoordinator(
                mActivity,
                mShareDelegateSupplier,
                mActivityTabProvider,
                mCustomTabProvider,
                mProfileSupplier,
                mBookmarkModelSupplier,
                mTabBookmarkerSupplier,
                ObservableSuppliers.createNonNull(mTabModelSelector),
                mBrowserControlsManager,
                mWindowAndroid,
                mActivityResultTracker,
                mChromeAndroidTask,
                mActivityLifecycleDispatcher,
                mMultiWindowModeStateDispatcher,
                mLayoutManagerSupplier,
                mMenuOrKeyboardActionController,
                mActivityThemeColorSupplier,
                mModalDialogManagerSupplier,
                mAppMenuBlocker,
                mSupportsAppMenuSupplier,
                mTabCreatorManagerSupplier,
                mFullscreenManager,
                mCompositorViewHolderSupplier,
                mTabContentManagerSupplier,
                mSnackbarManagerSupplier,
                mEdgeToEdgeControllerSupplier,
                activityType,
                mIsInOverviewModeSupplier,
                mAppMenuDelegate,
                mStatusBarColorProvider,
                mEphemeralTabCoordinatorSupplier,
                mIntentRequestTracker,
                mCustomTabToolbarCoordinator,
                mIntentDataProvider,
                mBackPressManager,
                mTabController,
                mMinimizeDelegateSupplier,
                CallbackUtils.emptyRunnable(),
                mEdgeToEdgeManager,
                mDesktopWindowStateManager,
                mBrowserServicesColorProviderSupplier,
                null,
                savedInstanceState,
                /* persistentState= */ null) {
            {
                mMessageDispatcher = mManagedMessageDispatcher;
                mAppMenuCoordinator =
                        BaseCustomTabRootUiCoordinatorUnitTest.this.mAppMenuCoordinator;
                mToolbarManager = BaseCustomTabRootUiCoordinatorUnitTest.this.mToolbarManager;
            }

            @Nullable
            @Override
            public GoogleBottomBarCoordinator getGoogleBottomBarCoordinator() {
                return mGoogleBottomBarCoordinator;
            }
        };
    }

    @Test
    public void testSavedFullscreenOptionsArePendingAfterRecreation() {
        Bundle savedInstanceState = new Bundle();
        savedInstanceState.putParcelable(
                ExclusiveAccessManager.LATEST_FULLSCREEN_OPTIONS,
                new FullscreenOptions(
                        /* showNavigationBar= */ false,
                        /* showStatusBar= */ false,
                        /* displayId= */ 1));

        BaseCustomTabRootUiCoordinator coordinator =
                createCoordinator(ActivityType.CUSTOM_TAB, savedInstanceState);

        ExclusiveAccessManager exclusiveAccessManager = coordinator.getExclusiveAccessManager();
        assertNotNull(exclusiveAccessManager);
        assertTrue(
                "Saved fullscreen should be pending re-entry",
                exclusiveAccessManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testNoSavedState_noPendingFullscreen() {
        ExclusiveAccessManager exclusiveAccessManager =
                mBaseCustomTabRootUiCoordinator.getExclusiveAccessManager();
        assertNotNull(exclusiveAccessManager);
        assertFalse(exclusiveAccessManager.isFullscreenForTabOrPending(null));
    }

    @Test
    public void testInstalledWebAppSurfacesAllowPageTheming() {
        // A homescreen webapp shortcut is the same product surface as a WebAPK; a bright
        // page theme-color (e.g. #ffffff) must reach the status bar so icon appearance
        // can follow it.
        BaseCustomTabRootUiCoordinator webapp = createCoordinator(ActivityType.WEBAPP);
        assertTrue(webapp.shouldAllowBrightThemeColors());
        assertTrue(webapp.shouldAllowThemingInNightMode());
        assertTrue(webapp.shouldAllowThemingOnTablets());

        assertFalse(mBaseCustomTabRootUiCoordinator.shouldAllowBrightThemeColors());
        assertFalse(mBaseCustomTabRootUiCoordinator.shouldAllowThemingInNightMode());
        assertFalse(mBaseCustomTabRootUiCoordinator.shouldAllowThemingOnTablets());
    }

    /**
     * The find toolbar cannot be built without an activity, so a request that arrives after
     * teardown (which nulls the activity out) must return null rather than crash.
     */
    @Test
    public void testFindToolbarManagerNotCreatedAfterDestroy() {
        mBaseCustomTabRootUiCoordinator.destroyActivityForTesting();

        assertNull(mBaseCustomTabRootUiCoordinator.getOrCreateFindToolbarManager());
    }

    /**
     * A manager created before teardown has already been destroyed by then, and its view stub has
     * been spent, so handing it back would crash on the next showToolbar(). It must be withheld
     * just like one that was never created.
     */
    @Test
    public void testFindToolbarManagerNotReturnedAfterDestroy_alreadyCreated() {
        assertNotNull(mBaseCustomTabRootUiCoordinator.getOrCreateFindToolbarManager());

        mBaseCustomTabRootUiCoordinator.destroyActivityForTesting();

        assertNull(mBaseCustomTabRootUiCoordinator.getOrCreateFindToolbarManager());
    }

    @After
    public void tearDown() {
        mFakeTimeTestRule.resetTimes();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR)
    public void testGoogleBottomBarEnabled_cctGoogleBottomBarTrue() throws Exception {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);

        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);
        assertTrue(
                "Google Bottom Bar should be enabled",
                BaseCustomTabRootUiCoordinator.isGoogleBottomBarEnabled(null));

        // The method should return false if any one of the conditions is not met .

        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(false);
        assertFalse(
                "Google Bottom Bar should be disabled",
                BaseCustomTabRootUiCoordinator.isGoogleBottomBarEnabled(null));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CCT_GOOGLE_BOTTOM_BAR)
    public void testGoogleBottomBarEnabled_cctGoogleBottomBarFalse() throws Exception {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.shouldEnableGoogleBottomBarForIntent(any())).thenReturn(true);

        // The method returns false if the flag is set to false

        assertFalse(
                "Google Bottom Bar should be disabled",
                BaseCustomTabRootUiCoordinator.isGoogleBottomBarEnabled(null));
    }

    @Test
    @DisableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testInitProfileDependantFeatures_callsInitDefaultSearchEngine() {
        mBaseCustomTabRootUiCoordinator.initProfileDependentFeatures(mProfile);

        verify(mGoogleBottomBarCoordinator).initDefaultSearchEngine(mProfile);
    }

    @Test
    @EnableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testInitProfileDependantFeatures_WebSigninAndHistorySyncCoordinatorSupplier() {
        SigninAndHistorySyncActivityLauncher launcherMock =
                Mockito.mock(SigninAndHistorySyncActivityLauncher.class);
        BottomSheetSigninAndHistorySyncCoordinator coordinatorMock =
                Mockito.mock(BottomSheetSigninAndHistorySyncCoordinator.class);
        when(launcherMock.createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        any(), any(), any(), any(), any(), any(), any(), any(), any(), anyInt()))
                .thenReturn(coordinatorMock);
        SigninAndHistorySyncActivityLauncherImpl.setLauncherForTest(launcherMock);

        mBaseCustomTabRootUiCoordinator.initProfileDependentFeatures(mProfile);

        Assert.assertEquals(
                "Coordinator retrieved from supplier should match the one created by the launcher",
                coordinatorMock,
                BottomSheetSigninAndHistorySyncCoordinatorSupplier.getValueForFlow(
                        mWindowAndroid, SupplierFlow.WEB_SIGNIN));
    }

    @Test
    @DisableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testInitProfileDependantFeatures_EnterpriseProxySigninCoordinatorSupplier() {
        SigninAndHistorySyncActivityLauncher launcherMock =
                Mockito.mock(SigninAndHistorySyncActivityLauncher.class);
        BottomSheetSigninAndHistorySyncCoordinator defaultCoordinatorMock =
                Mockito.mock(BottomSheetSigninAndHistorySyncCoordinator.class);
        BottomSheetSigninAndHistorySyncCoordinator enterpriseCoordinatorMock =
                Mockito.mock(BottomSheetSigninAndHistorySyncCoordinator.class);
        when(launcherMock.createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        any(), any(), any(), any(), any(), any(), any(), any(), any(), anyInt()))
                .thenReturn(defaultCoordinatorMock);
        doReturn(enterpriseCoordinatorMock)
                .when(launcherMock)
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        any(),
                        any(),
                        any(),
                        isA(EnterpriseProxySigninDelegate.class),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        eq(SigninAccessPoint.ENTERPRISE_PROXY));
        SigninAndHistorySyncActivityLauncherImpl.setLauncherForTest(launcherMock);

        mBaseCustomTabRootUiCoordinator.initProfileDependentFeatures(mProfile);

        Assert.assertEquals(
                "Coordinator retrieved from supplier should match the one created by the launcher",
                enterpriseCoordinatorMock,
                BottomSheetSigninAndHistorySyncCoordinatorSupplier.getValueForFlow(
                        mWindowAndroid, SupplierFlow.ENTERPRISE_PROXY));

        mBaseCustomTabRootUiCoordinator.onDestroy();

        verify(enterpriseCoordinatorMock).destroy();
        assertNull(
                BottomSheetSigninAndHistorySyncCoordinatorSupplier.getValueForFlow(
                        mWindowAndroid, SupplierFlow.ENTERPRISE_PROXY));
    }

    @Test
    @Config(sdk = 30)
    public void testEdgeToEdgeForMediaViewer() {
        doReturn(true)
                .when(mBrowserServicesIntentDataProvider)
                .shouldEnableEmbeddedMediaExperience();
        assertTrue(mBaseCustomTabRootUiCoordinator.supportsEdgeToEdge());
    }

    @Test
    @Config(sdk = 30)
    public void testEdgeToEdgeForMediaViewer_NotMediaViewer() {
        doReturn(false)
                .when(mBrowserServicesIntentDataProvider)
                .shouldEnableEmbeddedMediaExperience();
        assertFalse(
                "Not drawing E2E when not in media viewer.",
                mBaseCustomTabRootUiCoordinator.supportsEdgeToEdge());
    }

    @Test
    @EnableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testCreateMismatchNotificationChecker() {
        // No profile
        assertNull(
                "Should NOT create checker for no profile",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));

        HistogramWatcher freCompletedRecentlyWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        MismatchNotificationController.SuppressedReason.FRE_COMPLETED_RECENTLY);
        HistogramWatcher mismatchNoticeSuppressedWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Signin.CctAccountMismatchNoticeSuppressed",
                                MismatchNotificationController.SuppressedReason
                                        .FRE_COMPLETED_RECENTLY,
                                MismatchNotificationController.SuppressedReason
                                        .CCT_IS_OFF_THE_RECORD)
                        .build();
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.isAppForAccountMismatchNotification(
                        any(BrowserServicesIntentDataProvider.class)))
                .thenReturn(true);
        mProfileSupplier.set(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        assertNotNull(
                "Should create a checker",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));

        // Not the right app
        when(connection.isAppForAccountMismatchNotification(
                        any(BrowserServicesIntentDataProvider.class)))
                .thenReturn(false);
        assertNull(
                "Should NOT create a checker for a wrong app",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));
        when(connection.isAppForAccountMismatchNotification(
                        any(BrowserServicesIntentDataProvider.class)))
                .thenReturn(true);

        // Nulled-out app ID
        assertNull(
                "Should NOT create checker for no app ID",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker(null));

        // FRE was recently completed
        SigninPreferencesManager.getInstance()
                .setCctMismatchNoticeSuppressionPeriodStart(TimeUtils.currentTimeMillis());
        assertNull(
                "Should NOT create checker when the FRE was recently completed",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));
        freCompletedRecentlyWatcher.assertExpected();

        // Advance the clock so that the suppression period start is no longer recent.
        mFakeTimeTestRule.advanceMillis(DateUtils.WEEK_IN_MILLIS * 10);
        assertNotNull(
                "Should create a checker",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));
        Assert.assertEquals(
                "The pref saving the FRE completion time should have been cleared",
                0L,
                SigninPreferencesManager.getInstance()
                        .getCctMismatchNoticeSuppressionPeriodStart());

        // Off the record profile
        when(mProfile.isOffTheRecord()).thenReturn(true);
        assertNull(
                "Should NOT create checker for an OTR session",
                mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id"));
        mismatchNoticeSuppressedWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
        SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2,
    })
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testCreateMismatchNotificationChecker_delegatesToController() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        when(connection.isAppForAccountMismatchNotification(mBrowserServicesIntentDataProvider))
                .thenReturn(true);
        when(connection.getAppAccountName(mBrowserServicesIntentDataProvider))
                .thenReturn(TestAccounts.ACCOUNT1.getEmail());
        mProfileSupplier.set(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        when(mIdentityManager.getRefreshTokensLoadingState())
                .thenReturn(IdentityManager.RefreshTokensLoadingState.SUCCEEDED);
        when(mIdentityManager.getExtendedAccountInfoForAccountsWithRefreshToken())
                .thenReturn(List.of(TestAccounts.ACCOUNT1));
        SigninManager signinManager = Mockito.mock(SigninManager.class);
        when(mIdentityServicesProvider.getSigninManager(mProfile)).thenReturn(signinManager);
        when(signinManager.isSigninAllowed()).thenReturn(true);

        var mimData = new MismatchNotificationData();
        var appData = new MismatchNotificationData.AppUiData();
        appData.showCount = MismatchNotificationController.MISMATCH_NOTIFICATION_SHOW_LIMIT;
        mimData.setAppData(/* accountId= */ "", /* appId= */ "app-id", appData);

        long expiredLastShowTime =
                SystemClock.elapsedRealtime()
                        - MismatchNotificationController.MISMATCH_NOTIFICATION_CADENCE_MS
                        - 1;
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.CctAccountMismatchNoticeSuppressed",
                        MismatchNotificationController.SuppressedReason.NOTICE_DISPLAY_LIMIT_MET);

        var checker = mBaseCustomTabRootUiCoordinator.createMismatchNotificationChecker("app-id");
        assertNotNull(checker);
        assertFalse(checker.maybeShow("app-id", expiredLastShowTime, mimData, data -> {}));
        watcher.assertExpected();
        verify(connection, never())
                .shouldShowAccountMismatchNotification(any(), any(), any(), anyLong(), any());
    }

    @Test
    public void testOnDeferredStartup_DesktopSiteSettingsCreatedForCustomTab() {
        mBaseCustomTabRootUiCoordinator.onDeferredStartup();
        mProfileSupplier.set(mProfile);

        assertNotNull(
                "DesktopSiteSettingsIphController should be created for Custom Tab.",
                mBaseCustomTabRootUiCoordinator.getDesktopSiteSettingsIphControllerForTesting());
    }

    @Test
    public void testOnDeferredStartup_UpdateAppAccountForAccountPreview() {
        CustomTabsConnection.setInstanceForTesting(mCustomTabsConnection);

        mBaseCustomTabRootUiCoordinator.onDeferredStartup();
        mProfileSupplier.set(mProfile);

        verify(mCustomTabsConnection)
                .updateAppAccountForAccountPreview(mProfile, mBrowserServicesIntentDataProvider);
    }

    @Test
    public void testOnDeferredStartup_UpdateAppAccountPassesSelectedProfile() {
        CustomTabsConnection.setInstanceForTesting(mCustomTabsConnection);
        when(mOtrProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);

        mBaseCustomTabRootUiCoordinator.onDeferredStartup();
        mProfileSupplier.set(mOtrProfile);

        verify(mCustomTabsConnection)
                .updateAppAccountForAccountPreview(mOtrProfile, mBrowserServicesIntentDataProvider);
    }

    @Test
    public void testOnDeferredStartup_DesktopSiteSettingsSkippedForWebApps() {
        mPrefService.setBoolean(Pref.DESKTOP_SITE_GLOBAL_SETTING_DEFAULT_ENABLED, true);
        when(mWebsitePreferenceBridgeJniMock.isContentSettingEnabled(
                        mProfile, ContentSettingsType.REQUEST_DESKTOP_SITE))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.REQUEST_DESKTOP_SITE_DEFAULT_ON_FEATURE))
                .thenReturn(true);

        int[] webAppActivityTypes =
                new int[] {
                    ActivityType.TRUSTED_WEB_ACTIVITY, ActivityType.WEB_APK, ActivityType.WEBAPP
                };
        mProfileSupplier.set(mProfile);
        for (@ActivityType int activityType : webAppActivityTypes) {
            BaseCustomTabRootUiCoordinator coordinator = createCoordinator(activityType);
            coordinator.onDeferredStartup();

            verify(mManagedMessageDispatcher, never())
                    .enqueueWindowScopedMessage(any(), anyBoolean());
            assertNull(
                    "DesktopSiteSettingsIphController should not be created for activityType="
                            + activityType,
                    coordinator.getDesktopSiteSettingsIphControllerForTesting());
        }
    }

    @Test
    public void testPartialCustomTabConfigurationChange_MinimizeDelegateNullAndNonNull() {
        CustomTabsConnection connection = Mockito.mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);
        try {
            mActivity.setContentView(R.layout.custom_tabs_handle_view);
            FrameLayout coordinatorLayout = new FrameLayout(mActivity);
            coordinatorLayout.setId(R.id.coordinator);
            FrameLayout compositorViewHolder = new FrameLayout(mActivity);
            compositorViewHolder.setId(R.id.compositor_view_holder);
            coordinatorLayout.addView(compositorViewHolder);
            mActivity.addContentView(
                    coordinatorLayout,
                    new FrameLayout.LayoutParams(
                            ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.MATCH_PARENT));

            CustomTabToolbar toolbar = CustomTabToolbarTestUtils.inflateToolbar(mActivity);
            View toolbarCoordinator = new View(mActivity);
            toolbarCoordinator.setLayoutParams(
                    new FrameLayout.LayoutParams(
                            ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.MATCH_PARENT));
            CustomTabToolbarButtonsCoordinator toolbarButtonsCoordinator =
                    Mockito.mock(CustomTabToolbarButtonsCoordinator.class);

            when(mBrowserServicesIntentDataProvider.isPartialCustomTab()).thenReturn(true);
            when(mBrowserServicesIntentDataProvider.getInitialActivityHeight()).thenReturn(500);
            when(mMinimizeDelegateSupplier.get()).thenReturn(null);

            BaseCustomTabRootUiCoordinator coordinator = createCoordinator(ActivityType.CUSTOM_TAB);
            coordinator.onPreInflationStartup();

            PartialCustomTabDisplayManager displayManager =
                    (PartialCustomTabDisplayManager)
                            coordinator.getCustomTabSizeStrategyForTesting();
            assertNotNull(displayManager);
            displayManager.onToolbarInitialized(
                    toolbarCoordinator,
                    toolbar,
                    /* toolbarCornerRadius= */ 5,
                    toolbarButtonsCoordinator);
            Assert.assertEquals(
                    PartialCustomTabType.FULL_SIZE, displayManager.getActiveStrategyType());

            // 1. Null CustomTabMinimizeDelegate: switching strategy invokes mIsEnteringPip and must
            // not throw NullPointerException.
            verify(mMinimizeDelegateSupplier, never()).get();
            MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(false);
            displayManager.onConfigurationChanged(mActivity.getResources().getConfiguration());
            Assert.assertEquals(
                    PartialCustomTabType.BOTTOM_SHEET, displayManager.getActiveStrategyType());
            verify(mMinimizeDelegateSupplier, Mockito.times(2)).get();

            // 2. Non-null CustomTabMinimizeDelegate with isMinimized() == false.
            CustomTabMinimizeDelegate minimizeDelegate =
                    Mockito.mock(CustomTabMinimizeDelegate.class);
            when(mMinimizeDelegateSupplier.get()).thenReturn(minimizeDelegate);
            when(minimizeDelegate.isMinimized()).thenReturn(false);
            MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);
            displayManager.onConfigurationChanged(mActivity.getResources().getConfiguration());
            Assert.assertEquals(
                    PartialCustomTabType.FULL_SIZE, displayManager.getActiveStrategyType());
            verify(minimizeDelegate, Mockito.times(2)).isMinimized();

            // Reset back to BOTTOM_SHEET while isMinimized() == false, then test isMinimized() ==
            // true transitioning to FULL_SIZE.
            MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(false);
            displayManager.onConfigurationChanged(mActivity.getResources().getConfiguration());
            Assert.assertEquals(
                    PartialCustomTabType.BOTTOM_SHEET, displayManager.getActiveStrategyType());
            verify(minimizeDelegate, Mockito.times(4)).isMinimized();

            // 3. Non-null CustomTabMinimizeDelegate with isMinimized() == true.
            when(minimizeDelegate.isMinimized()).thenReturn(true);
            MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);
            displayManager.onConfigurationChanged(mActivity.getResources().getConfiguration());
            Assert.assertEquals(
                    PartialCustomTabType.FULL_SIZE, displayManager.getActiveStrategyType());
            verify(minimizeDelegate, Mockito.times(6)).isMinimized();
        } finally {
            MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(false);
        }
    }
}
