// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.handoff.HandoffUtils.HANDOFF_SDK_VERSION;

import android.app.Activity;
import android.app.Fragment;
import android.content.ComponentName;
import android.content.Intent;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.PersistableBundle;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;

import androidx.annotation.CallSuper;
import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.DeviceInfo;
import org.chromium.base.TraceEvent;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityUtils;
import org.chromium.chrome.browser.ChromeActionModeHandler;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.WebSearchDelegate;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinatorProvider;
import org.chromium.chrome.browser.automotivetoolbar.AutomotiveBackButtonToolbarCoordinator;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.BookmarkAllTabsHandler;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BottomControlsLayer;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanel;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanelManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulatorFactory;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager.ContextualSearchTabPromotionDelegate;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManagerSupplier;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchObserver;
import org.chromium.chrome.browser.crash.ChromePureJavaExceptionReporter;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.desktop_site.DesktopSiteUtils;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.download.DownloadMetrics.OpenWithExternalAppsSource;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.enterprise.net.EnterpriseProxySigninDelegate;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.findinpage.FindToolbarManager;
import org.chromium.chrome.browser.findinpage.FindToolbarObserver;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeEntryMethod;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeExitReason;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.handoff.HandoffController;
import org.chromium.chrome.browser.host_zoom.HostZoomListenerFactory;
import org.chromium.chrome.browser.hub.HubManager;
import org.chromium.chrome.browser.image_descriptions.ImageDescriptionsController;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthController;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthControllerImpl;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthCoordinatorFactory;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthManager;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.InflationObserver;
import org.chromium.chrome.browser.lifecycle.NativeInitObserver;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.chrome.browser.media.TabSharingToolbarUiCoordinator;
import org.chromium.chrome.browser.merchant_viewer.MerchantTrustMetrics;
import org.chromium.chrome.browser.merchant_viewer.MerchantTrustSignalsCoordinator;
import org.chromium.chrome.browser.messages.ChromeMessageAutodismissDurationProvider;
import org.chromium.chrome.browser.messages.ChromeMessageQueueMediator;
import org.chromium.chrome.browser.messages.MessageContainerCoordinator;
import org.chromium.chrome.browser.messages.MessageContainerObserver;
import org.chromium.chrome.browser.messages.MessagesResourceMapperInitializer;
import org.chromium.chrome.browser.metrics.UmaSessionStats;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.edge_to_edge.TopInsetCoordinator;
import org.chromium.chrome.browser.omnibox.OmniboxChipManager;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionHandler;
import org.chromium.chrome.browser.open_in_app.OpenInAppEntryPoint;
import org.chromium.chrome.browser.open_in_app.OpenInAppMenuItemProvider;
import org.chromium.chrome.browser.overlay_panel.PanelState;
import org.chromium.chrome.browser.paint_preview.DemoPaintPreview;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerLauncher;
import org.chromium.chrome.browser.pdf.PdfPage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.quick_delete.QuickDeleteController;
import org.chromium.chrome.browser.quick_delete.QuickDeleteDelegateImpl;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.readaloud.ReadAloudControllerSupplier;
import org.chromium.chrome.browser.reader_mode.ReaderModeBottomSheetManager;
import org.chromium.chrome.browser.reader_mode.ReaderModeIphController;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsFeatureHelper;
import org.chromium.chrome.browser.searchwidget.SearchActivityUtils;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.share.qrcode.QrCodeDialog;
import org.chromium.chrome.browser.share.scroll_capture.ScrollCaptureManager;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.WebSigninRedirectCoordinator;
import org.chromium.chrome.browser.signin.WebSigninRedirectCoordinatorSupplier;
import org.chromium.chrome.browser.signin.services.WebSigninTrackerBridge;
import org.chromium.chrome.browser.tab.AccessibilityVisibilityHandler;
import org.chromium.chrome.browser.tab.AutofillSessionLifetimeController;
import org.chromium.chrome.browser.tab.CurrentTabObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabObscuringHandlerSupplier;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabSwitcher;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabstrip.StripVisibilityState;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.theme.AdjustedTopUiThemeColorProvider;
import org.chromium.chrome.browser.theme.BottomUiThemeColorProvider;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ToolbarIntentMetadata;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarBehavior;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator.VisibilityDelegate;
import org.chromium.chrome.browser.toolbar.top.ToolbarActionModeCallback;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.ui.actions.ActionId;
import org.chromium.chrome.browser.ui.actions.ActionRegistry;
import org.chromium.chrome.browser.ui.activity_recreation.ActivityRecreationController;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBlocker;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinatorFactory;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.appmenu.AppMenuObserver;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.desktop_windowing.TopControlsLockCoordinator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerCreator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.MissingNavbarInsetsReason;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.edge_to_edge.TransitiveTopInsetProvider;
import org.chromium.chrome.browser.ui.interaction.ElementIdentifiers;
import org.chromium.chrome.browser.ui.lens.LensOverlayCoordinator;
import org.chromium.chrome.browser.ui.lens.LensOverlayInvocationSource;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier.SupplierFlow;
import org.chromium.chrome.browser.ui.signin.account_picker.ExtensionsSigninDelegate;
import org.chromium.chrome.browser.ui.signin.account_picker.WebSigninAccountPickerDelegate;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.browser.ui.system.StatusBarColorController.StatusBarColorProvider;
import org.chromium.components.browser_ui.accessibility.PageZoomBarCoordinator;
import org.chromium.components.browser_ui.accessibility.PageZoomBarCoordinatorDelegate;
import org.chromium.components.browser_ui.accessibility.PageZoomManager;
import org.chromium.components.browser_ui.accessibility.PageZoomManagerDelegate;
import org.chromium.components.browser_ui.accessibility.ZoomEventsObserver;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiControllerImpl;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetUtils;
import org.chromium.components.browser_ui.bottomsheet.ExpandedSheetHelper;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager.AppHeaderObserver;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncherSupplier;
import org.chromium.components.browser_ui.util.ComposedBrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessageContainer;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.messages.MessagesFactory;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsAccessibility;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.edge_to_edge.SystemBarColorHelper;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.interaction.TrackedElementViews;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogManagerObserver;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.Toast;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.Collections;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * The root UI coordinator. This class will eventually be responsible for inflating and managing
 * lifecycle of the main UI components.
 *
 * <p>The specific things this component will manage and how it will hook into Chrome*Activity are
 * still being discussed See https://crbug.com/40613711.
 */
@NullMarked
public class RootUiCoordinator
        implements DestroyObserver,
                InflationObserver,
                NativeInitObserver,
                MenuOrKeyboardActionController.MenuOrKeyboardActionHandler,
                AppMenuBlocker,
                ContextualSearchTabPromotionDelegate,
                WindowFocusChangedObserver {
    private static final String TAG = "RootUiCoordinator";
    protected final NonNullObservableSupplier<TabObscuringHandler> mTabObscuringHandlerSupplier;

    private final SettableMonotonicObservableSupplier<DeviceLockActivityLauncher>
            mDeviceLockActivityLauncherSupplier = ObservableSuppliers.createMonotonic();

    protected final SettableMonotonicObservableSupplier<ContextualSearchManager>
            mContextualSearchManagerSupplier = ObservableSuppliers.createMonotonic();

    private final SettableMonotonicObservableSupplier<BottomSheetSigninAndHistorySyncCoordinator>
            mWebSigninAndHistorySyncCoordinatorSupplier = ObservableSuppliers.createMonotonic();

    private final SettableMonotonicObservableSupplier<WebSigninRedirectCoordinator>
            mWebSigninRedirectCoordinatorSupplier = ObservableSuppliers.createMonotonic();

    private final SettableMonotonicObservableSupplier<BottomSheetSigninAndHistorySyncCoordinator>
            mExtensionsSigninAndHistorySyncCoordinatorSupplier =
                    ObservableSuppliers.createMonotonic();

    private final SettableMonotonicObservableSupplier<BottomSheetSigninAndHistorySyncCoordinator>
            mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier =
                    ObservableSuppliers.createMonotonic();

    protected final SettableMonotonicObservableSupplier<ReadAloudController>
            mReadAloudControllerSupplier = ObservableSuppliers.createMonotonic();

    protected AppCompatActivity mActivity;
    protected @MonotonicNonNull AppMenuCoordinator mAppMenuCoordinator;
    private final MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    protected final ActivityWindowAndroid mWindowAndroid;
    protected final ActivityResultTracker mActivityResultTracker;
    protected final MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    protected final OneshotSupplier<ChromeAndroidTask> mChromeAndroidTaskSupplier;

    protected final ActivityTabProvider mActivityTabProvider;
    protected MonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier;

    protected final LazyOneshotSupplier<FindToolbarManager> mFindToolbarManagerSupplier;
    private @Nullable FindToolbarObserver mFindToolbarObserver;

    private @Nullable OverlayPanelManager mOverlayPanelManager;
    private @Nullable Callback<Integer> mPanelStateCallback;

    protected OneshotSupplier<LayoutStateProvider> mLayoutStateProviderOneShotSupplier;
    protected @Nullable LayoutStateProvider mLayoutStateProvider;
    private @Nullable LayoutStateObserver mLayoutStateObserver;

    /**
     * A controller which is used to show an Incognito re-auth dialog when the feature is available.
     */
    private @Nullable IncognitoReauthController mIncognitoReauthController;

    /**
     * An {@link OneshotSupplierImpl} of the {@link IncognitoReauthController} that can be used by
     * clients to check to see if a re-auth is being shown or not.
     */
    private final OneshotSupplierImpl<IncognitoReauthController>
            mIncognitoReauthControllerOneshotSupplier = new OneshotSupplierImpl<>();

    /** The color of the top UI (i.e. status bar or top positioned toolbar). */
    private TopUiThemeColorProvider mTopUiThemeColorProvider;

    /**
     * An adjusted version of {@link TopUiThemeColorProvider} that correctly handles theme colors
     * for new tab page customization. A subset of toolbar controls use this provider instead of
     * {@link mTopUiThemeColorProvider}.
     */
    private @Nullable AdjustedTopUiThemeColorProvider mAdjustedTopUiThemeColorProvider;

    /** The color of the bottom UI (i.e. bottom positioned toolbar or any other bottom bars). */
    private BottomUiThemeColorProvider mBottomUiThemeColorProvider;

    /**
     * A wrapper around {@link TopUiThemeColorProvider} and {@link BottomUiThemeColorProvider} that
     * is used to provide theme colors for the toolbar depending on its position.
     */
    private ToolbarThemeColorProvider mToolbarThemeColorProvider;

    /**
     * The same as {@link mToolbarThemeColorProvider} but uses the {@link
     * mAdjustedTopUiThemeColorProvider} to handle new tab page customization.
     */
    private @Nullable ToolbarThemeColorProvider mAdjustedToolbarThemeColorProvider;

    protected IncognitoStateProvider mIncognitoStateProvider;

    private final @Nullable Callback<Boolean> mOnOmniboxFocusChangedListener;
    protected @Nullable ToolbarManager mToolbarManager;
    private @Nullable ModalDialogManagerObserver mModalDialogManagerObserver;

    private @Nullable BottomSheetManager mBottomSheetManager;
    private @Nullable AdaptiveUiControllerImpl mAdaptiveUiController;
    private final SettableMonotonicObservableSupplier<ManagedBottomSheetController>
            mBottomSheetControllerSupplier = ObservableSuppliers.createMonotonic();
    private final ToolbarActionModeCallback mActionModeControllerCallback;
    private final SettableNonNullObservableSupplier<Boolean> mOmniboxFocusStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<MerchantTrustSignalsCoordinator>
            mMerchantTrustSignalsCoordinatorSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<ScrimManager> mScrimManagerSupplier =
            ObservableSuppliers.createMonotonic();
    protected final MonotonicObservableSupplier<Profile> mProfileSupplier;
    protected final NullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    protected final MonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier;
    private final OneshotSupplierImpl<AppMenuCoordinator> mAppMenuSupplier;
    private @Nullable BottomSheetObserver mBottomSheetObserver;
    protected final CallbackController mCallbackController;
    protected final BrowserControlsManager mBrowserControlsManager;
    private @Nullable ChromeActionModeHandler mChromeActionModeHandler;
    private BrowserControlsStateProvider.@Nullable Observer mBrowserControlsObserver;
    protected final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    protected final OneshotSupplier<TabSwitcher> mTabSwitcherSupplier;
    protected final OneshotSupplier<TabSwitcher> mIncognitoTabSwitcherSupplier;
    protected @Nullable ManagedMessageDispatcher mMessageDispatcher;
    protected @Nullable MessageContainerCoordinator mMessageContainerCoordinator;
    private @Nullable MessageContainerObserver mMessageContainerObserver;
    private @Nullable ChromeMessageQueueMediator mMessageQueueMediator;
    private @Nullable LayoutManagerImpl mLayoutManager;
    protected OneshotSupplier<ToolbarIntentMetadata> mIntentMetadataOneshotSupplier;
    protected OneshotSupplierImpl<Boolean> mPromoShownOneshotSupplier = new OneshotSupplierImpl<>();
    private VoiceRecognitionHandler.@Nullable Observer mMicStateObserver;
    private @Nullable MediaCaptureOverlayController mCaptureController;
    private @Nullable ViewGroup mCoordinatorView;
    private @Nullable ScrollCaptureManager mScrollCaptureManager;
    private @Nullable HandoffController mHandoffController;
    protected final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    protected final MonotonicObservableSupplier<LayoutManagerImpl> mLayoutManagerImplSupplier;
    protected final NullableObservableSupplier<@StripVisibilityState Integer>
            mTabStripVisibilitySupplier;
    protected final SettableMonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier =
            ObservableSuppliers.createMonotonic();
    protected final NonNullObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final AppMenuBlocker mAppMenuBlocker;
    private final BooleanSupplier mSupportsAppMenuSupplier;
    protected final MonotonicObservableSupplier<TabCreatorManager> mTabCreatorManagerSupplier;
    protected final FullscreenManager mFullscreenManager;
    protected final MonotonicObservableSupplier<CompositorViewHolder> mCompositorViewHolderSupplier;
    protected StatusBarColorController mStatusBarColorController;
    protected final MonotonicObservableSupplier<SnackbarManager> mSnackbarManagerSupplier;
    protected final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier;
    protected @Nullable Destroyable mEdgeToEdgeBottomChin;
    protected @Nullable Destroyable mEdgeToEdgeTopScalp;
    protected final @ActivityType int mActivityType;
    protected final Supplier<Boolean> mIsInOverviewModeSupplier;
    private final AppMenuDelegate mAppMenuDelegate;
    protected final Supplier<@Nullable TabContentManager> mTabContentManagerSupplier;
    private final IntentRequestTracker mIntentRequestTracker;
    private final boolean mInitializeUiWithIncognitoColors;
    protected final SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
            mEphemeralTabCoordinatorSupplier;
    protected final BackPressManager mBackPressManager;
    private final boolean mIsIncognitoReauthPendingOnRestore;
    protected final ExpandedSheetHelper mExpandedBottomSheetHelper;
    protected @Nullable EdgeToEdgeControllerCreator mEdgeToEdgeControllerCreator;
    protected final BottomControlsStacker mBottomControlsStacker;
    protected final TopControlsStacker mTopControlsStacker;
    protected final @Nullable TopControlsLockCoordinator mTopControlsLockCoordinator;
    protected final NonNullObservableSupplier<Integer> mOverviewColorSupplier;
    private @Nullable ContextualSearchObserver mReadAloudContextualSearchObserver;
    private PageZoomBarCoordinator mPageZoomBarCoordinator;
    private @Nullable CurrentTabObserver mReaderModeTabObserver;
    private @Nullable ReaderModeBottomSheetManager mReaderModeBottomSheetManager;
    private @Nullable AppMenuObserver mAppMenuObserver;
    private @Nullable LinkHoverStatusBarCoordinator mLinkHoverStatusBarCoordinator;
    private @Nullable TabSharingToolbarUiCoordinator mTabSharingToolbarUiCoordinator;
    private @Nullable BookmarkAllTabsHandler mBookmarkAllTabsHandler;

    private final OneshotSupplierImpl<ToolbarManager> mToolbarManagerOneshotSupplier =
            new OneshotSupplierImpl<>();
    private ActivityRecreationController mActivityRecreationController;
    private @Nullable RestoreTabsFeatureHelper mRestoreTabsFeatureHelper;
    protected @Nullable EdgeToEdgeController mEdgeToEdgeController;
    private @Nullable ComposedBrowserControlsVisibilityDelegate
            mAppBrowserControlsVisibilityDelegate;
    protected final EdgeToEdgeManager mEdgeToEdgeManager;
    private @Nullable AutomotiveBackButtonToolbarCoordinator
            mAutomotiveBackButtonToolbarCoordinator;
    protected @Nullable AdaptiveToolbarUiCoordinator mAdaptiveToolbarUiCoordinator;
    protected final NonNullObservableSupplier<Boolean> mXrSpaceModeObservableSupplier;
    private final boolean mIsTablet;
    private final TopInsetProvider mTopInsetProvider;
    protected @Nullable TopInsetCoordinator mTopInsetCoordinator;
    private @Nullable ToolbarControlContainer mToolbarContainer;
    private @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private final @Nullable ExclusiveAccessManager mExclusiveAccessManager;
    private final PageZoomManager mPageZoomManager;
    private @Nullable AppHeaderObserver mAppHeaderObserver;
    protected final SettableMonotonicObservableSupplier<ReaderModeIphController>
            mReaderModeIphControllerSupplier = ObservableSuppliers.createMonotonic();
    protected @Nullable OpenInAppEntryPoint mOpenInAppEntryPoint;
    protected @Nullable OmniboxChipManager mOmniboxChipManager;
    protected @Nullable ActionRegistry mActionRegistry;
    protected @Nullable BottomBarHostManager mBottomBarHostManager;
    private @Nullable AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    private @Nullable EdgeToEdgePadAdjuster mBottomSheetEdgeToEdgePadAdjuster;

    /**
     * Create a new {@link RootUiCoordinator} for the given activity.
     *
     * @param activity The activity whose UI the coordinator is responsible for.
     * @param onOmniboxFocusChangedListener callback to invoke when Omnibox focus changes.
     * @param shareDelegateSupplier Supplies the {@link ShareDelegate}.
     * @param tabProvider The {@link ActivityTabProvider} to get current tab of the activity.
     * @param profileSupplier Supplier of the currently applicable profile.
     * @param bookmarkModelSupplier Supplier of the bookmark bridge for the current profile.
     * @param tabBookmarkerSupplier Supplier of {@link TabBookmarker} for bookmarking a given tab.
     * @param tabModelSelectorSupplier Supplies the {@link TabModelSelector}.
     * @param tabSwitcherSupplier Supplier of the {@link TabSwitcher}.
     * @param incognitoTabSwitcherSupplier Supplier of the incognito {@link TabSwitcher}.
     * @param intentMetadataOneshotSupplier Supplier with information about the launching intent.
     * @param layoutStateProviderOneshotSupplier Supplier of the {@link LayoutStateProvider}.
     * @param browserControlsManager Manages the browser controls.
     * @param windowAndroid The current {@link WindowAndroid}.
     * @param activityResultTracker Tracker dispatching activity result callbacks.
     * @param chromeAndroidTaskSupplier Supplies an {@link ChromeAndroidTask}.
     * @param activityLifecycleDispatcher Allows observation of the activity lifecycle.
     * @param multiWindowModeStateDispatcher Allows observation of the multi-window mode state.
     * @param layoutManagerSupplier Supplies the {@link LayoutManager}.
     * @param menuOrKeyboardActionController Controls the menu or keyboard action controller.
     * @param activityThemeColorSupplier Supplies the activity color theme.
     * @param modalDialogManagerSupplier Supplies the {@link ModalDialogManager}.
     * @param appMenuBlocker Controls the app menu blocking.
     * @param supportsAppMenuSupplier Supplies the support state for the app menu.
     * @param tabCreatorManagerSupplier Supplies the {@link TabCreatorManager}.
     * @param fullscreenManager Manages the fullscreen state.
     * @param compositorViewHolderSupplier Supplies the {@link CompositorViewHolder}.
     * @param tabContentManagerSupplier Supplier of the manager providing tab thumbnail snapshots.
     * @param snackbarManagerSupplier Supplies the {@link SnackbarManager}.
     * @param edgeToEdgeControllerSupplier Supplies an {@link EdgeToEdgeController}.
     * @param topInsetProvider The {@link TopInsetProvider} instance.
     * @param activityType The {@link ActivityType} for the activity.
     * @param isInOverviewModeSupplier Supplies whether the app is in overview mode.
     * @param appMenuDelegate The app menu delegate.
     * @param statusBarColorProvider Provides the status bar color.
     * @param intentRequestTracker Tracks intent requests.
     * @param ephemeralTabCoordinatorSupplier Supplies the {@link EphemeralTabCoordinator}.
     * @param initializeUiWithIncognitoColors Whether to initialize the UI with incognito colors.
     * @param backPressManager The {@link BackPressManager} handling back press.
     * @param savedInstanceState The saved bundle for the last recorded state.
     * @param persistentState The persisted bundle for the last recorded state.
     * @param overviewColorSupplier Notifies when the overview color changes.
     * @param edgeToEdgeManager Manages core edge-to-edge state and logic.
     * @param xrSpaceModeObservableSupplier Supplies current XR space mode status. True for XR full
     *     space mode, false otherwise.
     * @param desktopWindowStateManager Tracks whether in desktop windowing mode
     * @param bottomBarHostManager Manager hosting and sizing the bottom bar container.
     */
    public RootUiCoordinator(
            AppCompatActivity activity,
            @Nullable Callback<Boolean> onOmniboxFocusChangedListener,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            ActivityTabProvider tabProvider,
            MonotonicObservableSupplier<Profile> profileSupplier,
            NullableObservableSupplier<BookmarkModel> bookmarkModelSupplier,
            MonotonicObservableSupplier<TabBookmarker> tabBookmarkerSupplier,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            OneshotSupplier<TabSwitcher> tabSwitcherSupplier,
            OneshotSupplier<TabSwitcher> incognitoTabSwitcherSupplier,
            OneshotSupplier<ToolbarIntentMetadata> intentMetadataOneshotSupplier,
            OneshotSupplier<LayoutStateProvider> layoutStateProviderOneshotSupplier,
            BrowserControlsManager browserControlsManager,
            ActivityWindowAndroid windowAndroid,
            ActivityResultTracker activityResultTracker,
            OneshotSupplier<ChromeAndroidTask> chromeAndroidTaskSupplier,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            MultiWindowModeStateDispatcher multiWindowModeStateDispatcher,
            MonotonicObservableSupplier<LayoutManagerImpl> layoutManagerSupplier,
            MenuOrKeyboardActionController menuOrKeyboardActionController,
            Supplier<Integer> activityThemeColorSupplier,
            NonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            AppMenuBlocker appMenuBlocker,
            BooleanSupplier supportsAppMenuSupplier,
            MonotonicObservableSupplier<TabCreatorManager> tabCreatorManagerSupplier,
            FullscreenManager fullscreenManager,
            MonotonicObservableSupplier<CompositorViewHolder> compositorViewHolderSupplier,
            Supplier<@Nullable TabContentManager> tabContentManagerSupplier,
            MonotonicObservableSupplier<SnackbarManager> snackbarManagerSupplier,
            SettableMonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier,
            TopInsetProvider topInsetProvider,
            @ActivityType int activityType,
            Supplier<Boolean> isInOverviewModeSupplier,
            AppMenuDelegate appMenuDelegate,
            StatusBarColorProvider statusBarColorProvider,
            IntentRequestTracker intentRequestTracker,
            SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
                    ephemeralTabCoordinatorSupplier,
            boolean initializeUiWithIncognitoColors,
            BackPressManager backPressManager,
            @Nullable Bundle savedInstanceState,
            @Nullable PersistableBundle persistentState,
            NonNullObservableSupplier<Integer> overviewColorSupplier,
            EdgeToEdgeManager edgeToEdgeManager,
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            @Nullable BottomBarHostManager bottomBarHostManager) {
        mCallbackController = new CallbackController();
        mActivity = activity;
        mWindowAndroid = windowAndroid;
        mActivityResultTracker = activityResultTracker;
        mChromeAndroidTaskSupplier = chromeAndroidTaskSupplier;
        mEphemeralTabCoordinatorSupplier = ephemeralTabCoordinatorSupplier;
        mOnOmniboxFocusChangedListener = onOmniboxFocusChangedListener;
        mBrowserControlsManager = browserControlsManager;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mMultiWindowModeStateDispatcher = multiWindowModeStateDispatcher;
        mAppMenuBlocker = appMenuBlocker;
        mSupportsAppMenuSupplier = supportsAppMenuSupplier;
        mTabCreatorManagerSupplier = tabCreatorManagerSupplier;
        mFullscreenManager = fullscreenManager;
        mCompositorViewHolderSupplier = compositorViewHolderSupplier;
        mTabContentManagerSupplier = tabContentManagerSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
        mTopInsetProvider = topInsetProvider;
        mActivityType = activityType;
        mIsInOverviewModeSupplier = isInOverviewModeSupplier;
        mAppMenuDelegate = appMenuDelegate;
        mIntentRequestTracker = intentRequestTracker;
        mInitializeUiWithIncognitoColors = initializeUiWithIncognitoColors;
        mBackPressManager = backPressManager;
        mMenuOrKeyboardActionController = menuOrKeyboardActionController;
        mActivityTabProvider = tabProvider;
        mLayoutManagerImplSupplier = layoutManagerSupplier;
        mShareDelegateSupplier = shareDelegateSupplier;
        mProfileSupplier = profileSupplier;
        mBookmarkModelSupplier = bookmarkModelSupplier;
        mTabBookmarkerSupplier = tabBookmarkerSupplier;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mLayoutStateProviderOneShotSupplier = layoutStateProviderOneshotSupplier;
        mTabSwitcherSupplier = tabSwitcherSupplier;
        mIncognitoTabSwitcherSupplier = incognitoTabSwitcherSupplier;
        mIntentMetadataOneshotSupplier = intentMetadataOneshotSupplier;
        mOverviewColorSupplier = overviewColorSupplier;
        mEdgeToEdgeManager = edgeToEdgeManager;
        mXrSpaceModeObservableSupplier = xrSpaceModeObservableSupplier;
        mDesktopWindowStateManager = desktopWindowStateManager;
        mBottomBarHostManager = bottomBarHostManager;
        mAppMenuSupplier = new OneshotSupplierImpl<>();
        mIsTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity);
        mActionModeControllerCallback = new ToolbarActionModeCallback();
        mTabStripVisibilitySupplier =
                mLayoutManagerImplSupplier.createTransitiveNullable(
                        layoutManagerImpl -> {
                            StripLayoutHelperManager stripLayoutHelperManager =
                                    layoutManagerImpl.getStripLayoutHelperManager();
                            return stripLayoutHelperManager != null
                                    ? stripLayoutHelperManager.getStripVisibilityStateSupplier()
                                    : null;
                        });
        mTabObscuringHandlerSupplier = ObservableSuppliers.createNonNull(new TabObscuringHandler());
        mFindToolbarManagerSupplier =
                LazyOneshotSupplier.fromSupplier(this::createFindToolbarManager);

        setupUnownedUserDataSuppliers();
        mActivityLifecycleDispatcher.register(this);

        boolean savedIncognitoReauthPending =
                savedInstanceState != null
                        && savedInstanceState.getBoolean(
                                IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING,
                                false);
        boolean persistedIncognitoReauthPending =
                persistentState != null
                        && persistentState.getBoolean(
                                IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING,
                                false);
        mIsIncognitoReauthPendingOnRestore =
                savedIncognitoReauthPending || persistedIncognitoReauthPending;

        mMenuOrKeyboardActionController.registerMenuOrKeyboardActionHandler(this);

        mBookmarkAllTabsHandler =
                new BookmarkAllTabsHandler(
                        mTabModelSelectorSupplier, mSnackbarManagerSupplier, mWindowAndroid);
        mMenuOrKeyboardActionController.registerMenuOrKeyboardActionHandler(
                mBookmarkAllTabsHandler);

        // This little bit of arithmetic is necessary because of Java doesn't like accepting
        // Supplier<BaseImpl> where Supplier<Base> is expected. We should remove the need for
        // LayoutManagerImpl in this class so we can simply use Supplier<LayoutManager>.
        Callback<LayoutManagerImpl> layoutManagerSupplierCallback =
                (layoutManager) -> {
                    onLayoutManagerAvailable(layoutManager);
                    mLayoutManagerSupplier.set(layoutManager);
                };
        mLayoutManagerImplSupplier.addSyncObserverAndPostIfNonNull(layoutManagerSupplierCallback);

        mDeviceLockActivityLauncherSupplier.set(DeviceLockActivityLauncherImpl.get());
        new AccessibilityVisibilityHandler(
                mActivityLifecycleDispatcher,
                mActivityTabProvider,
                mTabObscuringHandlerSupplier.get());
        new AutofillSessionLifetimeController(
                activity, mActivityLifecycleDispatcher, mActivityTabProvider);

        mOmniboxFocusStateSupplier.set(false);

        mLayoutStateProviderOneShotSupplier.onAvailable(
                mCallbackController.makeCancelable(this::setLayoutStateProvider));

        mTopUiThemeColorProvider =
                new TopUiThemeColorProvider(
                        mActivity,
                        mActivityTabProvider.asObservable(),
                        activityThemeColorSupplier,
                        mIsTablet,
                        shouldAllowThemingInNightMode(),
                        shouldAllowBrightThemeColors(),
                        shouldAllowThemingOnTablets());
        if (NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mWindowAndroid, mIsTablet)) {
            mAdjustedTopUiThemeColorProvider =
                    new AdjustedTopUiThemeColorProvider(
                            mActivity,
                            mActivityTabProvider.asObservable(),
                            activityThemeColorSupplier,
                            mIsTablet,
                            shouldAllowThemingInNightMode(),
                            shouldAllowBrightThemeColors(),
                            shouldAllowThemingOnTablets());
        }

        mStatusBarColorController =
                new StatusBarColorController(
                        mActivity,
                        DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity),
                        statusBarColorProvider,
                        mLayoutManagerSupplier,
                        mActivityLifecycleDispatcher,
                        mActivityTabProvider,
                        mTopUiThemeColorProvider,
                        edgeToEdgeManager.getEdgeToEdgeSystemBarColorHelper(),
                        mDesktopWindowStateManager,
                        mOverviewColorSupplier,
                        mBrowserControlsManager,
                        mEdgeToEdgeControllerSupplier);
        mPageZoomManager =
                new PageZoomManager(
                        new PageZoomManagerDelegate() {
                            @Override
                            public @Nullable WebContents getWebContents() {
                                if (mActivityTabProvider.get() == null) {
                                    return null;
                                }
                                return mActivityTabProvider.get().getWebContents();
                            }

                            @Override
                            public BrowserContextHandle getBrowserContextHandle() {
                                Profile profile = mProfileSupplier.get();
                                assumeNonNull(profile);
                                return profile.getOriginalProfile();
                            }

                            @Override
                            public void addZoomEventsObserver(ZoomEventsObserver observer) {
                                Profile profile = mProfileSupplier.get();
                                assumeNonNull(profile);
                                HostZoomListenerFactory.getForProfile(profile.getOriginalProfile())
                                        .addObserver(observer);
                            }

                            @Override
                            public void removeZoomEventsObserver(ZoomEventsObserver observer) {
                                // HostZoomListenerFactory stores each HostZoomListener object in a
                                // ProfileKeyedMap. When the profile is destroyed, each
                                // HostZoomFactory will be destroyed, removing all observers stored.
                                Profile profile = mProfileSupplier.get();
                                if (profile != null) {
                                    HostZoomListenerFactory.getForProfile(
                                                    profile.getOriginalProfile())
                                            .removeObserver(observer);
                                }
                            }

                            @Override
                            public void enterImmersiveMode() {
                                toggleImmersiveMode(/* fromMenu= */ true);
                            }

                            @Override
                            public boolean isCurrentTabNull() {
                                return mActivityTabProvider.get() == null;
                            }

                            @Override
                            public boolean isPageZoomSupported() {
                                Tab tab = mActivityTabProvider.get();
                                if (tab == null || tab.isNativePage()) {
                                    return false;
                                }
                                return true;
                            }

                            @Override
                            public boolean canShowPopupWindow() {
                                if (ApplicationStatus.getLastTrackedFocusedActivity()
                                        != mActivity) {
                                    return false;
                                }
                                // The zoom indicator popup is only for web pages with zoomable
                                // content. Native pages (such as SettingsPage) render native
                                // Android UI and shouldn't display a zoom indicator popup.
                                Tab tab = mActivityTabProvider.get();
                                if (tab == null || tab.isNativePage()) {
                                    return false;
                                }
                                return mAppMenuCoordinator == null
                                        || !mAppMenuCoordinator
                                                .getAppMenuHandler()
                                                .isAppMenuShowing();
                            }

                            @Override
                            public void notifyPageZoomUsed() {
                                Profile profile = mProfileSupplier.get();
                                if (profile != null) {
                                    TrackerFactory.getTrackerForProfile(
                                                    profile.getOriginalProfile())
                                            .notifyEvent(EventConstants.PAGE_ZOOM_OPENED);
                                }
                            }
                        });

        mPageZoomBarCoordinator =
                new PageZoomBarCoordinator(
                        new PageZoomBarCoordinatorDelegate() {
                            @Override
                            public View getZoomControlView() {
                                ViewStub viewStub =
                                        mActivity.findViewById(R.id.page_zoom_container);
                                return viewStub.inflate();
                            }

                            @Override
                            public boolean isSheetActingAsBrowserControls() {
                                BottomSheetController controller =
                                        mBottomSheetControllerSupplier.get();
                                return controller != null
                                        && BottomSheetUtils.isContentActingAsBrowserControls(
                                                controller, isBottomSheetAsBrowserControlsEnabled())
                                        && controller.isFullWidth();
                            }
                        },
                        mPageZoomManager,
                        getBottomSheetControllerSupplier());

        mExclusiveAccessManager =
                new ExclusiveAccessManager(mFullscreenManager, mDesktopWindowStateManager);
        mBackPressManager.addHandler(
                new ExclusiveAccessManagerBackPressHandler(mExclusiveAccessManager),
                BackPressHandler.Type.FULLSCREEN);
        // Fullscreen manager state, not actual window state, has to be recreated as soon after
        // RootUiCoordinator creations as possible. It is needed to keep renderer in the
        // fullscreen state if recreation was caused by the window move to another display
        // during full screen to another screen call
        mExclusiveAccessManager.setFullscreenPendingState(savedInstanceState);

        mActivityRecreationController =
                new ActivityRecreationController(
                        mToolbarManagerOneshotSupplier,
                        mLayoutManagerSupplier,
                        mActivityTabProvider,
                        new Handler(),
                        mExclusiveAccessManager,
                        this::getSidePanelContentView);

        mExpandedBottomSheetHelper =
                new ExpandedSheetHelperImpl(
                        mModalDialogManagerSupplier.get(), mTabObscuringHandlerSupplier.get());
        mBottomControlsStacker =
                new BottomControlsStacker(mBrowserControlsManager, mActivity, mWindowAndroid);
        mTopControlsStacker =
                new TopControlsStacker(
                        mBrowserControlsManager,
                        getAppBrowserControlsVisibilityDelegate(),
                        mActivity,
                        mWindowAndroid);
        mIncognitoStateProvider = new IncognitoStateProvider();
        mBottomUiThemeColorProvider =
                new BottomUiThemeColorProvider(
                        mTopUiThemeColorProvider,
                        mBrowserControlsManager,
                        mBottomControlsStacker,
                        mIncognitoStateProvider,
                        mActivity);

        mToolbarThemeColorProvider =
                new ToolbarThemeColorProvider(
                        mActivity,
                        mTopUiThemeColorProvider,
                        mBottomUiThemeColorProvider,
                        mBrowserControlsManager);

        if (mAdjustedTopUiThemeColorProvider != null) {
            mAdjustedToolbarThemeColorProvider =
                    new ToolbarThemeColorProvider(
                            mActivity,
                            mAdjustedTopUiThemeColorProvider,
                            mBottomUiThemeColorProvider,
                            mBrowserControlsManager);
        }

        if (BrowserControlsUtils.doSyncMinHeightWithTotalHeightV2(mActivity)) {
            mTopControlsLockCoordinator =
                    new TopControlsLockCoordinator(
                            mActivity,
                            mTopControlsStacker,
                            mTabStripVisibilitySupplier,
                            mDesktopWindowStateManager);
        } else {
            mTopControlsLockCoordinator = null;
        }
    }

    /** Returns the {@link OneshotSupplier} for the {@link ToolbarManager}. */
    public OneshotSupplier<ToolbarManager> getToolbarManagerSupplier() {
        return mToolbarManagerOneshotSupplier;
    }

    public StatusBarColorController getStatusBarColorController() {
        return mStatusBarColorController;
    }

    // TODO(jinsukkim): remove this in favor of wiring it directly.
    /** Returns the {@link ThemeColorProvider} for top UI. */
    public TopUiThemeColorProvider getTopUiThemeColorProvider() {
        return mTopUiThemeColorProvider;
    }

    public ToolbarThemeColorProvider getToolbarThemeColorProvider() {
        return mToolbarThemeColorProvider;
    }

    /**
     * Returns the {@link DesktopWindowStateManager} instance associated with the current activity.
     */
    public @Nullable DesktopWindowStateManager getDesktopWindowStateManager() {
        return mDesktopWindowStateManager;
    }

    public void onAttachFragment(Fragment fragment) {
        if (fragment instanceof QrCodeDialog qrCodeDialog) {
            qrCodeDialog.setWindowAndroid(mWindowAndroid);
        }
    }

    /**
     * Toggles the Glic UI.
     *
     * @param preventClose whether to prevent closing the Glic UI if it's already open.
     * @return whether the UI was successfully toggled.
     */
    public boolean toggleGlic(boolean preventClose) {
        return toggleGlic(preventClose, GlicInvocationSource.UNSUPPORTED);
    }

    /**
     * Toggles the Glic UI.
     *
     * @param preventClose whether to prevent closing the Glic UI if it's already open.
     * @param invocationSource How the UI was triggered.
     * @return whether the UI was successfully toggled.
     */
    public boolean toggleGlic(boolean preventClose, @GlicInvocationSource int invocationSource) {
        return false;
    }

    @Override
    @SuppressWarnings("NullAway")
    public void onDestroy() {
        // TODO(meiliang): Understand why we need to set most of the class member instances to null
        //  other than the mActivity. If the nulling calls are not necessary, we can remove them.
        mCallbackController.destroy();
        mMenuOrKeyboardActionController.unregisterMenuOrKeyboardActionHandler(this);
        if (mBookmarkAllTabsHandler != null) {
            mMenuOrKeyboardActionController.unregisterMenuOrKeyboardActionHandler(
                    mBookmarkAllTabsHandler);
            mBookmarkAllTabsHandler = null;
        }

        destroyUnownedUserDataSuppliers();
        mActivityLifecycleDispatcher.unregister(this);

        if (mChromeActionModeHandler != null) {
            mChromeActionModeHandler.destroy();
            mChromeActionModeHandler = null;
        }

        if (mExclusiveAccessManager != null) {
            mExclusiveAccessManager.destroy();
        }

        if (mMessageDispatcher != null) {
            mMessageDispatcher.dismissAllMessages(DismissReason.ACTIVITY_DESTROYED);
            MessagesFactory.detachMessageDispatcher(mMessageDispatcher);
            mMessageDispatcher = null;
        }

        if (mMessageQueueMediator != null) {
            mMessageQueueMediator.destroy();
            mMessageQueueMediator = null;
        }

        if (mMessageContainerCoordinator != null) {
            if (mMessageContainerObserver != null) {
                mMessageContainerCoordinator.removeObserver(mMessageContainerObserver);
            }
            mMessageContainerCoordinator.destroy();
            mMessageContainerCoordinator = null;
        }

        if (mOverlayPanelManager != null && mPanelStateCallback != null) {
            mOverlayPanelManager.getPanelStateSupplier().removeObserver(mPanelStateCallback);
        }

        if (mLayoutStateProvider != null) {
            mLayoutStateProvider.removeObserver(mLayoutStateObserver);
            mLayoutStateProvider = null;
        }

        if (mToolbarManager != null) {
            if (mMicStateObserver != null && mToolbarManager.getVoiceRecognitionHandler() != null) {
                mToolbarManager.getVoiceRecognitionHandler().removeObserver(mMicStateObserver);
            }
            mToolbarManager.destroy();
            mToolbarManager = null;
        }

        if (mAdaptiveToolbarUiCoordinator != null) {
            mAdaptiveToolbarUiCoordinator.destroy();
            mAdaptiveToolbarUiCoordinator = null;
        }

        if (mAppMenuCoordinator != null) {
            mAppMenuCoordinator.unregisterAppMenuBlocker(this);
            mAppMenuCoordinator.unregisterAppMenuBlocker(mAppMenuBlocker);

            if (mAppMenuObserver != null) {
                mAppMenuCoordinator.getAppMenuHandler().removeObserver(mAppMenuObserver);
            }
            mAppMenuCoordinator.destroy();
        }

        if (mToolbarThemeColorProvider != null) {
            mToolbarThemeColorProvider.destroy();
            mToolbarThemeColorProvider = null;
        }

        if (mAdjustedToolbarThemeColorProvider != null) {
            mAdjustedToolbarThemeColorProvider.destroy();
            mAdjustedToolbarThemeColorProvider = null;
        }

        if (mTopUiThemeColorProvider != null) {
            mTopUiThemeColorProvider.destroy();
            mTopUiThemeColorProvider = null;
        }

        if (mAdjustedTopUiThemeColorProvider != null) {
            mAdjustedTopUiThemeColorProvider.destroy();
            mAdjustedTopUiThemeColorProvider = null;
        }

        if (mBottomUiThemeColorProvider != null) {
            mBottomUiThemeColorProvider.destroy();
            mBottomUiThemeColorProvider = null;
        }

        if (mIncognitoStateProvider != null) {
            mIncognitoStateProvider.destroy();
            mIncognitoStateProvider = null;
        }

        if (mFindToolbarManagerSupplier.hasValue()) {
            FindToolbarManager manager = mFindToolbarManagerSupplier.get();
            if (mFindToolbarObserver != null) {
                manager.removeObserver(mFindToolbarObserver);
                mFindToolbarObserver = null;
            }
            manager.destroy();
        }

        var modalDialogManager = mModalDialogManagerSupplier.get();
        if (mModalDialogManagerObserver != null && modalDialogManager != null) {
            modalDialogManager.removeObserver(mModalDialogManagerObserver);
        }

        EphemeralTabCoordinator ephemeralTabCoordinator = mEphemeralTabCoordinatorSupplier.get();
        if (ephemeralTabCoordinator != null) {
            ephemeralTabCoordinator.destroy();
        }

        if (mBottomSheetManager != null) mBottomSheetManager.onDestroy();

        // Closes any adaptive UI entries while the bottom sheet and dialog manager still exist.
        if (mAdaptiveUiController != null) {
            mAdaptiveUiController.destroy();
            mAdaptiveUiController = null;
        }

        ManagedBottomSheetController bottomSheetController = getBottomSheetController();
        if (bottomSheetController != null) {
            if (mBottomSheetObserver != null) {
                bottomSheetController.removeObserver(mBottomSheetObserver);
            }
            BottomSheetControllerFactory.detach(bottomSheetController);
            bottomSheetController.destroy();
        }

        ScrimManager scrimManager = mScrimManagerSupplier.get();
        if (scrimManager != null) {
            scrimManager.destroy();
        }

        if (mCaptureController != null) {
            mCaptureController.destroy();
            mCaptureController = null;
        }

        MerchantTrustSignalsCoordinator merchantTrustSignalsCoordinator =
                mMerchantTrustSignalsCoordinatorSupplier.get();
        mMerchantTrustSignalsCoordinatorSupplier.destroy();
        if (merchantTrustSignalsCoordinator != null) {
            merchantTrustSignalsCoordinator.destroy();
        }

        if (mScrollCaptureManager != null) {
            mScrollCaptureManager.destroy();
            mScrollCaptureManager = null;
        }

        if (mIncognitoReauthController != null) {
            mIncognitoReauthController.destroy();
        }

        if (mPageZoomBarCoordinator != null) {
            mPageZoomBarCoordinator.destroy();
            mPageZoomBarCoordinator = null;
        }

        if (mBrowserControlsObserver != null) {
            mBrowserControlsManager.removeObserver(mBrowserControlsObserver);
        }

        if (mActivityRecreationController != null) {
            mActivityRecreationController = null;
        }

        if (mRestoreTabsFeatureHelper != null) {
            mRestoreTabsFeatureHelper.destroy();
            mRestoreTabsFeatureHelper = null;
        }

        ReadAloudController readAloudController = mReadAloudControllerSupplier.get();
        mReadAloudControllerSupplier.destroy();
        if (readAloudController != null) {
            readAloudController.destroy();
        }

        ContextualSearchManager contextualSearchManager = mContextualSearchManagerSupplier.get();
        mContextualSearchManagerSupplier.destroy();
        if (contextualSearchManager != null) {
            contextualSearchManager.destroy();
        }

        BottomSheetSigninAndHistorySyncCoordinator webSigninAndHistorySyncCoordinator =
                mWebSigninAndHistorySyncCoordinatorSupplier.get();
        mWebSigninAndHistorySyncCoordinatorSupplier.destroy();
        if (webSigninAndHistorySyncCoordinator != null) {
            webSigninAndHistorySyncCoordinator.destroy();
        }

        WebSigninRedirectCoordinator webSigninRedirectCoordinator =
                mWebSigninRedirectCoordinatorSupplier.get();
        mWebSigninRedirectCoordinatorSupplier.destroy();
        if (webSigninRedirectCoordinator != null) {
            webSigninRedirectCoordinator.destroy();
        }

        BottomSheetSigninAndHistorySyncCoordinator extensionsSigninAndHistorySyncCoordinator =
                mExtensionsSigninAndHistorySyncCoordinatorSupplier.get();
        mExtensionsSigninAndHistorySyncCoordinatorSupplier.destroy();
        if (extensionsSigninAndHistorySyncCoordinator != null) {
            extensionsSigninAndHistorySyncCoordinator.destroy();
        }

        BottomSheetSigninAndHistorySyncCoordinator enterpriseProxySigninAndHistorySyncCoordinator =
                mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier.get();
        mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier.destroy();
        if (enterpriseProxySigninAndHistorySyncCoordinator != null) {
            enterpriseProxySigninAndHistorySyncCoordinator.destroy();
        }

        if (mEdgeToEdgeControllerSupplier.get() != null
                && mBottomSheetEdgeToEdgePadAdjuster != null) {
            mEdgeToEdgeControllerSupplier
                    .get()
                    .unregisterAdjuster(mBottomSheetEdgeToEdgePadAdjuster);
            mBottomSheetEdgeToEdgePadAdjuster = null;
        }
        if (mEdgeToEdgeController != null) {
            mEdgeToEdgeController.destroy();
            mEdgeToEdgeController = null;
        }
        mEdgeToEdgeControllerSupplier.destroy();

        if (mEdgeToEdgeControllerCreator != null) {
            mEdgeToEdgeControllerCreator.destroy();
            mEdgeToEdgeControllerCreator = null;
        }

        if (mEdgeToEdgeBottomChin != null) {
            mEdgeToEdgeBottomChin.destroy();
            mEdgeToEdgeBottomChin = null;
        }

        if (mEdgeToEdgeTopScalp != null) {
            mEdgeToEdgeTopScalp.destroy();
            mEdgeToEdgeTopScalp = null;
        }

        mTopInsetProvider.destroy();

        if (mReaderModeTabObserver != null) {
            mReaderModeTabObserver.destroy();
            mReaderModeTabObserver = null;
        }

        if (mReaderModeBottomSheetManager != null) {
            mReaderModeBottomSheetManager.destroy();
            mReaderModeBottomSheetManager = null;
        }

        if (mAnchoredDialogCoordinator != null) {
            AnchoredDialogCoordinatorProvider.detach(mAnchoredDialogCoordinator);
            mAnchoredDialogCoordinator.destroy();
            mAnchoredDialogCoordinator = null;
        }

        if (mLinkHoverStatusBarCoordinator != null) {
            mLinkHoverStatusBarCoordinator.destroy();
            mLinkHoverStatusBarCoordinator = null;
        }

        if (mTabSharingToolbarUiCoordinator != null) {
            mTabSharingToolbarUiCoordinator.destroy();
            mTabSharingToolbarUiCoordinator = null;
        }

        if (mAutomotiveBackButtonToolbarCoordinator != null) {
            mAutomotiveBackButtonToolbarCoordinator.destroy();
            mAutomotiveBackButtonToolbarCoordinator = null;
        }
        if (mTopControlsLockCoordinator != null) {
            mTopControlsLockCoordinator.destroy();
        }
        mBottomControlsStacker.destroy();
        mTopControlsStacker.destroy();

        if (mDesktopWindowStateManager != null) {
            if (mAppHeaderObserver != null) {
                mDesktopWindowStateManager.removeObserver(mAppHeaderObserver);
                mAppHeaderObserver = null;
            }
            mDesktopWindowStateManager.destroy();
            mDesktopWindowStateManager = null;
        }

        if (mHandoffController != null) {
            mHandoffController.destroy();
            mHandoffController = null;
        }

        // Clear the default identifier from the root (or in this case, near-root) element.
        if (mCoordinatorView != null) {
            TrackedElementViews.setTrackedElementIdentifier(
                    mCoordinatorView, /* nativeIdentifier= */ null);
            mCoordinatorView = null;
        }

        mActivity = null;
    }

    private void setupUnownedUserDataSuppliers() {
        var userDataHost = mWindowAndroid.getUnownedUserDataHost();
        TabObscuringHandlerSupplier.attach(userDataHost, mTabObscuringHandlerSupplier);
        DeviceLockActivityLauncherSupplier.attach(
                userDataHost, mDeviceLockActivityLauncherSupplier);
        ContextualSearchManagerSupplier.attach(userDataHost, mContextualSearchManagerSupplier);
        ReadAloudControllerSupplier.attach(userDataHost, mReadAloudControllerSupplier);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                userDataHost, mWebSigninAndHistorySyncCoordinatorSupplier, SupplierFlow.WEB_SIGNIN);
        WebSigninRedirectCoordinatorSupplier.attach(
                userDataHost, mWebSigninRedirectCoordinatorSupplier);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                userDataHost,
                mExtensionsSigninAndHistorySyncCoordinatorSupplier,
                SupplierFlow.EXTENSIONS);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                userDataHost,
                mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier,
                SupplierFlow.ENTERPRISE_PROXY);
    }

    private void destroyUnownedUserDataSuppliers() {
        // TabObscuringHandler doesn't have a destroy method.
        TabObscuringHandlerSupplier.destroy(mTabObscuringHandlerSupplier);
        DeviceLockActivityLauncherSupplier.destroy(mDeviceLockActivityLauncherSupplier);
        ContextualSearchManagerSupplier.destroy(mContextualSearchManagerSupplier);
        ReadAloudControllerSupplier.destroy(mReadAloudControllerSupplier);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.destroyForFlow(
                mWebSigninAndHistorySyncCoordinatorSupplier, SupplierFlow.WEB_SIGNIN);
        WebSigninRedirectCoordinatorSupplier.destroy(mWebSigninRedirectCoordinatorSupplier);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.destroyForFlow(
                mExtensionsSigninAndHistorySyncCoordinatorSupplier, SupplierFlow.EXTENSIONS);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.destroyForFlow(
                mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier,
                SupplierFlow.ENTERPRISE_PROXY);
    }

    @Override
    public void onPreInflationStartup() {
        initializeBottomSheetController();
    }

    @Override
    public void onInflationComplete() {
        mScrimManagerSupplier.set(buildScrimWidget());
        initializeToolbar();
    }

    @Override
    public void onPostInflationStartup() {
        initAppMenu();
        initBottomSheetObserver();
        initSnackbarObserver();
        initBrowserControlsObserver();
        var modalDialogManager = mModalDialogManagerSupplier.get();
        if (mAppMenuCoordinator != null && modalDialogManager != null) {
            mModalDialogManagerObserver =
                    new ModalDialogManagerObserver() {
                        @Override
                        public void onDialogAdded(PropertyModel model) {
                            mAppMenuCoordinator.getAppMenuHandler().hideAppMenu();
                        }
                    };
            modalDialogManager.addObserver(mModalDialogManagerObserver);
        }
        mChromeActionModeHandler =
                new ChromeActionModeHandler(
                        mActivityTabProvider,
                        new WebSearchDelegate(mActivityTabProvider, mTabModelSelectorSupplier)
                                ::performSearch,
                        showWebSearchInActionMode(),
                        mShareDelegateSupplier,
                        mBrowserControlsManager,
                        mReadAloudControllerSupplier);

        mCaptureController =
                new MediaCaptureOverlayController(
                        mWindowAndroid, mActivity.findViewById(R.id.capture_overlay));

        // Assign the default identifier to the root (or in this case, near-root) element.
        mCoordinatorView = mActivity.findViewById(R.id.coordinator);
        if (mCoordinatorView != null) {
            TrackedElementViews.setTrackedElementIdentifier(
                    mCoordinatorView, ElementIdentifiers.BROWSER_VIEW_ELEMENT_ID);
        }

        // Ensure the bottom sheet's container has been laid out at least once before hiding it.
        // TODO(crbug.com/40759801): This should be owned by the BottomSheetControllerImpl, but
        // there are some
        //                complexities around the order of events resulting from waiting for layout.
        ViewGroup sheetContainer = mActivity.findViewById(R.id.sheet_container);
        if (!sheetContainer.isLaidOut()) {
            sheetContainer.addOnLayoutChangeListener(
                    new View.OnLayoutChangeListener() {
                        @Override
                        public void onLayoutChange(
                                View view,
                                int left,
                                int top,
                                int right,
                                int bottom,
                                int oldLeft,
                                int oldTop,
                                int oldRight,
                                int oldBottom) {
                            sheetContainer.setVisibility(View.GONE);
                            sheetContainer.removeOnLayoutChangeListener(this);
                        }
                    });
        } else {
            sheetContainer.setVisibility(View.GONE);
        }
    }

    protected boolean showWebSearchInActionMode() {
        return true;
    }

    @Override
    @CallSuper
    public void onFinishNativeInitialization() {
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.asNonNull().get();
        mIncognitoStateProvider.setTabModelSelector(tabModelSelector);
        Profile profile = mProfileSupplier.get();
        if (profile != null) {
            initProfileDependentFeatures(profile);
        } else {
            new OneShotCallback<>(
                    mProfileSupplier,
                    mCallbackController.makeCancelable(this::initProfileDependentFeatures));
        }

        assumeNonNull(mExclusiveAccessManager);
        mExclusiveAccessManager.initialize(tabModelSelector, mWindowAndroid, mActivityTabProvider);

        initMessagesInfra();
        initScrollCapture();
        assumeNonNull(mAdaptiveToolbarUiCoordinator);
        mAdaptiveToolbarUiCoordinator.onFinishNativeInitialization();

        EdgeToEdgeUtils.recordBottomEligibilityForEveryStart(mActivity);
        if (supportsTopInset()) {
            boolean topEligible = EdgeToEdgeUtils.recordTopEligibilityForEveryStart(mActivity);
            UmaSessionStats.registerSyntheticFieldTrial(
                    "EdgeToEdgeTopEligibility", topEligible ? "Eligible" : "Not Eligible");
        }

        if (mWindowAndroid.getInsetObserver() != null
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                && ChromeFeatures.EdgeToEdgeMonitorConfigurations.isEnabled()) {
            mEdgeToEdgeControllerCreator =
                    new EdgeToEdgeControllerCreator(
                            new WeakReference<Activity>(mActivity),
                            mWindowAndroid.getInsetObserver(),
                            this::initializeEdgeToEdgeController,
                            supportsTopInset());
        } else {
            initializeEdgeToEdgeController();
        }

        initEphemeralTabCoordinator();
        ReadAloudController controller =
                new ReadAloudController(
                        mActivity,
                        mProfileSupplier,
                        tabModelSelector.getModel(/* incognito= */ false),
                        tabModelSelector.getModel(/* incognito= */ true),
                        assertNonNull(getBottomSheetController()),
                        mBottomControlsStacker,
                        mLayoutManagerSupplier,
                        mWindowAndroid,
                        mActivityLifecycleDispatcher,
                        mLayoutStateProviderOneShotSupplier,
                        mFullscreenManager,
                        getSideUiStateProviderSupplier());
        mReadAloudControllerSupplier.set(controller);
        mReadAloudContextualSearchObserver =
                new ContextualSearchObserver() {
                    @Override
                    public void onShowContextualSearch() {
                        controller.maybeHidePlayer();
                    }

                    @Override
                    public void onHideContextualSearch() {
                        controller.maybeShowPlayer();
                    }
                };
        ContextualSearchManager contextualSearchManager = mContextualSearchManagerSupplier.get();
        if (contextualSearchManager != null) {
            contextualSearchManager.addObserver(mReadAloudContextualSearchObserver);
        }
        initReaderModeBottomSheetLazyObserver();

        if (DeviceInfo.isAutomotive()) {
            mAutomotiveBackButtonToolbarCoordinator =
                    new AutomotiveBackButtonToolbarCoordinator(
                            mActivity,
                            mActivity.findViewById(R.id.automotive_base_frame_layout),
                            mFullscreenManager,
                            mCompositorViewHolderSupplier.asNonNull().get(),
                            mBackPressManager);
        }

        // TODO(crbug.com/498302496): Remove TopInsetCoordinator creation and
        // TransitiveTopInsetProvider once sEdgeToEdgeTopInset is fully launched and
        // TopInsetCoordinator is deleted.
        if (!EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled()
                && mWindowAndroid.getInsetObserver() != null
                && NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mWindowAndroid, mIsTablet)) {
            // Only create TopInsetCoordinator if there's a valid TransitiveTopInsetProvider
            // available. TopInsetCoordinator registers a listener with the singleton
            // NtpCustomizationConfigManager, which must be removed via destroy(). The destroy()
            // is called by TransitiveTopInsetProvider when the activity is destroyed. For
            // CustomTabActivity, no TransitiveTopInsetProvider is provided , so creating a
            // TopInsetCoordinator here would cause a memory leak since there's no owner to call
            // destroy().
            if (mTopInsetProvider
                    instanceof TransitiveTopInsetProvider transitiveTopInsetProvider) {
                var topInsetCoordinator =
                        new TopInsetCoordinator(
                                mActivityTabProvider.asObservable(),
                                mWindowAndroid.getInsetObserver(),
                                mLayoutStateProviderOneShotSupplier);
                mTopInsetCoordinator = topInsetCoordinator;
                transitiveTopInsetProvider.set(topInsetCoordinator);
            }
        }

        // Temporarily disable LinkHoverStatusBar on non-desktop devices.
        // TODO(b/542488395): Enable this on non-desktop devices.
        if (DeviceInfo.isDesktop()
                && ChromeFeatureList.isEnabled(ChromeFeatureList.LINK_HOVER_STATUS_BAR)) {
            ViewStub statusBarStub = mActivity.findViewById(R.id.link_hover_status_bar_stub);
            mLinkHoverStatusBarCoordinator =
                    new LinkHoverStatusBarCoordinator(
                            mActivity, mActivityTabProvider.asObservable(), statusBarStub);
        }

        mAnchoredDialogCoordinator =
                new AnchoredDialogCoordinator(
                        mActivity,
                        mCompositorViewHolderSupplier.asNonNull().get(),
                        () -> mBrowserControlsManager.getContentOffset());
        AnchoredDialogCoordinatorProvider.attach(mWindowAndroid, mAnchoredDialogCoordinator);

        ViewGroup controlContainer = (ViewGroup) mActivity.findViewById(R.id.control_container);
        if (ChromeFeatureList.sTabSharingToolbarAndroid.isEnabled() && controlContainer != null) {
            mTabSharingToolbarUiCoordinator =
                    new TabSharingToolbarUiCoordinator(
                            mActivity, controlContainer, mTopControlsStacker, mActivityTabProvider);
        }
    }

    private void initReaderModeBottomSheetManager() {
        if (mReaderModeBottomSheetManager != null) return;
        mReaderModeBottomSheetManager =
                new ReaderModeBottomSheetManager(
                        mActivity,
                        assertNonNull(getBottomSheetController()),
                        mActivityTabProvider.asObservable(),
                        mBrowserControlsManager,
                        mTopUiThemeColorProvider);
        if (mReaderModeTabObserver != null) {
            mReaderModeTabObserver.destroy();
            mReaderModeTabObserver = null;
        }
    }

    private void initReaderModeBottomSheetLazyObserver() {
        Tab currentTab = mActivityTabProvider.get();
        if (currentTab != null && WebDistillerUrlUtils.isDistilledPage(currentTab.getUrl())) {
            initReaderModeBottomSheetManager();
            return;
        }

        CurrentTabObserver observer =
                new CurrentTabObserver(
                        mActivityTabProvider.asObservable(),
                        new TabObserver() {
                            @Override
                            public void onDidFinishNavigationInPrimaryMainFrame(
                                    Tab tab, NavigationHandle navigationHandle) {
                                if (navigationHandle.hasCommitted()
                                        && navigationHandle.isInPrimaryMainFrame()
                                        && WebDistillerUrlUtils.isDistilledPage(tab.getUrl())) {
                                    initReaderModeBottomSheetManager();
                                }
                            }
                        },
                        (@Nullable Tab tab) -> {
                            if (tab != null && WebDistillerUrlUtils.isDistilledPage(tab.getUrl())) {
                                initReaderModeBottomSheetManager();
                            }
                        });

        if (mReaderModeBottomSheetManager != null) {
            observer.destroy();
        } else {
            mReaderModeTabObserver = observer;
        }
    }

    private void initEphemeralTabCoordinator() {
        if (EphemeralTabCoordinator.isSupported()) {
            Supplier<TabCreator> tabCreator =
                    () ->
                            mTabCreatorManagerSupplier
                                    .asNonNull()
                                    .get()
                                    .getTabCreator(
                                            mTabModelSelectorSupplier
                                                    .asNonNull()
                                                    .get()
                                                    .isIncognitoSelected());
            ContextMenuPopulatorFactory contextMenuPopulatorFactory =
                    new ChromeContextMenuPopulatorFactory(
                            /* itemDelegate= */ null,
                            mShareDelegateSupplier,
                            ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW,
                            /* customContentActions= */ Collections.emptyList());
            mEphemeralTabCoordinatorSupplier.set(
                    new EphemeralTabCoordinator(
                            mActivity,
                            mWindowAndroid,
                            mActivity.getWindow().getDecorView(),
                            mActivityTabProvider,
                            tabCreator,
                            assertNonNull(getBottomSheetController()),
                            contextMenuPopulatorFactory));
        }
    }

    protected boolean isContextualSearchEnabled() {
        // Caution: this cannot return anything else. A lot of code implicitly assumes the
        // mContextualSearchManager is always available.
        // Only special cases can currently override this value - ones where no logic ever
        // calls `assumeNonNull` on `mContextualSearchManagerSupplier`.
        return true;
    }

    public void createContextualSearchManager(Profile profile) {
        if (!isContextualSearchEnabled()) return;

        mContextualSearchManagerSupplier.set(
                new ContextualSearchManager(
                        mActivity,
                        profile,
                        this,
                        getScrimManager(),
                        mActivityTabProvider,
                        mFullscreenManager,
                        mBrowserControlsManager,
                        mWindowAndroid,
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mEdgeToEdgeControllerSupplier));
    }

    public void initContextualSearchManager() {
        var manager = mContextualSearchManagerSupplier.get();
        if (manager == null) return;

        int controlContainerHeightId = getControlContainerHeightResource();
        float toolbarHeightDp =
                controlContainerHeightId == ActivityUtils.NO_RESOURCE_ID
                        ? 0f
                        : mActivity.getResources().getDimension(controlContainerHeightId);

        assert mLayoutManager != null;

        manager.initialize(
                mActivity.findViewById(android.R.id.content),
                mLayoutManager,
                mCompositorViewHolderSupplier.asNonNull().get(),
                toolbarHeightDp,
                assertNonNull(mToolbarManager),
                canContextualSearchPromoteToNewTab(),
                getDesktopWindowStateManager(),
                mBottomControlsStacker);
    }

    public MonotonicObservableSupplier<ContextualSearchManager>
            getContextualSearchManagerSupplier() {
        return mContextualSearchManagerSupplier;
    }

    /** Whether contextual search panel is opened. */
    public boolean isContextualSearchOpened() {
        var manager = mContextualSearchManagerSupplier.get();
        return manager != null && manager.isSearchPanelOpened();
    }

    /** Hide contextual search panel. */
    public void hideContextualSearch() {
        var manager = mContextualSearchManagerSupplier.get();
        if (manager != null) {
            manager.hideContextualSearch(OverlayPanel.StateChangeReason.UNKNOWN);
        }
    }

    /** Returns the resource id that contains how large the browser controls are. */
    public int getControlContainerHeightResource() {
        return ActivityUtils.NO_RESOURCE_ID;
    }

    protected boolean canContextualSearchPromoteToNewTab() {
        return false;
    }

    @Override
    public void createContextualSearchTab(String searchUrl) {
        Tab currentTab = mActivityTabProvider.get();
        if (currentTab == null) return;

        TabCreator tabCreator =
                mTabCreatorManagerSupplier
                        .asNonNull()
                        .get()
                        .getTabCreator(currentTab.isIncognito());
        if (tabCreator == null) return;

        tabCreator.createNewTab(
                new LoadUrlParams(searchUrl, PageTransition.LINK),
                TabLaunchType.FROM_LINK,
                mActivityTabProvider.get());
    }

    /** Handle post native initialization of features that require the Profile to be available. */
    @CallSuper
    protected void initProfileDependentFeatures(Profile currentlySelectedProfile) {
        Profile originalProfile = currentlySelectedProfile.getOriginalProfile();

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.CROSS_DEVICE_TASK_HANDOFF)
                && Build.VERSION.SDK_INT >= HANDOFF_SDK_VERSION) {
            // TODO(crbug.com/444503472) Verify handoff works in custom tabs.
            mHandoffController =
                    new HandoffController(
                            mActivity,
                            mTabModelSelectorSupplier.asNonNull().get(),
                            mActivityTabProvider);
        }

        initBottomSheetSigninAndHistorySyncControllers(originalProfile);

        // Setup IncognitoReauthController as early as possible, to show the re-auth screen.
        if (IncognitoReauthManager.isIncognitoReauthFeatureAvailable()) {
            initIncognitoReauthController(originalProfile);
        }

        if (DeviceFormFactor.isWindowOnTablet(mWindowAndroid)
                && DesktopSiteUtils.maybeDefaultEnableGlobalSetting(
                        getPrimaryDisplaySizeInInches(), originalProfile, mActivity)) {
            // TODO(crbug.com/40856393): Remove this explicit load when this bug is addressed.
            if (mActivityTabProvider != null && mActivityTabProvider.get() != null) {
                mActivityTabProvider.get().loadIfNeeded(/* forceBackingSize= */ false);
            }
        }

        DesktopSiteUtils.maybeDefaultEnableWindowSetting(mActivity, originalProfile);

        initMerchantTrustSignals(originalProfile);
    }

    private void initMessagesInfra() {
        // TODO(crbug.com/40753426): Move feature flag and parameters into a separate class in
        MessagesResourceMapperInitializer.init();
        MessageContainer container = mActivity.findViewById(R.id.message_container);
        mMessageContainerCoordinator =
                new MessageContainerCoordinator(
                        container, mBrowserControlsManager, mEdgeToEdgeControllerSupplier);
        mMessageContainerObserver =
                new MessageContainerObserver() {
                    @Override
                    public void onShowMessageContainer(int viewId, Rect rect) {
                        if (mPageZoomBarCoordinator != null) {
                            mPageZoomBarCoordinator.hide();
                        }

                        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
                        if (tabModelSelector == null) {
                            return;
                        }

                        Tab tab = tabModelSelector.getCurrentTab();
                        if (tab == null) {
                            return;
                        }

                        WebContents webContents = tab.getWebContents();
                        if (webContents == null) {
                            return;
                        }

                        WebContentsAccessibility wcax =
                                WebContentsAccessibility.fromWebContents(webContents);
                        if (wcax != null) {
                            wcax.setOccludingRect(rect, viewId);
                        }
                    }

                    @Override
                    public void onHideMessageContainer(int viewId) {
                        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
                        if (tabModelSelector == null) {
                            return;
                        }

                        Tab tab = tabModelSelector.getCurrentTab();
                        if (tab == null) {
                            return;
                        }

                        WebContents webContents = tab.getWebContents();
                        if (webContents == null) {
                            return;
                        }

                        WebContentsAccessibility wcax =
                                WebContentsAccessibility.fromWebContents(webContents);
                        if (wcax != null) {
                            wcax.setOccludingRect(null, viewId);
                        }
                    }
                };
        mMessageContainerCoordinator.addObserver(mMessageContainerObserver);
        mMessageDispatcher =
                MessagesFactory.createMessageDispatcher(
                        container,
                        mMessageContainerCoordinator::getMessageTopOffset,
                        mMessageContainerCoordinator::getMessageMaxTranslation,
                        new ChromeMessageAutodismissDurationProvider(),
                        mWindowAndroid::startAnimationOverContent,
                        mWindowAndroid);
        mMessageQueueMediator =
                new ChromeMessageQueueMediator(
                        mBrowserControlsManager,
                        mMessageContainerCoordinator,
                        mActivityTabProvider,
                        mLayoutStateProviderOneShotSupplier,
                        mModalDialogManagerSupplier,
                        assertNonNull(getBottomSheetController()),
                        mActivityLifecycleDispatcher,
                        mMessageDispatcher);
        mMessageDispatcher.setDelegate(mMessageQueueMediator);
        MessagesFactory.attachMessageDispatcher(mWindowAndroid, mMessageDispatcher);
    }

    private void initBottomSheetSigninAndHistorySyncControllers(Profile profile) {
        // SigninAndHistorySyncActivityLauncher requires a OneshotSupplier<Profile>.
        // A local supplier is created here to wrap the provided profile and satisfy the API.
        OneshotSupplierImpl<Profile> profileSupplier = new OneshotSupplierImpl<>();
        profileSupplier.set(profile);
        if (SigninFeatureMap.getInstance().isActivitylessSigninAllEntryPointEnabled()) {
            mWebSigninAndHistorySyncCoordinatorSupplier.set(
                    createBottomSheetSigninCoordinator(
                            profileSupplier,
                            new WebSigninAccountPickerDelegate(
                                    profile,
                                    mTabModelSelectorSupplier.asNonNull().get(),
                                    new WebSigninTrackerBridge.Factory()),
                            SigninAccessPoint.WEB_SIGNIN));
        }
        mExtensionsSigninAndHistorySyncCoordinatorSupplier.set(
                createBottomSheetSigninCoordinator(
                        profileSupplier,
                        new ExtensionsSigninDelegate(profile, new WebSigninTrackerBridge.Factory()),
                        SigninAccessPoint.EXTENSIONS));
        mEnterpriseProxySigninAndHistorySyncCoordinatorSupplier.set(
                createBottomSheetSigninCoordinator(
                        profileSupplier,
                        new EnterpriseProxySigninDelegate(),
                        SigninAccessPoint.ENTERPRISE_PROXY));
    }

    private BottomSheetSigninAndHistorySyncCoordinator createBottomSheetSigninCoordinator(
            OneshotSupplier<Profile> profileSupplier,
            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate,
            @SigninAccessPoint int accessPoint) {
        return SigninAndHistorySyncActivityLauncherImpl.get()
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        mWindowAndroid,
                        mActivity,
                        mActivityResultTracker,
                        delegate,
                        assertNonNull(mDeviceLockActivityLauncherSupplier.get()),
                        profileSupplier,
                        getBottomSheetControllerSupplier().asNonNull(),
                        mModalDialogManagerSupplier,
                        mSnackbarManagerSupplier,
                        accessPoint);
    }

    private void initIncognitoReauthController(Profile profile) {
        IncognitoReauthCoordinatorFactory incognitoReauthCoordinatorFactory =
                getIncognitoReauthCoordinatorFactory(profile);
        assert incognitoReauthCoordinatorFactory != null
                : "Sub-classes need to provide a valid factory instance.";
        mIncognitoReauthController =
                new IncognitoReauthControllerImpl(
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mActivityLifecycleDispatcher,
                        mLayoutStateProviderOneShotSupplier,
                        mProfileSupplier,
                        incognitoReauthCoordinatorFactory,
                        () -> mIsIncognitoReauthPendingOnRestore,
                        mActivity::isChangingConfigurations,
                        mActivity.getTaskId());
        mIncognitoReauthControllerOneshotSupplier.set(mIncognitoReauthController);
    }

    /** Returns the primary display size of the device, in inches. */
    public double getPrimaryDisplaySizeInInches() {
        DisplayAndroid display = DisplayAndroid.getNonMultiDisplay(mActivity);
        return DisplayUtil.getDisplaySizeInInches(display);
    }

    /**
     * This method is meant to be overridden for sub-classes which needs to provide an incognito
     * re-auth view.
     *
     * @param profile The current active profile.
     * @return {@link IncognitoReauthCoordinatorFactory} instance.
     */
    protected IncognitoReauthCoordinatorFactory getIncognitoReauthCoordinatorFactory(
            Profile profile) {
        throw new UnsupportedOperationException();
    }

    private void initMerchantTrustSignals(Profile profile) {
        if (ShoppingServiceFactory.getForProfile(profile).isMerchantViewerEnabled()
                && shouldInitializeMerchantTrustSignals()) {
            MerchantTrustSignalsCoordinator merchantTrustSignalsCoordinator =
                    new MerchantTrustSignalsCoordinator(
                            mActivity,
                            mWindowAndroid,
                            assertNonNull(getBottomSheetController()),
                            mActivity.getWindow().getDecorView(),
                            MessageDispatcherProvider.from(mWindowAndroid),
                            mActivityTabProvider.asObservable(),
                            mProfileSupplier.asNonNull(),
                            new MerchantTrustMetrics(),
                            mIntentRequestTracker);
            mMerchantTrustSignalsCoordinatorSupplier.set(merchantTrustSignalsCoordinator);
        }
    }

    private void initScrollCapture() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return;

        mScrollCaptureManager = new ScrollCaptureManager(mActivityTabProvider.asObservable());
    }

    /**
     * Returns whether the {@link MerchantTrustSignalsCoordinator} should be initialized in the
     * context of this coordinator's UI.
     */
    protected boolean shouldInitializeMerchantTrustSignals() {
        return false;
    }

    /** Returns the supplier of {@link MerchantTrustSignalsCoordinator}. */
    public MonotonicObservableSupplier<MerchantTrustSignalsCoordinator>
            getMerchantTrustSignalsCoordinatorSupplier() {
        return mMerchantTrustSignalsCoordinatorSupplier;
    }

    /**
     * Triggered when the share menu item is selected. This creates and shows a share intent picker
     * dialog or starts a share intent directly.
     *
     * @param shareDirectly Whether it should share directly with the activity that was most
     *     recently used to share.
     */
    @VisibleForTesting
    public void onShareMenuItemSelected(final boolean shareDirectly) {
        ShareDelegate shareDelegate = mShareDelegateSupplier.get();
        Tab tab = mActivityTabProvider.get();

        if (shareDelegate == null || tab == null) return;

        WebContents webContents = tab.getWebContents();
        assert webContents != null;
        if (shareDirectly) {
            RecordUserAction.record("MobileMenuDirectShare");
            new UkmRecorder(webContents, "MobileMenu.DirectShare")
                    .addBooleanMetric("HasOccurred")
                    .record();
        } else {
            RecordUserAction.record("MobileMenuShare");
            new UkmRecorder(webContents, "MobileMenu.Share")
                    .addBooleanMetric("HasOccurred")
                    .record();
        }
        shareDelegate.share(tab, shareDirectly, ShareOrigin.OVERFLOW_MENU);
    }

    // MenuOrKeyboardActionHandler implementation

    @Override
    public boolean handleMenuOrKeyboardAction(int id, boolean fromMenu) {
        if (id == R.id.show_menu && mAppMenuCoordinator != null) {
            mAppMenuCoordinator.showAppMenuForKeyboardEvent();
            return true;
        } else if (id == R.id.find_in_page_id
                || id == R.id.find_next_id
                || id == R.id.find_previous_id) {
            if (mLayoutStateProvider != null
                    && mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)) {
                return false;
            }
            Tab tab = mActivityTabProvider.get();
            if (tab == null) return false;
            // PDF pages require Android pdf viewer API to "find in page".
            NativePage nativePage = tab.getNativePage();
            if (nativePage != null && nativePage.isPdf()) {
                assert nativePage instanceof PdfPage;
                PdfPage pdfPage = (PdfPage) nativePage;
                boolean handled =
                        id == R.id.find_in_page_id
                                ? pdfPage.findInPage()
                                : pdfPage.findNext(id == R.id.find_next_id);
                if (!handled) return false;
            } else {
                FindToolbarManager findToolbarManager = getOrCreateFindToolbarManager();
                // Null only after destroy(). Report the action as handled anyway: there is nothing
                // to show, and no other (equally torn down) handler should get a chance to act on
                // it.
                if (findToolbarManager == null) return true;
                if (id == R.id.find_in_page_id) {
                    findToolbarManager.showToolbar();
                } else {
                    findToolbarManager.findNext(/* forward= */ id == R.id.find_next_id);
                }
            }
            if (fromMenu) {
                RecordUserAction.record("MobileMenuFindInPage");
                WebContents webContents = tab.getWebContents();
                if (webContents != null) {
                    new UkmRecorder(webContents, "MobileMenu.FindInPage")
                            .addBooleanMetric("HasOccurred")
                            .record();
                }
            } else if (id == R.id.find_in_page_id) {
                RecordUserAction.record("MobileShortcutFindInPage");
            }
            return true;
        } else if (id == R.id.lens_overlay_menu_id) {
            Tab tab = mActivityTabProvider.get();
            if (tab != null && tab.getWebContents() != null) {
                LensOverlayCoordinator.getOrCreateForTab(tab)
                        .start(LensOverlayInvocationSource.APP_MENU);
                RecordUserAction.record("MobileMenuLensOverlay");
            }
            return true;
        } else if (id == R.id.ask_google_about_page_menu_id) {
            Tab tab = mActivityTabProvider.get();
            if (tab != null && tab.getWebContents() != null) {
                ContextualTasksUtils.openAskGoogleAboutThisPage(
                        tab, LensOverlayInvocationSource.APP_MENU_ASK_GOOGLE);
                RecordUserAction.record("MobileMenuAskGoogleAboutThisPage");
            }
            return true;
        } else if (id == R.id.share_menu_id || id == R.id.direct_share_menu_id) {
            onShareMenuItemSelected(id == R.id.direct_share_menu_id);
            return true;
        } else if (id == R.id.paint_preview_show_id) {
            DemoPaintPreview.showForTab(mActivityTabProvider.get());
            RecordUserAction.record("MobileMenuPaintPreview");
            return true;
        } else if (id == R.id.get_image_descriptions_id) {
            Tab tab = mActivityTabProvider.get();
            if (tab != null) {
                WebContents webContents = tab.getWebContents();
                assert webContents != null;
                ImageDescriptionsController.getInstance()
                        .onImageDescriptionsMenuItemSelected(
                                mActivity, mModalDialogManagerSupplier.get(), webContents);
            }
            return true;
        } else if (id == R.id.page_zoom_id) {
            Tab tab = mActivityTabProvider.get();
            assumeNonNull(tab);
            TrackerFactory.getTrackerForProfile(tab.getProfile())
                    .notifyEvent(EventConstants.PAGE_ZOOM_OPENED);
            mPageZoomBarCoordinator.show(tab.getWebContents());
            return true;
        } else if (id == R.id.fullscreen_button) {
            toggleImmersiveMode(fromMenu);
            return true;
        } else if (id == R.id.open_with_id) {
            Tab tab = mActivityTabProvider.get();
            assert tab != null && tab.isNativePage() && tab.getNativePage() instanceof PdfPage;
            Uri uri = ((PdfPage) tab.getNativePage()).getUri();
            if (uri == null
                    || !DownloadUtils.openFileWithExternalApps(
                            uri.toString(),
                            MimeTypeUtils.PDF_MIME_TYPE,
                            /* originalUrl= */ null,
                            /* referrer= */ null,
                            mActivity,
                            OpenWithExternalAppsSource.APP_MENU)) {
                Toast.makeText(
                                mActivity,
                                mActivity.getString(R.string.download_cant_open_file),
                                Toast.LENGTH_SHORT)
                        .show();
            }
            return true;
        } else if (id == R.id.esc_key) {
            // Unlike Back presses, which are plumbed through an OnBackPressedCallback provided
            // by View.java, Escape key presses do not have an equivalent callback and must be
            // handled manually. However, in most cases we want Escape key presses to behave the
            // same as Back presses, so we intercept them here and send them to the
            // BackPressManager, but Views can override this for custom behavior. Escape key
            // presses that include modifier keys (e.g. Ctrl), are not sent to BackPressManager.
            if (ChromeFeatures.KeyboardEscBackNavigation.isEnabled()
                    && Boolean.TRUE.equals(mBackPressManager.processEscapeKeyEvent())) {
                return true;
            }
            if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
                Tab tab = mActivityTabProvider.get();
                if (tab != null && tab.isLoading()) {
                    tab.stopLoading();
                    return true;
                }
            }
            return false;
        } else if (id == R.id.focus_app_menu_button || id == R.id.focus_toolbar) {
            if (mToolbarManager == null) return false;
            if (id == R.id.focus_app_menu_button) {
                View menuButtonView = mToolbarManager.getMenuButtonView();
                if (menuButtonView != null) {
                    menuButtonView.requestFocus();
                    return true;
                }
                return false;
            }
            mToolbarManager.requestFocus();
            return true;
        }
        return false;
    }

    private void toggleImmersiveMode(boolean fromMenu) {
        assert ChromeFeatureList.sAndroidZoomImmersive.isEnabled();
        Tab tab = mActivityTabProvider.get();
        if (tab == null) {
            return;
        }

        // Entry Method Split and Exit Reason Breakdown: Record whether Browser immersive mode was
        // entered via the 3-dot app menu fullscreen button or keyboard shortcut (F11). Also
        // attribute an exit triggered via the keyboard shortcut.
        boolean isExitingImmersiveMode = mFullscreenManager.getPersistentFullscreenMode();
        if (!isExitingImmersiveMode) {
            ImmersiveModeMetrics.recordEntryMethod(
                    fromMenu
                            ? ImmersiveModeEntryMethod.APP_MENU_FULLSCREEN_BUTTON
                            : ImmersiveModeEntryMethod.KEYBOARD_SHORTCUT);
        } else if (!fromMenu) {
            mFullscreenManager.setPendingBrowserImmersiveExitReasonIfUnset(
                    ImmersiveModeExitReason.KEYBOARD_SHORTCUT);
        }

        assumeNonNull(mExclusiveAccessManager);
        mExclusiveAccessManager.toggleBrowserFullscreenMode(/* userInitiated= */ true);
        if (isExitingImmersiveMode && !fromMenu) {
            mFullscreenManager.clearPendingBrowserImmersiveExitReason();
        }
        if (mAppMenuCoordinator != null) {
            mAppMenuCoordinator.getAppMenuHandler().hideAppMenu();
        }
    }

    // AppMenuBlocker implementation

    @Override
    public boolean canShowAppMenu() {
        // TODO(https:crbug.com/40613711): Eventually the ContextualSearchManager,
        // EphemeralTabCoordinator, and FindToolbarManager will all be owned by this class.

        // Do not show the menu if Contextual Search panel is opened.
        var manager = mContextualSearchManagerSupplier.get();
        if (manager != null && manager.isSearchPanelOpened()) {
            return false;
        }

        // Do not show the menu if we are in find in page view.
        FindToolbarManager findToolbarManager = getFindToolbarManager();
        if (findToolbarManager != null
                && findToolbarManager.isShowing()
                && !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            return false;
        }

        return true;
    }

    /** Returns the {@link VisibilityDelegate}. */
    protected @Nullable VisibilityDelegate getMenuButtonVisibilityDelegate() {
        return null;
    }

    // WindowFocusChangedObserver implementation

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (!hasFocus && mPageZoomBarCoordinator != null) {
            // If the window loses focus, dismiss the slider so two windows cannot modify the same
            // value simultaneously.
            mPageZoomBarCoordinator.hide();
        }
    }

    /** Returns the {@link PageZoomManager}. */
    public PageZoomManager getPageZoomManager() {
        return mPageZoomManager;
    }

    // Protected class methods
    protected void onLayoutManagerAvailable(LayoutManagerImpl layoutManager) {
        mLayoutManager = layoutManager;
        if (mOverlayPanelManager != null) {
            assumeNonNull(mPanelStateCallback);
            mOverlayPanelManager.getPanelStateSupplier().removeObserver(mPanelStateCallback);
        }
        mOverlayPanelManager = layoutManager.getOverlayPanelManager();

        if (mPanelStateCallback == null) {
            mPanelStateCallback =
                    state -> {
                        if (state != PanelState.CLOSED) {
                            FindToolbarManager findToolbarManager = getFindToolbarManager();
                            if (findToolbarManager != null) {
                                findToolbarManager.hideToolbar(false);
                            }

                            if (mPageZoomBarCoordinator != null) {
                                // On show overlay panel, hide page zoom dialog
                                mPageZoomBarCoordinator.hide();
                            }
                        }
                    };
        }

        mOverlayPanelManager
                .getPanelStateSupplier()
                .addSyncObserverAndCallIfNonNull(mPanelStateCallback);
    }

    protected AdaptiveToolbarBehavior createAdaptiveToolbarBehavior(
            Supplier<@Nullable Tracker> trackerSupplier) {
        throw new UnsupportedOperationException();
    }

    /**
     * Constructs {@link ToolbarManager} and the handler necessary for controlling the menu on the
     * {@link Toolbar}.
     */
    @EnsuresNonNull("mToolbarManager")
    protected void initializeToolbar() {
        try (TraceEvent te = TraceEvent.scoped("RootUiCoordinator.initializeToolbar")) {
            final View controlContainer = mActivity.findViewById(R.id.control_container);
            assert controlContainer != null;
            mToolbarContainer = (ToolbarControlContainer) controlContainer;

            Callback<Boolean> urlFocusChangedCallback =
                    hasFocus -> {
                        if (mOnOmniboxFocusChangedListener != null) {
                            mOnOmniboxFocusChangedListener.onResult(hasFocus);
                        }
                        if (mMessageQueueMediator != null) {
                            mMessageQueueMediator.onUrlFocusChange(hasFocus);
                        }
                        mOmniboxFocusStateSupplier.set(hasFocus);
                    };
            if (getDesktopWindowStateManager() != null) {
                mToolbarContainer.setAppInUnfocusedDesktopWindow(
                        getDesktopWindowStateManager().isInUnfocusedDesktopWindow());
            }

            Supplier<@Nullable Tracker> trackerSupplier =
                    () -> {
                        Profile profile = mProfileSupplier.get();
                        return profile == null
                                ? null
                                : TrackerFactory.getTrackerForProfile(profile);
                    };
            mAdaptiveToolbarUiCoordinator =
                    new AdaptiveToolbarUiCoordinator(
                            mActivity, mActivityTabProvider, mModalDialogManagerSupplier);
            mAdaptiveToolbarUiCoordinator.initialize(
                    createAdaptiveToolbarBehavior(trackerSupplier),
                    mActivityLifecycleDispatcher,
                    mTabModelSelectorSupplier,
                    assertNonNull(getBottomSheetController()),
                    SupplierUtils.asNonNull(mSnackbarManagerSupplier),
                    mTabBookmarkerSupplier.asNonNull(),
                    mProfileSupplier,
                    mBookmarkModelSupplier,
                    mReadAloudControllerSupplier,
                    mShareDelegateSupplier,
                    /* onShareRunnable= */ () -> {
                        assertNonNull(mToolbarManager).endFuseboxInput();
                    },
                    mWindowAndroid,
                    trackerSupplier,
                    mScrimManagerSupplier.asNonNull(),
                    mReaderModeIphControllerSupplier,
                    mToolbarContainer);

            var omniboxActionDelegate =
                    new OmniboxActionDelegateImpl(
                            mActivity,
                            mActivityTabProvider,
                            // TODO(ender): phase out callbacks when the modules below are
                            // components.
                            // Open URL in an existing, else new regular tab.
                            url -> {
                                Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                                intent.setComponent(
                                        new ComponentName(mActivity, ChromeLauncherActivity.class));
                                intent.putExtra(
                                        WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, true);
                                mActivity.startActivity(intent);
                            },
                            // Open Incognito Tab callback:
                            () -> {
                                mActivity.startActivity(
                                        IntentHandler.createTrustedOpenNewTabIntent(
                                                mActivity, true));
                            },
                            // Open Password Settings callback:
                            () -> {
                                PasswordManagerLauncher.showPasswordSettings(
                                        mActivity,
                                        mProfileSupplier.asNonNull().get(),
                                        ManagePasswordsReferrer.CHROME_SETTINGS,
                                        mModalDialogManagerSupplier.get(),
                                        /* managePasskeys= */ false);
                            },
                            // Open Quick Delete Dialog callback:
                            () -> {
                                QuickDeleteController quickDeleteController =
                                        QuickDeleteDelegateImpl.createController(
                                                mActivity,
                                                mProfileSupplier.asNonNull().get(),
                                                mTabSwitcherSupplier,
                                                mModalDialogManagerSupplier.get(),
                                                assertNonNull(mSnackbarManagerSupplier.get()),
                                                mLayoutManager,
                                                mTabModelSelectorSupplier.asNonNull().get());
                                quickDeleteController.showDialog();
                            },
                            TabWindowManagerSingleton::getInstance,
                            this::bringTabToFront);

            mToolbarManager =
                    new ToolbarManager(
                            mActivity,
                            mBottomControlsStacker,
                            mBrowserControlsManager,
                            mFullscreenManager,
                            mEdgeToEdgeControllerSupplier,
                            mToolbarContainer,
                            mCompositorViewHolderSupplier.asNonNull().get(),
                            urlFocusChangedCallback,
                            mToolbarThemeColorProvider,
                            mAdjustedToolbarThemeColorProvider,
                            mBottomUiThemeColorProvider,
                            mIncognitoStateProvider,
                            mTabObscuringHandlerSupplier.get(),
                            mShareDelegateSupplier,
                            mAdaptiveToolbarUiCoordinator.getButtonDataProviders(),
                            mActivityTabProvider,
                            getScrimManager(),
                            mActionModeControllerCallback,
                            mFindToolbarManagerSupplier,
                            mProfileSupplier,
                            mBookmarkModelSupplier,
                            mLayoutStateProviderOneShotSupplier,
                            mAppMenuSupplier,
                            canShowMenuUpdateBadge(),
                            mTabModelSelectorSupplier,
                            mOmniboxFocusStateSupplier,
                            mPromoShownOneshotSupplier,
                            mWindowAndroid,
                            mActivityResultTracker,
                            assertNonNull(mDeviceLockActivityLauncherSupplier.get()),
                            mChromeAndroidTaskSupplier,
                            mIsInOverviewModeSupplier,
                            mModalDialogManagerSupplier,
                            mStatusBarColorController,
                            mAppMenuDelegate,
                            mActivityLifecycleDispatcher,
                            mMultiWindowModeStateDispatcher,
                            assertNonNull(getBottomSheetController()),
                            getDataSharingTabManager(),
                            assertNonNull(mTabContentManagerSupplier.get()),
                            mTabCreatorManagerSupplier.asNonNull().get(),
                            getMerchantTrustSignalsCoordinatorSupplier(),
                            omniboxActionDelegate,
                            mEphemeralTabCoordinatorSupplier,
                            mInitializeUiWithIncognitoColors,
                            mBackPressManager,
                            mReadAloudControllerSupplier,
                            getDesktopWindowStateManager(),
                            mTopControlsLockCoordinator != null
                                    ? mTopControlsLockCoordinator.getDeferredLockingTokenJar()
                                    : null,
                            mTabBookmarkerSupplier,
                            getMenuButtonVisibilityDelegate(),
                            mTopControlsStacker,
                            mTopInsetProvider,
                            mXrSpaceModeObservableSupplier,
                            mPageZoomManager,
                            assertNonNull(mSnackbarManagerSupplier.get()),
                            mOmniboxChipManager,
                            mBottomBarHostManager,
                            mActionRegistry,
                            (preventClose, invocationSource) ->
                                    toggleGlic(preventClose, invocationSource),
                            shouldSuppressTabStripAtStart(),
                            getHubManagerSupplier());
            if (!mSupportsAppMenuSupplier.getAsBoolean()) {
                mToolbarManager.getToolbar().disableMenuButton();
            }

            var voiceButtonController =
                    mAdaptiveToolbarUiCoordinator.getVoiceToolbarButtonController();
            var voiceRecognitionHandler = mToolbarManager.getVoiceRecognitionHandler();
            if (voiceButtonController != null && voiceRecognitionHandler != null) {
                mMicStateObserver = voiceButtonController::updateMicButtonState;
                voiceRecognitionHandler.addObserver(mMicStateObserver);
            }
            mToolbarManagerOneshotSupplier.set(mToolbarManager);
        }
    }

    protected void addVoiceSearchAdaptiveButton(Supplier<@Nullable Tracker> trackerSupplier) {
        if (mAdaptiveToolbarUiCoordinator == null) {
            assert mActivity == null
                    : "mAdaptiveToolbarUiCoordinator was null but RootUiCoordinator was not"
                            + " destroyed";
            return;
        }

        mAdaptiveToolbarUiCoordinator.addVoiceSearchAdaptiveButton(
                () -> assumeNonNull(mToolbarManager).getVoiceRecognitionHandler(), trackerSupplier);
    }

    /**
     * Constructs a {@link ScrimManager} and sets up observers. Lifetime of all these objects should
     * match.
     */
    protected ScrimManager buildScrimWidget() {
        ViewGroup coordinator = mActivity.findViewById(R.id.coordinator);
        ScrimManager scrimManager =
                new ScrimManager(mActivity, coordinator, ScrimClient.ROOT_UI_COORDINATOR);
        scrimManager
                .getStatusBarColorSupplier()
                .addSyncObserverAndPostIfNonNull(this::onScrimColorChanged);
        return scrimManager;
    }

    protected void onScrimColorChanged(@ColorInt int scrimColor) {
        mStatusBarColorController.onScrimColorChanged(scrimColor);
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.onScrimColorChanged(scrimColor);
        }
    }

    protected void setLayoutStateProvider(LayoutStateProvider layoutStateProvider) {
        assert layoutStateProvider != null;
        assert mLayoutStateProvider == null : "The LayoutStateProvider should set at most once.";

        mLayoutStateProvider = layoutStateProvider;
        mLayoutStateObserver =
                new LayoutStateObserver() {
                    @Override
                    public void onStartedShowing(int layoutType) {
                        if (layoutType != LayoutType.BROWSING
                                && layoutType != LayoutType.SIMPLE_ANIMATION) {
                            // Hide contextual search.
                            ContextualSearchManager contextualSearchManager =
                                    mContextualSearchManagerSupplier.get();
                            if (contextualSearchManager != null) {
                                contextualSearchManager.dismissContextualSearchBar();
                            }
                        }

                        if (layoutType == LayoutType.HUB) {
                            // Hide find toolbar and app menu.
                            FindToolbarManager findToolbarManager = getFindToolbarManager();
                            if (findToolbarManager != null) {
                                findToolbarManager.hideToolbar();
                            }
                            hideAppMenu();
                            // Attempt to show the promo sheet for the restore tabs feature.
                            // Do not attempt to show the promo if in incognito mode.
                            if (!mTabModelSelectorSupplier
                                    .asNonNull()
                                    .get()
                                    .isIncognitoSelected()) {
                                // TODO(crbug.com/40274033): Add support for triggering in incognito
                                // mode.
                                attemptToShowRestoreTabsPromo();
                            }
                        }
                    }

                    @Override
                    public void onFinishedShowing(int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            // Ideally we wouldn't allow the app menu to show while animating the
                            // overview mode. This is hard to track, however, because in some
                            // instances #onOverviewModeStartedShowing is called after
                            // #onOverviewModeFinishedShowing (see https://crbug.com/41462043).
                            // Once that bug is fixed, we can remove this call to hide in favor of
                            // disallowing app menu shows during animation. Alternatively, we
                            // could expose a way to query whether an animation is in progress.
                            hideAppMenu();
                        }
                    }

                    @Override
                    public void onStartedHiding(int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            hideAppMenu();
                        }
                    }

                    @Override
                    public void onFinishedHiding(int layoutType) {
                        if (layoutType != LayoutType.HUB) {
                            hideAppMenu();
                        }
                    }
                };
        mLayoutStateProvider.addObserver(mLayoutStateObserver);
    }

    private void initAppMenu() {
        // TODO(crbug.com/40613711): Revisit this as part of the broader
        // discussion around activity-specific UI customizations.
        if (mSupportsAppMenuSupplier.getAsBoolean()) {
            mAppMenuCoordinator =
                    AppMenuCoordinatorFactory.createAppMenuCoordinator(
                            mActivity,
                            mActivityLifecycleDispatcher,
                            mToolbarManager,
                            mAppMenuDelegate,
                            mActivity.getWindow().getDecorView(),
                            mActivity
                                    .getWindow()
                                    .getDecorView()
                                    .findViewById(R.id.menu_anchor_stub),
                            this::getAppRectOnScreen,
                            mWindowAndroid,
                            mBrowserControlsManager,
                            R.id.submenu_header_menu_id);
            AppMenuCoordinatorFactory.setExceptionReporter(
                    ChromePureJavaExceptionReporter::reportJavaException);

            mAppMenuCoordinator.registerAppMenuBlocker(this);
            mAppMenuCoordinator.registerAppMenuBlocker(mAppMenuBlocker);

            mAppMenuSupplier.set(mAppMenuCoordinator);

            if (mActionRegistry != null) {
                mAppMenuCoordinator.setActionModelSupplier(mActionRegistry.get(ActionId.APP_MENU));
            }

            mAppMenuObserver =
                    new AppMenuObserver() {
                        @Override
                        public void onMenuVisibilityChanged(boolean isVisible) {
                            if (isVisible && mPageZoomBarCoordinator != null) {
                                // On show app menu, hide page zoom dialog
                                mPageZoomBarCoordinator.hide();
                            }
                        }

                        @Override
                        public void onMenuHighlightChanged(boolean highlighting) {}
                    };
            mAppMenuCoordinator.getAppMenuHandler().addObserver(mAppMenuObserver);
        }
    }

    /** Returns {@link Rect} that represents the app client area the app menu should fit in. */
    protected Rect getAppRectOnScreen() {
        Rect appRect = new Rect();
        mActivity.getWindow().getDecorView().getWindowVisibleDisplayFrame(appRect);
        return appRect;
    }

    private void hideAppMenu() {
        if (mAppMenuCoordinator != null) mAppMenuCoordinator.getAppMenuHandler().hideAppMenu();
    }

    protected int getFindToolbarStub() {
        int stubId = R.id.find_toolbar_stub;
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            stubId = R.id.find_toolbar_tablet_stub;
        }
        return stubId;
    }

    private FindToolbarManager createFindToolbarManager() {
        // This uses the activity, so it must not run after destroy(). The lazy supplier is only
        // triggered from getOrCreateFindToolbarManager(), which returns early once the activity is
        // gone.
        assert mActivity != null;
        int stubId = getFindToolbarStub();
        FindToolbarManager manager =
                new FindToolbarManager(
                        mActivity.findViewById(stubId),
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mWindowAndroid,
                        mActionModeControllerCallback,
                        mBackPressManager,
                        mActivity.findViewById(R.id.secondary_ui_container),
                        mIsTablet ? mActivity.findViewById(R.id.control_container) : null,
                        mBrowserControlsManager,
                        getSideUiStateProviderSupplier());

        mFindToolbarObserver =
                new FindToolbarObserver() {
                    @Override
                    public void onFindToolbarShown() {
                        RootUiCoordinator.this.onFindToolbarShown();
                    }

                    @Override
                    public void onFindToolbarHidden() {
                        RootUiCoordinator.this.onFindToolbarHidden();
                    }
                };

        manager.addObserver(mFindToolbarObserver);
        if (mToolbarManager != null) {
            mToolbarManager.setFindToolbarManager(manager);
        }
        return manager;
    }

    /**
     * Called when the find in page toolbar is shown. Sub-classes may override to manage
     * cross-feature interaction, e.g. hide other features when this feature is shown.
     */
    protected void onFindToolbarShown() {
        ContextualSearchManager contextualSearchManager = mContextualSearchManagerSupplier.get();
        if (contextualSearchManager != null) {
            contextualSearchManager.hideContextualSearch(OverlayPanel.StateChangeReason.UNKNOWN);
        }
    }

    /**
     * Called when the find in page toolbar is shown. Sub-classes may override to manage
     * cross-feature interaction, e.g. hide other features when this feature is shown.
     */
    protected void onFindToolbarHidden() {}

    /**
     * Returns whether the "update available" badge can be displayed on menu button(s) in the
     * context of this coordinator's UI.
     */
    protected boolean canShowMenuUpdateBadge() {
        return false;
    }

    /**
     * Whether the top toolbar theme color provider should allow using the web pages theme if the
     * device is in night mode.
     */
    protected boolean shouldAllowThemingInNightMode() {
        return false;
    }

    /** Whether the top toolbar theme color provider should allow bright theme colors. */
    protected boolean shouldAllowBrightThemeColors() {
        return false;
    }

    /**
     * Whether the top toolbar theme color provider should allow using a web page theme on large
     * form-factors.
     */
    protected boolean shouldAllowThemingOnTablets() {
        return false;
    }

    /**
     * Initialize the {@link BottomSheetController}. The view for this component is not created
     * until content is requested in the sheet.
     */
    private void initializeBottomSheetController() {
        Supplier<@Nullable OverlayPanelManager> panelManagerSupplier =
                () -> {
                    var compositorViewHolder = mCompositorViewHolderSupplier.get();
                    if (compositorViewHolder != null
                            && compositorViewHolder.getLayoutManager() != null) {
                        return compositorViewHolder.getLayoutManager().getOverlayPanelManager();
                    }
                    return null;
                };

        // TODO(crbug.com/40135255): Initialize after inflation so we don't need to pass in view
        // suppliers.
        ManagedBottomSheetController bottomSheetController =
                BottomSheetControllerFactory.createBottomSheetController(
                        mScrimManagerSupplier,
                        mActivity.getWindow(),
                        mWindowAndroid.getKeyboardDelegate(),
                        () -> {
                            if (mActivity != null) {
                                return mActivity.findViewById(R.id.sheet_container);
                            }
                            return null;
                        },
                        () -> {
                            var edgeToEdgeController = mEdgeToEdgeControllerSupplier.get();
                            return edgeToEdgeController == null
                                    ? 0
                                    : edgeToEdgeController.getBottomInset();
                        },
                        getDesktopWindowStateManager(),
                        mWindowAndroid.getInsetObserver(),
                        /* enableLargeFormFactorUi= */ ChromeFeatureList
                                .sBottomSheetOnDesktopWindowing
                                .isEnabled());
        mBottomSheetControllerSupplier.set(bottomSheetController);
        mBottomSheetEdgeToEdgePadAdjuster =
                new EdgeToEdgePadAdjuster() {
                    @Override
                    public void overrideBottomInset(int inset) {}

                    @Override
                    public void overrideTopInset(int inset) {
                        bottomSheetController.onTopInsetChanged(inset);
                    }

                    @Override
                    public void destroy() {}
                };
        mEdgeToEdgeControllerSupplier.addSyncObserverAndCallIfNonNull(
                mCallbackController.makeCancelable(
                        edgeToEdgeController -> {
                            edgeToEdgeController.registerAdjuster(
                                    assertNonNull(mBottomSheetEdgeToEdgePadAdjuster));
                        }));
        BottomSheetControllerFactory.setExceptionReporter(
                ChromePureJavaExceptionReporter::reportJavaException);
        BottomSheetControllerFactory.attach(mWindowAndroid, getBottomSheetController());

        if (ChromeFeatureList.sAndroidAdaptiveUiTransitions.isEnabled()) {
            // One per window; attaches itself so AdaptiveUiController.from(mWindowAndroid) works.
            mAdaptiveUiController =
                    new AdaptiveUiControllerImpl(
                            mWindowAndroid,
                            mModalDialogManagerSupplier.get(),
                            bottomSheetController);
        }

        mBottomSheetManager =
                new BottomSheetManager(
                        bottomSheetController,
                        mActivityTabProvider,
                        mBrowserControlsManager,
                        mExpandedBottomSheetHelper,
                        mOmniboxFocusStateSupplier,
                        panelManagerSupplier,
                        mLayoutStateProviderOneShotSupplier,
                        mBottomControlsStacker,
                        isBottomSheetAsBrowserControlsEnabled());

        // TODO(crbug.com/40208738): Consider moving handler registration to feature code.
        assert mBackPressManager != null
                && !mBackPressManager.has(BackPressHandler.Type.BOTTOM_SHEET);
        BackPressHandler bottomSheetBackPressHandler =
                bottomSheetController.getBottomSheetBackPressHandler();
        if (bottomSheetBackPressHandler != null) {
            mBackPressManager.addHandler(
                    bottomSheetBackPressHandler, BackPressHandler.Type.BOTTOM_SHEET);
        }
    }

    /**
     * Returns whether the bottom sheet acting as browser controls is enabled for the current
     * activity.
     */
    protected boolean isBottomSheetAsBrowserControlsEnabled() {
        return false;
    }

    /** Returns whether the Android Edge To Edge Feature is supported for the current activity. */
    protected boolean supportsEdgeToEdge() {
        return false;
    }

    /**
     * Returns whether top inset edge-to-edge is supported for the current activity. Overridden in
     * {@link TabbedRootUiCoordinator} to return true.
     */
    protected boolean supportsTopInset() {
        return false;
    }

    /**
     * Returns whether to suppress the tab strip when Chrome starts. Overridden by the subclass that
     * needs the behavior.
     */
    protected boolean shouldSuppressTabStripAtStart() {
        return false;
    }

    /** Setup drawing using Android Edge-to-Edge. */
    @CallSuper
    protected void initializeEdgeToEdgeController() {
        if (mEdgeToEdgeControllerCreator != null) {
            // Clean up the creator before creating the controller to ensure the creator doesn't
            // receive insets again when the EdgeToEdgeController gets created, as the
            // controller re-triggers inset consumption during its initialization.
            mEdgeToEdgeControllerCreator.destroy();
            mEdgeToEdgeControllerCreator = null;
        }

        boolean eligible = false;
        if (shouldRecordBottomChinEligibilityOnCreate()) {
            eligible = EdgeToEdgeUtils.recordEligibilityOnCreateForBottomChin(mActivity);

            UmaSessionStats.registerSyntheticFieldTrial(
                    "EdgeToEdgeChinEligibility", eligible ? "Eligible" : "Not Eligible");
        }

        if (supportsEdgeToEdge()) {
            assert eligible || EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)
                    : "The edge-to-edge controller is being initialized, though it should not be"
                            + " eligible!";

            mEdgeToEdgeController =
                    EdgeToEdgeControllerFactory.create(
                            mActivity,
                            mWindowAndroid,
                            mActivityTabProvider.asObservable(),
                            mEdgeToEdgeManager,
                            mBrowserControlsManager,
                            mLayoutManagerSupplier,
                            mFullscreenManager,
                            getSideUiStateProviderSupplier());
            mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
            // TODO(crbug.com/498302496): Pass mEdgeToEdgeController directly to downstream
            // consumers (e.g. ToolbarManager, NewTabAnimationLayout) instead of using
            // TransitiveTopInsetProvider.
            if (EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled()
                    && mTopInsetProvider
                            instanceof TransitiveTopInsetProvider transitiveTopInsetProvider) {
                transitiveTopInsetProvider.set(mEdgeToEdgeController);
            }
            if (EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity)) {
                mEdgeToEdgeBottomChin = initializeEdgeToEdgeBottomChin();
                // Only check for missing navbar insets when the bottom chin is enabled to avoid
                // false positives when initialized solely for top edge-to-edge (e.g. 3-button nav).
                if (mEdgeToEdgeBottomChin != null) {
                    recordIfMissingNavigationBar();
                }
            }
            mEdgeToEdgeTopScalp = initializeEdgeToEdgeTopScalp();
        }
    }

    /**
     * Returns whether bottom-chin {@code OnCreateController} eligibility metrics should be
     * recorded. Returns {@code false} when {@link EdgeToEdgeController} is initialized solely for
     * top edge-to-edge (e.g. on 3-button navigation phones), where the bottom chin is unsupported
     * and recording would skew bottom-chin metrics in the {@code sEdgeToEdgeTopInset} Enabled arm.
     */
    private boolean shouldRecordBottomChinEligibilityOnCreate() {
        boolean initializedSolelyForTop =
                supportsTopInset()
                        && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)
                        && !EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity);
        return !initializedSolelyForTop;
    }

    private void recordIfMissingNavigationBar() {
        var rootInsets = mActivity.getWindow().getDecorView().getRootWindowInsets();
        assert rootInsets != null;

        var rootInsetsCompat = WindowInsetsCompat.toWindowInsetsCompat(rootInsets);
        Insets navigationBarInsets =
                rootInsetsCompat.getInsets(WindowInsetsCompat.Type.navigationBars());
        if (!navigationBarInsets.equals(Insets.NONE)) {
            return;
        }

        @MissingNavbarInsetsReason int reason;
        if (AppHeaderUtils.isAppInDesktopWindow(getDesktopWindowStateManager())) {
            reason = MissingNavbarInsetsReason.IN_DESKTOP_WINDOW;
        } else if (MultiWindowUtils.getInstance().isInMultiWindowMode(mActivity)) {
            reason = MissingNavbarInsetsReason.IN_MULTI_WINDOW;
        } else if (mFullscreenManager.getPersistentFullscreenMode()) {
            // Fullscreen mode can lead to empty system bar insets. Being in fullscreen mode during
            // activity recreation should be rare.
            reason = MissingNavbarInsetsReason.IN_FULLSCREEN;
        } else if (!MultiWindowUtils.isActivityVisible(mActivity)) {
            // When activity is not visible (during theme recreation) we could get empty system bar
            // insets.
            reason = MissingNavbarInsetsReason.ACTIVITY_NOT_VISIBLE;
        } else if (rootInsetsCompat
                .getInsets(WindowInsetsCompat.Type.systemBars())
                .equals(Insets.NONE)) {
            reason = MissingNavbarInsetsReason.SYSTEM_BAR_INSETS_EMPTY;
        } else {
            reason = MissingNavbarInsetsReason.OTHER;
        }

        EdgeToEdgeUtils.recordIfMissingNavigationBar(reason);
    }

    /** Initialize the bottom chin for Edge-to-Edge if supported by the subclass. */
    protected @Nullable Destroyable initializeEdgeToEdgeBottomChin() {
        return null;
    }

    /** Initialize the top scalp for Edge-to-Edge if supported by the subclass. */
    protected @Nullable Destroyable initializeEdgeToEdgeTopScalp() {
        return null;
    }

    /** Create a bottom chin for Edge-to-Edge. */
    protected SystemBarColorHelper createEdgeToEdgeBottomChin() {
        boolean defaultVisibility =
                !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)
                        || EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity);
        assert mWindowAndroid != null;
        assert mLayoutManager != null;
        InsetObserver insetObserver = mWindowAndroid.getInsetObserver();
        assert insetObserver != null;
        return EdgeToEdgeControllerFactory.createBottomChin(
                mActivity.findViewById(R.id.edge_to_edge_bottom_chin),
                mWindowAndroid.getKeyboardDelegate(),
                insetObserver,
                mLayoutManager,
                mLayoutManager::requestUpdate,
                mEdgeToEdgeControllerSupplier.get(),
                mBottomControlsStacker,
                mFullscreenManager,
                defaultVisibility);
    }

    /** Create a top scalp for Edge-to-Edge. */
    protected @Nullable SystemBarColorHelper createEdgeToEdgeTopScalp() {
        if (!EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                || !EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)) {
            return null;
        }
        assert mLayoutManager != null;
        EdgeToEdgeController edgeToEdgeController = mEdgeToEdgeControllerSupplier.get();
        assert edgeToEdgeController != null;
        return EdgeToEdgeControllerFactory.createTopScalp(
                mLayoutManager, mTopControlsStacker, edgeToEdgeController, mFullscreenManager);
    }

    /**
     * TODO(jinsukkim): remove/hide this in favor of wiring it directly.
     *
     * @return {@link TabObscuringHandler} object.
     */
    public TabObscuringHandler getTabObscuringHandler() {
        return mTabObscuringHandlerSupplier.get();
    }

    /** Returns the {@link BottomSheetController} for this activity. */
    public @Nullable ManagedBottomSheetController getBottomSheetController() {
        return mBottomSheetControllerSupplier.get();
    }

    /** Returns the {@link BottomSheetController} Supplier for this activity. */
    public MonotonicObservableSupplier<BottomSheetController> getBottomSheetControllerSupplier() {
        return SupplierUtils.upcast(mBottomSheetControllerSupplier, BottomSheetController.class);
    }

    /** Returns the {@link BottomControlsLayer} for the bottom sheet, or null if not available. */
    public @Nullable BottomControlsLayer getBottomSheetControlsLayer() {
        return mBottomSheetManager != null
                ? mBottomSheetManager.getBottomSheetControlsLayer()
                : null;
    }

    /** Returns the supplier for the {@link EphemeralTabCoordinator}. */
    public Supplier<@Nullable EphemeralTabCoordinator> getEphemeralTabCoordinatorSupplier() {
        return mEphemeralTabCoordinatorSupplier;
    }

    /** Returns the {@link FindToolbarManager} controlling find toolbar. */
    public @Nullable FindToolbarManager getFindToolbarManager() {
        if (mActivity == null) return null;
        return mFindToolbarManagerSupplier.hasValue() ? mFindToolbarManagerSupplier.get() : null;
    }

    /**
     * Returns the {@link FindToolbarManager} controlling find toolbar, creating it if needed, or
     * null if this coordinator has been destroyed.
     */
    public @Nullable FindToolbarManager getOrCreateFindToolbarManager() {
        // Creating the manager requires the activity, so do not resurrect it after destroy().
        // Any manager created earlier has already been destroyed by then (see destroy()), so it
        // must not be handed out either.
        if (mActivity == null) return null;
        return mFindToolbarManagerSupplier.get();
    }

    /** Returns the {@link ComposedBrowserControlsVisibilityDelegate} for tabbed activity. */
    public ComposedBrowserControlsVisibilityDelegate getAppBrowserControlsVisibilityDelegate() {
        if (mAppBrowserControlsVisibilityDelegate == null) {
            mAppBrowserControlsVisibilityDelegate = new ComposedBrowserControlsVisibilityDelegate();
        }
        return mAppBrowserControlsVisibilityDelegate;
    }

    /**
     * Gets the browser controls manager, creates it unless already created.
     *
     * @deprecated Instead, inject this directly to your constructor. If that's not possible, then
     *     use {@link BrowserControlsManagerSupplier}.
     */
    @Deprecated
    public BrowserControlsManager getBrowserControlsManager() {
        return mBrowserControlsManager;
    }

    /** Returns the {@link ScrimManager} to control scrims over the activity. */
    public ScrimManager getScrimManager() {
        return mScrimManagerSupplier.asNonNull().get();
    }

    /** Returns the {@link TopControlsStacker} that handles all layers for this instance. */
    public TopControlsStacker getTopControlsStacker() {
        return mTopControlsStacker;
    }

    public boolean getBookmarkBarVisibility() {
        return false;
    }

    /**
     * Initializes a glue logic that suppresses Contextual Search and hides the Page Zoom slider
     * while a Bottom Sheet feature is in action.
     */
    private void initBottomSheetObserver() {
        ManagedBottomSheetController bottomSheetController = mBottomSheetControllerSupplier.get();
        if (bottomSheetController == null) return;

        mBottomSheetObserver =
                new BottomSheetObserver() {
                    private boolean mOpened;

                    @Override
                    public void onSheetStateChanged(int newState, int reason) {
                        switch (newState) {
                            case SheetState.PEEK:
                            case SheetState.HALF:
                            case SheetState.FULL:
                                if (!mOpened) {
                                    mOpened = true;
                                    ContextualSearchManager manager =
                                            mContextualSearchManagerSupplier.get();
                                    if (manager != null) manager.onBottomSheetVisible(true);
                                }
                                break;
                            case SheetState.HIDDEN:
                                mOpened = false;
                                ContextualSearchManager manager =
                                        mContextualSearchManagerSupplier.get();
                                if (manager != null) manager.onBottomSheetVisible(false);
                                break;
                        }
                    }
                };
        bottomSheetController.addObserver(mBottomSheetObserver);
    }

    /** Initialize logic for hiding page zoom slider when snackbar is showing */
    private void initSnackbarObserver() {
        // On show snackbar, hide page zoom dialog
        SnackbarManager snackbarManager = mSnackbarManagerSupplier.get();
        assumeNonNull(snackbarManager);
        snackbarManager
                .isShowingSupplier()
                .addSyncObserverAndPostIfNonNull(
                        (Boolean isShowing) -> {
                            if (isShowing && mPageZoomBarCoordinator != null) {
                                mPageZoomBarCoordinator.hide();
                            }
                        });
    }

    /**
     * Initialize logic for changing page zoom slider margins when browser bottom controls are
     * showing
     */
    private void initBrowserControlsObserver() {
        mBrowserControlsObserver =
                new BrowserControlsStateProvider.Observer() {
                    @Override
                    public void onBottomControlsHeightChanged(
                            int bottomControlsHeight, int bottomControlsMinHeight) {
                        mPageZoomBarCoordinator.onBottomControlsHeightChanged(bottomControlsHeight);
                    }
                };
        mBrowserControlsManager.addObserver(mBrowserControlsObserver);
    }

    public OneshotSupplier<IncognitoReauthController> getIncognitoReauthControllerSupplier() {
        return mIncognitoReauthControllerOneshotSupplier;
    }

    /** Returns the supplier of {@link ReadAloudController}. */
    public MonotonicObservableSupplier<ReadAloudController> getReadAloudControllerSupplier() {
        return mReadAloudControllerSupplier;
    }

    /** Returns the {@link AppMenuHandler}. */
    public @Nullable AppMenuHandler getAppMenuHandler() {
        if (mAppMenuCoordinator != null) {
            return mAppMenuCoordinator.getAppMenuHandler();
        }
        return null;
    }

    /**
     * Saves the relevant UI state when the activity is recreated (e.g. due to device fold or dark
     * mode).
     *
     * @see ActivityRecreationController#prepareUiState().
     */
    public void prepareUiState() {
        mActivityRecreationController.prepareUiState();
    }

    /** Returns the content {@link View} currently shown in the side panel, if any. */
    protected @Nullable View getSidePanelContentView() {
        return null;
    }

    /**
     * Saves relevant information preserved by {@code RootUiCoordinator#prepareUiState()} to the
     * saved instance state bundle that will be used to restore the UI state after the activity is
     * recreated. This is expected to be invoked in {@code Activity#onSaveInstanceState(Bundle)}.
     *
     * @param outState The {@link Bundle} that is used to save state information.
     */
    public void onSaveInstanceState(Bundle outState) {
        assert mTabModelSelectorSupplier.get() != null;
        mActivityRecreationController.saveUiState(outState);
        if (mExclusiveAccessManager != null) {
            mExclusiveAccessManager.saveFullscreenState(outState);
        }
    }

    /**
     * Saves relevant information preserved by {@code RootUiCoordinator#prepareUiState()} to the
     * persistent bundle that will be used to restore the UI state after the activity is recreated.
     * This is expected to be invoked in {@code Activity#onSaveInstanceState(Bundle,
     * PersistableBundle)}.
     *
     * @param outPersistentState The {@link PersistableBundle} that is used to save state
     *     information.
     */
    public void onSavePersistentState(PersistableBundle outPersistentState) {
        mActivityRecreationController.savePersistentState(outPersistentState);
    }

    /**
     * Restores the relevant UI state when the activity is recreated on a device fold transition.
     *
     * @param savedInstanceState The {@link Bundle} that is used to restore the UI state.
     */
    public void restoreUiState(@Nullable Bundle savedInstanceState) {
        mActivityRecreationController.restoreUiState(savedInstanceState);
    }

    /**
     * Restores the relevant UI state when the activity is recreated after a device reboot or app
     * update.
     *
     * @param outPersistentState The {@link PersistableBundle} that is used to restore the UI state.
     */
    public void restorePersistentUiState(@Nullable PersistableBundle outPersistentState) {
        mActivityRecreationController.restorePersistentState(outPersistentState);
    }

    private void attemptToShowRestoreTabsPromo() {
        if (mRestoreTabsFeatureHelper == null) {
            mRestoreTabsFeatureHelper = new RestoreTabsFeatureHelper();
        }

        Supplier<Integer> gtsTabListModelSizeSupplier =
                () -> {
                    var tabSwitcher = mTabSwitcherSupplier.get();
                    if (tabSwitcher != null) {
                        return tabSwitcher.getTabSwitcherTabListModelSize();
                    }
                    return 0;
                };

        Callback<Integer> scrollGTSToRestoredTabsCallback =
                (tabListModelSize) -> {
                    var tabSwitcher = mTabSwitcherSupplier.get();
                    if (tabSwitcher != null) {
                        tabSwitcher.setTabSwitcherRecyclerViewPosition(
                                new RecyclerViewPosition(tabListModelSize, 0));
                    }
                };

        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        @Nullable TabModel regularTabModel =
                tabModelSelector != null ? tabModelSelector.getModel(/* incognito= */ false) : null;

        mRestoreTabsFeatureHelper.maybeShowPromo(
                mActivity,
                mProfileSupplier.get(),
                mTabCreatorManagerSupplier.asNonNull().get(),
                regularTabModel,
                getTabGroupUiActionHandlerSupplier(),
                assertNonNull(getBottomSheetController()),
                gtsTabListModelSizeSupplier,
                scrollGTSToRestoredTabsCallback,
                mModalDialogManagerSupplier);
    }

    /** Returns a supplier for the {@link TabGroupUiActionHandler} for this activity. */
    protected Supplier<@Nullable TabGroupUiActionHandler> getTabGroupUiActionHandlerSupplier() {
        return () -> null;
    }

    private boolean bringTabToFront(TabWindowInfo tabWindowInfo, GURL url) {
        return SearchActivityUtils.bringTabToFront(
                mActivity,
                mTabModelSelectorSupplier.get(),
                tabWindowInfo,
                url,
                TabSelectionType.FROM_OMNIBOX,
                /* onTabSwitched= */ null);
    }

    // Testing methods

    public @Nullable AppMenuCoordinator getAppMenuCoordinatorForTesting() {
        return mAppMenuCoordinator;
    }

    @SuppressWarnings("NullAway")
    public void destroyActivityForTesting() {
        // Actually destroying or finishing the activity hinders the shutdown process after
        // a test is done. Just null it out to give an effect of |onDestroy| being invoked.
        mActivity = null;
    }

    public BottomControlsStacker getBottomControlsStackerForTesting() {
        return mBottomControlsStacker;
    }

    public @Nullable AdaptiveToolbarUiCoordinator getAdaptiveToolbarUiCoordinatorForTesting() {
        return mAdaptiveToolbarUiCoordinator;
    }

    public @Nullable ActionRegistry getActionRegistryForTesting() {
        return mActionRegistry;
    }

    public @Nullable DataSharingTabManager getDataSharingTabManager() {
        // TabbedRootUiCoordinator returns non-null.
        return null;
    }

    /** Returns the entry point for all scrim interactions. */
    public MonotonicObservableSupplier<ScrimManager> getScrimManagerSupplier() {
        return mScrimManagerSupplier;
    }

    /** Returns a supplier of the share delegate. */
    public MonotonicObservableSupplier<ShareDelegate> getShareDelegateSupplier() {
        return mShareDelegateSupplier;
    }

    /** Returns the supplier of the omnibox focus state. */
    public NonNullObservableSupplier<Boolean> getOmniboxFocusStateSupplier() {
        return mOmniboxFocusStateSupplier;
    }

    public @Nullable ExclusiveAccessManager getExclusiveAccessManager() {
        return mExclusiveAccessManager;
    }

    public @Nullable OpenInAppMenuItemProvider getOpenInAppMenuItemProvider() {
        return mOpenInAppEntryPoint;
    }

    public @Nullable OmniboxChipManager getOmniboxChipManager() {
        return mOmniboxChipManager;
    }

    public @Nullable HandoffController getHandoffController() {
        return mHandoffController;
    }

    /**
     * Returns the {@link OneshotSupplier} for the {@link SideUiStateProvider}. Can return null if
     * the current activity does not support Side Panel.
     */
    protected @Nullable OneshotSupplier<SideUiStateProvider> getSideUiStateProviderSupplier() {
        return null;
    }

    /**
     * Returns the {@link OneshotSupplier} for {@link HubManager}, if supported by the current
     * activity.
     */
    protected @Nullable OneshotSupplier<HubManager> getHubManagerSupplier() {
        return null;
    }

    public void setScrimManagerForTesting(ScrimManager scrimManager) {
        mScrimManagerSupplier.set(scrimManager);
    }

    public void setPageZoomBarCoordinatorForTesting(PageZoomBarCoordinator pageZoomBarCoordinator) {
        mPageZoomBarCoordinator = pageZoomBarCoordinator;
    }

    public @Nullable ReaderModeBottomSheetManager initReaderModeBottomSheetManagerForTesting() {
        initReaderModeBottomSheetManager();
        return mReaderModeBottomSheetManager;
    }
}
