// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.ViewStub;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.appcompat.app.AppCompatActivity;

import org.jni_zero.JniRawPtr;
import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.JavaExceptionReporter;
import org.chromium.base.JavaExceptionReporterJni;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.LazyOneshotSupplierImpl;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsSizer;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanelManager;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.download.DownloadStateModel;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorFactory;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.findinpage.FindToolbarManager;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.hub.HubExitNavigationHelper;
import org.chromium.chrome.browser.hub.HubManager;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponentSupplier;
import org.chromium.chrome.browser.layouts.CompositorModelChangeProcessor;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayerJni;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.media.PictureInPictureWindowManagerBridge;
import org.chromium.chrome.browser.media.PictureInPictureWindowManagerBridgeJni;
import org.chromium.chrome.browser.merchant_viewer.MerchantTrustSignalsCoordinator;
import org.chromium.chrome.browser.metrics.UmaActivityObserver;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifier;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteSchemeClassifierJni;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.NewTabPageDelegate;
import org.chromium.chrome.browser.omnibox.OmniboxChipManager;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridgeJni;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl;
import org.chromium.chrome.browser.paint_preview.services.PaintPreviewTabServiceFactory;
import org.chromium.chrome.browser.paint_preview.services.PaintPreviewTabServiceFactoryJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.send_tab_to_self.EntryPointDisplayReason;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridgeJni;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityService;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabViewManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetUtils;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabModelDotInfo;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.theme.BottomUiThemeColorProvider;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.LocationBarModel.NativeLocationBarModelAndroid;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator.VisibilityDelegate;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataImpl;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider.ButtonDataObserver;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.toolbar.top.ResourceFactory;
import org.chromium.chrome.browser.toolbar.top.ResourceFactoryJni;
import org.chromium.chrome.browser.toolbar.top.ToolbarActionModeCallback;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.toolbar.top.TopToolbarCoordinator;
import org.chromium.chrome.browser.toolbar.top.TopToolbarSceneLayer;
import org.chromium.chrome.browser.toolbar.top.TopToolbarSceneLayerJni;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.actions.ActionProperties;
import org.chromium.chrome.browser.ui.actions.ActionRegistry;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.browser.webapps.WebappRegistryAppInstalledDelegate;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.accessibility.PageZoomManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.styles.IncognitoColors;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.net.NetError;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.ui.util.TokenHolder;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.List;
import java.util.function.Supplier;

/** Unit tests for {@link ToolbarManager}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.HTTPS_FIRST_DIALOG_UI,
    SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT,
    ChromeFeatureList.GLIC,
    SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING
})
@DisableFeatures({
    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    SigninFeatures.ENABLE_ACCOUNT_MENU
})
public class ToolbarManagerUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private LayoutManagerImpl mLayoutManager;
    @Mock private CompositorModelChangeProcessor mCompositorModelChangeProcessor;
    @Mock private OverlayPanelManager mOverlayPanelManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModelDotInfo mTabModelDotInfo;
    @Mock private LocationBarModel.Natives mLocationBarModelNatives;
    @Mock private JniUniquePtr<NativeLocationBarModelAndroid> mNativeLocationBarModelAndroid;
    @Mock private FaviconHelper.Natives mFaviconHelperNatives;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeNatives;
    @Mock private ChromeAutocompleteSchemeClassifier.Natives mChromeAutocompleteSchemeClassifierJni;
    @Mock private ComposeboxQueryControllerBridge.Natives mComposeboxBridgeJni;
    @Mock private PaintPreviewTabServiceFactory.Natives mPaintPreviewTabServiceFactoryNatives;
    @Mock private PictureInPictureWindowManagerBridge.Natives mPictureInPictureBridgeNatives;
    @Mock private Callback<@HubShowReason Integer> mOpenGridTabSwitcherHandler;
    @Mock private Tracker mTracker;
    @Mock private TopToolbarSceneLayer.Natives mTopToolbarSceneLayerNatives;
    @Mock private ResourceFactory.Natives mResourceFactoryJni;
    @Mock private LocationBarDataProvider.Observer mLocationBarDataProviderObserver;
    @Mock private SceneLayer.Natives mSceneLayerNatives;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private TabViewManager mTabViewManager;
    @Mock private Profile mProfile;
    @Mock private BrowserControlsSizer mControlsSizer;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private Callback<Boolean> mUrlFocusChangedCallback;
    @Mock private ToolbarThemeColorProvider mToolbarThemeColorProvider;
    @Mock private ToolbarThemeColorProvider mAdjustedToolbarThemeColorProvider;
    @Mock private TabObscuringHandler mTabObscuringHandler;
    @Mock private ScrimManager mScrimManager;
    @Mock private ToolbarActionModeCallback mToolbarActionModeCallback;
    @Mock private FindToolbarManager mFindToolbarManager;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    @Mock private StatusBarColorController mStatusBarColorController;
    @Mock private AppMenuDelegate mAppMenuDelegate;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabContentManager mTabContentManager;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private OmniboxActionDelegateImpl mOmniboxActionDelegate;
    @Mock private BackPressManager mBackPressManager;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private TokenHolder mLockTopControlsTokenJar;
    @Mock private VisibilityDelegate mMenuButtonVisibilityDelegate;
    @Mock private TopControlsStacker mTopControlsStacker;
    @Mock private TopInsetProvider mTopInsetProvider;
    @Mock private PageZoomManager mPageZoomManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private OmniboxChipManager mOmniboxChipManager;
    @Mock private BottomBarHostManager mBottomBarHostManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private BottomUiThemeColorProvider mBottomUiThemeColorProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Mock private DisplayAndroid mDisplayAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private InsetObserver mInsetObserver;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private AutocompleteController mAutocompleteController;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private ActionRegistry mActionRegistry;
    @Mock private PropertyModel mActionPropertyModel;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private TabBottomSheetManager mTabBottomSheetManager;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private Profile mIncognitoProfile;
    @Mock private SubscriptionEligibilityService mSubscriptionEligibilityService;
    @Mock private ButtonDataProvider mAdaptiveButtonProvider;
    @Mock private HubManager mHubManager;
    @Mock private TabCreator mTabCreator;
    @Mock private TabBrowserControlsConstraintsHelper mConstraintsHelper;
    @Mock private WebContents mWebContents;
    @Mock private JavaExceptionReporter.Natives mJavaExceptionReporterJni;

    @Captor private ArgumentCaptor<ButtonDataObserver> mAdaptiveButtonObserverCaptor;
    @Captor private ArgumentCaptor<BackPressHandler> mBackPressHandlerCaptor;
    @Captor private ArgumentCaptor<Throwable> mThrowableCaptor;

    private List<ButtonDataProvider> mButtonDataProviders;
    private ActivityController<TestActivity> mActivityController;
    private CompositorViewHolder mCompositorViewHolder;
    private ToolbarControlContainer mControlContainer;
    private ToolbarManager mToolbarManager;
    private TopToolbarSceneLayer mTopToolbarSceneLayerInstance;
    private ActivityTabProvider mActivityTabProvider;
    private SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier;
    private OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier;
    private OneshotSupplierImpl<HubManager> mHubManagerSupplier;
    private UserActionTester mUserActionTester;

    @Before
    @SuppressWarnings("unchecked") // Raw CompositorModelChangeProcessor mock.
    public void setUp() {
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ActorUiTabController.setActorUiSupportedForTesting(true);
        ComposeboxQueryControllerBridge.setInstanceForTesting(null);
        ComposeboxQueryControllerBridgeJni.setInstanceForTesting(mComposeboxBridgeJni);
        ChromeAutocompleteSchemeClassifierJni.setInstanceForTesting(
                mChromeAutocompleteSchemeClassifierJni);
        when(mChromeAutocompleteSchemeClassifierJni.createAutocompleteClassifier(any()))
                .thenAnswer(invocation -> JniUniquePtr.createForTesting(1L));
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperNatives);
        when(mFaviconHelperNatives.init()).thenReturn(1L);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeNatives);
        when(mLargeIconBridgeNatives.init()).thenReturn(1L);
        PictureInPictureWindowManagerBridgeJni.setInstanceForTesting(
                mPictureInPictureBridgeNatives);
        PaintPreviewTabServiceFactoryJni.setInstanceForTesting(
                mPaintPreviewTabServiceFactoryNatives);
        when(mPaintPreviewTabServiceFactoryNatives.getServiceInstanceForProfile(any()))
                .thenReturn(null);
        LocationBarModelJni.setInstanceForTesting(mLocationBarModelNatives);
        when(mLocationBarModelNatives.init(any())).thenReturn(mNativeLocationBarModelAndroid);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        when(mPrefService.createPrefChangeRegistrar()).thenReturn(mPrefChangeRegistrar);
        UserPrefs.setPrefServiceForTesting(mIncognitoProfile, mPrefService);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        SceneLayerJni.setInstanceForTesting(mSceneLayerNatives);
        when(mLocationBarModelNatives.getUrlOfVisibleNavigationEntry(any()))
                .thenAnswer(
                        invocation -> {
                            Tab tab =
                                    mActivityTabProvider != null
                                            ? mActivityTabProvider.get()
                                            : null;
                            GURL url = tab != null ? tab.getUrl() : null;
                            return url != null ? url : GURL.emptyGURL();
                        });
        when(mLocationBarModelNatives.getFormattedFullURL(any())).thenReturn("");
        when(mLocationBarModelNatives.getURLForDisplay(any())).thenReturn("");
        TopToolbarSceneLayerJni.setInstanceForTesting(mTopToolbarSceneLayerNatives);
        when(mTopToolbarSceneLayerNatives.init(any()))
                .thenAnswer(
                        invocation -> {
                            mTopToolbarSceneLayerInstance = invocation.getArgument(0);
                            mTopToolbarSceneLayerInstance.setNativePtr(1L);
                            return JniRawPtr.createForTesting(1L);
                        });
        doAnswer(
                        invocation -> {
                            if (mTopToolbarSceneLayerInstance != null) {
                                mTopToolbarSceneLayerInstance.setNativePtr(0L);
                            }
                            return null;
                        })
                .when(mSceneLayerNatives)
                .destroy(anyLong());
        TrackerFactory.setTrackerForTests(mTracker);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        AutocompleteController.setInstanceForTesting(mAutocompleteController);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        SubscriptionEligibilityServiceFactory.setForTesting(mSubscriptionEligibilityService);

        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        BrowserStateBrowserControlsVisibilityDelegate browserVisibilityDelegate =
                new BrowserStateBrowserControlsVisibilityDelegate(
                        ObservableSuppliers.createNonNull(false));
        when(mControlsSizer.getBrowserVisibilityDelegate()).thenReturn(browserVisibilityDelegate);
        when(mDisplayAndroid.getDisplayHeight()).thenReturn(1000);
        when(mWindowAndroid.getDisplay()).thenReturn(mDisplayAndroid);

        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getTabViewManager()).thenReturn(mTabViewManager);
        UserDataHost userDataHost = new UserDataHost();
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModelSelector.getModels()).thenReturn(List.of(mTabModel));
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getCurrentModelTabCountSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(0));
        when(mTabModelSelector.getCurrentTabSupplier())
                .thenReturn(ObservableSuppliers.createNullable(mTab));
        mCurrentTabModelSupplier = ObservableSuppliers.createMonotonic();
        mCurrentTabModelSupplier.set(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mCurrentTabModelSupplier);
        when(mLayoutManager.getOverlayPanelManager()).thenReturn(mOverlayPanelManager);
        when(mLayoutManager.createCompositorMCP(any(), any(), any()))
                .thenReturn(mCompositorModelChangeProcessor);
        when(mLayoutManager.createCompositorMCPWithExclusions(any(), any(), any(), any()))
                .thenReturn(mCompositorModelChangeProcessor);

        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        KeyboardVisibilityDelegate.setInstanceForTesting(mKeyboardVisibilityDelegate);
        when(mWindowAndroid.getInsetObserver()).thenReturn(mInsetObserver);
        when(mInsetObserver.getSupplierForKeyboardInset())
                .thenReturn(ObservableSuppliers.createNonNull(0));

        when(mActionRegistry.get(ActionId.NEW_TAB))
                .thenReturn(ObservableSuppliers.createNullable(mActionPropertyModel));

        mActivityTabProvider = new ActivityTabProvider();
        mActivityTabProvider.setForTesting(mTab);

        mButtonDataProviders = List.of(mAdaptiveButtonProvider);

        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        verify(mAdaptiveButtonProvider).addObserver(mAdaptiveButtonObserverCaptor.capture());

        RobolectricUtil.runAllBackgroundAndUi();
    }

    @After
    public void tearDown() {
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
        DeviceInfo.resetIsDesktopForTesting();
        mToolbarManager.destroy();
        mActivityController.close();
    }

    private ToolbarManager createToolbarManager(
            LazyOneshotSupplier<FindToolbarManager> findToolbarManagerSupplier) {
        ToolbarManager toolbarManager =
                createToolbarManagerWithoutNative(findToolbarManagerSupplier);
        initializeToolbarManagerWithNative(toolbarManager);
        return toolbarManager;
    }

    private ToolbarManager createToolbarManagerWithoutNative(
            LazyOneshotSupplier<FindToolbarManager> findToolbarManagerSupplier) {
        if (mActivityController != null) {
            mActivityController.close();
        }
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        AppCompatActivity activity = mActivityController.get();
        activity.setContentView(R.layout.main);
        mCompositorViewHolder = new CompositorViewHolder(activity, /* attrs= */ null);
        ViewStub controlStub = activity.findViewById(R.id.control_container_stub);
        controlStub.setLayoutResource(R.layout.control_container);
        mControlContainer = (ToolbarControlContainer) controlStub.inflate();
        int toolbarLayoutId =
                DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity)
                        ? R.layout.toolbar_tablet
                        : R.layout.toolbar_phone;
        mControlContainer.initWithToolbar(toolbarLayoutId, R.dimen.toolbar_height_no_shadow);

        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(activity));
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(activity));
        UnownedUserDataHost unownedUserDataHost = new UnownedUserDataHost();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(unownedUserDataHost);
        SettableMonotonicObservableSupplier<ManualFillingComponent> manualFillingComponentSupplier =
                ObservableSuppliers.createMonotonic();
        ManualFillingComponentSupplier.attach(unownedUserDataHost, manualFillingComponentSupplier);

        SettableMonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier =
                ObservableSuppliers.createMonotonic();
        SettableMonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier =
                ObservableSuppliers.createMonotonic();
        SettableNonNullObservableSupplier<Profile> profileSupplier =
                ObservableSuppliers.createNonNull(mProfile);
        SettableMonotonicObservableSupplier<BookmarkModel> bookmarkModelSupplier =
                ObservableSuppliers.createMonotonic();
        mLayoutStateProviderSupplier = new OneshotSupplierImpl<>();
        OneshotSupplierImpl<AppMenuCoordinator> appMenuCoordinatorSupplier =
                new OneshotSupplierImpl<>();
        mHubManagerSupplier = new OneshotSupplierImpl<>();
        mHubManagerSupplier.set(mHubManager);
        when(mTabCreatorManager.getTabCreator(anyBoolean())).thenReturn(mTabCreator);
        SettableMonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier =
                ObservableSuppliers.createMonotonic();
        tabModelSelectorSupplier.set(mTabModelSelector);
        SettableNonNullObservableSupplier<Boolean> omniboxFocusStateSupplier =
                ObservableSuppliers.createNonNull(false);
        OneshotSupplierImpl<Boolean> promoShownOneshotSupplier = new OneshotSupplierImpl<>();
        OneshotSupplierImpl<ChromeAndroidTask> chromeAndroidTaskSupplier =
                new OneshotSupplierImpl<>();
        Supplier<Boolean> isInOverviewModeSupplier = SupplierUtils.alwaysFalse();
        SettableNonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier =
                ObservableSuppliers.createNonNull(mModalDialogManager);
        SettableMonotonicObservableSupplier<MerchantTrustSignalsCoordinator>
                merchantTrustSignalsCoordinatorSupplier = ObservableSuppliers.createMonotonic();
        SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
                ephemeralTabCoordinatorSupplier = ObservableSuppliers.createMonotonic();
        SettableMonotonicObservableSupplier<ReadAloudController> readAloudControllerSupplier =
                ObservableSuppliers.createMonotonic();
        SettableMonotonicObservableSupplier<TabBookmarker> tabBookmarkerSupplier =
                ObservableSuppliers.createMonotonic();
        SettableNonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier =
                ObservableSuppliers.createNonNull(false);

        ToolbarManager toolbarManager =
                new ToolbarManager(
                        activity,
                        mBottomControlsStacker,
                        mControlsSizer,
                        mFullscreenManager,
                        edgeToEdgeControllerSupplier,
                        mControlContainer,
                        mCompositorViewHolder,
                        mUrlFocusChangedCallback,
                        mToolbarThemeColorProvider,
                        mAdjustedToolbarThemeColorProvider,
                        mBottomUiThemeColorProvider,
                        mIncognitoStateProvider,
                        mTabObscuringHandler,
                        shareDelegateSupplier,
                        mButtonDataProviders,
                        mActivityTabProvider,
                        mScrimManager,
                        mToolbarActionModeCallback,
                        findToolbarManagerSupplier,
                        profileSupplier,
                        bookmarkModelSupplier,
                        mLayoutStateProviderSupplier,
                        appMenuCoordinatorSupplier,
                        /* canShowUpdateBadge= */ false,
                        tabModelSelectorSupplier,
                        omniboxFocusStateSupplier,
                        promoShownOneshotSupplier,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mDeviceLockActivityLauncher,
                        chromeAndroidTaskSupplier,
                        isInOverviewModeSupplier,
                        modalDialogManagerSupplier,
                        mStatusBarColorController,
                        mAppMenuDelegate,
                        mActivityLifecycleDispatcher,
                        mMultiWindowModeStateDispatcher,
                        mBottomSheetController,
                        mDataSharingTabManager,
                        mTabContentManager,
                        mTabCreatorManager,
                        merchantTrustSignalsCoordinatorSupplier,
                        mOmniboxActionDelegate,
                        ephemeralTabCoordinatorSupplier,
                        /* initializeWithIncognitoColors= */ false,
                        mBackPressManager,
                        readAloudControllerSupplier,
                        mDesktopWindowStateManager,
                        mLockTopControlsTokenJar,
                        tabBookmarkerSupplier,
                        mMenuButtonVisibilityDelegate,
                        mTopControlsStacker,
                        mTopInsetProvider,
                        xrSpaceModeObservableSupplier,
                        mPageZoomManager,
                        mSnackbarManager,
                        mOmniboxChipManager,
                        mBottomBarHostManager,
                        mActionRegistry,
                        /* toggleGlicCallback= */ (preventClose, invocationSource) -> {},
                        /* suppressTabStripAtStart= */ false,
                        mHubManagerSupplier);

        return toolbarManager;
    }

    private void initializeToolbarManagerWithNative(ToolbarManager toolbarManager) {
        NonNullObservableSupplier<TabModelDotInfo> dotSupplier =
                ObservableSuppliers.createNonNull(mTabModelDotInfo);
        toolbarManager.initializeWithNative(
                mLayoutManager,
                /* stripLayoutHelperManager= */ null,
                mOpenGridTabSwitcherHandler,
                /* bookmarkClickHandler= */ _ -> {},
                /* customTabsBackClickHandler= */ null,
                /* archivedTabCountSupplier= */ null,
                dotSupplier,
                /* undoBarThrottle= */ null,
                /* contextMenuPopulatorFactory= */ null,
                /* selectionDropdownMenuDelegate= */ null);
    }

    private Tab mockTab(boolean isNtp) {
        return mockTab(isNtp, false);
    }

    private Tab mockTab(boolean isNtp, boolean isIncognito) {
        Tab tab = mock(Tab.class);
        when(tab.getProfile()).thenReturn(isIncognito ? mIncognitoProfile : mProfile);
        when(tab.getTabViewManager()).thenReturn(mTabViewManager);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);
        when(tab.isInitialized()).thenReturn(true);
        when(tab.isIncognito()).thenReturn(isIncognito);
        when(tab.isNativePage()).thenReturn(isNtp);

        if (isNtp) {
            when(tab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
            NewTabPage ntpPage = mock(NewTabPage.class);
            when(ntpPage.getHost()).thenReturn("newtab");
            when(tab.getNativePage()).thenReturn(ntpPage);
        } else {
            when(tab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
            when(tab.getNativePage()).thenReturn(null);
        }
        return tab;
    }

    private void setMockConstraintsHelper(
            Tab tab, BrowserControlsVisibilityDelegate visibilityDelegate) {
        TabBrowserControlsConstraintsHelper helper =
                mock(TabBrowserControlsConstraintsHelper.class);
        when(helper.getObservableConstraints()).thenReturn(visibilityDelegate);
        TabBrowserControlsConstraintsHelper.setForTesting(tab, helper);
    }

    @Test
    @DisableFeatures(
            ChromeFeatureList
                    .ANDROID_BOTTOM_BAR) // TODO(crbug.com/527933081): Re-enable or add coverage.
    public void testSetUrlBarFocusAfterDestroy() {
        mToolbarManager.beginFuseboxInput(new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP));
        assertTrue(mToolbarManager.isUrlBarFocused());

        mToolbarManager.endFuseboxInput();
        assertFalse(mToolbarManager.isUrlBarFocused());

        mToolbarManager.destroy();

        mToolbarManager.beginFuseboxInput(new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP));
        assertFalse(mToolbarManager.isUrlBarFocused());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.HOME_BUTTON_REMOVAL + ":remove_home_button_everywhere/true")
    public void testHomeButtonRemovedWhenFlagOn() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be inflated", homeButton);
        assertEquals(
                "Home button should be GONE when flag is on",
                View.GONE,
                homeButton.getVisibility());
    }

    @Test
    public void testThemeColorObserverRegistration() {
        // Verify registration in setUp() / constructor
        verify(mToolbarThemeColorProvider).addThemeColorObserver(mToolbarManager);
        verify(mAdjustedToolbarThemeColorProvider).addThemeColorObserver(eq(mToolbarManager));

        // Verify unregistration in destroy()
        mToolbarManager.destroy();
        verify(mToolbarThemeColorProvider).removeThemeColorObserver(mToolbarManager);
        verify(mAdjustedToolbarThemeColorProvider).removeThemeColorObserver(eq(mToolbarManager));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    @DisableFeatures(ChromeFeatureList.CROSS_DEVICE_PREF_TRACKER_EXTRA_LOGS)
    public void testBottomToolbarColorWhenSelectedTabIsNull_Incognito() {
        AppCompatActivity activity = mActivityController.get();

        // 1. Position the toolbar at the bottom by changing the preference
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);

        // Run pending looper tasks to propagate preference change
        RobolectricUtil.runAllBackgroundAndUi();

        // 2. Mock the incognito TabModel and Profile
        when(mIncognitoTabModel.getProfile()).thenReturn(mIncognitoProfile);
        when(mIncognitoProfile.isIncognitoBranded()).thenReturn(true);

        // Mock the selector to return null tab (empty model) and the incognito model/profile
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);

        // 3. Switch the active model in the supplier to trigger mCurrentTabModelObserver
        mCurrentTabModelSupplier.set(mIncognitoTabModel);

        // Run pending looper tasks to propagate model change
        RobolectricUtil.runAllBackgroundAndUi();

        // 4. Verify that the primary color matches bottom bar's dark grey incognito color
        int expectedColor = IncognitoColors.getColorSurfaceContainerHigh(activity, true);
        int actualColor = mToolbarManager.getLocationBarModelForTesting().getPrimaryColor();
        assertEquals(
                "Fallback color for bottom toolbar in incognito should be Surface Container High",
                expectedColor,
                actualColor);
    }

    @Test
    public void testRefreshSelectedTab_NullTabAndNullIncognitoProfile() {
        LocationBarModel locationBarModel = mToolbarManager.getLocationBarModelForTesting();
        assertEquals(mTab, locationBarModel.getTab());

        // When the last tab in an Incognito-only window closes, IncognitoTabModelImpl destroys its
        // delegate model (so getProfile() becomes null) while remaining the selected model.
        when(mIncognitoTabModel.getProfile()).thenReturn(null);
        when(mTabModelSelector.isOffTheRecordModelSelected()).thenReturn(true);
        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);

        mActivityTabProvider.setForTesting(null);
        mCurrentTabModelSupplier.set(mIncognitoTabModel);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(locationBarModel.getTab());
        assertNull(locationBarModel.getProfile());
        assertTrue(locationBarModel.isOffTheRecord());
        assertTrue(locationBarModel.isIncognitoBranded());
    }

    @Test
    public void testHomeButtonClickCollapsesBottomSheet() {
        TabBottomSheetUtils.attachManagerToWindow(mWindowAndroid, mTabBottomSheetManager);

        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);
        homeButton.performClick();

        verify(mTabBottomSheetManager).setSheetExpanded(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":ntp_scroll_off_enabled/true")
    public void testBottomBarConstraintsSupplier_ntpScrollOffEnabled() {
        var supplier = mToolbarManager.getBottomBarConstraintsSupplierForTesting();
        Tab ntpTab = mockTab(/* isNtp= */ true);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        setMockConstraintsHelper(ntpTab, visibilityDelegate);

        mActivityTabProvider.setForTesting(ntpTab);
        RobolectricUtil.runAllBackgroundAndUi();

        // Because NTP scroll-off returns true, the supplier should return BOTH even though the tab
        // constraints are SHOWN.
        assertEquals(BrowserControlsState.BOTH, supplier.get().intValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":ntp_scroll_off_enabled/false")
    public void testBottomBarConstraintsSupplier_ntpScrollOffDisabledButForcedBoth() {
        var supplier = mToolbarManager.getBottomBarConstraintsSupplierForTesting();
        Tab ntpTab = mockTab(/* isNtp= */ true);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        setMockConstraintsHelper(ntpTab, visibilityDelegate);

        mActivityTabProvider.setForTesting(ntpTab);
        RobolectricUtil.runAllBackgroundAndUi();

        // Even if scroll-off is disabled, we force BOTH on NTP to allow screenshots.
        assertEquals(BrowserControlsState.BOTH, supplier.get().intValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":ntp_scroll_off_enabled/true")
    public void testBottomBarConstraintsSupplier_normalPage() {
        var supplier = mToolbarManager.getBottomBarConstraintsSupplierForTesting();
        Tab normalTab = mockTab(/* isNtp= */ false);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        setMockConstraintsHelper(normalTab, visibilityDelegate);

        mActivityTabProvider.setForTesting(normalTab);
        RobolectricUtil.runAllBackgroundAndUi();

        // On a normal page, the supplier should respect the tab constraints (SHOWN).
        assertEquals(BrowserControlsState.SHOWN, supplier.get().intValue());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarConstraintsSupplier_bottomBarFeatureDisabled() {
        var supplier = mToolbarManager.getBottomBarConstraintsSupplierForTesting();
        Tab ntpTab = mockTab(/* isNtp= */ true);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        setMockConstraintsHelper(ntpTab, visibilityDelegate);

        mActivityTabProvider.setForTesting(ntpTab);
        RobolectricUtil.runAllBackgroundAndUi();

        // When the bottom bar feature is disabled, the constraints should not be forced to BOTH.
        assertEquals(Integer.valueOf(BrowserControlsState.SHOWN), supplier.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":ntp_scroll_off_enabled/true")
    public void testBottomBarConstraintsSupplier_incognitoNtpForcedBoth() {
        var supplier = mToolbarManager.getBottomBarConstraintsSupplierForTesting();
        Tab ntpTab = mockTab(/* isNtp= */ true, /* isIncognito= */ true);
        BrowserControlsVisibilityDelegate visibilityDelegate =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        setMockConstraintsHelper(ntpTab, visibilityDelegate);

        mActivityTabProvider.setForTesting(ntpTab);
        RobolectricUtil.runAllBackgroundAndUi();

        // For bottom controls, we force BOTH constraints on incognito NTP to allow screenshot
        // updates,
        // even though tab constraints are SHOWN.
        assertEquals(BrowserControlsState.BOTH, supplier.get().intValue());
    }

    @Test
    public void testMaybeShowBottomBarPromo_delegatesToBottomBarHostManager() {
        when(mBottomBarHostManager.maybeClaimPromoSlotForEducation(mProfile)).thenReturn(true);
        assertTrue(mToolbarManager.maybeShowBottomBarPromo(mProfile));

        when(mBottomBarHostManager.maybeClaimPromoSlotForEducation(mProfile)).thenReturn(false);
        assertFalse(mToolbarManager.maybeShowBottomBarPromo(mProfile));
    }

    @Test
    public void testFullscreenHairlineVisibility() {
        ArgumentCaptor<FullscreenManager.Observer> captor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        verify(mFullscreenManager).addObserver(captor.capture());
        FullscreenManager.Observer observer = captor.getValue();

        AppCompatActivity activity = mActivityController.get();
        View hairline = activity.findViewById(R.id.toolbar_hairline);
        assertNotNull(hairline);

        // Test basic fullscreen transitions.
        observer.onEnterFullscreen(null, null);
        assertEquals(View.INVISIBLE, hairline.getVisibility());
        observer.onExitFullscreen(null);
        assertEquals(View.VISIBLE, hairline.getVisibility());

        // Test overlapping state suppression (XR Space Mode + Fullscreen).
        mToolbarManager.onXrSpaceModeChanged(true);
        assertEquals(View.INVISIBLE, hairline.getVisibility());

        observer.onEnterFullscreen(null, null);
        assertEquals(View.INVISIBLE, hairline.getVisibility());

        // Exiting fullscreen while still in XR space mode should keep hairline INVISIBLE.
        observer.onExitFullscreen(null);
        assertEquals(View.INVISIBLE, hairline.getVisibility());

        // Exiting XR space mode should finally restore hairline to VISIBLE.
        mToolbarManager.onXrSpaceModeChanged(false);
        assertEquals(View.VISIBLE, hairline.getVisibility());
    }

    private void focusOmniboxAndEnterFullscreen() {
        ArgumentCaptor<FullscreenManager.Observer> captor =
                ArgumentCaptor.forClass(FullscreenManager.Observer.class);
        verify(mFullscreenManager).addObserver(captor.capture());

        mToolbarManager.beginFuseboxInput(new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP));
        assertTrue(mToolbarManager.isUrlBarFocused());

        captor.getValue().onEnterFullscreen(/* tab= */ null, /* options= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testEnterFullscreen_endsOmniboxInput() {
        focusOmniboxAndEnterFullscreen();
        assertFalse(mToolbarManager.isUrlBarFocused());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testEnterFullscreen_featureDisabled_keepsOmniboxFocused() {
        focusOmniboxAndEnterFullscreen();
        assertTrue(mToolbarManager.isUrlBarFocused());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testToolbarOptionalButton_shownOnWebPage_hiddenOnNtp_whenBottomBarDisabled() {
        Tab webTab = mockTab(/* isNtp= */ false);
        mActivityTabProvider.setForTesting(webTab);

        ButtonDataImpl shareButtonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        /* drawable= */ null,
                                        /* contentDescription= */ "Share",
                                        /* supportsTinting= */ false)
                                .setButtonVariant(AdaptiveToolbarButtonVariant.SHARE)
                                .build());
        when(mAdaptiveButtonProvider.get(webTab)).thenReturn(shareButtonData);

        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        AppCompatActivity activity = mActivityController.get();
        View toolbar = activity.findViewById(R.id.toolbar);
        View toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);
        assertNotNull(toolbarButton);
        assertEquals(View.VISIBLE, toolbarButton.getVisibility());

        Tab ntpTab = mockTab(/* isNtp= */ true);
        when(mAdaptiveButtonProvider.get(ntpTab)).thenReturn(shareButtonData);

        mActivityTabProvider.setForTesting(ntpTab);
        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testToolbarOptionalButtonHidden_onNtp_whenBottomBarEnabled() {
        Tab ntpTab = mockTab(/* isNtp= */ true);
        mActivityTabProvider.setForTesting(ntpTab);

        ButtonDataImpl shareButtonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        /* drawable= */ null,
                                        /* contentDescription= */ "Share",
                                        /* supportsTinting= */ false)
                                .setButtonVariant(AdaptiveToolbarButtonVariant.SHARE)
                                .build());
        when(mAdaptiveButtonProvider.get(ntpTab)).thenReturn(shareButtonData);

        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        AppCompatActivity activity = mActivityController.get();
        View toolbar = activity.findViewById(R.id.toolbar);
        View toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testMutualExclusion_bothOptionalButtonsNeverVisibleSimultaneously() {
        Tab webTab = mockTab(/* isNtp= */ false);
        mActivityTabProvider.setForTesting(webTab);

        ButtonDataImpl shareButtonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        /* drawable= */ null,
                                        /* contentDescription= */ "Share",
                                        /* supportsTinting= */ false)
                                .setButtonVariant(AdaptiveToolbarButtonVariant.SHARE)
                                .build());
        when(mAdaptiveButtonProvider.get(webTab)).thenReturn(shareButtonData);

        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        AppCompatActivity activity = mActivityController.get();
        View locationBar = activity.findViewById(R.id.location_bar);
        View locationBarButton = locationBar.findViewById(R.id.optional_button);
        View toolbar = activity.findViewById(R.id.toolbar);
        View toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);

        assertNotNull(locationBarButton);
        assertEquals(View.VISIBLE, locationBarButton.getVisibility());
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testTransition_WebPageToNtp_optionalButtonsUpdate() {
        Tab webTab = mockTab(/* isNtp= */ false);
        mActivityTabProvider.setForTesting(webTab);

        ButtonDataImpl shareButtonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        /* drawable= */ null,
                                        /* contentDescription= */ "Share",
                                        /* supportsTinting= */ false)
                                .setButtonVariant(AdaptiveToolbarButtonVariant.SHARE)
                                .build());
        when(mAdaptiveButtonProvider.get(webTab)).thenReturn(shareButtonData);

        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        AppCompatActivity activity = mActivityController.get();
        View locationBar = activity.findViewById(R.id.location_bar);
        View locationBarButton = locationBar.findViewById(R.id.optional_button);
        View toolbar = activity.findViewById(R.id.toolbar);
        View toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);
        assertNotNull(locationBarButton);
        assertEquals(View.VISIBLE, locationBarButton.getVisibility());
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);

        Tab ntpTab = mockTab(/* isNtp= */ true);
        when(mAdaptiveButtonProvider.get(ntpTab)).thenReturn(shareButtonData);

        mActivityTabProvider.setForTesting(ntpTab);
        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        locationBarButton = locationBar.findViewById(R.id.optional_button);
        toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);

        assertTrue(locationBarButton == null || locationBarButton.getVisibility() == View.GONE);
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testTransition_NtpToWebPage_optionalButtonsUpdate() {
        Tab ntpTab = mockTab(/* isNtp= */ true);
        mActivityTabProvider.setForTesting(ntpTab);

        ButtonDataImpl shareButtonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        /* drawable= */ null,
                                        /* contentDescription= */ "Share",
                                        /* supportsTinting= */ false)
                                .setButtonVariant(AdaptiveToolbarButtonVariant.SHARE)
                                .build());
        when(mAdaptiveButtonProvider.get(ntpTab)).thenReturn(shareButtonData);

        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        AppCompatActivity activity = mActivityController.get();
        View locationBar = activity.findViewById(R.id.location_bar);
        View locationBarButton = locationBar.findViewById(R.id.optional_button);
        View toolbar = activity.findViewById(R.id.toolbar);
        View toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
        assertTrue(locationBarButton == null || locationBarButton.getVisibility() == View.GONE);

        Tab webTab = mockTab(/* isNtp= */ false);
        when(mAdaptiveButtonProvider.get(webTab)).thenReturn(shareButtonData);

        mActivityTabProvider.setForTesting(webTab);
        mAdaptiveButtonObserverCaptor.getValue().buttonDataChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        locationBarButton = locationBar.findViewById(R.id.optional_button);
        toolbarButton =
                toolbar.findViewById(R.id.toolbar_buttons)
                        .findViewById(R.id.optional_toolbar_button_container);

        assertNotNull(locationBarButton);
        assertEquals(View.VISIBLE, locationBarButton.getVisibility());
        assertTrue(toolbarButton == null || toolbarButton.getVisibility() == View.GONE);
    }

    @Test
    public void testIsIncognitoNewTabPageCurrentlyVisible() {
        LocationBarModel locationBarModel = mToolbarManager.getLocationBarModelForTesting();
        NewTabPageDelegate delegate = locationBarModel.getNewTabPageDelegate();

        // 1. Regular web tab -> returns false
        Tab webTab = mockTab(/* isNtp= */ false, /* isIncognito= */ false);
        locationBarModel.setTab(webTab, mProfile);
        assertFalse(delegate.isIncognitoNewTabPageCurrentlyVisible());

        // 2. Incognito tab with null nativePage but NTP URL (e.g. during back navigation) ->
        // returns true
        Tab incognitoNtpTab = mockTab(/* isNtp= */ false, /* isIncognito= */ true);
        when(incognitoNtpTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        locationBarModel.setTab(incognitoNtpTab, mIncognitoProfile);
        assertTrue(delegate.isIncognitoNewTabPageCurrentlyVisible());

        // 3. Incognito tab with IncognitoNewTabPage nativePage -> returns true
        IncognitoNewTabPage incognitoNtpPage = mock(IncognitoNewTabPage.class);
        when(incognitoNtpTab.getNativePage()).thenReturn(incognitoNtpPage);
        assertTrue(delegate.isIncognitoNewTabPageCurrentlyVisible());
    }

    private MarginLayoutParams setUpTabletLayoutForAutoHiddenVerticalTab(int initialRightMargin) {
        View tabletLayout = new View(mActivityController.get());
        tabletLayout.setId(R.id.toolbar_tablet_layout);
        mControlContainer.addView(tabletLayout, /* width= */ 100, /* height= */ 100);
        MarginLayoutParams params = (MarginLayoutParams) tabletLayout.getLayoutParams();
        params.rightMargin = initialRightMargin;
        params.topMargin = 0;
        params.leftMargin = 0;
        tabletLayout.setLayoutParams(params);

        mControlContainer.setIsVerticalTabsActiveSupplier(ObservableSuppliers.createNonNull(true));
        when(mDesktopWindowStateManager.getAppHeaderState())
                .thenReturn(
                        new AppHeaderState(
                                new Rect(0, 0, 100, 100),
                                new Rect(10, 0, 80, 100),
                                /* isInDesktopWindow= */ true));
        return params;
    }

    @Test
    public void testSetToolbarTabletMarginsForAutoHiddenVerticalTab() {
        MarginLayoutParams params =
                setUpTabletLayoutForAutoHiddenVerticalTab(/* initialRightMargin= */ 20);
        params.leftMargin = 30;
        View toolbarContainer = mControlContainer.findViewById(R.id.toolbar_container);
        MarginLayoutParams containerParams =
                (MarginLayoutParams) toolbarContainer.getLayoutParams();

        SettableNonNullObservableSupplier<Boolean> isAutoHiddenSupplier =
                ObservableSuppliers.createNonNull(false);
        mToolbarManager.setVerticalTabsAutoHiddenSupplier(isAutoHiddenSupplier);

        int tabStripHeight =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_height);

        // When Vertical Tabs is hidden due to narrow window width
        isAutoHiddenSupplier.set(true);
        assertEquals(tabStripHeight, containerParams.topMargin);
        assertEquals(0, params.rightMargin);
        assertEquals(0, params.leftMargin);

        // When Vertical Tabs gets shown again or turned off
        isAutoHiddenSupplier.set(false);
        assertEquals(0, containerParams.topMargin);
        assertEquals(20, params.rightMargin);
        assertEquals(30, params.leftMargin);
    }

    @Test
    public void testSetToolbarTabletMarginsForAutoHiddenVerticalTab_UpdateMarginsWhileHidden() {
        // Simulate returning from fullscreen where margins were 0.
        MarginLayoutParams params =
                setUpTabletLayoutForAutoHiddenVerticalTab(/* initialRightMargin= */ 0);
        View toolbarContainer = mControlContainer.findViewById(R.id.toolbar_container);
        MarginLayoutParams containerParams =
                (MarginLayoutParams) toolbarContainer.getLayoutParams();
        int tabStripHeight =
                mActivityController
                        .get()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_height);

        SettableNonNullObservableSupplier<Boolean> isAutoHiddenSupplier =
                ObservableSuppliers.createNonNull(false);
        mToolbarManager.setVerticalTabsAutoHiddenSupplier(isAutoHiddenSupplier);

        // Vertical Tabs is auto-hidden in narrow window.
        isAutoHiddenSupplier.set(true);
        assertEquals(tabStripHeight, containerParams.topMargin);
        assertEquals(0, params.leftMargin);
        assertEquals(0, params.rightMargin);

        // Insets update notifies new left and right margins while Vertical Tabs is auto-hidden.
        mToolbarManager.onToolbarHorizontalMarginsChanged(15, 20);
        // Active layout margins remain 0 while auto-hidden.
        assertEquals(0, params.leftMargin);
        assertEquals(0, params.rightMargin);

        // When Vertical Tabs gets shown again on window widening, the updated margins are restored.
        isAutoHiddenSupplier.set(false);
        assertEquals(0, containerParams.topMargin);
        assertEquals(15, params.leftMargin);
        assertEquals(20, params.rightMargin);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testMaybeShowGlicIph_nullGlicActionChipView() {
        // Setup Glic eligibility conditions.
        when(mTab.isIncognitoBranded()).thenReturn(false);
        when(mTab.isOffTheRecord()).thenReturn(false);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.SEARCH_URL);

        TopToolbarCoordinator toolbar = mToolbarManager.getTopToolbarCoordinator();
        toolbar.observeGlicVerticalTabs(
                ObservableSuppliers.createNonNull(true),
                ObservableSuppliers.createNonNull(true),
                mIncognitoStateProvider,
                _ -> false);
        assertTrue(toolbar.shouldShowGlicToolbarButton());
        assertNull(toolbar.getGlicActionChipView());

        // Trigger the code path through the registered tab observer.
        mToolbarManager
                .getActivityTabTabObserverForTesting()
                .onPageLoadFinished(mTab, JUnitTestGURLs.SEARCH_URL);
        verify(mTracker, never()).shouldTriggerHelpUi(any());
    }

    @Test
    public void testOnSendTabToSelfClicked_recordsEvent() {
        when(mLocationBarModelNatives.getUrlOfVisibleNavigationEntry(any()))
                .thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(mTab.isInitialized()).thenReturn(true);
        mToolbarManager.getLocationBarModelForTesting().setTab(mTab, mProfile);

        SendTabToSelfAndroidBridge.Natives bridgeMock =
                mock(SendTabToSelfAndroidBridge.Natives.class);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(bridgeMock);
        when(bridgeMock.getEntryPointDisplayReason(any(), any())).thenReturn(null);

        mToolbarManager.onSendTabToSelfClicked();

        verify(mTracker).notifyEvent(EventConstants.SEND_TAB_TO_SELF_OMNIBOX_USED);
    }

    @Test
    public void testOnSendTabToSelfClicked_emptyUrl_doesNotRecordEvent() {
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        when(mTab.isInitialized()).thenReturn(true);
        mToolbarManager.getLocationBarModelForTesting().setTab(mTab, mProfile);

        mToolbarManager.onSendTabToSelfClicked();

        verify(mTracker, never()).notifyEvent(EventConstants.SEND_TAB_TO_SELF_OMNIBOX_USED);
    }

    @Test
    public void testIsSendTabToSelfAvailable() {
        SendTabToSelfAndroidBridge.Natives bridgeMock =
                mock(SendTabToSelfAndroidBridge.Natives.class);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(bridgeMock);

        when(bridgeMock.getEntryPointDisplayReason(any(), any()))
                .thenReturn(EntryPointDisplayReason.OFFER_FEATURE);
        assertTrue(mToolbarManager.isSendTabToSelfAvailable(JUnitTestGURLs.EXAMPLE_URL));

        when(bridgeMock.getEntryPointDisplayReason(any(), any())).thenReturn(null);
        assertFalse(mToolbarManager.isSendTabToSelfAvailable(JUnitTestGURLs.EXAMPLE_URL));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER,
        ChromeFeatureList.ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP
    })
    public void testCreateTabSwitcherLongClickListener_disabledOnDesktop() {
        View initialButton = mActivityController.get().findViewById(R.id.tab_switcher_button);
        assertNotNull(Shadows.shadowOf(initialButton).getOnLongClickListener());

        mToolbarManager.destroy();
        DeviceInfo.setIsDesktopForTesting(true);
        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        View desktopButton = mActivityController.get().findViewById(R.id.tab_switcher_button);
        assertNull(Shadows.shadowOf(desktopButton).getOnLongClickListener());
    }

    @Test
    public void testTabSwitcherLongTapMenu_passesLongTapMenuExtra() {
        when(mTabModelSelector.getModel(true)).thenReturn(mTabModel);
        IncognitoUtils.setEnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);

        AnchoredPopupWindow[] popupHolder = new AnchoredPopupWindow[1];
        ListMenuHost.setMenuChangedListenerForTesting(
                popup -> {
                    popupHolder[0] = popup;
                    return popup;
                });

        View tabSwitcherButton = mActivityController.get().findViewById(R.id.tab_switcher_button);
        assertTrue(tabSwitcherButton.performLongClick());

        AnchoredPopupWindow popup = popupHolder[0];
        assertNotNull(popup);
        ListView listView = popup.getContentView().findViewById(R.id.menu_list);
        ListAdapter adapter = listView.getAdapter();
        int newTabIndex = -1;
        for (int i = 0; i < adapter.getCount(); i++) {
            if (adapter.getItemId(i) == R.id.new_tab_menu_id) {
                newTabIndex = i;
                break;
            }
        }
        assertTrue("Expected new_tab_menu_id item in long-tap menu", newTabIndex >= 0);
        assertTrue(adapter.getView(newTabIndex, null, listView).performClick());
        popup.dismiss();

        ArgumentCaptor<Bundle> menuItemDataCaptor = ArgumentCaptor.forClass(Bundle.class);
        verify(mAppMenuDelegate)
                .onOptionsItemSelected(eq(R.id.new_tab_menu_id), menuItemDataCaptor.capture());
        Bundle menuItemData = menuItemDataCaptor.getValue();
        assertNotNull(menuItemData);
        assertTrue(
                menuItemData.getBoolean(ToolbarManager.FROM_TAB_SWITCHER_LONG_TAP_MENU_BUNDLE_KEY));
    }

    @Test
    public void testHomeButtonPressInHub() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        mActivityTabProvider.setForTesting(mTab);
        when(mTab.getId()).thenReturn(123);
        when(mTab.isClosing()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(false);
        when(mTab.getProfile()).thenReturn(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();

        verify(mHubManager).selectTabAndHideHub(123);
        verify(mTab, never()).loadUrl(any());

        HubExitNavigationHelper helper = mToolbarManager.getHubExitNavigationHelperForTesting();
        assertNotNull(helper);
        verify(layoutStateProvider).addObserver(helper);

        helper.onFinishedHiding(LayoutType.HUB);
        verify(mTab).loadUrl(any());
    }

    @Test
    public void testHomeButtonPressInHub_NullTab() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        mToolbarManager.getLocationBarModelForTesting().setTab(null, mProfile);
        when(mIncognitoStateProvider.isIncognitoSelected()).thenReturn(false);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();

        verify(mHubManager, never()).selectTabAndHideHub(anyInt());
        verify(mTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_CHROME_UI), isNull());
    }

    @Test
    public void testHomeButtonPressInHub_TabClosing() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        mActivityTabProvider.setForTesting(mTab);
        when(mTab.getId()).thenReturn(123);
        when(mTab.isClosing()).thenReturn(true);
        when(mIncognitoStateProvider.isIncognitoSelected()).thenReturn(false);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();

        verify(mHubManager, never()).selectTabAndHideHub(anyInt());
        verify(mTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_CHROME_UI), isNull());
    }

    @Test
    public void testHomeButtonPressInHub_TabDestroyed() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        mActivityTabProvider.setForTesting(mTab);
        when(mTab.getId()).thenReturn(123);
        when(mTab.isClosing()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(true);
        when(mIncognitoStateProvider.isIncognitoSelected()).thenReturn(false);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();

        verify(mHubManager, never()).selectTabAndHideHub(anyInt());
        verify(mTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_CHROME_UI), isNull());
    }

    @Test
    public void testHomeButtonPress_NotInHub_HelperNotCreated() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);
        assertNotNull("Home button should be present", homeButton);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        mActivityTabProvider.setForTesting(mTab);
        when(mTab.getId()).thenReturn(123);
        when(mTab.isClosing()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(false);
        when(mTab.getProfile()).thenReturn(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();

        verify(mTab).loadUrl(any());
        assertNull(
                "HubExitNavigationHelper should not be created",
                mToolbarManager.getHubExitNavigationHelperForTesting());
    }

    @Test
    public void testToolbarManagerDestroy_CleansUpHubExitNavigationHelper() {
        AppCompatActivity activity = mActivityController.get();
        View homeButton = activity.findViewById(R.id.home_button);

        LayoutStateProvider layoutStateProvider = mock(LayoutStateProvider.class);
        mLayoutStateProviderSupplier.set(layoutStateProvider);
        when(layoutStateProvider.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
        mActivityTabProvider.setForTesting(mTab);
        when(mTab.getId()).thenReturn(123);
        when(mTab.isClosing()).thenReturn(false);
        when(mTab.isDestroyed()).thenReturn(false);
        when(mTab.getProfile()).thenReturn(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        homeButton.performClick();
        HubExitNavigationHelper helper = mToolbarManager.getHubExitNavigationHelperForTesting();
        assertNotNull(helper);

        mToolbarManager.destroy();
        assertNull(mToolbarManager.getHubExitNavigationHelperForTesting());
        verify(layoutStateProvider).removeObserver(helper);
    }

    @Test
    public void
            testOnDidFinishNavigationInPrimaryMainFrame_resetsNtpAnimationsWhenNavigatingBackToNtp() {
        testOnDidFinishNavigationInPrimaryMainFrameImpl(
                JUnitTestGURLs.NTP_URL, /* shouldReset= */ true);
    }

    @Test
    public void testOnDidFinishNavigationInPrimaryMainFrame_doesNotResetNtpAnimationsForWebpage() {
        testOnDidFinishNavigationInPrimaryMainFrameImpl(
                JUnitTestGURLs.EXAMPLE_URL, /* shouldReset= */ false);
    }

    private void testOnDidFinishNavigationInPrimaryMainFrameImpl(GURL url, boolean shouldReset) {
        Tab tab = mockTab(/* isNtp= */ true, /* isIncognito= */ false);
        NewTabPage ntp = (NewTabPage) tab.getNativePage();

        mActivityTabProvider.setForTesting(tab);
        RobolectricUtil.runAllBackgroundAndUi();

        ActivityTabTabObserver observer = mToolbarManager.getActivityTabTabObserverForTesting();
        assertNotNull(observer);

        NavigationHandle navigation = mock(NavigationHandle.class);
        when(navigation.hasCommitted()).thenReturn(true);
        when(navigation.isSameDocument()).thenReturn(false);
        when(navigation.getUrl()).thenReturn(url);
        when(navigation.errorCode()).thenReturn(NetError.OK);

        observer.onDidFinishNavigationInPrimaryMainFrame(tab, navigation);

        if (shouldReset) {
            verify(ntp).setUrlFocusAnimationsDisabled(false);
        } else {
            verify(ntp, never()).setUrlFocusAnimationsDisabled(anyBoolean());
        }
    }

    @Test
    public void testFindToolbarManagerLazySupplier() {
        mToolbarManager.destroy();

        FindToolbarManager findToolbarManager = mock(FindToolbarManager.class);
        LazyOneshotSupplierImpl<FindToolbarManager> supplier =
                new LazyOneshotSupplierImpl<>() {
                    @Override
                    public void doSet() {}
                };

        mToolbarManager = createToolbarManager(supplier);

        verify(findToolbarManager, never()).addObserver(any());

        supplier.set(findToolbarManager);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(findToolbarManager).addObserver(any());
    }

    @Test
    public void testFindToolbarManagerLazySupplier_destroyedBeforeAvailable() {
        mToolbarManager.destroy();

        FindToolbarManager findToolbarManager = mock(FindToolbarManager.class);
        LazyOneshotSupplierImpl<FindToolbarManager> supplier =
                new LazyOneshotSupplierImpl<>() {
                    @Override
                    public void doSet() {}
                };

        mToolbarManager = createToolbarManager(supplier);
        mToolbarManager.destroy();

        supplier.set(findToolbarManager);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(findToolbarManager, never()).addObserver(any());
    }

    private ActivityTabTabObserver setUpForTabLoadStopped(Tab activeTab) {
        // onLoadStopped() calls mToolbar.onPageLoadStopped(), which triggers bitmap texture
        // capture (ViewResourceAdapter). Stub the JNI and theme color providers required during
        // the view drawing and native container resource creation.
        ResourceFactoryJni.setInstanceForTesting(mResourceFactoryJni);
        ResettersForTesting.register(() -> ResourceFactoryJni.setInstanceForTesting(null));
        when(mToolbarThemeColorProvider.getTint()).thenReturn(ColorStateList.valueOf(Color.BLACK));
        when(mAdjustedToolbarThemeColorProvider.getTint())
                .thenReturn(ColorStateList.valueOf(Color.BLACK));

        mActivityTabProvider.setForTesting(activeTab);
        RobolectricUtil.runAllBackgroundAndUi();
        mToolbarManager
                .getLocationBarModelForTesting()
                .addObserver(mLocationBarDataProviderObserver);
        ActivityTabTabObserver tabObserver = mToolbarManager.getActivityTabTabObserverForTesting();
        assertNotNull(tabObserver);
        return tabObserver;
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.ZERO_SUGGEST_PREFETCH_ON_PAGE_LOAD_AND_TAB_SWITCH)
    public void testOnLoadStopped_zeroSuggestPrefetch_featureEnabled() {
        Tab tab = mockTab(/* isNtp= */ true);
        ActivityTabTabObserver tabObserver = setUpForTabLoadStopped(tab);

        tabObserver.onLoadStopped(tab, /* toDifferentDocument= */ true);
        verify(mLocationBarDataProviderObserver).hintZeroSuggestRefresh();
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.ZERO_SUGGEST_PREFETCH_ON_PAGE_LOAD_AND_TAB_SWITCH)
    public void testOnLoadStopped_zeroSuggestPrefetch_featureDisabled() {
        Tab tab = mockTab(/* isNtp= */ true);
        ActivityTabTabObserver tabObserver = setUpForTabLoadStopped(tab);

        tabObserver.onLoadStopped(tab, /* toDifferentDocument= */ true);
        verify(mLocationBarDataProviderObserver, never()).hintZeroSuggestRefresh();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.ZERO_SUGGEST_PREFETCH_ON_PAGE_LOAD_AND_TAB_SWITCH)
    public void testOnLoadStopped_zeroSuggestPrefetch_notDifferentDocument() {
        Tab tab = mockTab(/* isNtp= */ true);
        ActivityTabTabObserver tabObserver = setUpForTabLoadStopped(tab);

        tabObserver.onLoadStopped(tab, /* toDifferentDocument= */ false);
        verify(mLocationBarDataProviderObserver, never()).hintZeroSuggestRefresh();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.ZERO_SUGGEST_PREFETCH_ON_PAGE_LOAD_AND_TAB_SWITCH)
    public void testOnLoadStopped_zeroSuggestPrefetch_notActiveTab() {
        Tab activeTab = mockTab(/* isNtp= */ true);
        Tab backgroundTab = mockTab(/* isNtp= */ true);
        ActivityTabTabObserver tabObserver = setUpForTabLoadStopped(activeTab);

        tabObserver.onLoadStopped(backgroundTab, /* toDifferentDocument= */ true);
        verify(mLocationBarDataProviderObserver, never()).hintZeroSuggestRefresh();
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_address_bar_iph_enabled/true")
    public void testMaybeShowBottomToolbarIph_EducationAddressBarIph_TopPosition() {
        triggerMaybeShowBottomToolbarIph(ControlsPosition.TOP);

        verify(mTracker, atLeastOnce())
                .shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_ADDRESS_BAR);
        verify(mTracker, never())
                .shouldTriggerHelpUi(eq(FeatureConstants.BOTTOM_TOOLBAR_FEATURE), any());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_address_bar_iph_enabled/true")
    public void testMaybeShowBottomToolbarIph_EducationAddressBarIph_BottomPosition() {
        triggerMaybeShowBottomToolbarIph(ControlsPosition.BOTTOM);

        verify(mTracker, never())
                .shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_ADDRESS_BAR);
        verify(mTracker, never())
                .shouldTriggerHelpUi(eq(FeatureConstants.BOTTOM_TOOLBAR_FEATURE), any());
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR
                    + ":education_enabled/true/education_address_bar_iph_enabled/false")
    public void
            testMaybeShowBottomToolbarIph_EducationAddressBarIphDisabled_ShowsBottomToolbarIph() {
        triggerMaybeShowBottomToolbarIph(ControlsPosition.TOP);

        verify(mTracker, atLeastOnce())
                .shouldTriggerHelpUi(eq(FeatureConstants.BOTTOM_TOOLBAR_FEATURE), any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(FeatureConstants.ANDROID_BOTTOM_BAR_ADDRESS_BAR);
    }

    private void triggerMaybeShowBottomToolbarIph(@ControlsPosition int controlsPosition) {
        MockitoHelper.doCallback((Callback<Boolean> callback) -> callback.onResult(true))
                .when(mTracker)
                .addOnInitializedCallback(any());
        when(mControlsSizer.getControlsPosition()).thenReturn(controlsPosition);
        clearInvocations(mTracker);

        Tab webTab = mockTab(/* isNtp= */ false);
        mActivityTabProvider.setForTesting(webTab);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testControlContainerTopMargin_TopScalpNonScrollableAndScrollable() {
        int statusBarHeight = 60;
        int toolbarHeight = 56;
        BrowserControlsStateProvider.Observer observer =
                mToolbarManager.getBrowserControlsObserverForTesting();
        MarginLayoutParams layoutParams = (MarginLayoutParams) mControlContainer.getLayoutParams();
        assertEquals(0, layoutParams.topMargin);

        // Non-scrollable TOP_SCALP (minHeight == statusBarHeight) at ControlsPosition.TOP:
        // onTopControlsHeightChanged updates topMargin even without onControlsOffsetChanged.
        when(mControlsSizer.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(statusBarHeight);
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, statusBarHeight);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        // Reset via hidden TOP_SCALP (e.g., customized-background NTP where topMargin becomes 0).
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP)).thenReturn(0);
        observer.onTopControlsHeightChanged(toolbarHeight, 0);
        assertEquals(0, layoutParams.topMargin);

        // Scrollable TOP_SCALP (minHeight == 0, e.g., switching from customized-background NTP to
        // a viewport-fit=cover web tab where offsets stay 0 and onControlsOffsetChanged does not
        // fire): onTopControlsHeightChanged updates topMargin to statusBarHeight.
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(statusBarHeight);
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, 0);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        // Scrolled web page (topOffset == -30): onControlsOffsetChanged keeps topMargin anchored
        // at statusBarHeight.
        observer.onControlsOffsetChanged(
                /* topOffset= */ -30,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        // Animated height change (e.g., status indicator sliding in below TOP_SCALP):
        // onTopControlsHeightChanged defers the margin update until onControlsOffsetChanged
        // delivers animation frames so the visible toolbar does not jump prematurely.
        int statusIndicatorHeight = 24;
        int combinedHeight = statusBarHeight + statusIndicatorHeight;
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(true);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(combinedHeight);
        observer.onTopControlsHeightChanged(combinedHeight + toolbarHeight, combinedHeight);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        observer.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ combinedHeight,
                /* topControlsMinHeightChanged= */ true,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        assertEquals(combinedHeight, layoutParams.topMargin);
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testControlContainerTopMargin_TopScalpHiddenAndBottomControlsPosition() {
        int statusBarHeight = 60;
        int toolbarHeight = 56;
        BrowserControlsStateProvider.Observer observer =
                mToolbarManager.getBrowserControlsObserverForTesting();
        MarginLayoutParams layoutParams = (MarginLayoutParams) mControlContainer.getLayoutParams();

        // Start with visible TOP_SCALP at ControlsPosition.TOP.
        when(mControlsSizer.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(statusBarHeight);
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, 0);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        // Hidden TOP_SCALP (customized-background NTP / fullscreen / bottom split-screen).
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP)).thenReturn(0);
        observer.onTopControlsHeightChanged(toolbarHeight, 0);
        assertEquals(0, layoutParams.topMargin);

        // Restore visible TOP_SCALP.
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(statusBarHeight);
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, 0);
        assertEquals(statusBarHeight, layoutParams.topMargin);

        // Animated switch ControlsPosition.TOP -> ControlsPosition.BOTTOM (where
        // onControlsOffsetChanged is skipped): onTopControlsHeightChanged defers while animating,
        // and onControlsPositionChanged updates topMargin to 0.
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(true);
        when(mControlsSizer.getControlsPosition()).thenReturn(ControlsPosition.BOTTOM);
        observer.onTopControlsHeightChanged(statusBarHeight, statusBarHeight);
        assertEquals(statusBarHeight, layoutParams.topMargin);
        observer.onControlsPositionChanged(ControlsPosition.BOTTOM);
        assertEquals(0, layoutParams.topMargin);

        // Non-animated height changes while at ControlsPosition.BOTTOM must keep topMargin == 0.
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(false);
        observer.onTopControlsHeightChanged(statusBarHeight, statusBarHeight);
        assertEquals(0, layoutParams.topMargin);

        // Animated switch ControlsPosition.BOTTOM -> ControlsPosition.TOP without
        // onControlsOffsetChanged: onTopControlsHeightChanged defers while animating, and
        // onControlsPositionChanged updates topMargin to statusBarHeight.
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(true);
        when(mControlsSizer.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, statusBarHeight);
        assertEquals(0, layoutParams.topMargin);
        observer.onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(statusBarHeight, layoutParams.topMargin);
        when(mControlsSizer.shouldAnimateBrowserControlsHeightChanges()).thenReturn(false);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testControlContainerTopMargin_TopScalpFlagDisabled() {
        verifyControlContainerTopMarginOnlyUpdatesOnOffsetChanged();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/false")
    public void testControlContainerTopMargin_RefactorOnlyArmDisabled() {
        verifyControlContainerTopMarginOnlyUpdatesOnOffsetChanged();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.DOWNLOAD_TOOLBAR_BUTTON_FOR_DESKTOP,
        ChromeFeatureList.ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP
    })
    public void testDownloadToolbarButtonSetup_tabletToolbar() {
        OfflineContentProvider provider = mock(OfflineContentProvider.class);
        OfflineContentAggregatorFactory.setOfflineContentProviderForTests(provider);
        DownloadStateModel.setInstanceForTesting(null);

        mToolbarManager.destroy();
        DeviceInfo.setIsDesktopForTesting(true);
        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        verify(provider).addObserver(any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.DOWNLOAD_TOOLBAR_BUTTON_FOR_DESKTOP,
        ChromeFeatureList.ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP
    })
    public void testDownloadToolbarButtonSetup_nonTabletToolbarSkipped() {
        OfflineContentProvider provider = mock(OfflineContentProvider.class);
        OfflineContentAggregatorFactory.setOfflineContentProviderForTests(provider);
        DownloadStateModel.setInstanceForTesting(null);

        mToolbarManager.destroy();
        DeviceInfo.setIsDesktopForTesting(true);
        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        verify(provider, never()).addObserver(any());
    }

    private void verifyControlContainerTopMarginOnlyUpdatesOnOffsetChanged() {
        int statusBarHeight = 60;
        int toolbarHeight = 56;
        BrowserControlsStateProvider.Observer observer =
                mToolbarManager.getBrowserControlsObserverForTesting();
        MarginLayoutParams layoutParams = (MarginLayoutParams) mControlContainer.getLayoutParams();

        when(mControlsSizer.getControlsPosition()).thenReturn(ControlsPosition.TOP);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TABSTRIP))
                .thenReturn(statusBarHeight);

        // When EdgeToEdgeUtils.isTopEdgeToEdgeEnabled() is false, height and position changes do
        // not update topMargin.
        observer.onTopControlsHeightChanged(statusBarHeight + toolbarHeight, statusBarHeight);
        assertEquals(0, layoutParams.topMargin);

        observer.onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(0, layoutParams.topMargin);

        // onControlsOffsetChanged continues to update topMargin as before.
        observer.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ statusBarHeight,
                /* topControlsMinHeightChanged= */ true,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);
        assertEquals(statusBarHeight, layoutParams.topMargin);
    }

    @Test
    public void testHandleBackPress_showsBrowserControls() {
        TabBrowserControlsConstraintsHelper.setForTesting(mTab, mConstraintsHelper);
        when(mTab.canGoBack()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        assertEquals(BackPressResult.SUCCESS, mToolbarManager.handleBackPress());
        when(mTab.getWebContents()).thenReturn(null);

        verify(mConstraintsHelper).update(BrowserControlsState.SHOWN, /* animate= */ true);
        verify(mTab).goBack();
    }

    @Test
    public void testHandleBackPress_doesNotShowBrowserControlsWhenNotHandled() {
        TabBrowserControlsConstraintsHelper.setForTesting(mTab, mConstraintsHelper);
        when(mTab.canGoBack()).thenReturn(false);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        assertEquals(BackPressResult.FAILURE, mToolbarManager.handleBackPress());
        when(mTab.getWebContents()).thenReturn(null);

        verify(mConstraintsHelper, never()).update(anyInt(), anyBoolean());
    }

    @Test
    public void testHandleBackPress_doesNotShowBrowserControlsWithoutWebContents() {
        TabBrowserControlsConstraintsHelper.setForTesting(mTab, mConstraintsHelper);
        when(mTab.canGoBack()).thenReturn(true);

        assertEquals(BackPressResult.SUCCESS, mToolbarManager.handleBackPress());

        verify(mConstraintsHelper, never()).update(anyInt(), anyBoolean());
        verify(mTab).goBack();
    }

    @Test
    public void testTabHistoryBackPressHandler_showsBrowserControls() {
        verify(mBackPressManager)
                .addHandler(
                        mBackPressHandlerCaptor.capture(), eq(BackPressHandler.Type.TAB_HISTORY));

        TabBrowserControlsConstraintsHelper.setForTesting(mTab, mConstraintsHelper);
        when(mTab.canGoBack()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        assertEquals(BackPressResult.SUCCESS, mBackPressHandlerCaptor.getValue().handleBackPress());
        when(mTab.getWebContents()).thenReturn(null);

        verify(mConstraintsHelper).update(BrowserControlsState.SHOWN, /* animate= */ true);
        verify(mTab).goBack();
    }

    @Test
    public void testOnUrlFocusChange_cctActivityType_gatedOnNativeInit() {
        mToolbarManager.destroy();

        JavaExceptionReporterJni.setInstanceForTesting(mJavaExceptionReporterJni);
        UmaActivityObserver.setCurrentActivityTypeForTesting(ActivityType.CUSTOM_TAB);

        mToolbarManager =
                createToolbarManagerWithoutNative(
                        LazyOneshotSupplier.fromValue(mFindToolbarManager));

        // Before `initializeWithNative()`, focus churn must not report a stale CUSTOM_TAB
        // ActivityType.
        mToolbarManager.onUrlFocusChange(false);
        mToolbarManager.onUrlFocusChange(true);
        verify(mJavaExceptionReporterJni, never()).reportJavaException(anyBoolean(), any());

        // Once initialized with native, a lingering CUSTOM_TAB ActivityType is reported.
        initializeToolbarManagerWithNative(mToolbarManager);
        RobolectricUtil.runAllBackgroundAndUi();
        // Clear any first-draw UrlBar focus report triggered when draining UI tasks above.
        clearInvocations(mJavaExceptionReporterJni);
        mToolbarManager.onUrlFocusChange(false);

        verify(mJavaExceptionReporterJni)
                .reportJavaException(eq(false), mThrowableCaptor.capture());
        assertEquals(
                "NOT A CRASH: Unexpected ActivityType reported by UmaActivityObserver",
                mThrowableCaptor.getValue().getMessage());
    }

    @Test
    public void testSetToolbarSceneLayerSuppressed_acquireAndRelease() {
        NonNullObservableSupplier<Boolean> suppressSupplier =
                mToolbarManager.getSuppressToolbarSceneLayerSupplierForTesting();
        assertFalse(suppressSupplier.get());

        int token = mToolbarManager.setToolbarSceneLayerSuppressed(true, TokenHolder.INVALID_TOKEN);
        assertTrue(token != TokenHolder.INVALID_TOKEN);
        assertTrue(suppressSupplier.get());

        // Calling with true while already holding a valid token returns the same token without
        // acquiring a second token.
        int sameToken = mToolbarManager.setToolbarSceneLayerSuppressed(true, token);
        assertEquals(token, sameToken);
        assertTrue(suppressSupplier.get());

        // Releasing with false returns INVALID_TOKEN and restores the scene layer.
        int releasedToken = mToolbarManager.setToolbarSceneLayerSuppressed(false, token);
        assertEquals(TokenHolder.INVALID_TOKEN, releasedToken);
        assertFalse(suppressSupplier.get());

        // Calling with false when not holding a token is a safe no-op.
        assertEquals(
                TokenHolder.INVALID_TOKEN,
                mToolbarManager.setToolbarSceneLayerSuppressed(false, TokenHolder.INVALID_TOKEN));
        assertFalse(suppressSupplier.get());
    }

    @Test
    public void testSetToolbarSceneLayerSuppressed_multipleIndependentCallers() {
        NonNullObservableSupplier<Boolean> suppressSupplier =
                mToolbarManager.getSuppressToolbarSceneLayerSupplierForTesting();
        assertFalse(suppressSupplier.get());

        int token1 =
                mToolbarManager.setToolbarSceneLayerSuppressed(true, TokenHolder.INVALID_TOKEN);
        int token2 =
                mToolbarManager.setToolbarSceneLayerSuppressed(true, TokenHolder.INVALID_TOKEN);
        assertTrue(token1 != TokenHolder.INVALID_TOKEN);
        assertTrue(token2 != TokenHolder.INVALID_TOKEN);
        assertTrue(token1 != token2);
        assertTrue(suppressSupplier.get());

        // Releasing one caller's token keeps suppression active while another caller holds one.
        assertEquals(
                TokenHolder.INVALID_TOKEN,
                mToolbarManager.setToolbarSceneLayerSuppressed(false, token1));
        assertTrue(suppressSupplier.get());

        // Releasing the final token restores the scene layer.
        assertEquals(
                TokenHolder.INVALID_TOKEN,
                mToolbarManager.setToolbarSceneLayerSuppressed(false, token2));
        assertFalse(suppressSupplier.get());
    }

    @Test
    public void testSuppressToolbarSceneLayer_independentSignalsDoNotClobber() {
        NonNullObservableSupplier<Boolean> suppressSupplier =
                mToolbarManager.getSuppressToolbarSceneLayerSupplierForTesting();
        SettableNonNullObservableSupplier<Boolean> miniOriginSupplier =
                mToolbarManager.getMiniOriginBarSuppressToolbarSceneLayerSupplierForTesting();
        assertTrue(miniOriginSupplier.hasObservers());

        setUpTabletLayoutForAutoHiddenVerticalTab(/* initialRightMargin= */ 20);
        SettableNonNullObservableSupplier<Boolean> isAutoHiddenSupplier =
                ObservableSuppliers.createNonNull(false);
        mToolbarManager.setVerticalTabsAutoHiddenSupplier(isAutoHiddenSupplier);

        assertFalse(suppressSupplier.get());

        // Activate all four independent suppressors.
        int token = mToolbarManager.setToolbarSceneLayerSuppressed(true, TokenHolder.INVALID_TOKEN);
        assertTrue(suppressSupplier.get());

        mToolbarManager.onXrSpaceModeChanged(true);
        assertTrue(suppressSupplier.get());

        miniOriginSupplier.set(true);
        assertTrue(suppressSupplier.get());

        isAutoHiddenSupplier.set(true);
        assertTrue(suppressSupplier.get());

        // Clearing MiniOriginBar (e.g. IME dismiss) must not clobber token/XR/vertical-tabs.
        miniOriginSupplier.set(false);
        assertTrue(suppressSupplier.get());

        // Releasing the token must not clobber XR or vertical tabs.
        token = mToolbarManager.setToolbarSceneLayerSuppressed(false, token);
        assertEquals(TokenHolder.INVALID_TOKEN, token);
        assertTrue(suppressSupplier.get());

        // Exiting XR must not clobber vertical tabs.
        mToolbarManager.onXrSpaceModeChanged(false);
        assertTrue(suppressSupplier.get());

        // Exiting vertical tabs auto-hide finally restores suppression to false.
        isAutoHiddenSupplier.set(false);
        assertFalse(suppressSupplier.get());

        // Verify MiniOriginBar suppression works on its own and does not leak observer on destroy.
        miniOriginSupplier.set(true);
        assertTrue(suppressSupplier.get());
        token = mToolbarManager.setToolbarSceneLayerSuppressed(true, TokenHolder.INVALID_TOKEN);
        miniOriginSupplier.set(false);
        assertTrue(suppressSupplier.get());
        mToolbarManager.setToolbarSceneLayerSuppressed(false, token);
        assertFalse(suppressSupplier.get());

        mToolbarManager.destroy();
        assertFalse(miniOriginSupplier.hasObservers());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testInitialProgressBarVisibility_controlsInvisible() {
        mToolbarManager.destroy();
        when(mControlsSizer.getAndroidControlsVisibility()).thenReturn(View.INVISIBLE);
        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        ToolbarProgressBar progressBar =
                mActivityController.get().findViewById(R.id.toolbar_progress_bar);
        assertNotNull(progressBar);
        assertEquals(View.INVISIBLE, progressBar.getDesiredAndroidVisibility());
        progressBar.setAlpha(1.0f);
        assertEquals(View.INVISIBLE, progressBar.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER)
    public void testInitialProgressBarVisibility_controlsVisible() {
        mToolbarManager.destroy();
        when(mControlsSizer.getAndroidControlsVisibility()).thenReturn(View.VISIBLE);
        mToolbarManager = createToolbarManager(LazyOneshotSupplier.fromValue(mFindToolbarManager));

        ToolbarProgressBar progressBar =
                mActivityController.get().findViewById(R.id.toolbar_progress_bar);
        assertNotNull(progressBar);
        assertEquals(View.VISIBLE, progressBar.getDesiredAndroidVisibility());
        progressBar.setAlpha(1.0f);
        assertEquals(View.VISIBLE, progressBar.getVisibility());
    }

    @Test
    public void testBottomBarTabSwitcherAction_recordsUserAction() {
        mUserActionTester = new UserActionTester();
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mActionRegistry).register(eq(ActionId.TAB_SWITCHER), modelCaptor.capture());

        modelCaptor
                .getValue()
                .get(ActionProperties.ON_PRESS_CALLBACK)
                .onResult(new View(mActivityController.get()));

        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.TabSwitcher"));
        verify(mOpenGridTabSwitcherHandler).onResult(HubShowReason.BOTTOM_BAR_BUTTON);

        View tabSwitcherButton = mActivityController.get().findViewById(R.id.tab_switcher_button);
        assertNotNull(tabSwitcherButton);
        tabSwitcherButton.performClick();

        verify(mOpenGridTabSwitcherHandler).onResult(HubShowReason.TOOLBAR_BUTTON);
        assertEquals(1, mUserActionTester.getActionCount("Android.BottomBar.TabSwitcher"));
    }

    @Test
    public void testAppInstalledDelegateObservesTopResumedActivity() {
        // ToolbarManager gives the delegate its dispatcher, and destroys the delegate.
        ArgumentCaptor<WebappRegistryAppInstalledDelegate> delegateCaptor =
                ArgumentCaptor.forClass(WebappRegistryAppInstalledDelegate.class);
        verify(mActivityLifecycleDispatcher).register(delegateCaptor.capture());
        mToolbarManager.destroy();
        verify(mActivityLifecycleDispatcher).unregister(delegateCaptor.getValue());
    }
}
