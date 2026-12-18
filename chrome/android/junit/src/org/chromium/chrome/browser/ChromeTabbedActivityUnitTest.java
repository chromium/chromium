// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Looper;
import android.os.PersistableBundle;
import android.os.PowerManager;
import android.provider.Browser;
import android.view.Window;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.ActivityState;
import org.chromium.base.ApkInfo;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.BaseSwitches;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.Token;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler.BringToFrontSource;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.TabbedModeTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChrome;
import org.chromium.chrome.browser.cookies.CookiesFetcher;
import org.chromium.chrome.browser.download.DownloadActivityTabHelper;
import org.chromium.chrome.browser.educational_tip.EducationTipModuleActionDelegate;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.history.HistoryPane;
import org.chromium.chrome.browser.hub.Pane;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.incognito.IncognitoNotificationManager;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthControllerImpl;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.NativeInitObserver;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinatorFactory;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileManagerJni;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.quick_delete.QuickDeleteController;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.tabmodel.ChromeTabCreator;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHost;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabwindow.ProfileTabWindowLookup;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabSearchOverlayCoordinator.TabSearchEntryPoint;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.ui.IncognitoRestoreAppLaunchDrawBlocker;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.supervised_user.SupervisedUserConstants;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Base64;
import java.util.List;

/** Unit tests for {@link ChromeTabbedActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeTabbedActivityUnitTest {
    private static class TestChromeTabbedActivity extends ChromeTabbedActivity {
        private Boolean mAreTabModelsInitialized;
        private boolean mIsActivityFinishingOrDestroyed;
        private boolean mIsFinishing;
        private boolean mIsTablet;
        private boolean mDidFinishNativeInitialization;
        private boolean mTerminateIncognitoSessionCalled;
        private boolean mFinishCalled;
        private boolean mFinishAndRemoveTaskCalled;
        private OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
        private ActivityLifecycleDispatcher mLifecycleDispatcher;
        private final List<Integer> mRequestedWindowFeatures = new ArrayList<>();
        private OnBackInvokedDispatcher mMockOnBackInvokedDispatcher;
        private ActivityWindowAndroid mWindowAndroid;
        private SnackbarManager mSnackbarManager;
        private MonotonicObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
        private ChromeTabCreator mTabCreator;
        private Bundle mSavedInstanceStateForTesting;
        private PersistableBundle mPersistentInstanceStateForTesting;
        private boolean mShouldPersistAcrossRebootsForTesting;
        private Runnable mOnCreateRootUiCoordinatorForTesting;
        private LayoutManagerChrome mLayoutManager;
        private Tab mActivityTab;
        private QuickDeleteController mQuickDeleteController;

        public void setOnCreateRootUiCoordinatorForTesting(Runnable callback) {
            mOnCreateRootUiCoordinatorForTesting = callback;
        }

        public void setMockOnBackInvokedDispatcher(OnBackInvokedDispatcher dispatcher) {
            mMockOnBackInvokedDispatcher = dispatcher;
        }

        public void setTabCreatorForTesting(ChromeTabCreator tabCreator) {
            mTabCreator = tabCreator;
        }

        @Override
        public ChromeTabCreator getTabCreator(boolean incognito) {
            return mTabCreator != null ? mTabCreator : super.getTabCreator(incognito);
        }

        public void setWindowAndroidForTesting(ActivityWindowAndroid windowAndroid) {
            mWindowAndroid = windowAndroid;
        }

        public void setSnackbarManagerForTesting(SnackbarManager snackbarManager) {
            mSnackbarManager = snackbarManager;
        }

        public void setModalDialogManagerSupplierForTesting(
                MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier) {
            mModalDialogManagerSupplier = modalDialogManagerSupplier;
        }

        public void setSavedInstanceStateForTesting(Bundle savedInstanceState) {
            mSavedInstanceStateForTesting = savedInstanceState;
        }

        public void setPersistentInstanceStateForTesting(PersistableBundle persistentState) {
            mPersistentInstanceStateForTesting = persistentState;
        }

        public void setShouldPersistAcrossRebootsForTesting(boolean shouldPersist) {
            mShouldPersistAcrossRebootsForTesting = shouldPersist;
        }

        @Override
        public Bundle getSavedInstanceState() {
            return mSavedInstanceStateForTesting != null
                    ? mSavedInstanceStateForTesting
                    : super.getSavedInstanceState();
        }

        @Override
        public PersistableBundle getPersistentInstanceState() {
            return mPersistentInstanceStateForTesting != null
                    ? mPersistentInstanceStateForTesting
                    : super.getPersistentInstanceState();
        }

        @Override
        public boolean shouldPersistAcrossReboots() {
            return mShouldPersistAcrossRebootsForTesting;
        }

        @Override
        protected RootUiCoordinator createRootUiCoordinator() {
            if (mOnCreateRootUiCoordinatorForTesting != null) {
                mOnCreateRootUiCoordinatorForTesting.run();
            }
            return super.createRootUiCoordinator();
        }

        public void setLayoutManagerForTesting(LayoutManagerChrome layoutManager) {
            mLayoutManager = layoutManager;
        }

        public void setActivityTabForTesting(Tab activityTab) {
            mActivityTab = activityTab;
        }

        public void setQuickDeleteControllerForTesting(
                QuickDeleteController quickDeleteController) {
            mQuickDeleteController = quickDeleteController;
        }

        @Override
        public LayoutManagerChrome getLayoutManager() {
            return mLayoutManager != null ? mLayoutManager : super.getLayoutManager();
        }

        @Override
        public Tab getActivityTab() {
            return mActivityTab != null ? mActivityTab : super.getActivityTab();
        }

        @Override
        QuickDeleteController createQuickDeleteController() {
            return mQuickDeleteController != null
                    ? mQuickDeleteController
                    : super.createQuickDeleteController();
        }

        @Override
        public ActivityWindowAndroid getWindowAndroid() {
            return mWindowAndroid != null ? mWindowAndroid : super.getWindowAndroid();
        }

        @Override
        public SnackbarManager getSnackbarManager() {
            return mSnackbarManager != null ? mSnackbarManager : super.getSnackbarManager();
        }

        @Override
        public MonotonicObservableSupplier<ModalDialogManager> getModalDialogManagerSupplier() {
            return mModalDialogManagerSupplier != null
                    ? mModalDialogManagerSupplier
                    : super.getModalDialogManagerSupplier();
        }

        @Override
        public OnBackInvokedDispatcher getOnBackInvokedDispatcher() {
            return mMockOnBackInvokedDispatcher != null
                    ? mMockOnBackInvokedDispatcher
                    : super.getOnBackInvokedDispatcher();
        }

        public List<Integer> getRequestedWindowFeatures() {
            return mRequestedWindowFeatures;
        }

        // AppCompatDelegate#hasWindowFeature() cannot be queried before onCreate(), so record the
        // request instead (intentionally without calling super).
        @Override
        public boolean supportRequestWindowFeature(int featureId) {
            mRequestedWindowFeatures.add(featureId);
            return true;
        }

        public void setAreTabModelsInitialized(boolean areTabModelsInitialized) {
            mAreTabModelsInitialized = areTabModelsInitialized;
        }

        public void setIsActivityFinishingOrDestroyed(boolean isActivityFinishingOrDestroyed) {
            mIsActivityFinishingOrDestroyed = isActivityFinishingOrDestroyed;
        }

        public void setIsFinishing(boolean isFinishing) {
            mIsFinishing = isFinishing;
        }

        public void setIsTablet(boolean isTablet) {
            mIsTablet = isTablet;
        }

        public void setIsRecreating(boolean isRecreating) {
            mIsRecreating = isRecreating;
        }

        public void setDidFinishNativeInitialization(boolean didFinishNativeInitialization) {
            mDidFinishNativeInitialization = didFinishNativeInitialization;
        }

        public void setProfileProviderSupplierForTesting(
                OneshotSupplier<ProfileProvider> profileProviderSupplier) {
            mProfileProviderSupplier = profileProviderSupplier;
        }

        public void setRootUiCoordinatorForTesting(RootUiCoordinator rootUiCoordinator) {
            mRootUiCoordinator = rootUiCoordinator;
        }

        public void setLifecycleDispatcherForTesting(
                ActivityLifecycleDispatcher lifecycleDispatcher) {
            mLifecycleDispatcher = lifecycleDispatcher;
        }

        public boolean wasTerminateIncognitoSessionCalled() {
            return mTerminateIncognitoSessionCalled;
        }

        public boolean wasFinishCalled() {
            return mFinishCalled;
        }

        public boolean wasFinishAndRemoveTaskCalled() {
            return mFinishAndRemoveTaskCalled;
        }

        @Override
        public boolean areTabModelsInitialized() {
            return mAreTabModelsInitialized != null
                    ? mAreTabModelsInitialized
                    : super.areTabModelsInitialized();
        }

        @Override
        public boolean isActivityFinishingOrDestroyed() {
            return mIsActivityFinishingOrDestroyed;
        }

        @Override
        public boolean isFinishing() {
            return mIsFinishing;
        }

        @Override
        public boolean isTablet() {
            return mIsTablet;
        }

        @Override
        public boolean didFinishNativeInitialization() {
            return mDidFinishNativeInitialization;
        }

        @Override
        public OneshotSupplier<ProfileProvider> getProfileProviderSupplier() {
            return mProfileProviderSupplier != null
                    ? mProfileProviderSupplier
                    : super.getProfileProviderSupplier();
        }

        @Override
        public Profile getOriginalProfile() {
            ProfileProvider profileProvider = getProfileProviderSupplier().get();
            return profileProvider != null
                    ? profileProvider.getOriginalProfile()
                    : super.getOriginalProfile();
        }

        @Override
        public ActivityLifecycleDispatcher getLifecycleDispatcher() {
            return mLifecycleDispatcher != null
                    ? mLifecycleDispatcher
                    : super.getLifecycleDispatcher();
        }

        @Override
        public void terminateIncognitoSession() {
            mTerminateIncognitoSessionCalled = true;
        }

        @Override
        public void finish() {
            mFinishCalled = true;
        }

        @Override
        public void finishAndRemoveTask() {
            mFinishAndRemoveTaskCalled = true;
            mIsFinishing = true;
            mIsActivityFinishingOrDestroyed = true;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final TestProfile mRegularProfile = TestProfile.createRegular();
    private final TestProfile mOtrProfile = mRegularProfile.getOrCreatePrimaryOtrProfile();

    @Mock private TabModelSelectorBase mTabModelSelector;
    @Mock private TabModel mRegularTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private ProfileTabWindowLookup mProfileTabWindowLookup;
    @Mock private ProfileProvider mProfileProvider;

    private ChromeTabbedActivity mActivity;
    private MultiInstanceOrchestrator mMultiInstanceOrchestrator;

    @Before
    public void setUp() {
        mActivity = new ChromeTabbedActivity();
        ProfileManager.resetForTesting();
        mMultiInstanceOrchestrator = mock(MultiInstanceOrchestrator.class);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
    }

    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
        DeviceInfo.resetIsDesktopForTesting();
        IncognitoTabHostRegistry.getInstance().clearForTesting();
        // onPreCreate() attaches observers to the TabWindowManager singleton, which this runner
        // does not reset between tests (unlike ChromeRobolectricTestRunner).
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
    }

    @Test
    public void testTransformSavedInstanceStateForOnCreate_nullState() {
        assertNull(mActivity.transformSavedInstanceStateForOnCreate(null));
    }

    @Test
    public void testTransformSavedInstanceStateForOnCreate_profileManagerNotInitialized() {
        assertFalse(ProfileManager.isInitialized());

        Bundle savedState = new Bundle();
        savedState.putBundle("android:support:fragments", new Bundle());
        savedState.putString("custom_key", "custom_value");

        assertNull(mActivity.transformSavedInstanceStateForOnCreate(savedState));
    }

    @Test
    public void testTransformSavedInstanceStateForOnCreate_profileManagerInitialized() {
        Profile profile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(profile);
        assertTrue(ProfileManager.isInitialized());

        Bundle savedState = new Bundle();
        savedState.putBundle("android:support:fragments", new Bundle());
        savedState.putString("custom_key", "custom_value");

        Bundle result = mActivity.transformSavedInstanceStateForOnCreate(savedState);

        assertNotNull(result);
        assertTrue(result.containsKey("android:support:fragments"));
        assertEquals("custom_value", result.getString("custom_key"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testEducationTipModuleActionDelegate_openHubPane_disabledOnDesktop_suppressesHub() {
        DeviceInfo.setIsDesktopForTesting(true);
        EducationTipModuleActionDelegate delegate =
                mActivity.createEducationTipModuleActionDelegate();
        // Should return early without throwing any NPE or calling layout manager
        delegate.openHubPane(PaneId.TAB_GROUPS);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void
            testEducationTipModuleActionDelegate_openTabGroupIphDialog_disabledOnDesktop_suppressesIphAndHub() {
        DeviceInfo.setIsDesktopForTesting(true);
        EducationTipModuleActionDelegate delegate =
                mActivity.createEducationTipModuleActionDelegate();
        // Should return early without throwing any NPE or creating IPH coordinator
        delegate.openTabGroupIphDialog();
    }

    @Test
    public void
            testEducationTipModuleActionDelegate_openNtpThemeCustomizationBottomSheet_usesGivenProfile() {
        RootUiCoordinator rootUiCoordinator = mock(RootUiCoordinator.class);
        when(rootUiCoordinator.getBottomSheetController())
                .thenReturn(mock(ManagedBottomSheetController.class));
        TestChromeTabbedActivity activity =
                createActivityForEducationTipModuleActionDelegate(rootUiCoordinator);
        NtpCustomizationCoordinatorFactory factory = mock(NtpCustomizationCoordinatorFactory.class);
        when(factory.create(any(), any(), any(), anyInt(), any(), any(), any()))
                .thenReturn(mock(NtpCustomizationCoordinator.class));
        NtpCustomizationCoordinatorFactory.setInstanceForTesting(factory);
        Profile profile = mock(Profile.class);

        activity.createEducationTipModuleActionDelegate()
                .openNtpThemeCustomizationBottomSheet(profile);

        // The bottom sheet is opened for the given profile, not the profile of the activity.
        verify(factory)
                .create(
                        any(),
                        any(),
                        argThat(profileSupplier -> profileSupplier.get() == profile),
                        eq(NtpCustomizationCoordinator.BottomSheetType.THEME),
                        any(),
                        any(),
                        any());
    }

    @Test
    public void
            testEducationTipModuleActionDelegate_createBottomSheetSigninAndHistorySyncCoordinator_usesGivenProfile() {
        RootUiCoordinator rootUiCoordinator = mock(RootUiCoordinator.class);
        SettableMonotonicObservableSupplier<BottomSheetController> bottomSheetControllerSupplier =
                ObservableSuppliers.createMonotonic();
        bottomSheetControllerSupplier.set(mock(BottomSheetController.class));
        when(rootUiCoordinator.getBottomSheetControllerSupplier())
                .thenReturn(bottomSheetControllerSupplier);
        TestChromeTabbedActivity activity =
                createActivityForEducationTipModuleActionDelegate(rootUiCoordinator);
        SigninAndHistorySyncActivityLauncher launcher =
                mock(SigninAndHistorySyncActivityLauncher.class);
        SigninAndHistorySyncActivityLauncherImpl.setLauncherForTest(launcher);
        Profile profile = mock(Profile.class);

        activity.createEducationTipModuleActionDelegate()
                .createBottomSheetSigninAndHistorySyncCoordinator(
                        profile,
                        mock(BottomSheetSigninAndHistorySyncCoordinator.Delegate.class),
                        SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP);

        // The sign-in flow uses the given profile, not the profile of the activity.
        verify(launcher)
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        argThat(profileSupplier -> profileSupplier.get() == profile),
                        any(),
                        any(),
                        any(),
                        eq(SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP));
    }

    @Test
    public void testDestroyTabModels_unregistersIncognitoTabHost() {
        IncognitoTabHost host = mActivity.getIncognitoTabHostForTesting();
        IncognitoTabHostRegistry.getInstance().register(host);
        assertTrue(IncognitoTabHostRegistry.getInstance().getHosts().contains(host));

        mActivity.destroyTabModels();

        assertFalse(IncognitoTabHostRegistry.getInstance().getHosts().contains(host));
    }

    @Test
    public void testDestroyTabModels_unregistersEvenIfOrchestratorThrows() {
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        doThrow(new RuntimeException("destroy failure")).when(orchestrator).destroy();
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setTabModelOrchestratorForTesting(orchestrator);
        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        IncognitoTabHostRegistry.getInstance().register(host);
        assertTrue(IncognitoTabHostRegistry.getInstance().getHosts().contains(host));

        assertThrows(RuntimeException.class, activity::destroyTabModels);
        verify(orchestrator).destroy();

        assertFalse(IncognitoTabHostRegistry.getInstance().getHosts().contains(host));
    }

    @Test
    public void testDestroyTabModels_notifiesTabWindowManagerWhenRecreating() {
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();

        activity.destroyTabModels();
        verify(tabWindowManager, never()).notifyActivityRecreating(any());

        activity.setIsRecreating(true);
        activity.destroyTabModels();
        verify(tabWindowManager).notifyActivityRecreating(activity);
    }

    @Test
    public void testIncognitoTabHost_uninitializedTabModels() {
        IncognitoTabHost host = mActivity.getIncognitoTabHostForTesting();
        assertFalse(mActivity.areTabModelsInitialized());
        assertFalse(host.hasIncognitoTabs(/* otrProfile= */ null));
        assertFalse(host.isActiveModel(mock(Profile.class)));
    }

    @Test
    public void testIncognitoTabHost_initializedTabModels() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setAreTabModelsInitialized(true);
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOffTheRecordProfile()).thenReturn(otrProfile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);

        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel incognitoTabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(/* incognito= */ true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getCount()).thenReturn(2);
        when(incognitoTabModel.isActiveModel()).thenReturn(true);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        assertTrue(host.hasIncognitoTabs(/* otrProfile= */ null));
        assertTrue(host.hasIncognitoTabs(otrProfile));
        assertTrue(host.isActiveModel(otrProfile));

        // An activity that is finishing must still report living incognito tabs until tab models
        // are actually destroyed.
        activity.setIsActivityFinishingOrDestroyed(true);
        assertTrue(host.hasIncognitoTabs(/* otrProfile= */ null));
        assertTrue(host.hasIncognitoTabs(otrProfile));

        when(incognitoTabModel.getCount()).thenReturn(0);
        when(incognitoTabModel.isActiveModel()).thenReturn(false);
        assertFalse(host.hasIncognitoTabs(/* otrProfile= */ null));
        assertFalse(host.hasIncognitoTabs(otrProfile));
        assertFalse(host.isActiveModel(otrProfile));
    }

    @Test
    public void
            testCloseAllIncognitoTabs_initialized_terminatesSessionEvenIfFinishingOrDestroyed() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(true);
        activity.setAreTabModelsInitialized(true);
        activity.setIsActivityFinishingOrDestroyed(true);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabs(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertTrue(activity.wasTerminateIncognitoSessionCalled());
        assertFalse(activity.wasFinishCalled());
    }

    @Test
    public void
            testCloseAllIncognitoTabs_nativeNotInitialized_delegatesToCloseAllIncognitoTabsOnInit() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(false);
        activity.setAreTabModelsInitialized(true);
        activity.setIsActivityFinishingOrDestroyed(true);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabs(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertFalse(activity.wasTerminateIncognitoSessionCalled());
        assertFalse(activity.wasFinishCalled());
    }

    @Test
    public void testCloseAllIncognitoTabs_uninitialized_finishesIfNotFinishing() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(true);
        activity.setAreTabModelsInitialized(false);
        activity.setIsActivityFinishingOrDestroyed(false);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabs(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertFalse(activity.wasTerminateIncognitoSessionCalled());
        assertTrue(activity.wasFinishCalled());
    }

    @Test
    public void testCloseAllIncognitoTabs_uninitialized_noOpIfFinishingOrDestroyed() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(true);
        activity.setAreTabModelsInitialized(false);
        activity.setIsActivityFinishingOrDestroyed(true);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabs(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertFalse(activity.wasTerminateIncognitoSessionCalled());
        assertFalse(activity.wasFinishCalled());
    }

    @Test
    public void testCloseAllIncognitoTabsOnInit_finishingOrDestroyed_noOp() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setIsActivityFinishingOrDestroyed(true);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabsOnInit(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertFalse(activity.wasTerminateIncognitoSessionCalled());
        assertFalse(activity.wasFinishCalled());
    }

    @Test
    public void
            testCloseAllIncognitoTabsOnInit_initializedAndTabStateInitialized_terminatesSession() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(true);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();
        host.closeAllIncognitoTabsOnInit(/* originalProfile= */ null, /* otrProfileId= */ null);

        assertTrue(activity.wasTerminateIncognitoSessionCalled());
        assertFalse(activity.wasFinishCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testMaybeRegisterIncognitoTabHost_withIsolation() {
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        mActivity.maybeRegisterIncognitoTabHost();
        assertFalse(
                IncognitoTabHostRegistry.getInstance()
                        .getHosts()
                        .contains(mActivity.getIncognitoTabHostForTesting()));

        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        mActivity.maybeRegisterIncognitoTabHost();
        assertTrue(
                IncognitoTabHostRegistry.getInstance()
                        .getHosts()
                        .contains(mActivity.getIncognitoTabHostForTesting()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_offTheRecordFinishing_destroysOtrProfile() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        activity.setIsFinishing(true);
        activity.setDidFinishNativeInitialization(true);

        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.shutdownStarted()).thenReturn(false);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOffTheRecordProfile()).thenReturn(otrProfile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni).destroyWhenAppropriate(otrProfile);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_offTheRecordFinishing_skipsDestroyWhenOtherHostActive() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        activity.setIsFinishing(true);
        activity.setDidFinishNativeInitialization(true);

        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.shutdownStarted()).thenReturn(false);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOffTheRecordProfile()).thenReturn(otrProfile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);

        IncognitoTabHost otherHost = mock(IncognitoTabHost.class);
        when(otherHost.isActiveModel(otrProfile)).thenReturn(true);
        IncognitoTabHostRegistry.getInstance().register(otherHost);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testIncognitoTabHost_multiProfileIsolation() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        Profile regularProfileA = mock(Profile.class);
        Profile otrProfileA = mock(Profile.class);
        when(otrProfileA.isOffTheRecord()).thenReturn(true);
        when(regularProfileA.getPrimaryOtrProfile(/* createIfNeeded= */ false))
                .thenReturn(otrProfileA);
        Profile regularProfileB = mock(Profile.class);
        Profile otrProfileB = mock(Profile.class);
        when(otrProfileB.isOffTheRecord()).thenReturn(true);

        ProfileProvider profileProviderA = mock(ProfileProvider.class);
        when(profileProviderA.getOriginalProfile()).thenReturn(regularProfileA);
        when(profileProviderA.getOffTheRecordProfile()).thenReturn(otrProfileA);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProviderA);

        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel incognitoTabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(/* incognito= */ true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getCount()).thenReturn(1);
        when(incognitoTabModel.isActiveModel()).thenReturn(true);

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        activity.setDidFinishNativeInitialization(true);
        activity.setAreTabModelsInitialized(true);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        IncognitoTabHost host = activity.getIncognitoTabHostForTesting();

        assertTrue(host.hasIncognitoTabs(otrProfileA));
        assertFalse(host.hasIncognitoTabs(otrProfileB));

        assertTrue(host.isActiveModel(otrProfileA));
        assertFalse(host.isActiveModel(otrProfileB));

        host.closeAllIncognitoTabs(regularProfileB, OtrProfileId.getPrimaryOtrProfileId());
        host.closeAllIncognitoTabs(regularProfileA, new OtrProfileId("cct::unique"));
        assertFalse(activity.wasTerminateIncognitoSessionCalled());

        host.closeAllIncognitoTabs(regularProfileA, OtrProfileId.getPrimaryOtrProfileId());
        assertTrue(activity.wasTerminateIncognitoSessionCalled());

        IncognitoTabHost otherHost = mock(IncognitoTabHost.class);
        when(otherHost.hasIncognitoTabs(otrProfileA)).thenReturn(false);
        when(otherHost.isActiveModel(otrProfileA)).thenReturn(false);
        when(otherHost.isActiveModel(otrProfileB)).thenReturn(true);
        IncognitoTabHostRegistry.getInstance().register(otherHost);

        activity.setIsFinishing(true);
        activity.maybeRegisterIncognitoTabHost();
        assertEquals(0, IncognitoTabHostUtils.getActiveIncognitoHostCount(/* profile= */ null));
        assertEquals(1, IncognitoTabHostUtils.getActiveIncognitoHostCount(otrProfileA));
        assertEquals(1, IncognitoTabHostUtils.getActiveIncognitoHostCount(regularProfileA));
        assertEquals(1, IncognitoTabHostUtils.getActiveIncognitoHostCount(otrProfileB));
        assertEquals(0, IncognitoTabHostUtils.getActiveIncognitoHostCount(regularProfileB));
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni).destroyWhenAppropriate(otrProfileA);
    }

    @Test
    public void testIncognitoTabHost_deferredCloseSurvivesPrimaryOtrDestruction() {
        Profile regularProfileA = mock(Profile.class);
        Profile otrProfileA = createPrimaryOtrProfileMock(regularProfileA);
        Profile nonPrimaryOtrA = mock(Profile.class);
        when(nonPrimaryOtrA.isOffTheRecord()).thenReturn(true);
        when(nonPrimaryOtrA.getOtrProfileId()).thenReturn(new OtrProfileId("cct::unique"));
        when(nonPrimaryOtrA.getOriginalProfile()).thenReturn(regularProfileA);

        Profile regularProfileB = mock(Profile.class);
        Profile otrProfileB = createPrimaryOtrProfileMock(regularProfileB);

        ProfileProvider profileProviderA = mock(ProfileProvider.class);
        when(profileProviderA.getOriginalProfile()).thenReturn(regularProfileA);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProviderA);

        ActivityLifecycleDispatcher lifecycleDispatcher = mock(ActivityLifecycleDispatcher.class);
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setDidFinishNativeInitialization(false);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);
        activity.setLifecycleDispatcherForTesting(lifecycleDispatcher);

        IncognitoTabHostRegistry.getInstance().register(activity.getIncognitoTabHostForTesting());

        IncognitoTabHostUtils.closeAllIncognitoTabsForProfile(nonPrimaryOtrA);
        verify(lifecycleDispatcher, never()).register(any());

        ArgumentCaptor<NativeInitObserver> observerCaptor =
                ArgumentCaptor.forClass(NativeInitObserver.class);

        IncognitoTabHostUtils.closeAllIncognitoTabsForProfile(otrProfileB);
        verify(lifecycleDispatcher).register(observerCaptor.capture());
        NativeInitObserver observerB = observerCaptor.getValue();

        clearInvocations(lifecycleDispatcher);
        IncognitoTabHostUtils.closeAllIncognitoTabsForProfile(otrProfileA);
        verify(lifecycleDispatcher).register(observerCaptor.capture());
        NativeInitObserver observerA = observerCaptor.getValue();

        // profileProviderA.getOffTheRecordProfile() returns null by default, simulating another
        // window destroying otrProfileA before native init finishes.

        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        activity.setTabModelSelectorForTesting(tabModelSelector);
        activity.setDidFinishNativeInitialization(true);
        activity.setAreTabModelsInitialized(true);

        observerB.onFinishNativeInitialization();
        assertFalse(activity.wasTerminateIncognitoSessionCalled());

        observerA.onFinishNativeInitialization();
        assertTrue(activity.wasTerminateIncognitoSessionCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_offTheRecordNotFinishingOrNativeNotInitialized_skipsDestroy() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);

        // Not finishing: should not destroy OTR profile.
        activity.setIsFinishing(false);
        activity.setDidFinishNativeInitialization(true);
        activity.onPostDestroy();
        verify(profileManagerJni, never()).destroyWhenAppropriate(any());

        // Finishing, but native not initialized (e.g. early abort): should not access
        // ProfileProviderSupplier or destroy OTR profile.
        activity.setIsFinishing(true);
        activity.setDidFinishNativeInitialization(false);
        activity.onPostDestroy();
        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_offTheRecordFinishing_enforceIsolationDisabled_destroysProfile() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        BaseNotificationManagerProxy notificationManager = mock(BaseNotificationManagerProxy.class);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(notificationManager);

        Profile otrProfile = mock(Profile.class);
        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);
        setOtrProfile(activity, otrProfile);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni).destroyWhenAppropriate(otrProfile);
        verify(notificationManager)
                .cancel(eq(IncognitoNotificationManager.INCOGNITO_TABS_OPEN_TAG), anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_mixedFinishing_destroysOtrProfile() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        BaseNotificationManagerProxy notificationManager = mock(BaseNotificationManagerProxy.class);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(notificationManager);

        Profile otrProfile = mock(Profile.class);
        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.MIXED,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);
        setOtrProfile(activity, otrProfile);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni).destroyWhenAppropriate(otrProfile);
        verify(notificationManager)
                .cancel(eq(IncognitoNotificationManager.INCOGNITO_TABS_OPEN_TAG), anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_regularFinishing_skipsDestroy() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.REGULAR,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);

        activity.onPostDestroy();

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_recreating_skipsDestroy() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ true,
                        /* isRecreating= */ true);

        activity.onPostDestroy();

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_unloadedRecentsTask_skipsDestroy() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);

        when(mMultiInstanceOrchestrator.mayHaveUnloadedIncognitoTabs()).thenReturn(true);

        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);
        setOtrProfile(activity, mock(Profile.class));

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_destroysCookiesFetcherAfterOtrProfile() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        CookiesFetcher cookiesFetcher = mock(CookiesFetcher.class);

        Profile otrProfile = mock(Profile.class);
        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);
        setOtrProfile(activity, otrProfile);
        activity.setIncognitoCookiesFetcherForTesting(cookiesFetcher);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        InOrder order = inOrder(profileManagerJni, cookiesFetcher);
        order.verify(profileManagerJni).destroyWhenAppropriate(otrProfile);
        order.verify(cookiesFetcher).destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_notFinishing_stillDestroysCookiesFetcher() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        CookiesFetcher cookiesFetcher = mock(CookiesFetcher.class);

        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ false,
                        /* isRecreating= */ false);
        activity.setIncognitoCookiesFetcherForTesting(cookiesFetcher);

        activity.onPostDestroy();

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
        verify(cookiesFetcher).destroy();
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.DESTROY_OTR_PROFILE_ON_WINDOW_CLOSE,
        ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION
    })
    public void testOnPostDestroy_killSwitchDisabled_skipsDestroyForOtrAndMixed() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        BaseNotificationManagerProxy notificationManager = mock(BaseNotificationManagerProxy.class);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(notificationManager);

        for (@SupportedProfileType
        int profileType :
                new int[] {SupportedProfileType.OFF_THE_RECORD, SupportedProfileType.MIXED}) {
            TestChromeTabbedActivity activity =
                    createPostDestroyActivity(
                            profileType, /* isFinishing= */ true, /* isRecreating= */ false);

            activity.maybeRegisterIncognitoTabHost();
            activity.destroyTabModels();
            activity.onPostDestroy();
        }

        verify(profileManagerJni, never()).destroyWhenAppropriate(any());
        verify(notificationManager, never()).cancel(any(), anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DESTROY_OTR_PROFILE_ON_WINDOW_CLOSE)
    @EnableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testOnPostDestroy_killSwitchDisabled_enforceIsolationUsesLegacyPath() {
        ProfileManager.Natives profileManagerJni = mock(ProfileManager.Natives.class);
        ProfileManagerJni.setInstanceForTesting(profileManagerJni);
        BaseNotificationManagerProxy notificationManager = mock(BaseNotificationManagerProxy.class);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(notificationManager);

        // The legacy path neither queries unloaded Recents tasks nor dismisses the notification.
        Profile otrProfile = mock(Profile.class);
        TestChromeTabbedActivity activity =
                createPostDestroyActivity(
                        SupportedProfileType.OFF_THE_RECORD,
                        /* isFinishing= */ true,
                        /* isRecreating= */ false);
        setOtrProfile(activity, otrProfile);

        activity.maybeRegisterIncognitoTabHost();
        activity.destroyTabModels();
        activity.onPostDestroy();

        verify(profileManagerJni).destroyWhenAppropriate(otrProfile);
        verify(mMultiInstanceOrchestrator, never()).mayHaveUnloadedIncognitoTabs();
        verify(notificationManager, never()).cancel(any(), anyInt());
    }

    private static TestChromeTabbedActivity createPostDestroyActivity(
            @SupportedProfileType int supportedProfileType,
            boolean isFinishing,
            boolean isRecreating) {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setSupportedProfileTypeForTesting(supportedProfileType);
        activity.setIsFinishing(isFinishing);
        activity.setIsRecreating(isRecreating);
        activity.setDidFinishNativeInitialization(true);
        return activity;
    }

    /**
     * Provides {@code otrProfile} as the OTR profile of {@code activity}. Only call this in tests
     * that reach the OTR profile destruction check, so that the stubs are used under STRICT_STUBS.
     */
    private static void setOtrProfile(TestChromeTabbedActivity activity, Profile otrProfile) {
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.shutdownStarted()).thenReturn(false);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOffTheRecordProfile()).thenReturn(otrProfile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);
    }

    @Test
    public void testOnPreCreate_requestsFeatureActionModeOverlay() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.onPreCreate();
        assertTrue(
                activity.getRequestedWindowFeatures().contains(Window.FEATURE_ACTION_MODE_OVERLAY));
    }

    @Test
    public void testOnPreCreate_registersMultiInstanceOrchestrator() {
        // onPostDestroy() relies on the orchestrator observing every ChromeTabbedActivity from
        // creation, so that a closing window's task is recorded as closed.
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        assertSame(mMultiInstanceOrchestrator, MultiInstanceOrchestratorFactory.getInstance());

        activity.onPreCreate();

        assertNotSame(mMultiInstanceOrchestrator, MultiInstanceOrchestratorFactory.getInstance());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testShouldRemoveWindowWithZeroTabs_gtsDisabledOnDesktop_quickDeleteClosesWindow() {
        // Normal profile on desktop case.
        DeviceInfo.setIsDesktopForTesting(true);
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertFalse(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));

        // Off-the-record profile case (Verify it closes unconditionally).
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertTrue(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void
            testShouldRemoveWindowWithZeroTabs_gtsEnabledOnDesktop_quickDeleteDoesNotCloseWindow() {
        // Normal profile on desktop case.
        DeviceInfo.setIsDesktopForTesting(true);
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertFalse(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));

        // Off-the-record profile case (Verify it closes unconditionally).
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertTrue(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));
    }

    @Test
    public void testShouldRemoveWindowWithZeroTabs_nonDesktop_quickDeleteDoesNotCloseWindow() {
        // Normal profile on non-desktop case (GTS always enabled on non-desktop).
        DeviceInfo.setIsDesktopForTesting(false);
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertFalse(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertFalse(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));

        // Off-the-record profile case (Verify it closes unconditionally even when GTS is enabled)
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.GRID_TAB_SWITCHER));
        assertTrue(
                mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.BOTTOM_TAB_GROUP_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.QUICK_DELETE));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.CLEAR_BROWSING_DATA));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.TABLET_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.KEYBOARD_SHORTCUT));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.VERTICAL_TAB_STRIP));
        assertTrue(mActivity.shouldRemoveWindowWithZeroTabs(TabClosingSource.UNKNOWN));
    }

    @Test
    public void testSelectTabKeyboardAction_boundsChecking() {
        final int tabCount = 3;
        final int targetIndex = 1;

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setAreTabModelsInitialized(true);
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(GURL.emptyGURL());
        when(tabModel.getTabAt(anyInt())).thenReturn(tab);
        when(orchestrator.getTabModelSelector()).thenReturn(tabModelSelector);
        when(tabModelSelector.getCurrentModel()).thenReturn(tabModel);
        when(tabModel.getCount()).thenReturn(tabCount);
        activity.setTabModelOrchestratorForTesting(orchestrator);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        // In-bounds tab selection: target index 1 (< 3) should switch tabs.
        assertTrue(activity.onMenuOrKeyboardAction(R.id.select_tab_1, /* fromMenu= */ false));
        verify(tabModel).setIndex(targetIndex, TabSelectionType.FROM_USER);

        // Out-of-bounds tab selection: target index 5 (>= 3) should be a no-op.
        clearInvocations(tabModel);
        assertTrue(activity.onMenuOrKeyboardAction(R.id.select_tab_5, /* fromMenu= */ false));
        verify(tabModel, never()).setIndex(anyInt(), anyInt());

        // Select last tab: should select index 2 (count - 1).
        clearInvocations(tabModel);
        assertTrue(activity.onMenuOrKeyboardAction(R.id.select_last_tab, /* fromMenu= */ false));
        verify(tabModel).setIndex(tabCount - 1, TabSelectionType.FROM_USER);

        // Select last tab with 0 tabs: should be a no-op.
        clearInvocations(tabModel);
        when(tabModel.getCount()).thenReturn(0);
        assertTrue(activity.onMenuOrKeyboardAction(R.id.select_last_tab, /* fromMenu= */ false));
        verify(tabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnMenuOrKeyboardAction_tabSearch_prefersOverlayOverHubSearch() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        TabbedRootUiCoordinator rootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        when(rootUiCoordinator.showTabSearchOverlay(TabSearchEntryPoint.KEYBOARD_SHORTCUT))
                .thenReturn(true);
        activity.setRootUiCoordinatorForTesting(rootUiCoordinator);
        UserActionTester userActionTester = new UserActionTester();
        try {
            assertTrue(activity.onMenuOrKeyboardAction(R.id.tab_search, /* fromMenu= */ false));
            verify(rootUiCoordinator).showTabSearchOverlay(TabSearchEntryPoint.KEYBOARD_SHORTCUT);
            // Hub search was not used.
            assertEquals(0, userActionTester.getActionCount("MobileMenuTabSearch"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnMenuOrKeyboardAction_tabSearch_fallsBackToHubSearchWithoutOverlay() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Profile profile = mock(Profile.class);
        when(tabModelSelector.getCurrentModel()).thenReturn(tabModel);
        when(tabModel.getProfile()).thenReturn(profile);
        activity.setTabModelSelectorForTesting(tabModelSelector);
        // The hub search intent carries a token for the profile.
        ProfileResolver.Natives profileResolverNatives = mock(ProfileResolver.Natives.class);
        when(profileResolverNatives.tokenizeProfileToBytes(profile)).thenReturn(new byte[] {1});
        ProfileResolverJni.setInstanceForTesting(profileResolverNatives);
        // An unstubbed coordinator reports that there is no overlay in this window.
        TabbedRootUiCoordinator rootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        activity.setRootUiCoordinatorForTesting(rootUiCoordinator);
        UserActionTester userActionTester = new UserActionTester();
        try {
            assertTrue(activity.onMenuOrKeyboardAction(R.id.tab_search, /* fromMenu= */ false));
            verify(rootUiCoordinator).showTabSearchOverlay(TabSearchEntryPoint.KEYBOARD_SHORTCUT);
            assertEquals(1, userActionTester.getActionCount("MobileMenuTabSearch"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnMenuOrKeyboardAction_newTab_recordsAppMenuUserAction() {
        TestChromeTabbedActivity activity = createActivityForMenuActionTest();
        UserActionTester userActionTester = new UserActionTester();
        try {
            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_tab_menu_id,
                            /* fromMenu= */ true,
                            /* menuItemData= */ null,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewTab"));
            assertEquals(1, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewTab.AppMenu"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_incognito_tab_menu_id,
                            /* fromMenu= */ true,
                            /* menuItemData= */ null,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewIncognitoTab"));
            assertEquals(2, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewIncognitoTab.AppMenu"));

            // A non-null Bundle without FROM_TAB_SWITCHER_LONG_TAP_MENU_BUNDLE_KEY still records
            // .AppMenu actions.
            Bundle emptyBundle = new Bundle();
            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_tab_menu_id,
                            /* fromMenu= */ true,
                            emptyBundle,
                            /* triggeringMotion= */ null));
            assertEquals(2, userActionTester.getActionCount("MobileMenuNewTab"));
            assertEquals(3, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(2, userActionTester.getActionCount("MobileMenuNewTab.AppMenu"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_incognito_tab_menu_id,
                            /* fromMenu= */ true,
                            emptyBundle,
                            /* triggeringMotion= */ null));
            assertEquals(2, userActionTester.getActionCount("MobileMenuNewIncognitoTab"));
            assertEquals(4, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(2, userActionTester.getActionCount("MobileMenuNewIncognitoTab.AppMenu"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnMenuOrKeyboardAction_newTab_skipsAppMenuUserActionForLongTapMenu() {
        TestChromeTabbedActivity activity = createActivityForMenuActionTest();
        UserActionTester userActionTester = new UserActionTester();
        try {
            Bundle longTapData = new Bundle();
            longTapData.putBoolean(ToolbarManager.FROM_TAB_SWITCHER_LONG_TAP_MENU_BUNDLE_KEY, true);

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_tab_menu_id,
                            /* fromMenu= */ true,
                            longTapData,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewTab"));
            assertEquals(1, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewTab.AppMenu"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_incognito_tab_menu_id,
                            /* fromMenu= */ true,
                            longTapData,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewIncognitoTab"));
            assertEquals(2, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewIncognitoTab.AppMenu"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnMenuOrKeyboardAction_newTab_skipsAppMenuUserActionForKeyboardShortcut() {
        TestChromeTabbedActivity activity = createActivityForMenuActionTest();
        UserActionTester userActionTester = new UserActionTester();
        try {
            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_tab_menu_id,
                            /* fromMenu= */ false,
                            /* menuItemData= */ null,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewTab"));
            assertEquals(1, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewTab.AppMenu"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.new_incognito_tab_menu_id,
                            /* fromMenu= */ false,
                            /* menuItemData= */ null,
                            /* triggeringMotion= */ null));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewIncognitoTab"));
            assertEquals(2, userActionTester.getActionCount("MobileNewTabOpened"));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewIncognitoTab.AppMenu"));
        } finally {
            userActionTester.tearDown();
        }
    }

    private static TestChromeTabbedActivity createActivityForMenuActionTest() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setAreTabModelsInitialized(true);
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel regularTabModel = mock(TabModel.class);
        Profile profile = mock(Profile.class);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOriginalProfile()).thenReturn(profile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        when(orchestrator.getTabModelSelector()).thenReturn(tabModelSelector);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(tabModelSelector.getModel(false)).thenReturn(regularTabModel);
        when(tabModelSelector.getCurrentModel()).thenReturn(regularTabModel);
        when(regularTabModel.getProfile()).thenReturn(profile);

        activity.setTabModelOrchestratorForTesting(orchestrator);
        activity.setTabModelSelectorForTesting(tabModelSelector);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);
        activity.setTabCreatorForTesting(mock(ChromeTabCreator.class));
        activity.setLocaleManagerForTesting(mock(LocaleManager.class));

        IncognitoUtils.setEnabledForTesting(true);
        TrackerFactory.setTrackerForTests(mock(Tracker.class));
        return activity;
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testPredictiveBackToHomeCallback_registeredOnBaklava() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        OnBackInvokedDispatcher dispatcher = mock(OnBackInvokedDispatcher.class);
        activity.setMockOnBackInvokedDispatcher(dispatcher);

        activity.maybeRegisterPredictiveBackToHomeCallback();

        OnBackInvokedCallback callback = activity.getMoveTaskToBackCallbackForTesting();
        assertNotNull(callback);
        verify(dispatcher)
                .registerOnBackInvokedCallback(
                        eq(OnBackInvokedDispatcher.PRIORITY_DEFAULT), eq(callback));

        activity.maybeUnregisterPredictiveBackToHomeCallback();
        verify(dispatcher).unregisterOnBackInvokedCallback(eq(callback));
        assertNull(activity.getMoveTaskToBackCallbackForTesting());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testOnPreCreate_registersPredictiveBackToHomeCallbackBeforeBackPressEnabled() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        OnBackInvokedDispatcher dispatcher = mock(OnBackInvokedDispatcher.class);
        activity.setMockOnBackInvokedDispatcher(dispatcher);

        activity.onPreCreate();

        OnBackInvokedCallback callback = activity.getMoveTaskToBackCallbackForTesting();
        assertNotNull(callback);
        assertFalse(activity.getBackPressManagerForTesting().getCallback().isEnabled());
        verify(dispatcher)
                .registerOnBackInvokedCallback(
                        eq(OnBackInvokedDispatcher.PRIORITY_DEFAULT), eq(callback));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testPredictiveBackToHomeCallback_desktopConventions_notRegistered() {
        DeviceInfo.setIsDesktopForTesting(true);
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        OnBackInvokedDispatcher dispatcher = mock(OnBackInvokedDispatcher.class);
        activity.setMockOnBackInvokedDispatcher(dispatcher);

        activity.maybeRegisterPredictiveBackToHomeCallback();

        assertNull(activity.getMoveTaskToBackCallbackForTesting());
        verify(dispatcher, never()).registerOnBackInvokedCallback(anyInt(), any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testPredictiveBackToHomeCallback_preBaklava_notRegistered() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        OnBackInvokedDispatcher dispatcher = mock(OnBackInvokedDispatcher.class);
        activity.setMockOnBackInvokedDispatcher(dispatcher);

        activity.maybeRegisterPredictiveBackToHomeCallback();

        assertNull(activity.getMoveTaskToBackCallbackForTesting());
        verify(dispatcher, never()).registerOnBackInvokedCallback(anyInt(), any());
    }

    @Test
    public void testBackShouldCloseTab_tabFromLink() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(anyBoolean())).thenReturn(tabModel);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        Tab tab = mock(Tab.class);
        when(tab.isInitialized()).thenReturn(true);
        when(tab.isClosing()).thenReturn(false);
        when(tab.isDestroyed()).thenReturn(false);
        when(tab.getLaunchType()).thenReturn(TabLaunchType.FROM_LINK);

        assertTrue(activity.backShouldCloseTab(tab));
    }

    @Test
    public void testBackShouldCloseTab_nonIncognitoOtrTab() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel otrTabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(true)).thenReturn(otrTabModel);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        Tab tab = mock(Tab.class);
        when(tab.isInitialized()).thenReturn(true);
        when(tab.isClosing()).thenReturn(false);
        when(tab.isDestroyed()).thenReturn(false);
        when(tab.isOffTheRecord()).thenReturn(true);
        when(tab.getLaunchType()).thenReturn(TabLaunchType.FROM_LINK);

        assertTrue(activity.backShouldCloseTab(tab));
        verify(tabModelSelector).getModel(true);
        verify(tabModelSelector, never()).getModel(false);
    }

    @Test
    public void testBackShouldCloseTab_tabFromChromeUiWithoutParent() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(anyBoolean())).thenReturn(tabModel);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        Tab tab = mock(Tab.class);
        when(tab.isInitialized()).thenReturn(true);
        when(tab.isClosing()).thenReturn(false);
        when(tab.isDestroyed()).thenReturn(false);
        when(tab.getLaunchType()).thenReturn(TabLaunchType.FROM_CHROME_UI);
        when(tab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);

        assertFalse(activity.backShouldCloseTab(tab));
        assertFalse(activity.minimizationShouldCloseTab(tab));
    }

    @Test
    public void testMinimizationShouldCloseTab_tabFromLauncherShortcut() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        when(tabModelSelector.getModel(anyBoolean())).thenReturn(tabModel);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        Tab shortcutTab = mock(Tab.class);
        when(shortcutTab.isInitialized()).thenReturn(true);
        when(shortcutTab.isClosing()).thenReturn(false);
        when(shortcutTab.isDestroyed()).thenReturn(false);
        when(shortcutTab.getLaunchType()).thenReturn(TabLaunchType.FROM_LAUNCHER_SHORTCUT);

        assertTrue(activity.backShouldCloseTab(shortcutTab));
        assertTrue(activity.minimizationShouldCloseTab(shortcutTab));

        Tab linkTab = mock(Tab.class);
        when(linkTab.isInitialized()).thenReturn(true);
        when(linkTab.isClosing()).thenReturn(false);
        when(linkTab.isDestroyed()).thenReturn(false);
        when(linkTab.getLaunchType()).thenReturn(TabLaunchType.FROM_LINK);

        assertTrue(activity.backShouldCloseTab(linkTab));
        assertFalse(activity.minimizationShouldCloseTab(linkTab));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    public void testShouldIgnoreIncognitoFiles_withoutEnforceIncognitoIsolation() {
        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.MIXED);
        assertTrue(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ false));
        assertFalse(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ true));

        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        assertTrue(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ false));
        assertFalse(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ true));

        mActivity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        assertTrue(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ false));
        assertTrue(mActivity.shouldIgnoreIncognitoFiles(/* hadCipherData= */ true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION)
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testShouldIgnoreRegularFiles_withoutEnforceIncognitoIsolation() {
        IncognitoUtils.Natives incognitoUtilsJni = mock(IncognitoUtils.Natives.class);
        IncognitoUtilsJni.setInstanceForTesting(incognitoUtilsJni);

        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        Profile regularProfile = mock(Profile.class);
        ProfileProvider profileProvider = mock(ProfileProvider.class);
        when(profileProvider.getOriginalProfile()).thenReturn(regularProfile);
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(profileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);

        when(incognitoUtilsJni.getIncognitoModeForced(regularProfile)).thenReturn(false);
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.MIXED);
        assertFalse(activity.shouldIgnoreRegularFiles());

        activity.setSupportedProfileTypeForTesting(SupportedProfileType.REGULAR);
        assertFalse(activity.shouldIgnoreRegularFiles());

        activity.setSupportedProfileTypeForTesting(SupportedProfileType.OFF_THE_RECORD);
        assertTrue(activity.shouldIgnoreRegularFiles());

        when(incognitoUtilsJni.getIncognitoModeForced(regularProfile)).thenReturn(true);
        activity.setSupportedProfileTypeForTesting(SupportedProfileType.MIXED);
        assertTrue(activity.shouldIgnoreRegularFiles());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMaybeScheduleTabGroupMerge_regularTab_waitsForTabGroupSyncReady() {
        int destTabId = 42;
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Tab destTab = mock(Tab.class);
        Tab pushedTab = mock(Tab.class);
        TabbedRootUiCoordinator tabbedRootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        OneshotSupplierImpl<Boolean> tabGroupSyncReadySupplier = new OneshotSupplierImpl<>();
        when(tabbedRootUiCoordinator.getTabGroupSyncReadySupplier())
                .thenReturn(tabGroupSyncReadySupplier);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(false);
        when(tabModelSelector.getModel(false)).thenReturn(tabModel);
        when(tabModel.getTabById(destTabId)).thenReturn(destTab);
        when(tabModel.indexOf(pushedTab)).thenReturn(0);
        ArgumentCaptor<TabModelSelectorObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        doNothing().when(tabModelSelector).addObserver(observerCaptor.capture());

        TestChromeTabbedActivity activity =
                createTabMergeActivity(tabModelSelector, tabbedRootUiCoordinator);
        Intent intent = createTabMergeIntent(destTabId);
        activity.maybeScheduleTabGroupMerge(intent, List.of(pushedTab));

        assertFalse(intent.hasExtra(IntentHandler.EXTRA_DEST_TAB_ID));
        verify(tabbedRootUiCoordinator, never()).getTabGroupSyncReadySupplier();
        verify(tabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());

        observerCaptor.getValue().onTabStateInitialized();

        verify(tabbedRootUiCoordinator).getTabGroupSyncReadySupplier();
        verify(tabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());

        tabGroupSyncReadySupplier.set(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(tabModel)
                .mergeListOfTabsToGroup(
                        eq(List.of(pushedTab)),
                        eq(destTab),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMaybeScheduleTabGroupMerge_whenTabStateAlreadyInitialized_waitsForSync() {
        int destTabId = 42;
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Tab destTab = mock(Tab.class);
        Tab pushedTab = mock(Tab.class);
        TabbedRootUiCoordinator tabbedRootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        OneshotSupplierImpl<Boolean> tabGroupSyncReadySupplier = new OneshotSupplierImpl<>();
        when(tabbedRootUiCoordinator.getTabGroupSyncReadySupplier())
                .thenReturn(tabGroupSyncReadySupplier);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(tabModelSelector.getModel(false)).thenReturn(tabModel);
        when(tabModel.getTabById(destTabId)).thenReturn(destTab);
        when(tabModel.indexOf(pushedTab)).thenReturn(0);

        TestChromeTabbedActivity activity =
                createTabMergeActivity(tabModelSelector, tabbedRootUiCoordinator);
        activity.maybeScheduleTabGroupMerge(createTabMergeIntent(destTabId), List.of(pushedTab));

        verify(tabbedRootUiCoordinator).getTabGroupSyncReadySupplier();
        verify(tabModel, never()).mergeListOfTabsToGroup(any(), any(), anyInt());

        tabGroupSyncReadySupplier.set(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(tabModel)
                .mergeListOfTabsToGroup(
                        eq(List.of(pushedTab)),
                        eq(destTab),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMaybeScheduleTabGroupMerge_whenSyncAlreadyReady_mergesSynchronously() {
        int destTabId = 42;
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Tab destTab = mock(Tab.class);
        Tab pushedTab = mock(Tab.class);
        TabbedRootUiCoordinator tabbedRootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        OneshotSupplierImpl<Boolean> tabGroupSyncReadySupplier = new OneshotSupplierImpl<>();
        tabGroupSyncReadySupplier.set(true);
        when(tabbedRootUiCoordinator.getTabGroupSyncReadySupplier())
                .thenReturn(tabGroupSyncReadySupplier);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(tabModelSelector.getModel(false)).thenReturn(tabModel);
        when(tabModel.getTabById(destTabId)).thenReturn(destTab);
        when(tabModel.indexOf(pushedTab)).thenReturn(0);

        TestChromeTabbedActivity activity =
                createTabMergeActivity(tabModelSelector, tabbedRootUiCoordinator);
        activity.maybeScheduleTabGroupMerge(createTabMergeIntent(destTabId), List.of(pushedTab));

        verify(tabModel)
                .mergeListOfTabsToGroup(
                        eq(List.of(pushedTab)),
                        eq(destTab),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMaybeScheduleTabGroupMerge_incognitoTab_mergesWithoutWaitingForSync() {
        int destTabId = 42;
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        Tab destTab = mock(Tab.class);
        Tab pushedTab = mock(Tab.class);
        TabbedRootUiCoordinator tabbedRootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        when(pushedTab.isIncognito()).thenReturn(true);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(tabModelSelector.getModel(true)).thenReturn(tabModel);
        when(tabModel.getTabById(destTabId)).thenReturn(destTab);
        when(tabModel.indexOf(pushedTab)).thenReturn(0);

        TestChromeTabbedActivity activity =
                createTabMergeActivity(tabModelSelector, tabbedRootUiCoordinator);
        activity.maybeScheduleTabGroupMerge(createTabMergeIntent(destTabId), List.of(pushedTab));

        verify(tabbedRootUiCoordinator, never()).getTabGroupSyncReadySupplier();
        verify(tabModel)
                .mergeListOfTabsToGroup(
                        eq(List.of(pushedTab)),
                        eq(destTab),
                        eq(TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS)
    public void testMaybeScheduleTabGroupMerge_activityDestroyedBeforeSyncReady_doesNotMerge() {
        int destTabId = 42;
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        Tab pushedTab = mock(Tab.class);
        TabbedRootUiCoordinator tabbedRootUiCoordinator = mock(TabbedRootUiCoordinator.class);
        OneshotSupplierImpl<Boolean> tabGroupSyncReadySupplier = new OneshotSupplierImpl<>();
        when(tabbedRootUiCoordinator.getTabGroupSyncReadySupplier())
                .thenReturn(tabGroupSyncReadySupplier);
        when(tabModelSelector.isTabStateInitialized()).thenReturn(true);

        TestChromeTabbedActivity activity =
                createTabMergeActivity(tabModelSelector, tabbedRootUiCoordinator);
        activity.maybeScheduleTabGroupMerge(createTabMergeIntent(destTabId), List.of(pushedTab));
        activity.setIsActivityFinishingOrDestroyed(true);
        tabGroupSyncReadySupplier.set(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(tabModelSelector, never()).getModel(anyBoolean());
    }

    @Test
    public void testCreateHistoryPane_usesRegularTabModelSupplierWhenIncognitoSelected() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setAreTabModelsInitialized(true);
        activity.setWindowAndroidForTesting(mock(ActivityWindowAndroid.class));
        activity.setSnackbarManagerForTesting(mock(SnackbarManager.class));
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);

        RootUiCoordinator rootUiCoordinator = mock(RootUiCoordinator.class);
        SettableMonotonicObservableSupplier<BottomSheetController> bottomSheetControllerSupplier =
                ObservableSuppliers.createMonotonic();
        bottomSheetControllerSupplier.set(mock(BottomSheetController.class));
        when(rootUiCoordinator.getBottomSheetControllerSupplier())
                .thenReturn(bottomSheetControllerSupplier);
        activity.setRootUiCoordinatorForTesting(rootUiCoordinator);

        SettableMonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier =
                ObservableSuppliers.createMonotonic();
        modalDialogManagerSupplier.set(mock(ModalDialogManager.class));
        activity.setModalDialogManagerSupplierForTesting(modalDialogManagerSupplier);

        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel regularTabModel = mock(TabModel.class);
        SettableNullableObservableSupplier<Tab> regularTabSupplier =
                ObservableSuppliers.createNullable();
        when(orchestrator.getTabModelSelector()).thenReturn(tabModelSelector);
        when(tabModelSelector.getModel(/* incognito= */ false)).thenReturn(regularTabModel);
        when(regularTabModel.getCurrentTabSupplier()).thenReturn(regularTabSupplier);
        activity.setTabModelOrchestratorForTesting(orchestrator);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        Pane pane = activity.createHistoryPane();

        assertTrue(pane instanceof HistoryPane);
        assertEquals(PaneId.HISTORY, pane.getPaneId());
        assertSame(regularTabSupplier, ((HistoryPane) pane).getTabSupplierForTesting());
        verify(tabModelSelector).getModel(/* incognito= */ false);
        verify(regularTabModel).getCurrentTabSupplier();
        verify(tabModelSelector, never()).getModel(/* incognito= */ true);
        verify(tabModelSelector, never()).getCurrentModel();
    }

    @Test
    public void testDownloadActivityTabHelper_ServiceLoaderResolvesAndDelegates() {
        DownloadActivityTabHelper helper =
                ServiceLoaderUtil.maybeCreate(DownloadActivityTabHelper.class);
        assertNotNull(helper);
        assertTrue(helper instanceof ChromeTabbedActivity.DownloadActivityTabHelperImpl);

        Activity nonTabbedActivity = Robolectric.buildActivity(Activity.class).get();
        assertFalse(helper.isTabbedActivity(nonTabbedActivity));
        assertNull(helper.getActivityTab(nonTabbedActivity));
        assertFalse(helper.isTablet(nonTabbedActivity));

        Tab tab = mock(Tab.class);
        TabModel tabModel = mock(TabModel.class);
        when(tabModel.index()).thenReturn(0);
        when(tabModel.getTabAt(0)).thenReturn(tab);
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        when(tabModelSelector.getCurrentModel()).thenReturn(tabModel);
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        when(orchestrator.getTabModelSelector()).thenReturn(tabModelSelector);

        TestChromeTabbedActivity tabbedActivity = new TestChromeTabbedActivity();
        tabbedActivity.setAreTabModelsInitialized(true);
        tabbedActivity.setTabModelOrchestratorForTesting(orchestrator);
        tabbedActivity.setTabModelSelectorForTesting(tabModelSelector);
        tabbedActivity.setIsTablet(false);

        assertTrue(helper.isTabbedActivity(tabbedActivity));
        assertSame(tab, helper.getActivityTab(tabbedActivity));
        assertFalse(helper.isTablet(tabbedActivity));

        tabbedActivity.setIsTablet(true);
        assertTrue(helper.isTablet(tabbedActivity));
    }

    @Test
    public void testRestoreSessionStateCryptor_restoresFromSavedInstanceState() {
        byte[] plaintext = new byte[] {1, 2, 3, 4};
        byte[] tabStateKey = new byte[48];
        tabStateKey[0] = 42;
        Bundle savedState = new Bundle();
        byte[] ciphertext = createSavedCryptorBundle(plaintext, tabStateKey, savedState);

        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setSavedInstanceStateForTesting(savedState);

        SessionStateCryptor restored = new SessionStateCryptor();
        ChromeTabbedActivity.setSessionStateCryptorForTesting(restored);
        activity.restoreSessionStateCryptor();
        assertTrue(activity.getHadCipherDataForTesting());
        assertArrayEquals(plaintext, restored.decrypt(ciphertext));
        assertArrayEquals(tabStateKey, restored.getKeyForTabStateStorage());
    }

    @Test
    @CommandLineFlags.Add({
        ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
        BaseSwitches.DISABLE_NATIVE_INITIALIZATION
    })
    public void testPerformPreInflationStartup_restoresCryptorBeforeRootUiCoordinator() {
        byte[] plaintext = new byte[] {1, 2, 3, 4};
        byte[] tabStateKey = new byte[48];
        tabStateKey[0] = 42;
        Bundle savedState = new Bundle();
        byte[] ciphertext = createSavedCryptorBundle(plaintext, tabStateKey, savedState);
        PersistableBundle persistentState = createRebootPersistentState();

        SessionStateCryptor activityCryptor = new SessionStateCryptor();
        ChromeTabbedActivity.setSessionStateCryptorForTesting(activityCryptor);

        ActivityController<TestChromeTabbedActivity> controller =
                Robolectric.buildActivity(TestChromeTabbedActivity.class);
        TestChromeTabbedActivity activity = controller.get();
        activity.setTheme(R.style.Theme_Chromium_TabbedMode);
        activity.setPersistentInstanceStateForTesting(persistentState);
        activity.setShouldPersistAcrossRebootsForTesting(true);

        boolean[] checkedBeforeRootUi = new boolean[1];
        activity.setOnCreateRootUiCoordinatorForTesting(
                () -> {
                    checkedBeforeRootUi[0] = true;
                    assertArrayEquals(plaintext, activityCryptor.decrypt(ciphertext));
                    assertArrayEquals(tabStateKey, activityCryptor.getKeyForTabStateStorage());
                    assertTrue(activity.getHadCipherDataForTesting());
                    assertFalse(
                            persistentState.containsKey(
                                    IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING));
                    assertFalse(
                            persistentState.containsKey(
                                    IncognitoRestoreAppLaunchDrawBlocker.IS_INCOGNITO_SELECTED));
                });

        try {
            controller.create(savedState);
            assertTrue(checkedBeforeRootUi[0]);
            assertFalse(activity.shouldIgnoreIncognitoFiles(activity.getHadCipherDataForTesting()));
        } finally {
            controller.destroy();
        }
    }

    @Test
    public void testRestoreSessionStateCryptor_restoresFromPersistableBundleOnUpdate() {
        byte[] plaintext = new byte[] {9, 8, 7};
        SessionStateCryptor source = new SessionStateCryptor();
        byte[] ciphertext = source.encrypt(plaintext);

        PersistableBundle persistentState = new PersistableBundle();
        source.saveToPersistableBundle(persistentState);
        persistentState.putLong(
                IncognitoReauthControllerImpl.PREVIOUS_VERSION_CODE,
                ApkInfo.getPackageVersionCodeAsLong() - 1);

        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setShouldPersistAcrossRebootsForTesting(true);
        activity.setPersistentInstanceStateForTesting(persistentState);

        SessionStateCryptor restored = new SessionStateCryptor();
        ChromeTabbedActivity.setSessionStateCryptorForTesting(restored);
        activity.restoreSessionStateCryptor();
        assertTrue(activity.getHadCipherDataForTesting());
        assertArrayEquals(plaintext, restored.decrypt(ciphertext));
    }

    @Test
    public void testRestoreSessionStateCryptor_clearsPersistableBundleOnRebootAndFallsBack() {
        byte[] plaintext = new byte[] {5, 6, 7};
        SessionStateCryptor persistentSource = new SessionStateCryptor();
        persistentSource.ensureGcmKey();
        PersistableBundle persistentState = createRebootPersistentState();
        persistentSource.saveToPersistableBundle(persistentState);

        SessionStateCryptor bundleSource = new SessionStateCryptor();
        byte[] ciphertext = bundleSource.encrypt(plaintext);
        Bundle savedState = new Bundle();
        bundleSource.saveToBundle(savedState);

        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setShouldPersistAcrossRebootsForTesting(true);
        activity.setPersistentInstanceStateForTesting(persistentState);
        activity.setSavedInstanceStateForTesting(savedState);

        SessionStateCryptor restored = new SessionStateCryptor();
        ChromeTabbedActivity.setSessionStateCryptorForTesting(restored);
        activity.restoreSessionStateCryptor();
        assertTrue(activity.getHadCipherDataForTesting());
        assertArrayEquals(plaintext, restored.decrypt(ciphertext));
        assertFalse(
                persistentState.containsKey(
                        IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING));
        assertFalse(
                persistentState.containsKey(
                        IncognitoRestoreAppLaunchDrawBlocker.IS_INCOGNITO_SELECTED));
        assertFalse(new SessionStateCryptor().restoreFromPersistableBundle(persistentState));
    }

    @Test
    public void testRestoreSessionStateCryptor_returnsFalseWhenNoState() {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        ChromeTabbedActivity.setSessionStateCryptorForTesting(new SessionStateCryptor());
        activity.restoreSessionStateCryptor();
        assertFalse(activity.getHadCipherDataForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_persistedTokenTakesPrecedence() {
        String persistedToken = encodeProfileToken("Profile 1", null);
        String regularIntentToken = encodeProfileToken("Profile 1", null);
        String otrIntentToken = encodeProfileToken("Profile 1", "PrimaryOTR");

        assertEquals(
                persistedToken,
                ChromeTabbedActivity.resolveProfileToken(regularIntentToken, persistedToken));
        assertEquals(
                persistedToken,
                ChromeTabbedActivity.resolveProfileToken(otrIntentToken, persistedToken));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_nullIntent_returnsPersistedToken() {
        String persistedToken = encodeProfileToken("Profile 1", null);

        assertEquals(
                persistedToken,
                ChromeTabbedActivity.resolveProfileToken(/* intentToken= */ null, persistedToken));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_mismatchedIntentAndPersisted_returnsPersistedToken() {
        String intentToken = encodeProfileToken("Profile 2", null);
        String persistedToken = encodeProfileToken("Profile 1", null);

        assertEquals(
                persistedToken,
                ChromeTabbedActivity.resolveProfileToken(intentToken, persistedToken));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_nullOrEmptyPersisted_fallsBackToIntentToken() {
        String intentToken = encodeProfileToken("Profile 2", null);

        assertEquals(intentToken, ChromeTabbedActivity.resolveProfileToken(intentToken, null));
        assertEquals(intentToken, ChromeTabbedActivity.resolveProfileToken(intentToken, ""));
        assertNull(ChromeTabbedActivity.resolveProfileToken(null, null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_invalidPersisted_asserts() {
        String intentToken = encodeProfileToken("Profile 2", null);

        assertThrows(
                AssertionError.class,
                () ->
                        ChromeTabbedActivity.resolveProfileToken(
                                intentToken, "not-a-valid-token!!!"));
        assertThrows(
                AssertionError.class,
                () -> ChromeTabbedActivity.resolveProfileToken(null, "not-a-valid-token!!!"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_otrPersisted_asserts() {
        String intentToken = encodeProfileToken("Profile 1", null);
        String otrPersistedToken = encodeProfileToken("Profile 1", "primary_otr");

        assertThrows(
                AssertionError.class,
                () -> ChromeTabbedActivity.resolveProfileToken(intentToken, otrPersistedToken));
        assertThrows(
                AssertionError.class,
                () ->
                        ChromeTabbedActivity.resolveProfileToken(
                                /* intentToken= */ null, otrPersistedToken));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testResolveProfileToken_multiProfileDisabled_returnsIntentToken() {
        String intentToken = encodeProfileToken("Profile 2", null);
        String persistedToken = encodeProfileToken("Profile 1", null);

        assertEquals(
                intentToken, ChromeTabbedActivity.resolveProfileToken(intentToken, persistedToken));
    }

    @Test
    public void testMaybeHandleOpenTabGroupIntent_incognitoSelected_usesOriginalProfile() {
        when(mProfileProvider.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);

        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 2L));
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.syncId = "sync-id";
        savedTabGroup.localId = new LocalTabGroupId(tabGroupId);
        when(mTabGroupSyncService.getGroup("sync-id")).thenReturn(savedTabGroup);
        when(mTabWindowManager.forProfile(mRegularProfile)).thenReturn(mProfileTabWindowLookup);
        when(mProfileTabWindowLookup.findWindowIdForTabGroup(tabGroupId))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);

        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TestChromeTabbedActivity activity =
                createActivityWithIncognitoSelected(SupportedProfileType.MIXED);
        Intent intent =
                IntentHandler.createTrustedBringTabGroupToFrontIntent(
                        "sync-id", BringToFrontSource.SEARCH_ACTIVITY);
        activity.maybeHandleOpenTabGroupIntent(intent);

        verify(mTabGroupSyncService).getGroup("sync-id");
        verify(mTabWindowManager).forProfile(mRegularProfile);
        verify(mTabWindowManager, never()).forProfile(mOtrProfile);
        verify(mProfileTabWindowLookup).findWindowIdForTabGroup(tabGroupId);
    }

    @Test
    public void testMaybeHandleOpenTabGroupIntent_incognitoWindow_returnsEarly() {
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        TestChromeTabbedActivity activity =
                createActivityWithIncognitoSelected(SupportedProfileType.OFF_THE_RECORD);
        Intent intent =
                IntentHandler.createTrustedBringTabGroupToFrontIntent(
                        "sync-id", BringToFrontSource.SEARCH_ACTIVITY);
        activity.maybeHandleOpenTabGroupIntent(intent);

        verify(mProfileProvider, never()).getOriginalProfile();
        verify(mTabGroupSyncService, never()).getGroup(any(String.class));
        verify(mTabWindowManager, never()).forProfile(any());
    }

    private static byte[] createSavedCryptorBundle(
            byte[] plaintext, byte[] tabStateKey, Bundle outSavedState) {
        SessionStateCryptor source = new SessionStateCryptor();
        byte[] ciphertext = source.encrypt(plaintext);
        source.setKeyForTabStateStorage(tabStateKey);
        source.saveToBundle(outSavedState);
        return ciphertext;
    }

    private static PersistableBundle createRebootPersistentState() {
        PersistableBundle persistentState = new PersistableBundle();
        persistentState.putLong(
                IncognitoReauthControllerImpl.PREVIOUS_VERSION_CODE,
                ApkInfo.getPackageVersionCodeAsLong());
        persistentState.putBoolean(
                IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING, true);
        persistentState.putBoolean(
                IncognitoRestoreAppLaunchDrawBlocker.IS_INCOGNITO_SELECTED, true);
        return persistentState;
    }

    private static TestChromeTabbedActivity createTabMergeActivity(
            TabModelSelectorBase tabModelSelector,
            TabbedRootUiCoordinator tabbedRootUiCoordinator) {
        TabModelOrchestrator orchestrator = mock(TabModelOrchestrator.class);
        when(orchestrator.getTabModelSelector()).thenReturn(tabModelSelector);
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        activity.setAreTabModelsInitialized(true);
        activity.setTabModelOrchestratorForTesting(orchestrator);
        activity.setTabModelSelectorForTesting(tabModelSelector);
        activity.setRootUiCoordinatorForTesting(tabbedRootUiCoordinator);
        return activity;
    }

    private static Intent createTabMergeIntent(int destTabId) {
        Intent intent = new Intent();
        IntentHandler.setDestTabId(intent, destTabId);
        return intent;
    }

    private static Profile createPrimaryOtrProfileMock(Profile regularProfile) {
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(otrProfile.getOriginalProfile()).thenReturn(regularProfile);
        return otrProfile;
    }

    private static String encodeProfileToken(String relativePath, String otrProfileId) {
        ProfileToken.Builder builder = ProfileToken.newBuilder().setRelativePath(relativePath);
        if (otrProfileId != null) {
            builder.setOtrProfileId(otrProfileId);
        }
        return Base64.getUrlEncoder()
                .withoutPadding()
                .encodeToString(builder.build().toByteArray());
    }

    private TestChromeTabbedActivity createActivityWithIncognitoSelected(
            @SupportedProfileType int supportedProfileType) {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(mProfileProvider);
        activity.setProfileProviderSupplierForTesting(profileProviderSupplier);
        activity.setSupportedProfileTypeForTesting(supportedProfileType);
        activity.setTabModelSelectorForTesting(mTabModelSelector);
        when(mIncognitoTabModel.getProfile()).thenReturn(mOtrProfile);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(mIncognitoTabModel));
        ((SettableMonotonicObservableSupplier<TabModelSelector>)
                        activity.getTabModelSelectorSupplier())
                .set(mTabModelSelector);
        return activity;
    }

    @Test
    public void testQuickDeleteMenuAction() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        TabModelSelectorBase tabModelSelector = mock(TabModelSelectorBase.class);
        TabModel tabModel = mock(TabModel.class);
        when(tabModelSelector.getCurrentModel()).thenReturn(tabModel);
        activity.setTabModelSelectorForTesting(tabModelSelector);

        LayoutManagerChrome layoutManager = mock(LayoutManagerChrome.class);
        when(layoutManager.getActiveLayoutType()).thenReturn(LayoutType.BROWSING);
        activity.setLayoutManagerForTesting(layoutManager);

        QuickDeleteController quickDeleteController = mock(QuickDeleteController.class);
        activity.setQuickDeleteControllerForTesting(quickDeleteController);

        UserActionTester userActionTester = new UserActionTester();
        try {
            // Incognito returns false and does not record the user action.
            when(tabModel.isIncognito()).thenReturn(true);
            assertFalse(
                    activity.onMenuOrKeyboardAction(
                            R.id.quick_delete_menu_id, /* fromMenu= */ true));
            verify(quickDeleteController, never()).showDialog();
            assertEquals(0, userActionTester.getActionCount("MobileMenuQuickDelete"));

            when(tabModel.isIncognito()).thenReturn(false);
            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.quick_delete_menu_id, /* fromMenu= */ false));
            assertEquals(0, userActionTester.getActionCount("MobileMenuQuickDelete"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.quick_delete_menu_id, /* fromMenu= */ true));
            verify(quickDeleteController, times(2)).showDialog();
            assertEquals(1, userActionTester.getActionCount("MobileMenuQuickDelete"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testContentFilterHelpCenterMenuAction() {
        TestChromeTabbedActivity activity = new TestChromeTabbedActivity();
        Tab tab = mock(Tab.class);
        when(tab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        activity.setActivityTabForTesting(tab);
        UserActionTester userActionTester = new UserActionTester();
        try {
            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.menu_item_content_filter_help_center_id, /* fromMenu= */ false));
            assertEquals(0, userActionTester.getActionCount("MobileMenuContentFilterHelpCenter"));

            assertTrue(
                    activity.onMenuOrKeyboardAction(
                            R.id.menu_item_content_filter_help_center_id, /* fromMenu= */ true));
            ArgumentCaptor<LoadUrlParams> paramsCaptor =
                    ArgumentCaptor.forClass(LoadUrlParams.class);
            verify(tab, times(2)).loadUrl(paramsCaptor.capture());
            assertEquals(
                    SupervisedUserConstants.DEVICE_FILTERS_HELP_CENTER_URL,
                    paramsCaptor.getValue().getUrl());
            assertEquals(1, userActionTester.getActionCount("MobileMenuContentFilterHelpCenter"));
        } finally {
            userActionTester.tearDown();
        }
    }

    private TestChromeTabbedActivity createActivityForEducationTipModuleActionDelegate(
            RootUiCoordinator rootUiCoordinator) {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setWindowAndroidForTesting(mock(ActivityWindowAndroid.class));
        activity.setSnackbarManagerForTesting(mock(SnackbarManager.class));
        activity.setRootUiCoordinatorForTesting(rootUiCoordinator);
        SettableMonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier =
                ObservableSuppliers.createMonotonic();
        modalDialogManagerSupplier.set(mock(ModalDialogManager.class));
        activity.setModalDialogManagerSupplierForTesting(modalDialogManagerSupplier);
        return activity;
    }

    private static final String TEST_GOOGLE_URL = "https://www.google.com";

    private static final class ForcedIncognitoFixture {
        public final TestChromeTabbedActivity activity;
        public final Profile regularProfile;
        public final TabModelSelectorBase tabModelSelector;
        public final TabModel regularModel;
        public final TabRemover regularTabRemover;
        public final TabbedModeTabModelOrchestrator orchestrator;
        public final ChromeTabCreator tabCreator;
        private final ProfileProvider mProfileProvider;

        static ForcedIncognitoFixture createForced(Intent startupIntent) {
            return new ForcedIncognitoFixture(startupIntent)
                    .withForcedPolicy(true)
                    .withRegularTabClose();
        }

        ForcedIncognitoFixture(Intent startupIntent) {
            IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
            ExternalIntentUrlCheckerJni.setInstanceForTesting(
                    url -> url.getSpec().startsWith(TEST_GOOGLE_URL));
            regularProfile = mock(Profile.class);
            activity =
                    startupIntent != null
                            ? Robolectric.buildActivity(
                                            TestChromeTabbedActivity.class, startupIntent)
                                    .get()
                            : Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
            OneshotSupplierImpl<ProfileProvider> supplier = new OneshotSupplierImpl<>();
            mProfileProvider = mock(ProfileProvider.class);
            supplier.set(mProfileProvider);
            activity.setProfileProviderSupplierForTesting(supplier);

            tabModelSelector = mock(TabModelSelectorBase.class);
            regularModel = mock(TabModel.class);
            regularTabRemover = mock(TabRemover.class);
            activity.setTabModelSelectorForTesting(tabModelSelector);
            orchestrator = mock(TabbedModeTabModelOrchestrator.class);
            activity.setTabModelOrchestratorForTesting(orchestrator);
            tabCreator = mock(ChromeTabCreator.class);
            activity.setTabCreatorForTesting(tabCreator);
            withScreenOn(true);
        }

        ForcedIncognitoFixture withScreenOn(boolean screenOn) {
            PowerManager pm = (PowerManager) activity.getSystemService(Context.POWER_SERVICE);
            Shadows.shadowOf(pm).turnScreenOn(screenOn);
            return this;
        }

        ForcedIncognitoFixture withForcedPolicy(boolean forced) {
            IncognitoUtils.Natives incognitoUtilsJni = mock(IncognitoUtils.Natives.class);
            when(mProfileProvider.getOriginalProfile()).thenReturn(regularProfile);
            when(incognitoUtilsJni.getIncognitoModeForced(regularProfile)).thenReturn(forced);
            IncognitoUtilsJni.setInstanceForTesting(incognitoUtilsJni);
            return this;
        }

        ForcedIncognitoFixture withRegularTabClose() {
            when(regularModel.getTabRemover()).thenReturn(regularTabRemover);
            when(tabModelSelector.getModel(/* incognito= */ false)).thenReturn(regularModel);
            return this;
        }

        ForcedIncognitoFixture withLifecycleState(@ActivityState int activityState) {
            if (activityState != ActivityState.CREATED
                    && ApplicationStatus.getStateForActivity(activity) == ActivityState.DESTROYED) {
                ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
            }
            ApplicationStatus.onStateChangeForTesting(activity, activityState);
            return this;
        }

        String attachProfileToken(Intent intent) {
            ProfileResolver.Natives resolverNatives = mock(ProfileResolver.Natives.class);
            when(resolverNatives.tokenizeProfileToBytes(regularProfile))
                    .thenReturn(new byte[] {7, 8});
            ProfileResolverJni.setInstanceForTesting(resolverNatives);
            intent.setPackage(activity.getPackageName());
            ProfileTokenUtils.addProfileToIntent(regularProfile, intent);
            return ProfileTokenUtils.getProfileToken(intent);
        }

        void markTrusted(Intent intent) {
            intent.setPackage(activity.getPackageName());
            IntentUtils.addTrustedIntentExtras(intent);
        }

        boolean enforceFreshStartup(Intent startupIntent) {
            return activity.enforceIncognitoForcedPolicy(
                    /* isStartup= */ true,
                    startupIntent,
                    /* hasSavedOrPersistentInstanceState= */ false);
        }

        Intent assertBlankRedirect() {
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            assertNull(started.getAction());
            assertNull(started.getData());
            assertTrue(activity.wasFinishAndRemoveTaskCalled());
            return started;
        }
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void
            testInitializeState_incognitoForcedSyncRedirect_loadsEmptyStateAndSkipsIntentHandling() {
        Intent startupIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL));
        startupIntent.putExtra("org.example.EXTRA", "drop");
        ForcedIncognitoFixture fixture = ForcedIncognitoFixture.createForced(startupIntent);

        fixture.activity.initializeState();
        Intent started = Shadows.shadowOf(fixture.activity).getNextStartedActivity();
        assertNotNull(started);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertNull(Shadows.shadowOf(fixture.activity).getNextStartedActivity());
        assertEquals(Intent.ACTION_VIEW, started.getAction());
        assertEquals(Uri.parse(TEST_GOOGLE_URL), started.getData());
        assertEquals(
                fixture.activity.getPackageName(),
                started.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertTrue(
                started.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));
        assertFalse(started.hasExtra("org.example.EXTRA"));
        assertTrue(fixture.activity.wasFinishAndRemoveTaskCalled());
        verify(fixture.regularTabRemover).closeTabs(any(), eq(false));
        verify(fixture.orchestrator).loadState(true, true, null);
        verify(fixture.orchestrator).restoreTabs(false);
        verify(fixture.orchestrator, never()).clearState();
        verifyNoInteractions(fixture.tabCreator);
    }

    @Test
    @CommandLineFlags.Add(ChromeSwitches.NO_RESTORE_STATE)
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testInitializeState_incognitoForcedSyncRedirect_noRestoreState_clearsStore() {
        ForcedIncognitoFixture fixture =
                ForcedIncognitoFixture.createForced(
                        new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL)));

        fixture.activity.initializeState();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertTrue(fixture.activity.wasFinishAndRemoveTaskCalled());
        verify(fixture.orchestrator).clearState();
        verify(fixture.orchestrator, never()).restoreTabs(anyBoolean());
        verify(fixture.orchestrator, never()).loadState(anyBoolean(), anyBoolean(), any());
        verifyNoInteractions(fixture.tabCreator);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testInitializeState_restoredSavedOrPersistentState_redirectsBlankWithToken() {
        for (boolean usePersistent : new boolean[] {false, true}) {
            ForcedIncognitoFixture fixture =
                    ForcedIncognitoFixture.createForced(
                                    new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL)))
                            .withLifecycleState(ActivityState.CREATED);
            if (usePersistent) {
                fixture.activity.setPersistentInstanceStateForTesting(new PersistableBundle());
            } else {
                fixture.activity.setSavedInstanceStateForTesting(new Bundle());
            }
            String expectedToken = fixture.attachProfileToken(fixture.activity.getIntent());

            fixture.activity.initializeState();

            assertEquals(
                    expectedToken,
                    ProfileTokenUtils.getProfileToken(fixture.assertBlankRedirect()));
            verify(fixture.orchestrator).loadState(true, true, null);
            verify(fixture.orchestrator).restoreTabs(false);
        }
        ForcedIncognitoFixture background =
                ForcedIncognitoFixture.createForced(
                                new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL)))
                        .withLifecycleState(ActivityState.STOPPED);
        background.activity.setPersistentInstanceStateForTesting(new PersistableBundle());
        background.activity.initializeState();
        assertNull(Shadows.shadowOf(background.activity).getNextStartedActivity());
        assertTrue(background.activity.wasFinishAndRemoveTaskCalled());
    }

    @Test
    @CommandLineFlags.Add(ChromeSwitches.NO_RESTORE_STATE)
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testInitializeState_policyFlipsBeforeOnAvailable_redirectsBlankWithCapturedToken() {
        Intent startupIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL));
        ForcedIncognitoFixture fixture =
                new ForcedIncognitoFixture(startupIntent)
                        .withForcedPolicy(false)
                        .withRegularTabClose()
                        .withLifecycleState(ActivityState.RESUMED);
        fixture.activity.setInactivityTrackerForTesting(mock(ChromeInactivityTracker.class));
        fixture.activity.setAreTabModelsInitialized(true);
        when(fixture.orchestrator.getTabModelSelector()).thenReturn(fixture.tabModelSelector);
        when(fixture.orchestrator.getRestoredTabCount()).thenReturn(1);
        when(fixture.tabModelSelector.getCurrentModel()).thenReturn(fixture.regularModel);
        RootUiCoordinator rootUiCoordinator = mock(RootUiCoordinator.class);
        OneshotSupplierImpl<ToolbarManager> toolbarManagerSupplier = new OneshotSupplierImpl<>();
        toolbarManagerSupplier.set(mock(ToolbarManager.class));
        when(rootUiCoordinator.getToolbarManagerSupplier()).thenReturn(toolbarManagerSupplier);
        fixture.activity.setRootUiCoordinatorForTesting(rootUiCoordinator);
        PartnerBrowserCustomizations.setInstanceForTesting(
                mock(PartnerBrowserCustomizations.class));
        String expectedToken = fixture.attachProfileToken(fixture.activity.getIntent());

        fixture.activity.initializeState();
        assertNull(Shadows.shadowOf(fixture.activity).getNextStartedActivity());

        fixture.activity.setIntent(new Intent(Intent.ACTION_MAIN));
        fixture.withForcedPolicy(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertEquals(
                expectedToken, ProfileTokenUtils.getProfileToken(fixture.assertBlankRedirect()));
        verify(fixture.regularTabRemover).closeTabs(any(), eq(false));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testOnIncognitoModeAvailabilityChanged_gatesOnForegroundAndScreenOn() {
        // Calling twice while foregrounded/screen-on launches only one blank redirect.
        ForcedIncognitoFixture foreground =
                ForcedIncognitoFixture.createForced(null).withLifecycleState(ActivityState.RESUMED);
        foreground.activity.onIncognitoModeAvailabilityChanged();
        foreground.activity.onIncognitoModeAvailabilityChanged();
        foreground.assertBlankRedirect();

        for (@ActivityState int state : new int[] {ActivityState.PAUSED, ActivityState.STOPPED}) {
            ForcedIncognitoFixture background =
                    ForcedIncognitoFixture.createForced(null).withLifecycleState(state);
            background.activity.onIncognitoModeAvailabilityChanged();
            assertNull(Shadows.shadowOf(background.activity).getNextStartedActivity());
            assertTrue(background.activity.wasFinishAndRemoveTaskCalled());
        }

        ForcedIncognitoFixture screenOff =
                ForcedIncognitoFixture.createForced(null)
                        .withScreenOn(false)
                        .withLifecycleState(ActivityState.RESUMED);
        screenOff.activity.onIncognitoModeAvailabilityChanged();
        assertNull(Shadows.shadowOf(screenOff.activity).getNextStartedActivity());
        assertTrue(screenOff.activity.wasFinishAndRemoveTaskCalled());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testEnforceIncognitoForcedPolicy_skipsRedirectWhenIncognitoOrNonWindowed() {
        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL));

        for (boolean isIncognitoWindow : new boolean[] {true, false}) {
            ForcedIncognitoFixture fixture = ForcedIncognitoFixture.createForced(viewIntent);
            if (isIncognitoWindow) {
                Intent incognitoIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL));
                incognitoIntent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true);
                fixture.markTrusted(incognitoIntent);
                fixture.activity.onPreAttachIntentAvailable(incognitoIntent);
            } else {
                IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
            }
            when(fixture.tabModelSelector.getCurrentModel()).thenReturn(fixture.regularModel);
            assertFalse(fixture.enforceFreshStartup(viewIntent));
            verify(fixture.tabModelSelector).selectModel(true);
            verify(fixture.tabCreator).launchNtp(TabLaunchType.FROM_CHROME_UI);
            assertNull(Shadows.shadowOf(fixture.activity).getNextStartedActivity());
            assertFalse(fixture.activity.wasFinishAndRemoveTaskCalled());
        }
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testEnforceIncognitoForcedPolicy_ignoredStartupIntent_doesNotStartActivity() {
        Intent unsafeIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome://settings"));
        ForcedIncognitoFixture fixture = ForcedIncognitoFixture.createForced(unsafeIntent);

        assertTrue(fixture.enforceFreshStartup(unsafeIntent));
        verify(fixture.regularTabRemover).closeTabs(any(), eq(false));
        assertNull(Shadows.shadowOf(fixture.activity).getNextStartedActivity());
        assertTrue(fixture.activity.wasFinishAndRemoveTaskCalled());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testEnforceIncognitoForcedPolicy_alreadyFinishing_isNoOp() {
        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(TEST_GOOGLE_URL));
        ForcedIncognitoFixture fixture = new ForcedIncognitoFixture(viewIntent);
        fixture.activity.setIsActivityFinishingOrDestroyed(true);

        assertTrue(fixture.enforceFreshStartup(viewIntent));
        fixture.activity.initializeState();

        verifyNoInteractions(fixture.tabModelSelector, fixture.orchestrator, fixture.tabCreator);
        assertNull(Shadows.shadowOf(fixture.activity).getNextStartedActivity());
        assertFalse(fixture.activity.wasFinishAndRemoveTaskCalled());
    }
}
