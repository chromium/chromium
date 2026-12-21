// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PersistableBundle;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.app.AppCompatActivity;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.shared_preferences.SharedPreferenceObserver;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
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
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.ChromeActivitySessionTracker;
import org.chromium.chrome.browser.ChromeInactivityTracker;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.SwipeRefreshHandler;
import org.chromium.chrome.browser.accessibility.PageZoomIphController;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ui.ActorOverlayCoordinator;
import org.chromium.chrome.browser.ai_overlay_dialog.AiOverlayDialogBridge;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkOpenerImpl;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarCoordinator;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarIphController;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarVisibilityProvider;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarVisibilityProvider.BookmarkBarVisibilityObserver;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BottomOverscrollHandler;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.collaboration.CollaborationControllerDelegateFactory;
import org.chromium.chrome.browser.collaboration.CollaborationControllerDelegateImpl;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.overlays.strip.GlicButtonContextMenuCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper.LeadingButtonDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.TabStripLayoutType;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulatorFactory;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksBridgeRegistrar;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabLauncherImpl;
import org.chromium.chrome.browser.data_sharing.DataSharingNotificationManager;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabGroupUtils;
import org.chromium.chrome.browser.data_sharing.DataSharingTabGroupsDelegate;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.data_sharing.InstantMessageDelegateFactory;
import org.chromium.chrome.browser.data_sharing.InstantMessageDelegateImpl;
import org.chromium.chrome.browser.desktop_site.DesktopSiteSettingsIphController;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.dragdrop.ChromeTabbedOnDragListener;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.extensions.ExtensionsUrlOverrideRegistryManagerFactory;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.gesturenav.BackActionDelegate;
import org.chromium.chrome.browser.gesturenav.GestureUserEducationIphController;
import org.chromium.chrome.browser.gesturenav.HistoryNavigationCoordinator;
import org.chromium.chrome.browser.gesturenav.NavigationSheet;
import org.chromium.chrome.browser.gesturenav.TabbedSheetDelegate;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicHelper;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceHandler;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.glic.GlicPrefNames;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.glic.ui.GlicUiCoordinator;
import org.chromium.chrome.browser.history.HistoryFeatures;
import org.chromium.chrome.browser.history.HistoryManagerUtils;
import org.chromium.chrome.browser.history.IncognitoHistoryDisclaimerCoordinator;
import org.chromium.chrome.browser.hub.HubManager;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthCoordinatorFactory;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthManager;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent;
import org.chromium.chrome.browser.language.AppLanguagePromoDialog;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityResultWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.lifetime.ApplicationLifetime;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.messages.MessageContainerCoordinator;
import org.chromium.chrome.browser.metrics.UmaSessionStats;
import org.chromium.chrome.browser.multiwindow.MultiInstanceIphController;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.CloseWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.multiwindow.TabbedStartupCoordinator;
import org.chromium.chrome.browser.night_mode.WebContentsDarkModeMessageController;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionController;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionController.RationaleDelegate;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionRationaleDialogController;
import org.chromium.chrome.browser.ntp.NewTabPageLocationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpSyncedThemeManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.NtpBackgroundDataSyncController;
import org.chromium.chrome.browser.offlinepages.indicator.OfflineIndicatorControllerV2;
import org.chromium.chrome.browser.offlinepages.indicator.OfflineIndicatorInProductHelpController;
import org.chromium.chrome.browser.omaha.UpdateMenuItemHelper;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateController;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateDiscoveryEvent;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateRestartScheduler;
import org.chromium.chrome.browser.omnibox.LocationBarEmbedder;
import org.chromium.chrome.browser.omnibox.OmniboxChipManager;
import org.chromium.chrome.browser.omnibox.OmniboxStub;
import org.chromium.chrome.browser.omnibox.UrlFocusChangeListener;
import org.chromium.chrome.browser.open_in_app.OpenInAppUtils;
import org.chromium.chrome.browser.open_in_app.TabbedOpenInAppEntryPoint;
import org.chromium.chrome.browser.page_info.ChromePageInfo;
import org.chromium.chrome.browser.page_info.ChromePageInfoHighlight;
import org.chromium.chrome.browser.pdf.PdfPageIphController;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerFactory;
import org.chromium.chrome.browser.privacy.settings.PrivacySettings;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.read_later.ReadLaterIphController;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.readaloud.ReadAloudIphController;
import org.chromium.chrome.browser.readaloud.ReadAloudMetrics.ReasonForStoppingPlayback;
import org.chromium.chrome.browser.reader_mode.ReaderModeIphController;
import org.chromium.chrome.browser.safe_browsing.AdvancedProtectionCoordinator;
import org.chromium.chrome.browser.search_engines.choice_screen.ChoiceDialogCoordinator;
import org.chromium.chrome.browser.selection.ChromeSelectionDropdownMenuDelegate;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextIphController;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfOmniboxIphController;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.status_indicator.StatusIndicatorCoordinator;
import org.chromium.chrome.browser.status_indicator.StatusIndicatorCoordinator.StatusIndicatorObserver;
import org.chromium.chrome.browser.subscriptions.CommerceSubscriptionsService;
import org.chromium.chrome.browser.subscriptions.CommerceSubscriptionsServiceFactory;
import org.chromium.chrome.browser.sync.synced_set_up.CrossDeviceSettingImporter;
import org.chromium.chrome.browser.tab.RequestDesktopUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseViewFactory;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManagerImpl;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetUtils;
import org.chromium.chrome.browser.tab_group_suggestion.toolbar.GroupSuggestionsButtonController;
import org.chromium.chrome.browser.tab_group_suggestion.toolbar.GroupSuggestionsButtonControllerFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncControllerImpl;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tab_ui.TabSwitcher;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoGroupSnackbarController;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.tasks.tab_management.FaviconResolver;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowChecker;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupFaviconCluster;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListFaviconResolverFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabSearchOverlayCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabSearchOverlayCoordinator.TabSearchEntryPoint;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherBackPressHandlerManager;
import org.chromium.chrome.browser.tasks.tab_management.TabUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabsActionDelegate;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabsSideUiCoordinator;
import org.chromium.chrome.browser.toolbar.ToolbarButtonInProductHelpController;
import org.chromium.chrome.browser.toolbar.ToolbarFeatures;
import org.chromium.chrome.browser.toolbar.ToolbarIntentMetadata;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarBehavior;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.ttc.TtcEntryPoint;
import org.chromium.chrome.browser.ttc.TtcSessionCoordinator;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.actions.ActionRegistry;
import org.chromium.chrome.browser.ui.actions.ActionUtils;
import org.chromium.chrome.browser.ui.app_rating.AppRatingPromoController;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBlocker;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeatureKey;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderCoordinator;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.enterprise_signals_disclaimer.StartupEnterpriseSignalsDisclaimerController;
import org.chromium.chrome.browser.ui.extensions.side_panel.ExtensionSidePanelManagerBridge;
import org.chromium.chrome.browser.ui.extensions.side_panel.ExtensionSidePanelManagerBridgeFactory;
import org.chromium.chrome.browser.ui.floating_pill.FloatingPillLayer;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.side_panel.AndroidSidePanelEnabledFn;
import org.chromium.chrome.browser.ui.side_panel.SidePanelContainerCoordinator;
import org.chromium.chrome.browser.ui.side_panel.SidePanelContainerCoordinatorFactory;
import org.chromium.chrome.browser.ui.side_panel.dev.SidePanelDevFeature;
import org.chromium.chrome.browser.ui.side_panel.dev.SidePanelDevFeatureFactory;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinatorFactory;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.side_ui.ViewMarginAdjusterForSideUi;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.ForcedSigninController;
import org.chromium.chrome.browser.ui.signin.FullscreenSigninPromoLauncher;
import org.chromium.chrome.browser.ui.system.StatusBarColorController.StatusBarColorProvider;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentHairlineCoordinator;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentHairlineCoordinatorFactory;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.chrome.browser.user_education.UserEducationUtils;
import org.chromium.chrome.browser.user_education.UserEducationUtils.OptionalPromoType;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.browser_ui.accessibility.PageZoomUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.widget.CoordinatorLayoutForPointer;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.TouchEventObserver;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.loading.LoadingFullscreenCoordinator;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.page_info.PageInfoController.OpenedFromSource;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncController;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.webapps.bottomsheet.PwaBottomSheetController;
import org.chromium.components.webapps.bottomsheet.PwaBottomSheetControllerFactory;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.edge_to_edge.SystemBarColorHelper;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.widget.ViewRectProvider;
import org.chromium.url.GURL;

import java.util.Collections;
import java.util.Set;
import java.util.function.BooleanSupplier;
import java.util.function.Function;
import java.util.function.IntSupplier;
import java.util.function.Supplier;

/** A {@link RootUiCoordinator} variant that controls tabbed-mode specific UI. */
@NullMarked
public class TabbedRootUiCoordinator extends RootUiCoordinator {
    // The tag length is restricted to be at most 20 characters.
    private static final String TAG = "TabbedRootUiCoord";
    private static boolean sDisableTopControlsAnimationForTesting;
    private final RootUiTabObserver mRootUiTabObserver;
    private final TabSwitcherBackPressHandlerManager mDragHandlerManager;
    private final SettableNonNullObservableSupplier<Boolean> mIsVerticalTabsActiveSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsGlicPinnedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Integer> mVerticalTabsWidthSupplier =
            ObservableSuppliers.createNonNull(0);
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;
    private @Nullable SharedPreferenceObserver mVerticalTabsPreferenceObserver;
    private @Nullable Callback<Boolean> mVerticalTabsActiveObserver;
    private @Nullable PauseResumeWithNativeObserver mPendingUnsuppressTabStripObserver;
    private @Nullable TabbedSystemUiCoordinator mSystemUiCoordinator;
    private @Nullable TabGroupSyncController mTabGroupSyncController;
    private final OneshotSupplierImpl<TabGroupUiActionHandler> mTabGroupUiActionHandlerSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<Boolean> mTabGroupSyncReadySupplier =
            new OneshotSupplierImpl<>();

    private @Nullable StatusIndicatorCoordinator mStatusIndicatorCoordinator;
    private @Nullable StatusIndicatorObserver mStatusIndicatorObserver;
    private @Nullable OfflineIndicatorControllerV2 mOfflineIndicatorController;
    private @Nullable OfflineIndicatorInProductHelpController
            mOfflineIndicatorInProductHelpController;
    private @Nullable LinkToTextIphController mLinkToTextIphController;
    private @Nullable ReadAloudIphController mReadAloudIphController;
    private @Nullable ReadLaterIphController mReadLaterIphController;
    private @Nullable SendTabToSelfOmniboxIphController mSendTabToSelfOmniboxIphController;
    private @Nullable DesktopSiteSettingsIphController mDesktopSiteSettingsIphController;
    private @Nullable PdfPageIphController mPdfPageIphController;
    private @Nullable UrlFocusChangeListener mUrlFocusChangeListener;
    private @Nullable UrlFocusChangeListener mActorUrlFocusChangeListener;
    private @Nullable ToolbarButtonInProductHelpController mToolbarButtonInProductHelpController;
    private @Nullable PwaBottomSheetController mPwaBottomSheetController;
    private @Nullable NotificationPermissionController mNotificationPermissionController;
    private @Nullable HistoryNavigationCoordinator mHistoryNavigationCoordinator;
    private @Nullable NavigationSheet mNavigationSheet;
    private @Nullable LayoutManagerImpl mLayoutManager;
    private @Nullable CommerceSubscriptionsService mCommerceSubscriptionsService;
    private @Nullable UndoGroupSnackbarController mUndoGroupSnackbarController;
    private @Nullable GestureUserEducationIphController mGestureUserEducationIphController;
    private @Nullable GlicButtonContextMenuCoordinator mGlicButtonContextMenuCoordinator;
    private @Nullable ToolbarControlContainer mControlContainer;
    private final InsetObserver mInsetObserver;
    private final Function<Tab, Boolean> mBackButtonShouldCloseTabFn;
    private final Callback<@Nullable Tab> mSendToBackground;
    private final LayoutStateProvider.LayoutStateObserver mGestureNavLayoutObserver;

    private final @Nullable MultiInstanceManager mMultiInstanceManager;
    private int mStatusIndicatorHeight;
    private final OneshotSupplier<HubManager> mHubManagerSupplier;
    private @Nullable NonNullObservableSupplier<Integer> mBottomOverviewColorSupplier;
    private @Nullable TouchEventObserver mDragDropTouchObserver;
    private @Nullable ChromeTabbedOnDragListener mChromeTabbedOnDragListener;
    private @Nullable ViewGroup mCoordinator;
    private final OneshotSupplierImpl<SystemBarColorHelper> mSystemBarColorHelperSupplier;

    @SuppressWarnings("UnusedVariable")
    private final OneshotSupplierImpl<SystemBarColorHelper> mTopScalpColorHelperSupplier;

    private final MonotonicObservableSupplier<ManualFillingComponent>
            mManualFillingComponentSupplier;
    private final DataSharingTabManager mDataSharingTabManager;
    private final Supplier<Boolean> mCanAnimateBrowserControls;
    protected @Nullable InstantMessageDelegateImpl mInstantMessageDelegateImpl;
    private @Nullable BookmarkBarCoordinator mBookmarkBarCoordinator;
    private @Nullable BookmarkBarIphController mBookmarkBarIphController;
    private @Nullable BookmarkBarVisibilityProvider mBookmarkBarVisibilityProvider;
    private @Nullable BookmarkBarVisibilityObserver mBookmarkBarVisibilityObserver;
    private @Nullable Supplier<Integer> mBookmarkBarHeightSupplier;
    private @Nullable LoadingFullscreenCoordinator mLoadingFullscreenCoordinator;
    private @Nullable BookmarkOpener mBookmarkOpener;
    private @Nullable TabBottomSheetManager mTabBottomSheetManager;
    private @Nullable Callback<ReadAloudController> mTabBottomSheetReadAloudControllerCallback;
    private @Nullable CoBrowseViewFactory mCoBrowseViewFactory;
    private final MonotonicObservableSupplier<BookmarkManagerOpener> mBookmarkManagerOpenerSupplier;
    private @Nullable AdvancedProtectionCoordinator mAdvancedProtectionCoordinator;
    private final KeyboardFocusRowManager mKeyboardFocusRowManager;
    private CharSequence mApplicationLabel;
    private @Nullable ForegroundPromoController mForegroundPromoController;
    private @Nullable StartupEnterpriseSignalsDisclaimerController
            mEnterpriseSignalsDisclaimerController;
    // Whether the App Rating promo is waiting on its segmentation result at startup.
    private boolean mAppRatingPromoPending;
    private final OneshotSupplier<ChromeInactivityTracker> mInactivityTrackerSupplier;
    private @Nullable CrossDeviceSettingImporter mCrossDeviceSettingImporter;
    private @Nullable SideUiCoordinator mSideUiCoordinator;
    private @Nullable WebContentHairlineCoordinator mWebContentHairlineCoordinator;
    private @Nullable SidePanelContainerCoordinator mSidePanelContainerCoordinator;
    private @Nullable SidePanelDevFeature mSidePanelDevFeature;
    private final OneshotSupplierImpl<Boolean> mTrackerInitializedOneshotSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<SideUiStateProvider> mSideUiStateProviderSupplier =
            new OneshotSupplierImpl<>();
    private @Nullable ViewMarginAdjusterForSideUi mSecondaryUiContainerMarginAdjuster;
    private @Nullable ViewMarginAdjusterForSideUi mTabModalContainerMarginAdjuster;
    private @Nullable BottomSheetContainerMarginAdjusterForSideUi
            mBottomSheetContainerMarginAdjuster;
    private @Nullable ContextualTasksBridgeRegistrar mContextualTasksBridgeRegistrar;
    private @Nullable GlicUiCoordinator mGlicUiCoordinator;
    private @Nullable FloatingPillLayer mFloatingPillLayer;
    private @Nullable TtcSessionCoordinator mTtcSessionCoordinator;
    private @Nullable ForcedSigninController mForcedSigninController;
    private @Nullable VerticalTabsSideUiCoordinator mVerticalTabsSideUiCoordinator;
    private @Nullable TabSearchOverlayCoordinator mTabSearchOverlayCoordinator;
    private final VerticalTabsActionDelegate mVerticalTabsActionDelegate;
    private final Runnable mOnTabLayoutAvailable;
    private final BooleanSupplier mIsWarmOnResumeSupplier;
    private @Nullable InAppUpdateController mInAppUpdateController;
    private @Nullable ActivityResultWithNativeObserver mInAppUpdateActivityResultObserver;
    private @Nullable PauseResumeWithNativeObserver mInAppUpdateResumeObserver;
    private boolean mInAppUpdateStartupCheckScheduled;
    private @Nullable IncognitoHistoryDisclaimerCoordinator mIncognitoHistoryDisclaimerCoordinator;

    // Activity tab observer that updates the current tab used by various UI components.
    private class RootUiTabObserver extends ActivityTabTabObserver {
        private @Nullable Tab mTab;

        private RootUiTabObserver(ActivityTabProvider activityTabProvider) {
            super(activityTabProvider);
        }

        @Override
        public void onObservingDifferentTab(@Nullable Tab tab) {
            swapToTab(tab);
            updateBookmarkBarVisibility();
        }

        @Override
        public void onTitleUpdated(Tab tab) {
            setActivityTitle(tab, /* isHub= */ false);
        }

        @Override
        public void onUrlUpdated(Tab tab) {
            updateBookmarkBarVisibility();
        }

        @Override
        public void onContentChanged(Tab tab) {
            updateBookmarkBarVisibility();
        }

        private void swapToTab(@Nullable Tab tab) {
            if (mTab != null && !mTab.isDestroyed()) {
                var swipeHandler = SwipeRefreshHandler.from(mTab);
                swipeHandler.setNavigationCoordinator(null);
                swipeHandler.setBottomOverscrollHandler(null);
                swipeHandler.setSideUiStateProvider(null);
            }
            mTab = tab;

            if (tab != null && !tab.isDestroyed()) {
                var swipeHandler = SwipeRefreshHandler.from(tab);
                swipeHandler.setNavigationCoordinator(mHistoryNavigationCoordinator);
                if (UiAndroidFeatureList.sReportBottomOverscrolls.isEnabled()) {
                    swipeHandler.setBottomOverscrollHandler(
                            new BottomOverscrollHandler(mBrowserControlsManager));
                }
                if (mSideUiStateProviderSupplier.get() != null) {
                    swipeHandler.setSideUiStateProvider(mSideUiStateProviderSupplier.get());
                }
            }
            setActivityTitle(tab, /* isHub= */ false);
        }

        private void setSideUiStateProvider(SideUiStateProvider provider) {
            if (mTab != null && !mTab.isDestroyed()) {
                SwipeRefreshHandler.from(mTab).setSideUiStateProvider(provider);
            }
        }

        @Override
        public void destroy() {
            if (mLayoutStateProvider != null && mGestureNavLayoutObserver != null) {
                mLayoutStateProvider.removeObserver(mGestureNavLayoutObserver);
            }
            if (mPrefChangeRegistrar != null) {
                mPrefChangeRegistrar.destroy();
                mPrefChangeRegistrar = null;
            }
            super.destroy();
            swapToTab(null);
        }
    }

    private static class BottomSheetContainerMarginAdjusterForSideUi
            extends ViewMarginAdjusterForSideUi implements LayoutStateProvider.LayoutStateObserver {
        private final Supplier<@Nullable SideUiCoordinator> mSideUiCoordinatorSupplier;
        private boolean mIsInHub;

        BottomSheetContainerMarginAdjusterForSideUi(
                View view, Supplier<@Nullable SideUiCoordinator> sideUiCoordinatorSupplier) {
            super(view);
            mSideUiCoordinatorSupplier = sideUiCoordinatorSupplier;
        }

        @Override
        public void onSideUiSpecsChangeStarted(
                SideUiCoordinator.SideUiSpecs sideUiSpecs,
                SideUiCoordinator.UiUpdateRequest request) {
            if (mIsInHub) {
                updateMarginsForSideUi(new SideUiCoordinator.SideUiSpecs(Collections.emptyMap()));
            } else {
                updateMarginsForSideUi(sideUiSpecs);
            }
        }

        @Override
        public void onStartedShowing(@LayoutType int layoutType) {
            if (layoutType == LayoutType.HUB) {
                mIsInHub = true;
                updateMarginsForSideUi(new SideUiCoordinator.SideUiSpecs(Collections.emptyMap()));
            }
        }

        @Override
        public void onStartedHiding(@LayoutType int layoutType) {
            if (layoutType == LayoutType.HUB) {
                mIsInHub = false;
                var sideUiCoordinator = mSideUiCoordinatorSupplier.get();
                if (sideUiCoordinator != null) {
                    updateMarginsForSideUi(sideUiCoordinator.getCurrentSideUiSpecs());
                }
            }
        }
    }

    /**
     * Construct a new TabbedRootUiCoordinator.
     *
     * @param activity The activity whose UI the coordinator is responsible for.
     * @param onOmniboxFocusChangedListener callback to invoke when Omnibox focus changes.
     * @param shareDelegateSupplier Supplies the {@link ShareDelegate}.
     * @param tabProvider The {@link ActivityTabProvider} to get current tab of the activity.
     * @param profileSupplier Supplier of the currently applicable profile.
     * @param bookmarkModelSupplier Supplier of the bookmark bridge for the current profile.
     * @param tabBookmarkerSupplier Supplier to trigger tab bookmarking workflows.
     * @param tabModelSelectorSupplier Supplies the {@link TabModelSelector}.
     * @param tabSwitcherSupplier Supplier of the {@link TabSwitcher}.
     * @param incognitoTabSwitcherSupplier Supplier of the incognito {@link TabSwitcher}.
     * @param hubManagerSupplier Supplier for the {@link HubManager}.
     * @param intentMetadataOneshotSupplier Supplier with information about the launching intent.
     * @param layoutStateProviderOneshotSupplier Supplier of the {@link LayoutStateProvider}.
     * @param browserControlsManager Manages the browser controls.
     * @param windowAndroid The current {@link WindowAndroid}.
     * @param activityResultTracker Tracker dispatching activity result callbacks.
     * @param chromeAndroidTaskSupplier Supplier for root multi-instance task coordination.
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
     * @param edgeToEdgeSupplier Supplies the {@link EdgeToEdgeController}.
     * @param topInsetProvider The {@link TopInsetProvider} instance.
     * @param systemBarColorHelperSupplier Supplies the {@link SystemBarColorHelper} for the
     *     edge-to-edge bottom chin.
     * @param topScalpColorHelperSupplier Supplies the {@link SystemBarColorHelper} for the
     *     edge-to-edge top scalp.
     * @param activityType The {@link ActivityType} for the activity.
     * @param isInOverviewModeSupplier Supplies whether the app is in overview mode.
     * @param appMenuDelegate The app menu delegate.
     * @param statusBarColorProvider Provides the status bar color.
     * @param ephemeralTabCoordinatorSupplier Supplies the {@link EphemeralTabCoordinator}.
     * @param intentRequestTracker Tracks intent requests.
     * @param insetObserver The {@link InsetObserver}.
     * @param backButtonShouldCloseTabFn Function which supplies whether or not the back button
     *     should close the tab.
     * @param sendToBackground Callback exiting the app and closing the tab.
     * @param initializeUiWithIncognitoColors Whether to initialize the UI with incognito colors.
     * @param backPressManager The {@link BackPressManager} handling back press.
     * @param dragHandlerManager The activity's shared handler for cancelling tab drags on ESC.
     * @param savedInstanceState The saved bundle for the last recorded state.
     * @param persistentState The persistent bundle for the last recorded state.
     * @param multiInstanceManager Manages multi-instance mode.
     * @param manualFillingComponentSupplier Supplies the {@link ManualFillingComponent} for
     *     interacting with non-popup filling UI.
     * @param edgeToEdgeManager Manages core edge-to-edge state and logic.
     * @param bookmarkManagerOpenerSupplier Supplies {@link BookmarkManagerOpener}.
     * @param xrSpaceModeObservableSupplier Supplies current XR space mode status. True for XR full
     *     space mode, false otherwise.
     * @param inactivityTrackerSupplier Supplier tracking background and inactive duration.
     * @param bottomBarHostManager Manager hosting and sizing the bottom bar container.
     * @param verticalTabsActionDelegate Delegate to handle actions from the vertical tabs UI.
     * @param urlBarVisibleSupplier Supplier indicating if the omnibox URL bar is visible.
     * @param onTabLayoutAvailable Runnable to invoke when the tab layout UI is ready.
     * @param isWarmOnResumeSupplier Supplier indicating whether the activity is warm on resume.
     * @param launchCauseSupplier Supplier for the current {@code LaunchCause}.
     */
    public TabbedRootUiCoordinator(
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
            OneshotSupplier<HubManager> hubManagerSupplier,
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
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            AppMenuBlocker appMenuBlocker,
            BooleanSupplier supportsAppMenuSupplier,
            MonotonicObservableSupplier<TabCreatorManager> tabCreatorManagerSupplier,
            FullscreenManager fullscreenManager,
            MonotonicObservableSupplier<CompositorViewHolder> compositorViewHolderSupplier,
            Supplier<@Nullable TabContentManager> tabContentManagerSupplier,
            MonotonicObservableSupplier<SnackbarManager> snackbarManagerSupplier,
            SettableMonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            TopInsetProvider topInsetProvider,
            OneshotSupplierImpl<SystemBarColorHelper> systemBarColorHelperSupplier,
            OneshotSupplierImpl<SystemBarColorHelper> topScalpColorHelperSupplier,
            @ActivityType int activityType,
            Supplier<Boolean> isInOverviewModeSupplier,
            AppMenuDelegate appMenuDelegate,
            StatusBarColorProvider statusBarColorProvider,
            SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
                    ephemeralTabCoordinatorSupplier,
            IntentRequestTracker intentRequestTracker,
            InsetObserver insetObserver,
            Function<Tab, Boolean> backButtonShouldCloseTabFn,
            Callback<@Nullable Tab> sendToBackground,
            boolean initializeUiWithIncognitoColors,
            BackPressManager backPressManager,
            TabSwitcherBackPressHandlerManager dragHandlerManager,
            @Nullable Bundle savedInstanceState,
            @Nullable PersistableBundle persistentState,
            @Nullable MultiInstanceManager multiInstanceManager,
            MonotonicObservableSupplier<ManualFillingComponent> manualFillingComponentSupplier,
            EdgeToEdgeManager edgeToEdgeManager,
            MonotonicObservableSupplier<BookmarkManagerOpener> bookmarkManagerOpenerSupplier,
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier,
            OneshotSupplier<ChromeInactivityTracker> inactivityTrackerSupplier,
            @Nullable BottomBarHostManager bottomBarHostManager,
            VerticalTabsActionDelegate verticalTabsActionDelegate,
            Supplier<Boolean> urlBarVisibleSupplier,
            Runnable onTabLayoutAvailable,
            BooleanSupplier isWarmOnResumeSupplier,
            IntSupplier launchCauseSupplier) {
        super(
                activity,
                onOmniboxFocusChangedListener,
                shareDelegateSupplier,
                tabProvider,
                profileSupplier,
                bookmarkModelSupplier,
                tabBookmarkerSupplier,
                tabModelSelectorSupplier,
                tabSwitcherSupplier,
                incognitoTabSwitcherSupplier,
                intentMetadataOneshotSupplier,
                layoutStateProviderOneshotSupplier,
                browserControlsManager,
                windowAndroid,
                activityResultTracker,
                chromeAndroidTaskSupplier,
                activityLifecycleDispatcher,
                multiWindowModeStateDispatcher,
                layoutManagerSupplier,
                menuOrKeyboardActionController,
                activityThemeColorSupplier,
                modalDialogManagerSupplier.asNonNull(),
                appMenuBlocker,
                supportsAppMenuSupplier,
                tabCreatorManagerSupplier,
                fullscreenManager,
                compositorViewHolderSupplier,
                tabContentManagerSupplier,
                snackbarManagerSupplier,
                edgeToEdgeSupplier,
                topInsetProvider,
                activityType,
                isInOverviewModeSupplier,
                appMenuDelegate,
                statusBarColorProvider,
                intentRequestTracker,
                ephemeralTabCoordinatorSupplier,
                initializeUiWithIncognitoColors,
                backPressManager,
                savedInstanceState,
                persistentState,
                initHubOverviewColorSupplier(
                        hubManagerSupplier, HubManager::getHubOverviewColorSupplier),
                edgeToEdgeManager,
                xrSpaceModeObservableSupplier,
                initAppHeaderCoordinator(
                        activity,
                        savedInstanceState,
                        persistentState,
                        edgeToEdgeManager.getEdgeToEdgeStateProvider(),
                        browserControlsManager,
                        insetObserver,
                        activityLifecycleDispatcher,
                        multiInstanceManager),
                bottomBarHostManager);

        // Match ToolbarManager, which builds the bottom bar only when the host manager exists.
        if (bottomBarHostManager != null) {
            if (BottomBarConfigUtils.shouldShowOnGts()) {
                Function<HubManager, NonNullObservableSupplier<Integer>> supplierGetter =
                        hubManager -> assumeNonNull(hubManager.getHubBottomOverviewColorSupplier());
                mBottomOverviewColorSupplier =
                        initHubOverviewColorSupplier(hubManagerSupplier, supplierGetter);
            }
            mActionRegistry = new ActionRegistry();
            ActionUtils.registerBottomBarActions(mActionRegistry);
        }

        mInsetObserver = insetObserver;
        mBackButtonShouldCloseTabFn = backButtonShouldCloseTabFn;
        mSendToBackground = sendToBackground;

        mStatusBarColorController.maybeInitializeForCustomizedNtp(
                NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(
                        windowAndroid,
                        DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity)));
        mCanAnimateBrowserControls =
                () -> {
                    // These null checks prevent any exceptions that may be caused by callbacks
                    // after destruction.
                    if (mActivity == null || mActivityTabProvider == null) return false;
                    final Tab tab = mActivityTabProvider.get();
                    return tab != null && tab.isUserInteractable() && !tab.isNativePage();
                };

        getAppBrowserControlsVisibilityDelegate()
                .addDelegate(browserControlsManager.getBrowserVisibilityDelegate());
        mRootUiTabObserver = new RootUiTabObserver(tabProvider);
        mGestureNavLayoutObserver =
                new LayoutStateProvider.LayoutStateObserver() {
                    @Override
                    public void onStartedShowing(int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            assert mHistoryNavigationCoordinator != null;
                            mHistoryNavigationCoordinator.reset();
                            setActivityTitle(/* tab= */ null, /* isHub= */ true);
                        }
                    }
                };
        mMultiInstanceManager = multiInstanceManager;
        mDragHandlerManager = dragHandlerManager;
        mHubManagerSupplier = hubManagerSupplier;
        mStatusBarColorController.setAllowToolbarColorOnTablets(true);
        mSystemBarColorHelperSupplier = systemBarColorHelperSupplier;
        mTopScalpColorHelperSupplier = topScalpColorHelperSupplier;
        mManualFillingComponentSupplier = manualFillingComponentSupplier;
        mInactivityTrackerSupplier = inactivityTrackerSupplier;
        mVerticalTabsActionDelegate = verticalTabsActionDelegate;
        mOnTabLayoutAvailable = onTabLayoutAvailable;
        mIsWarmOnResumeSupplier = isWarmOnResumeSupplier;

        DataSharingTabGroupsDelegate dataSharingTabGroupsDelegate =
                createDataSharingTabGroupsDelegate();

        Callback<Callback<Boolean>> startAccountRefreshCallback =
                (Callback<Boolean> successCallback) -> {
                    assert getDataSharingTabManager() != null;
                    var profile = mProfileSupplier.get();
                    assert profile != null;
                    IdentityManager identityManager =
                            IdentityServicesProvider.get().getIdentityManager(profile);
                    assumeNonNull(identityManager);
                    @Nullable AccountInfo primaryAccountInfo =
                            identityManager.getPrimaryAccountInfo();
                    if (primaryAccountInfo == null) {
                        // Can happen in case of a race condition between a sign-out (because the
                        // primary account got removed from the device) and the user interacting
                        // with the collaboration coordinator.
                        successCallback.onResult(false);
                        return;
                    }
                    AccountManagerFacadeProvider.getInstance()
                            .updateCredentials(
                                    primaryAccountInfo.getId(), mActivity, successCallback);
                };

        CollaborationControllerDelegateFactory collaborationControllerDelegateFactory =
                (flowType, switchToTabSwitcherCallback) -> {
                    assert getDataSharingTabManager() != null;
                    return new CollaborationControllerDelegateImpl(
                            mActivity,
                            flowType,
                            getDataSharingTabManager(),
                            SigninAndHistorySyncActivityLauncherImpl.get(),
                            getLoadingFullscreenCoordinator(),
                            switchToTabSwitcherCallback,
                            startAccountRefreshCallback);
                };

        mDataSharingTabManager =
                new DataSharingTabManager(
                        mTabModelSelectorSupplier,
                        dataSharingTabGroupsDelegate,
                        getBottomSheetControllerSupplier(),
                        mShareDelegateSupplier,
                        mWindowAndroid,
                        mActivity.getResources(),
                        mTabGroupUiActionHandlerSupplier,
                        collaborationControllerDelegateFactory);

        mBookmarkManagerOpenerSupplier = bookmarkManagerOpenerSupplier;

        mKeyboardFocusRowManager =
                new KeyboardFocusRowManager(
                        () -> mBookmarkBarCoordinator, // Gets current mBookmarkBarCoordinator
                        compositorViewHolderSupplier,
                        () -> mMessageContainerCoordinator,
                        modalDialogManagerSupplier,
                        () -> mSidePanelContainerCoordinator,
                        mSideUiStateProviderSupplier,
                        () -> assumeNonNull(mLayoutManager).getStripLayoutHelperManager(),
                        mTabObscuringHandlerSupplier.get(),
                        () -> mToolbarManager, // Gets current value of mToolbarManager
                        urlBarVisibleSupplier,
                        () -> mVerticalTabsSideUiCoordinator);

        mForegroundPromoController =
                new ForegroundPromoController(
                        mActivity,
                        mProfileSupplier,
                        mInactivityTrackerSupplier,
                        mTrackerInitializedOneshotSupplier,
                        getBottomSheetControllerSupplier(),
                        mSnackbarManagerSupplier,
                        mActivityLifecycleDispatcher,
                        launchCauseSupplier);

        new OneShotCallback<>(mProfileSupplier, this::waitForTrackerInit);

        if (ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()) {
            mApplicationLabel =
                    mActivity
                            .getPackageManager()
                            .getApplicationLabel(mActivity.getApplicationInfo());
        } else {
            try {
                PackageManager packageManager = mActivity.getPackageManager();
                ApplicationInfo applicationInfo =
                        packageManager.getApplicationInfo(mActivity.getPackageName(), 0);
                mApplicationLabel = packageManager.getApplicationLabel(applicationInfo);
            } catch (PackageManager.NameNotFoundException e) {
                Log.w(TAG, "Error getting application info", e);
                mApplicationLabel = mActivity.getResources().getString(R.string.app_name);
            }
        }

        initInAppUpdateObservers();
    }

    @Override
    @SuppressWarnings("NullAway")
    public void onDestroy() {
        destroyInAppUpdate();

        if (mVerticalTabsPreferenceObserver != null) {
            mVerticalTabsPreferenceObserver.destroy();
            mVerticalTabsPreferenceObserver = null;
        }
        setTabLayoutSwitchingInProgress(false);
        maybeClearPendingTabStripUnsuppression();
        if (mOpenInAppEntryPoint != null) {
            mOpenInAppEntryPoint.destroy();
            mOpenInAppEntryPoint = null;
        }

        if (mOmniboxChipManager != null) {
            mOmniboxChipManager = null;
        }

        if (mSystemUiCoordinator != null) mSystemUiCoordinator.destroy();

        if (mOfflineIndicatorController != null) {
            mOfflineIndicatorController.destroy();
        }

        if (mTabGroupSyncController != null) {
            mTabGroupSyncController.destroy();
            mTabGroupSyncController = null;
        }

        if (mToolbarManager != null) {
            mToolbarManager.getOmniboxStub().removeUrlFocusChangeListener(mUrlFocusChangeListener);
            if (mActorUrlFocusChangeListener != null) {
                OmniboxStub omniboxStub = mToolbarManager.getOmniboxStub();
                if (omniboxStub != null) {
                    omniboxStub.removeUrlFocusChangeListener(mActorUrlFocusChangeListener);
                }
                mActorUrlFocusChangeListener = null;
            }
        }

        if (mOfflineIndicatorInProductHelpController != null) {
            mOfflineIndicatorInProductHelpController.destroy();
        }
        if (mLinkToTextIphController != null) {
            mLinkToTextIphController.destroy();
            mLinkToTextIphController = null;
        }
        if (mStatusIndicatorCoordinator != null) {
            mStatusIndicatorCoordinator.removeObserver(mStatusIndicatorObserver);
            mStatusIndicatorCoordinator.removeObserver(mStatusBarColorController);
            mStatusIndicatorCoordinator.destroy();
        }

        if (mToolbarButtonInProductHelpController != null) {
            mToolbarButtonInProductHelpController.destroy();
        }

        if (mReadAloudIphController != null) {
            mReadAloudIphController.destroy();
        }

        if (mSendTabToSelfOmniboxIphController != null) {
            mSendTabToSelfOmniboxIphController.destroy();
            mSendTabToSelfOmniboxIphController = null;
        }

        if (mRootUiTabObserver != null) mRootUiTabObserver.destroy();

        if (mPwaBottomSheetController != null) {
            PwaBottomSheetControllerFactory.detach(mPwaBottomSheetController);
        }

        if (mHistoryNavigationCoordinator != null) {
            TouchEventObserver obs = mHistoryNavigationCoordinator.getTouchEventObserver();
            var compositorViewHolder = mCompositorViewHolderSupplier.get();
            if (compositorViewHolder != null && obs != null) {
                compositorViewHolder.removeTouchEventObserver(obs);
            }
            mHistoryNavigationCoordinator.destroy();
            mHistoryNavigationCoordinator = null;
        }

        if (mUndoGroupSnackbarController != null) {
            mUndoGroupSnackbarController.destroy();
        }

        if (mCommerceSubscriptionsService != null) {
            mCommerceSubscriptionsService.destroy();
            mCommerceSubscriptionsService = null;
        }

        if (mNotificationPermissionController != null) {
            NotificationPermissionController.detach(mNotificationPermissionController);
            mNotificationPermissionController = null;
        }

        if (mDesktopSiteSettingsIphController != null) {
            mDesktopSiteSettingsIphController.destroy();
            mDesktopSiteSettingsIphController = null;
        }

        if (mPdfPageIphController != null) {
            mPdfPageIphController.destroy();
            mPdfPageIphController = null;
        }

        if (mCoordinator != null && mDragDropTouchObserver != null) {
            ((CoordinatorLayoutForPointer) mCoordinator)
                    .removeTouchEventObserver(mDragDropTouchObserver);
            mDragDropTouchObserver = null;
        }
        mChromeTabbedOnDragListener = null;

        mDataSharingTabManager.destroy();

        if (mInstantMessageDelegateImpl != null) {
            mInstantMessageDelegateImpl.detachWindow(mWindowAndroid);
        }

        if (mBookmarkBarVisibilityProvider != null) {
            if (mBookmarkBarCoordinator != null) {
                mBookmarkBarVisibilityProvider.removeObserver(mBookmarkBarCoordinator);
            }
            mBookmarkBarVisibilityProvider.removeObserver(mBookmarkBarVisibilityObserver);
            mBookmarkBarVisibilityProvider.destroy();
            mBookmarkBarVisibilityProvider = null;
        }

        if (mBookmarkBarCoordinator != null) {
            mBookmarkBarCoordinator.destroy();
            mBookmarkBarCoordinator = null;
            mBookmarkOpener = null;
            if (mToolbarManager != null) {
                mToolbarManager.setBookmarkBarHeightSupplier(null);
            }
        }

        if (mLoadingFullscreenCoordinator != null) {
            mLoadingFullscreenCoordinator.destroy();
            mLoadingFullscreenCoordinator = null;
        }

        if (mAdvancedProtectionCoordinator != null) {
            mAdvancedProtectionCoordinator.destroy();
            mAdvancedProtectionCoordinator = null;
        }

        if (mBookmarkBarIphController != null) {
            mBookmarkBarIphController.destroy();
            mBookmarkBarIphController = null;
        }

        if (mForegroundPromoController != null) {
            mForegroundPromoController.destroy();
            mForegroundPromoController = null;
        }

        if (mEnterpriseSignalsDisclaimerController != null) {
            mEnterpriseSignalsDisclaimerController.destroy();
            mEnterpriseSignalsDisclaimerController = null;
        }

        if (mTabBottomSheetReadAloudControllerCallback != null) {
            mReadAloudControllerSupplier.removeObserver(mTabBottomSheetReadAloudControllerCallback);
            mTabBottomSheetReadAloudControllerCallback = null;
        }

        if (mTabBottomSheetManager != null) {
            mTabBottomSheetManager.destroy();
            mTabBottomSheetManager = null;
        }

        if (mContextualTasksBridgeRegistrar != null) {
            mContextualTasksBridgeRegistrar.destroy();
            mContextualTasksBridgeRegistrar = null;
        }

        if (mCoBrowseViewFactory != null) {
            mCoBrowseViewFactory.destroy();
            mCoBrowseViewFactory = null;
        }

        if (mCrossDeviceSettingImporter != null) {
            mCrossDeviceSettingImporter.destroy();
            mCrossDeviceSettingImporter = null;
        }

        if (mGlicUiCoordinator != null) {
            mGlicUiCoordinator.destroy();
            mGlicUiCoordinator = null;
        }

        if (mTtcSessionCoordinator != null) {
            mTtcSessionCoordinator.destroy();
            mTtcSessionCoordinator = null;
        }

        if (mFloatingPillLayer != null) {
            mFloatingPillLayer.destroy();
            mFloatingPillLayer = null;
        }

        if (mGlicButtonContextMenuCoordinator != null) {
            mGlicButtonContextMenuCoordinator.dismiss();
            mGlicButtonContextMenuCoordinator = null;
        }

        if (mGestureUserEducationIphController != null) {
            mGestureUserEducationIphController.destroy();
            mGestureUserEducationIphController = null;
        }

        if (mForcedSigninController != null) {
            mForcedSigninController.destroy();
            mForcedSigninController = null;
        }

        if (mControlContainer != null) {
            mControlContainer.setVerticalTabsContainerWidthSupplier(null);
            mControlContainer = null;
        }

        // The hairline observes SideUiCoordinator, so it must be destroyed first.
        destroyWebContentHairline();
        destroySideUi();
        if (mIncognitoHistoryDisclaimerCoordinator != null) {
            mIncognitoHistoryDisclaimerCoordinator.destroy();
            mIncognitoHistoryDisclaimerCoordinator = null;
        }

        super.onDestroy();
    }

    @Override
    public void onPostInflationStartup() {
        super.onPostInflationStartup();

        ToolbarManager toolbarManager = mToolbarManager;
        assert toolbarManager != null;

        var bottomSheetController = getBottomSheetController();
        assert bottomSheetController != null;
        mSystemUiCoordinator =
                new TabbedSystemUiCoordinator(
                        mActivity.getWindow(),
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mLayoutManagerSupplier,
                        mFullscreenManager,
                        mEdgeToEdgeControllerSupplier,
                        mBottomControlsStacker,
                        mBrowserControlsManager,
                        mContextualSearchManagerSupplier,
                        bottomSheetController,
                        toolbarManager.getLocationBar().getOmniboxSuggestionsVisualState(),
                        mManualFillingComponentSupplier.get(),
                        mBottomOverviewColorSupplier != null
                                ? mBottomOverviewColorSupplier
                                : mOverviewColorSupplier,
                        mInsetObserver,
                        mEdgeToEdgeManager.getEdgeToEdgeSystemBarColorHelper());
    }

    @Override
    @EnsuresNonNull("mToolbarManager")
    protected void initializeToolbar() {
        mControlContainer = mActivity.findViewById(R.id.control_container);
        if (OpenInAppUtils.isOpenInAppAvailable()) {
            assert mControlContainer != null;

            ViewGroup omniboxChipContainer =
                    mControlContainer.findViewById(R.id.omnibox_chip_container);
            LocationBarEmbedder locationBarEmbedder = mActivity.findViewById(R.id.toolbar);
            mOmniboxChipManager = new OmniboxChipManager(omniboxChipContainer, locationBarEmbedder);
        }

        super.initializeToolbar();
        if (mControlContainer != null) {
            mControlContainer.setIsVerticalTabsActiveSupplier(mIsVerticalTabsActiveSupplier);
            mControlContainer.setVerticalTabsContainerWidthSupplier(mVerticalTabsWidthSupplier);
        }

        if (AndroidSidePanelEnabledFn.isEnabled()
                || VerticalTabUtils.isVerticalTabsEligible(mActivity)) {
            mToolbarManager.setSideUiStateProviderSupplier(mSideUiStateProviderSupplier);
        }

        mActorUrlFocusChangeListener =
                new UrlFocusChangeListener() {
                    @Override
                    public void onUrlFocusChange(boolean hasFocus) {
                        if (hasFocus) {
                            ActorMetrics.recordOmniboxFocus(mActivityTabProvider.get());
                        }
                    }
                };
        mToolbarManager
                .getOmniboxStubSupplier()
                .onAvailable(
                        omniboxStub -> {
                            if (mActorUrlFocusChangeListener != null) {
                                omniboxStub.addUrlFocusChangeListener(mActorUrlFocusChangeListener);
                            }
                        });
    }

    @Override
    protected void onFindToolbarShown() {
        super.onFindToolbarShown();
        EphemeralTabCoordinator coordinator = mEphemeralTabCoordinatorSupplier.get();
        if (coordinator != null && coordinator.isOpened()) coordinator.close();
    }

    @Override
    public int getControlContainerHeightResource() {
        return R.dimen.control_container_height;
    }

    @Override
    protected boolean canContextualSearchPromoteToNewTab() {
        return true;
    }

    @Override
    public DataSharingTabManager getDataSharingTabManager() {
        return mDataSharingTabManager;
    }

    /**
     * Returns the {@link LoadingFullscreenCoordinator} to control loading over the activity, lazily
     * creating it the first time a client asks for it, or {@code null} if it cannot be created (for
     * example, after {@link #onDestroy()} when the activity is gone or the loading view stub is
     * missing).
     */
    public @Nullable LoadingFullscreenCoordinator getLoadingFullscreenCoordinator() {
        if (mActivity == null) return null;
        if (mLoadingFullscreenCoordinator != null) return mLoadingFullscreenCoordinator;

        ViewStub loadingStub = mActivity.findViewById(R.id.loading_stub);
        if (loadingStub == null) return null;

        loadingStub.setLayoutResource(R.layout.loading_fullscreen);
        loadingStub.inflate();

        mLoadingFullscreenCoordinator =
                new LoadingFullscreenCoordinator(
                        mActivity,
                        getScrimManager(),
                        mActivity.findViewById(R.id.loading_fullscreen_container));
        return mLoadingFullscreenCoordinator;
    }

    /** Show navigation history sheet. */
    public void showFullHistorySheet() {
        if (mActivity == null) return;
        Tab tab = mActivityTabProvider.get();
        if (tab == null
                || tab.getWebContents() == null
                || !tab.isUserInteractable()
                || tab.getContentView() == null) return;
        Profile profile = tab.getProfile();
        mNavigationSheet =
                NavigationSheet.create(
                        tab.getContentView(),
                        mActivity,
                        getBottomSheetControllerSupplier(),
                        profile);
        mNavigationSheet.setDelegate(
                new TabbedSheetDelegate(
                        tab,
                        aTab ->
                                HistoryManagerUtils.showHistoryManager(
                                        mWindowAndroid, aTab, aTab.getProfile()),
                        mActivity.getResources().getString(R.string.show_full_history)));
        if (!mNavigationSheet.startAndExpand(/* forward= */ false, /* animate= */ true)) {
            mNavigationSheet = null;
        } else {
            var controller = getBottomSheetController();
            assert controller != null;
            controller.addObserver(
                    new BottomSheetObserver() {
                        @Override
                        public void onSheetClosed(int reason) {
                            var bottomSheetController = getBottomSheetController();
                            assumeNonNull(bottomSheetController);
                            bottomSheetController.removeObserver(this);
                            mNavigationSheet = null;
                        }
                    });
        }
    }

    @Override
    public void onInflationComplete() {
        mCoordinator = mActivity.findViewById(R.id.coordinator);
        maybeMoveMiniPlayerBehindLowerBottomControls();

        super.onInflationComplete();

        if (OpenInAppUtils.isOpenInAppAvailable()) {
            var omniboxChipManager = mOmniboxChipManager;
            assert omniboxChipManager != null;
            mOpenInAppEntryPoint =
                    new TabbedOpenInAppEntryPoint(
                            mActivityTabProvider.asObservable(), omniboxChipManager, mActivity);
        }

        if (AndroidSidePanelEnabledFn.isEnabled()
                || VerticalTabUtils.isVerticalTabsEligible(mActivity)) {
            mCompositorViewHolderSupplier
                    .asNonNull()
                    .get()
                    .setSideUiStateProviderSupplier(mSideUiStateProviderSupplier);
        }
    }

    @Override
    public void onFinishNativeInitialization() {
        super.onFinishNativeInitialization();
        assert mLayoutManager != null;

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_UPDATE_FLOW)) {
            scheduleInAppUpdateDeferredStartup();
        } else if (InAppUpdateRestartScheduler.hasPendingCleanup()) {
            DeferredStartupHandler.getInstance()
                    .addDeferredTask(InAppUpdateRestartScheduler::onFeatureDisabled);
        }

        mAdvancedProtectionCoordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, PrivacySettings.class);

        UmaSessionStats.registerSyntheticFieldTrial(
                "AndroidNavigationMode",
                UiUtils.isGestureNavigationMode(mActivity.getWindow())
                        ? "GestureNav"
                        : "ThreeButton");

        if (VerticalTabUtils.isVerticalTabsEligible(mActivity)) {
            boolean enabled = VerticalTabUtils.isVerticalTabsEnabled(mActivity);
            UmaSessionStats.registerSyntheticFieldTrial(
                    "VerticalTabsAndroid", enabled ? "Enabled" : "Disabled");
        }

        CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.asNonNull().get();
        mHistoryNavigationCoordinator =
                HistoryNavigationCoordinator.create(
                        mWindowAndroid,
                        mActivityLifecycleDispatcher,
                        compositorViewHolder,
                        mCallbackController.makeCancelable(
                                () -> {
                                    assumeNonNull(mLayoutManager);
                                    var activeLayout = mLayoutManager.getActiveLayout();
                                    if (activeLayout != null) activeLayout.requestUpdate();
                                }),
                        mActivityTabProvider.asObservable(),
                        mInsetObserver,
                        new BackActionDelegate() {
                            @Override
                            public @ActionType int getBackActionType(Tab tab) {
                                if (tab.canGoBack()) {
                                    return ActionType.NAVIGATE_BACK;
                                }
                                // On desktop Android, back actions should not close tabs or
                                // minimize the Chrome app.
                                if (ChromeFeatureList.sBackGestureReflectsDesktopBehavior
                                                .isEnabled()
                                        && DeviceInfo.isDesktop()) {
                                    return ActionType.NONE;
                                }
                                return getBackActionTypeForNonNavigableTab(tab);
                            }

                            @Override
                            public void onBackGesture(Tab tab) {
                                // Back navigation gesture performs only history navigation or
                                // closing the current tab/chrome. Other actions back button can do
                                // is not considered.
                                switch (getBackActionType(tab)) {
                                    case ActionType.NAVIGATE_BACK:
                                        tab.goBack();
                                        break;
                                    case ActionType.CLOSE_TAB:
                                        mTabModelSelectorSupplier
                                                .asNonNull()
                                                .get()
                                                .getCurrentModel()
                                                .getTabRemover()
                                                .closeTabs(
                                                        TabClosureParams.closeTab(tab).build(),
                                                        /* allowDialog= */ false);
                                        break;
                                    case ActionType.EXIT_APP_AND_CLOSE_TAB:
                                        mSendToBackground.onResult(tab);
                                        break;
                                    case ActionType.EXIT_APP_ONLY:
                                        mSendToBackground.onResult(null);
                                        break;
                                    case ActionType.NONE:
                                        break;
                                }
                            }
                        },
                        compositorViewHolder,
                        mFullscreenManager);
        SideUiStateProvider sideUiStateProvider = mSideUiStateProviderSupplier.get();
        if (sideUiStateProvider != null) {
            mHistoryNavigationCoordinator.setSideUiStateProvider(sideUiStateProvider);
        }
        mRootUiTabObserver.swapToTab(mActivityTabProvider.get());

        // TODO(crbug.com/40946488): Consider register this drag listener to other views besides
        // CVH.
        // Instantiating ChromeTabbedOnDragListener on tablets since tab drags is enabled only via
        // tablet tab strip.
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            assert mMultiInstanceManager != null;
            mChromeTabbedOnDragListener =
                    new ChromeTabbedOnDragListener(
                            mMultiInstanceManager,
                            mTabModelSelectorSupplier.asNonNull().get(),
                            mActivity,
                            mLayoutStateProviderOneShotSupplier);

            compositorViewHolder.setOnDragListener(mChromeTabbedOnDragListener);

            // Disable touch event while drag is in progress.
            mDragDropTouchObserver = e -> DragDropGlobalState.hasValue();
            assumeNonNull(mCoordinator);
            ((CoordinatorLayoutForPointer) mCoordinator)
                    .addTouchEventObserver(mDragDropTouchObserver);
        }

        if (!DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            // mToolbarManager is initialized in initializeToolbar() which happens during
            // inflation.
            assumeNonNull(mToolbarManager).enableBottomControls();
        }

        SupplierUtils.waitForAll(
                mCallbackController.makeCancelable(
                        () -> {
                            var profile = mProfileSupplier.asNonNull().get();
                            var intentMetadata = mIntentMetadataOneshotSupplier.get();
                            assert intentMetadata != null;
                            initializeIph(
                                    profile.getOriginalProfile(),
                                    intentMetadata.getIsIntentWithEffect());
                        }),
                mIntentMetadataOneshotSupplier,
                mProfileSupplier,
                mTrackerInitializedOneshotSupplier);

        // TODO(crbug.com/40736706): Investigate switching to per-Activity coordinator that
        // uses signals from the current Tab to decide when to show the PWA install bottom sheet
        // rather than relying on unowned user data.
        mPwaBottomSheetController =
                PwaBottomSheetControllerFactory.createPwaBottomSheetController(mActivity);
        PwaBottomSheetControllerFactory.attach(mWindowAndroid, mPwaBottomSheetController);
        initCommerceSubscriptionsService();

        new OneShotCallback<>(
                mProfileSupplier,
                mCallbackController.makeCancelable(this::initCollaborationDelegatesOnProfile));

        if (BookmarkBarUtils.isDeviceBookmarkBarCompatible(mActivity)) {
            // The device prefs are per profile, so record once the profile is available.
            new OneShotCallback<>(
                    mProfileSupplier,
                    mCallbackController.makeCancelable(
                            profile -> {
                                if (ChromeFeatureList.isEnabled(
                                        ChromeFeatureList.BOOKMARKS_BAR_NTP)) {
                                    BookmarkBarUtils.recordStartUpMetricsForVisibilityState(
                                            profile);
                                } else {
                                    BookmarkBarUtils.recordStartUpMetrics(
                                            mActivity,
                                            profile,
                                            mXrSpaceModeObservableSupplier.get());
                                }
                            }));
            mBookmarkBarVisibilityProvider =
                    new BookmarkBarVisibilityProvider(
                            mActivity,
                            mActivityLifecycleDispatcher,
                            mProfileSupplier,
                            mXrSpaceModeObservableSupplier);
            mBookmarkBarVisibilityObserver =
                    new BookmarkBarVisibilityObserver() {
                        @Override
                        public void onVisibilityChanged(boolean visibility) {
                            updateBookmarkBarIfNecessary(visibility);
                        }

                        @Override
                        public void onVisibilityChanged_TriState(
                                @BookmarkBarVisibilityState int visibilityState) {
                            updateBookmarkBarIfNecessary(getBookmarkBarVisibility());
                        }
                    };
            mBookmarkBarVisibilityProvider.addObserver(mBookmarkBarVisibilityObserver);
        }

        boolean isGlicEnabledByFlags = GlicEnabling.isEnabledByFlags();
        if (isGlicEnabledByFlags) {
            GlicNavigationUtils.setLauncher(SigninAndHistorySyncActivityLauncherImpl::get);
            GlicNavigationUtils.setCustomTabLauncher(CustomTabLauncherImpl::new);
        }

        initializeTabBottomSheetManagers();

        if (isGlicEnabledByFlags
                && (mTabBottomSheetManager != null || GlicUtils.isSidePanelFormFactor(mActivity))) {
            ViewStub actorOverlayStub = mActivity.findViewById(R.id.actor_overlay_stub);
            mGlicUiCoordinator =
                    new GlicUiCoordinator(
                            mActivity,
                            mWindowAndroid,
                            mProfileSupplier,
                            mTabModelSelectorSupplier,
                            mBrowserControlsManager,
                            getFloatingPillLayer(),
                            mTabObscuringHandlerSupplier.get(),
                            assumeNonNull(mSnackbarManagerSupplier.get()),
                            mBackPressManager,
                            mLayoutManagerSupplier,
                            actorOverlayStub,
                            mActivityLifecycleDispatcher,
                            getOmniboxFocusStateSupplier(),
                            mSideUiStateProviderSupplier.get());
            if (IntentHandler.hasPendingActorTaskExtra(mActivity.getIntent())) {
                mGlicUiCoordinator.onPendingActorTaskTrigger();
            }
        }

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.TTC)) {
            mTtcSessionCoordinator =
                    new TtcSessionCoordinator(
                            mActivity.findViewById(R.id.coordinator),
                            getFloatingPillLayer(),
                            mWindowAndroid,
                            mProfileSupplier,
                            mActivityLifecycleDispatcher,
                            new CustomTabLauncherImpl(),
                            this::createTtcSigninCoordinator);
        }

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_DEVICE_SIGNALS_DISCLAIMER)) {
            mEnterpriseSignalsDisclaimerController =
                    StartupEnterpriseSignalsDisclaimerController.maybeCreateForProfile(
                            mProfileSupplier.asNonNull().get().getOriginalProfile(),
                            assertNonNull(getBottomSheetController()),
                            mModalDialogManagerSupplier.get(),
                            mActivity,
                            url -> CustomTabActivity.showInfoPage(mActivity, url));
        }
    }

    /** Creates the coordinator of the sign-in flow that TTC shows to a signed-out user. */
    private BottomSheetSigninAndHistorySyncCoordinator createTtcSigninCoordinator(
            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate) {
        // Sign-in is for the regular profile, also in an incognito window.
        OneshotSupplierImpl<Profile> profileSupplier = new OneshotSupplierImpl<>();
        new OneShotCallback<>(
                mProfileSupplier, profile -> profileSupplier.set(profile.getOriginalProfile()));
        return SigninAndHistorySyncActivityLauncherImpl.get()
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        mWindowAndroid,
                        mActivity,
                        mActivityResultTracker,
                        delegate,
                        DeviceLockActivityLauncherImpl.get(),
                        profileSupplier,
                        getBottomSheetControllerSupplier().asNonNull(),
                        mModalDialogManagerSupplier,
                        mSnackbarManagerSupplier,
                        SigninAccessPoint.TTC_ENTRY_POINT);
    }

    /** Returns the window's floating pill layer, creating it on first use. */
    private FloatingPillLayer getFloatingPillLayer() {
        if (mFloatingPillLayer == null) {
            mFloatingPillLayer =
                    new FloatingPillLayer(
                            mActivity.findViewById(R.id.floating_pill_container_stub),
                            mTopControlsStacker,
                            mBrowserControlsManager,
                            getOmniboxFocusStateSupplier(),
                            mSideUiStateProviderSupplier);
        }
        return mFloatingPillLayer;
    }

    @VisibleForTesting
    @BackActionDelegate.ActionType
    int getBackActionTypeForNonNavigableTab(Tab tab) {
        if (!mBackButtonShouldCloseTabFn.apply(tab)) {
            return BackActionDelegate.ActionType.EXIT_APP_ONLY;
        }
        if (TabAssociatedApp.isOpenedFromExternalApp(tab)
                || tab.getLaunchType() == TabLaunchType.FROM_LAUNCHER_SHORTCUT) {
            return BackActionDelegate.ActionType.EXIT_APP_AND_CLOSE_TAB;
        }
        return BackActionDelegate.ActionType.CLOSE_TAB;
    }

    @Override
    protected AdaptiveToolbarBehavior createAdaptiveToolbarBehavior(
            Supplier<@Nullable Tracker> trackerSupplier) {

        Supplier<GroupSuggestionsButtonController> groupSuggestionsButtonControllerSupplier =
                () -> {
                    Profile profile = mProfileSupplier.asNonNull().get();
                    var controller = GroupSuggestionsButtonControllerFactory.getForProfile(profile);
                    assert controller != null;
                    return controller;
                };

        return new TabbedAdaptiveToolbarBehavior(
                mActivity,
                mActivityLifecycleDispatcher,
                mTabCreatorManagerSupplier,
                mTabBookmarkerSupplier,
                mBookmarkModelSupplier,
                mActivityTabProvider,
                () -> addVoiceSearchAdaptiveButton(trackerSupplier),
                groupSuggestionsButtonControllerSupplier,
                mTabModelSelectorSupplier,
                // TODO(agrieve): See if this can be changed to a NonNullObservableSupplier.
                (MonotonicObservableSupplier<Integer>) mTabStripVisibilitySupplier,
                (preventClose, invocationSource) -> toggleGlic(preventClose, invocationSource),
                mChromeAndroidTaskSupplier,
                mBrowserControlsManager,
                mIsVerticalTabsActiveSupplier,
                mIsGlicPinnedSupplier,
                TtcEntryPoint.from(mWindowAndroid));
    }

    /** Returns the {@link LeadingButtonDelegate} for the tab strip's leading button. */
    public LeadingButtonDelegate getLeadingButtonDelegate() {
        return () -> {
            showTabSearchOverlay(TabSearchEntryPoint.HORIZONTAL_TAB_STRIP);
        };
    }

    @Override
    protected void initProfileDependentFeatures(Profile currentlySelectedProfile) {
        super.initProfileDependentFeatures(currentlySelectedProfile);
        Profile originalProfile = currentlySelectedProfile.getOriginalProfile();

        if (ChromeFeatureList.sChromeNativeUrlOverriding.isEnabled()) {
            ExtensionsUrlOverrideRegistryManagerFactory.getForProfile(originalProfile);
        }

        initTabGroupSyncController(originalProfile);

        boolean isTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity);
        // Observe policy changes on supported devices even when WebUI NTP or policies disable user
        // editing, while gating out non-edge-to-edge phones.
        if (NtpCustomizationUtils.isNtpThemeSupportedForDevice(mWindowAndroid, isTablet)) {
            NtpCustomizationPolicyManager.getInstance()
                    .onFinishNativeInitialization(originalProfile);
        }
        boolean isNtpThemeCustomizationEnabled =
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, isTablet);
        if (isNtpThemeCustomizationEnabled) {
            NtpSyncedThemeManager.getInstance().onFinishNativeInitialization(originalProfile);
            if (NtpCustomizationUtils.isNTPCustomizationSyncEnabled()) {
                NtpBackgroundDataSyncController.getInstance()
                        .onFinishNativeInitialization(originalProfile);
            }
        }
        mCrossDeviceSettingImporter =
                DeviceInfo.isDesktop()
                                || !CrossDeviceSettingImporter.shouldCreateImporter(originalProfile)
                        ? null
                        : new CrossDeviceSettingImporter(
                                mActivityLifecycleDispatcher,
                                mActivityTabProvider.asObservable(),
                                mActivity,
                                mModalDialogManagerSupplier,
                                mSnackbarManagerSupplier);
        NewTabPageLocationPolicyManager.getInstance().onFinishNativeInitialization(originalProfile);

        // Must precede initializeSideUi(), which passes this controller to vertical tabs.
        initUndoGroupSnackbarController();
        initializeSideUi(currentlySelectedProfile);
        initializeWebContentHairline();

        // ContextualTasksBridge depends on the side panel framework set up by initializeSideUi().
        ChromeAndroidTask chromeAndroidTask = mChromeAndroidTaskSupplier.get();
        if (ContextualTasksUtils.isContextualTasksUiEnabled() && chromeAndroidTask != null) {
            mContextualTasksBridgeRegistrar =
                    new ContextualTasksBridgeRegistrar(
                            chromeAndroidTask,
                            mWindowAndroid,
                            mTabModelSelectorSupplier.asNonNull().get(),
                            (webContents) -> {
                                if (webContents.isDestroyed()) return;
                                Profile webContentsProfile = Profile.fromWebContents(webContents);
                                if (webContentsProfile == null) return;
                                boolean isIncognito = webContentsProfile.isOffTheRecord();
                                var tabCreatorManager = mTabCreatorManagerSupplier.get();
                                new ChromePageInfo(
                                                () -> mModalDialogManagerSupplier.get(),
                                                /* publisher= */ null,
                                                OpenedFromSource.CONTEXTUAL_TASKS,
                                                /* storeInfoActionHandlerSupplier= */ null,
                                                mEphemeralTabCoordinatorSupplier,
                                                tabCreatorManager != null
                                                        ? tabCreatorManager.getTabCreator(
                                                                isIncognito)
                                                        : null)
                                        .show(
                                                mActivity,
                                                webContents,
                                                ChromePageInfoHighlight.noHighlight());
                            });
            mContextualTasksBridgeRegistrar.init();
        }

        // Activity-scoped so the native AiOverlayDialogControllerAndroid, which attaches itself to
        // the native BrowserWindowInterface, is destroyed before that window.
        if (ChromeFeatureList.sAiOverlayDialog.isEnabled()
                && mChromeAndroidTaskSupplier.get() != null) {
            mChromeAndroidTaskSupplier
                    .get()
                    .addFeature(
                            new ChromeAndroidTaskFeatureKey(
                                    AiOverlayDialogBridge.class,
                                    currentlySelectedProfile,
                                    mWindowAndroid),
                            AiOverlayDialogBridge::new);
        }
        maybeInitIncognitoHistoryDisclaimerCoordinator();
    }

    @VisibleForTesting
    void initTabGroupSyncController(Profile originalProfile) {
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.asNonNull().get();
        if (!(tabModelSelector.getModel(false) instanceof StubTabModel)
                && TabGroupSyncFeatures.isTabGroupSyncEnabled(originalProfile)) {
            var tabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(originalProfile);
            assert tabGroupSyncService != null;
            mTabGroupSyncController =
                    new TabGroupSyncControllerImpl(
                            tabModelSelector,
                            tabGroupSyncService,
                            UserPrefs.get(originalProfile),
                            () -> {
                                return MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY)
                                                <= 1
                                        || ApplicationStatus.getLastTrackedFocusedActivity()
                                                == mActivity;
                            });
            mTabGroupUiActionHandlerSupplier.set(mTabGroupSyncController);
            mTabGroupSyncController
                    .getStartupSyncInitializedSupplier()
                    .runSyncOrOnAvailable(
                            mCallbackController.makeCancelable(
                                    ignored -> mTabGroupSyncReadySupplier.set(true)));
            return;
        }
        mTabGroupSyncReadySupplier.set(true);
    }

    /** Creates an instance of {@link IncognitoReauthCoordinatorFactory} for tabbed activity. */
    @Override
    protected IncognitoReauthCoordinatorFactory getIncognitoReauthCoordinatorFactory(
            Profile profile) {
        IncognitoReauthCoordinatorFactory incognitoReauthCoordinatorFactory =
                new IncognitoReauthCoordinatorFactory(
                        mActivity,
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mModalDialogManagerSupplier.get(),
                        new IncognitoReauthManager(mActivity, profile),
                        mLayoutManager,
                        mHubManagerSupplier,
                        /* showRegularOverviewIntent= */ null,
                        /* isTabbedActivity= */ true);

        mIncognitoTabSwitcherSupplier.onAvailable(
                mCallbackController.makeCancelable(
                        (tabSwitcher) -> {
                            var tabSwitcherCustomViewManager =
                                    tabSwitcher.getTabSwitcherCustomViewManager();
                            if (tabSwitcherCustomViewManager != null) {
                                incognitoReauthCoordinatorFactory.setTabSwitcherCustomViewManager(
                                        tabSwitcherCustomViewManager);
                            }
                        }));

        return incognitoReauthCoordinatorFactory;
    }

    @Override
    protected void setLayoutStateProvider(LayoutStateProvider layoutStateProvider) {
        super.setLayoutStateProvider(layoutStateProvider);
        layoutStateProvider.addObserver(mGestureNavLayoutObserver);
    }

    // Protected class methods

    @Override
    protected void onLayoutManagerAvailable(LayoutManagerImpl layoutManager) {
        super.onLayoutManagerAvailable(layoutManager);

        initStatusIndicatorCoordinator(layoutManager);
        mLayoutManager = layoutManager;
    }

    @Override
    protected boolean canShowMenuUpdateBadge() {
        return true;
    }

    @Override
    protected boolean shouldInitializeMerchantTrustSignals() {
        return true;
    }

    @Override
    protected ScrimManager buildScrimWidget() {
        assert mCoordinator != null;
        ScrimManager scrimManager =
                new ScrimManager(mActivity, mCoordinator, ScrimClient.TABBED_ROOT_UI_COORDINATOR);
        scrimManager
                .getStatusBarColorSupplier()
                .addSyncObserverAndPostIfNonNull(this::onScrimColorChanged);
        scrimManager
                .getNavigationBarColorSupplier()
                .addSyncObserverAndPostIfNonNull(this::onNavBarScrimColorChanged);
        return scrimManager;
    }

    @SuppressLint("NewApi")
    private void onNavBarScrimColorChanged(@ColorInt int color) {
        // When drawing edge to edge, scrim already draws over the nav bar region.
        // No need to change the nav bar color.
        final var edgeToEdgeController = mEdgeToEdgeControllerSupplier.get();
        if (edgeToEdgeController != null && edgeToEdgeController.isDrawingToEdge()) {
            return;
        }

        assumeNonNull(mSystemUiCoordinator);
        TabbedNavigationBarColorController controller =
                mSystemUiCoordinator.getNavigationBarColorController();
        if (controller == null) {
            return;
        }
        controller.setNavigationBarScrimColor(color);
    }

    // Private class methods
    private void initializeIph(Profile profile, boolean intentWithEffect) {
        if (mActivity == null) return;
        ToolbarManager toolbarManager = mToolbarManager;
        if (toolbarManager == null) return;

        var menuButtonView = toolbarManager.getMenuButtonView();
        assert menuButtonView != null;
        assert mAppMenuCoordinator != null;
        assert mMessageDispatcher != null;

        mToolbarButtonInProductHelpController =
                new ToolbarButtonInProductHelpController(
                        mActivity,
                        mWindowAndroid,
                        mAppMenuCoordinator,
                        profile,
                        mActivityTabProvider.asObservable(),
                        mIsInOverviewModeSupplier,
                        menuButtonView);
        mReadAloudIphController =
                new ReadAloudIphController(
                        mActivity,
                        profile,
                        menuButtonView,
                        mAppMenuCoordinator.getAppMenuHandler(),
                        mActivityTabProvider.asObservable(),
                        mReadAloudControllerSupplier,
                        /* showAppMenuTextBubble= */ true);
        mReadLaterIphController =
                new ReadLaterIphController(
                        mActivity,
                        profile,
                        menuButtonView,
                        mAppMenuCoordinator.getAppMenuHandler());
        mReaderModeIphControllerSupplier.set(
                new ReaderModeIphController(
                        mActivity,
                        profile,
                        menuButtonView,
                        mAppMenuCoordinator.getAppMenuHandler()));

        if (mOfflineIndicatorController != null) {
            // Initialize the OfflineIndicatorInProductHelpController if the
            // mOfflineIndicatorController is enabled and initialized. For example, it wouldn't be
            // initialized if the OfflineIndicatorV2 feature is disabled.
            assert mOfflineIndicatorInProductHelpController == null;
            assert mStatusIndicatorCoordinator != null;

            mOfflineIndicatorInProductHelpController =
                    new OfflineIndicatorInProductHelpController(
                            mActivity,
                            profile,
                            toolbarManager,
                            mAppMenuCoordinator.getAppMenuHandler(),
                            mStatusIndicatorCoordinator);
        }

        mLinkToTextIphController =
                new LinkToTextIphController(
                        mActivityTabProvider.asObservable(),
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mProfileSupplier);

        boolean didTriggerPromo = maybeShowRequiredPromptsAndPromos(profile, intentWithEffect);
        // While App Rating waits on its segmentation result, onAppRatingPromoResult finishes this.
        if (!mAppRatingPromoPending) {
            finishStartupPromoFlow(profile, didTriggerPromo);
        }
    }

    @VisibleForTesting
    boolean hasTabGroupsForIph(Profile profile) {
        if (mActivity.isFinishing()
                || mActivity.isDestroyed()
                || profile.isOffTheRecord()
                || !TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) {
            return false;
        }
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        if (tabModelSelector == null) {
            return false;
        }
        TabModel normalTabModel = tabModelSelector.getModel(/* incognito= */ false);
        TabGroupSyncService syncService = TabGroupSyncServiceFactory.getForProfile(profile);
        return new GroupWindowChecker(mActivity, syncService, normalTabModel)
                .hasOtherGroups(/* currentGroupId= */ null);
    }

    /**
     * Runs the startup work that depends on whether a promo was shown, such as cold-start IPHs.
     *
     * @param profile The current profile.
     * @param didTriggerPromo Whether a startup promo was shown.
     */
    private void finishStartupPromoFlow(Profile profile, boolean didTriggerPromo) {
        if (mActivity == null) return;
        ToolbarManager toolbarManager = mToolbarManager;
        if (toolbarManager == null) return;

        var menuButtonView = toolbarManager.getMenuButtonView();
        assert menuButtonView != null;
        assert mAppMenuCoordinator != null;
        assert mMessageDispatcher != null;
        assert mToolbarButtonInProductHelpController != null;
        assert mReadLaterIphController != null;

        didTriggerPromo =
                didTriggerPromo
                        || RequestDesktopUtils.maybeShowDefaultEnableGlobalSettingMessage(
                                profile, mMessageDispatcher, mActivity);

        if (mBottomBarHostManager != null) {
            mBottomBarHostManager.onStartupPromoFlowFinished(didTriggerPromo);
        }

        if (didTriggerPromo) {
            TrackerFactory.getTrackerForProfile(profile)
                    .notifyEvent(EventConstants.ANDROID_STARTUP_PROMO_SHOWN);
        } else {
            maybeShowTabGroupSyncAppMenuIph(
                    profile, menuButtonView, mAppMenuCoordinator.getAppMenuHandler());
            mToolbarButtonInProductHelpController.showColdStartIph();
            mReadLaterIphController.showColdStartIph();
            maybeShowMultiInstanceIph(
                    profile, menuButtonView, mAppMenuCoordinator.getAppMenuHandler());

            mDesktopSiteSettingsIphController =
                    DesktopSiteSettingsIphController.create(
                            mActivity,
                            mWindowAndroid,
                            mActivityTabProvider,
                            profile,
                            menuButtonView,
                            mAppMenuCoordinator.getAppMenuHandler());
            mPdfPageIphController =
                    PdfPageIphController.create(
                            mActivity,
                            mWindowAndroid,
                            mActivityTabProvider,
                            profile,
                            menuButtonView,
                            mAppMenuCoordinator.getAppMenuHandler(),
                            /* isBrowserApp= */ true);
            mSendTabToSelfOmniboxIphController =
                    SendTabToSelfOmniboxIphController.create(
                            mActivity,
                            profile,
                            mActivityTabProvider.asObservable(),
                            toolbarManager.getLocationBar().getContainerView());
            if (ChromeFeatureList.sGestureUserEducationBackSwipe.isEnabled()
                    && !DeviceInfo.isAutomotive()
                    && !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)
                    && TrackerFactory.getTrackerForProfile(profile)
                            .wouldTriggerHelpUi(FeatureConstants.GESTURE_USER_EDUCATION)
                    && UiUtils.isGestureNavigationMode(mActivity.getWindow())) {
                mGestureUserEducationIphController =
                        new GestureUserEducationIphController(
                                mActivity.findViewById(R.id.compositor_view_holder),
                                mActivityTabProvider,
                                mBackPressManager,
                                getScrimManager());
            }
        }
        mPromoShownOneshotSupplier.set(didTriggerPromo);

        Tab tab = mActivityTabProvider.get();

        if (!didTriggerPromo
                && ChromeFeatureList.isEnabled(
                        ChromeFeatureList.DARKEN_WEBSITES_CHECKBOX_IN_THEMES_SETTING)) {
            // TODO(crbug.com/40793438): Investigate locking feature engagement system during
            // "second run promos" to avoid !didTriggerPromo check.
            WebContentsDarkModeMessageController.attemptToSendMessage(
                    mActivity,
                    tab != null ? tab.getProfile() : profile,
                    tab != null ? tab.getWebContents() : null,
                    mMessageDispatcher);
        }

        if (!didTriggerPromo && PageZoomUtils.shouldShowZoomMenuItem(mActivity)) {
            // Page Zoom IPH should only show if the menu item is visible, and not on NTP or CCT.
            if (!BuildConfig.IS_FOR_TEST && PageZoomIphController.shouldShowForTab(tab)) {
                PageZoomIphController pageZoomIphController =
                        new PageZoomIphController(
                                mActivity,
                                profile,
                                mAppMenuCoordinator.getAppMenuHandler(),
                                menuButtonView);
                pageZoomIphController.showColdStartIph();
            }
        }

        // If the device uses the synced profile user prefs, we will use that preference to
        // determine bookmark bar visibility and therefore do not need to show the bookmark bar
        // visibility IPH (crbug.com/440359932, crbug.com/537474140).
        if (BookmarkBarUtils.isDeviceBookmarkBarCompatible(mActivity)
                && !BookmarkBarUtils.shouldUseProfileUserPrefs()) {
            var bookmarkModel = mBookmarkModelSupplier.get();
            assert bookmarkModel != null;
            mBookmarkBarIphController =
                    new BookmarkBarIphController(
                            mActivity,
                            profile,
                            mAppMenuCoordinator.getAppMenuHandler(),
                            menuButtonView,
                            bookmarkModel,
                            mXrSpaceModeObservableSupplier,
                            getBottomSheetController(),
                            mModalDialogManagerSupplier.get(),
                            mActivityLifecycleDispatcher);
        }
    }

    @VisibleForTesting
    void maybeShowTabGroupSyncAppMenuIph(
            Profile profile, View menuButtonView, AppMenuHandler appMenuHandler) {
        if (mActivity.isFinishing()
                || mActivity.isDestroyed()
                || !TabGroupUiUtils.isRemoteGroupOperationsEnabled()
                || !TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mActivity)
                || profile.isOffTheRecord()
                || !TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) {
            return;
        }
        mTabGroupSyncReadySupplier.runSyncOrOnAvailable(
                mCallbackController.makeCancelable(
                        ignored ->
                                maybeShowTabGroupSyncAppMenuIphAfterSyncReady(
                                        profile, menuButtonView, appMenuHandler)));
    }

    private void maybeShowTabGroupSyncAppMenuIphAfterSyncReady(
            Profile profile, View menuButtonView, AppMenuHandler appMenuHandler) {
        if (mActivity.isFinishing()
                || mActivity.isDestroyed()
                || Boolean.TRUE.equals(mIsInOverviewModeSupplier.get())
                || appMenuHandler.isAppMenuShowing()) {
            return;
        }
        Tab currentTab = mActivityTabProvider.get();
        if (currentTab == null
                || currentTab.isOffTheRecord()
                || currentTab.isIncognitoBranded()
                || !hasTabGroupsForIph(profile)) {
            return;
        }
        new UserEducationHelper(mActivity, profile, new Handler(Looper.getMainLooper()))
                .requestShowIph(
                        new IphCommandBuilder(
                                        mActivity.getResources(),
                                        FeatureConstants.TAB_GROUP_SYNC_APP_MENU_FEATURE,
                                        R.string.find_hidden_tab_group_iph,
                                        R.string.find_hidden_tab_group_iph)
                                .setAnchorView(menuButtonView)
                                .setOnShowCallback(
                                        () ->
                                                appMenuHandler.setMenuHighlight(
                                                        R.id.tab_groups_parent_menu_id))
                                .setOnDismissCallback(appMenuHandler::clearMenuHighlight)
                                .build());
    }

    @VisibleForTesting
    void maybeShowMultiInstanceIph(
            Profile profile, View menuButtonView, AppMenuHandler appMenuHandler) {
        if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
        boolean useRecentTabs = MultiWindowUtils.isWindowManagerDeprecated();
        String featureName =
                useRecentTabs ? FeatureConstants.RECENT_TABS : FeatureConstants.INSTANCE_SWITCHER;
        // initializeIph() already waits on mTrackerInitializedOneshotSupplier.
        Tracker tracker = TrackerFactory.getTrackerForProfile(profile);
        // UiFormat.UNKNOWN applies no cooldown group, so this pre-check is never stricter than
        // UserEducationHelper#showIph().
        if (!tracker.wouldTriggerHelpUi(featureName, new FeatureProperties(UiFormat.UNKNOWN))) {
            return;
        }
        int stringId;
        int menuId;
        if (useRecentTabs) {
            if (!MultiWindowUtils.shouldShowRecentTabsIph()) return;
            stringId = R.string.iph_recent_tabs_text;
            menuId =
                    TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mActivity)
                            ? R.id.history_parent_menu_id
                            : R.id.recent_tabs_menu_id;
        } else {
            if (!MultiWindowUtils.shouldShowInstanceSwitcherIph()) return;
            stringId = R.string.iph_instance_switcher_text;
            menuId = R.id.manage_all_windows_menu_id;
        }
        MultiInstanceIphController.maybeShowInProductHelp(
                mActivity, profile, menuButtonView, appMenuHandler, featureName, stringId, menuId);
    }

    private void updateTopControlsHeight() {
        updateTopControlsHeight(/* allowAnimations= */ true);
    }

    private void updateTopControlsHeight(boolean allowAnimations) {
        if (mToolbarManager == null) return;

        // TODO(crbug/331844971): Do a smooth transition head into DW mode.
        final boolean animate =
                allowAnimations
                        && !sDisableTopControlsAnimationForTesting
                        && !AppHeaderUtils.isAppInDesktopWindow(getDesktopWindowStateManager());
        mTopControlsStacker.requestLayerUpdateSync(animate);
    }

    private void initCommerceSubscriptionsService() {
        SupplierUtils.waitForAll(
                mCallbackController.makeCancelable(
                        () -> {
                            mCommerceSubscriptionsService =
                                    CommerceSubscriptionsServiceFactory.getInstance()
                                            .getForProfile(mProfileSupplier.asNonNull().get());
                            mCommerceSubscriptionsService.initDeferredStartupForActivity(
                                    mTabModelSelectorSupplier.asNonNull().get(),
                                    mActivityLifecycleDispatcher);
                        }),
                mTabModelSelectorSupplier,
                mProfileSupplier);
    }

    @VisibleForTesting
    void maybeInitIncognitoHistoryDisclaimerCoordinator() {
        if (!HistoryFeatures.isAndroidDesktopWebUiHistoryEnabled()) return;
        mIncognitoHistoryDisclaimerCoordinator =
                new IncognitoHistoryDisclaimerCoordinator(
                        mActivity,
                        mWindowAndroid,
                        new int[] {R.id.incognito_indicator, R.id.menu_button_wrapper});
    }

    private void initInAppUpdateObservers() {
        // Observers are registered early during pre-inflation startup so they are present when
        // AsyncInitializationActivity replays queued activity results and resume events during
        // finishNativeInitialization(). Because these observers only fire once native is ready,
        // the IN_APP_UPDATE_FLOW feature flag check is deferred to
        // getOrCreateInAppUpdateController()
        // inside the callbacks, avoiding the need to make IN_APP_UPDATE_FLOW a CachedFlag.
        if (mInAppUpdateActivityResultObserver == null) {
            mInAppUpdateActivityResultObserver =
                    new ActivityResultWithNativeObserver() {
                        @Override
                        public void onActivityResultWithNative(
                                int requestCode, int resultCode, @Nullable Intent data) {
                            if (requestCode == InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE) {
                                InAppUpdateController controller =
                                        getOrCreateInAppUpdateController();
                                if (controller != null) {
                                    controller.handleActivityResult(requestCode, resultCode);
                                }
                            }
                        }
                    };
            mActivityLifecycleDispatcher.register(mInAppUpdateActivityResultObserver);
        }
        if (mInAppUpdateResumeObserver == null) {
            mInAppUpdateResumeObserver =
                    new PauseResumeWithNativeObserver() {
                        @Override
                        public void onResumeWithNative() {
                            if (mIsWarmOnResumeSupplier.getAsBoolean()) {
                                InAppUpdateController controller =
                                        getOrCreateInAppUpdateController();
                                if (controller != null) {
                                    controller.onResume();
                                }
                            }
                        }

                        @Override
                        public void onPauseWithNative() {
                            // In-app update flow only reacts to warm resume events.
                        }
                    };
            mActivityLifecycleDispatcher.register(mInAppUpdateResumeObserver);
        }
    }

    @VisibleForTesting
    @Nullable InAppUpdateController getOrCreateInAppUpdateController() {
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) {
            return null;
        }
        if (mInAppUpdateController == null
                && ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_UPDATE_FLOW)) {
            mInAppUpdateController =
                    new InAppUpdateController(
                            mActivity,
                            () -> mMessageDispatcher,
                            mPromoShownOneshotSupplier,
                            this::getInAppUpdateDiscoverySkipReason,
                            mSnackbarManagerSupplier);
        }
        return mInAppUpdateController;
    }

    /**
     * Returns why launching Play's modal update consent dialog on startup should yield to Chrome's
     * launch context or competing UI, or {@code null} when clear to show.
     */
    @VisibleForTesting
    @InAppUpdateDiscoveryEvent
    @Nullable Integer getInAppUpdateDiscoverySkipReason() {
        ToolbarIntentMetadata intentMetadata = mIntentMetadataOneshotSupplier.get();
        if (intentMetadata == null || intentMetadata.getIsIntentWithEffect()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_EXTERNAL_INTENT;
        }
        // triggerPromo() suppresses startup promos during FRE by returning false, so guard here to
        // avoid opening Play's modal dialog back-to-back with FRE.
        if (!FirstRunStatus.getFirstRunFlowComplete() || FirstRunStatus.isFirstRunTriggered()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        if (tabModelSelector == null || tabModelSelector.isIncognitoSelected()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_INCOGNITO;
        }
        if (mToolbarManager != null && mToolbarManager.isUrlBarFocused()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_OMNIBOX_FOCUSED;
        }
        if (mLayoutStateProvider == null
                || !mLayoutStateProvider.isLayoutVisible(LayoutType.BROWSING)) {
            return InAppUpdateDiscoveryEvent.SKIPPED_NON_BROWSING_LAYOUT;
        }
        if (mModalDialogManagerSupplier.get().isShowing()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        BottomSheetController bottomSheetController = getBottomSheetController();
        if (bottomSheetController != null) {
            int sheetState = bottomSheetController.getSheetState();
            if (sheetState != SheetState.NONE && sheetState != SheetState.HIDDEN) {
                return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
            }
        }
        if (mMessageContainerCoordinator != null && mMessageContainerCoordinator.isVisible()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        if (mAppMenuCoordinator != null
                && mAppMenuCoordinator.getAppMenuHandler().isAppMenuShowing()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        if (mFullscreenManager.getPersistentFullscreenMode()) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        View contentView = mActivity.findViewById(android.R.id.content);
        if (contentView != null
                && mWindowAndroid.getKeyboardDelegate().isKeyboardVisible(contentView)) {
            return InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI;
        }
        return null;
    }

    @VisibleForTesting
    void scheduleInAppUpdateDeferredStartup() {
        // A finishing or destroyed activity has no use for a startup update check. Once this
        // coordinator is destroyed, mCallbackController can also no longer wrap a new task.
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) return;
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.IN_APP_UPDATE_FLOW)) return;
        if (mInAppUpdateStartupCheckScheduled) return;
        mInAppUpdateStartupCheckScheduled = true;
        // DeferredStartupHandler keeps its tasks in a static queue that is only drained once an
        // activity reaches deferred startup. The task is cancelable so that the queue does not
        // keep this coordinator, and through it the activity, alive if the activity is destroyed
        // before then.
        DeferredStartupHandler.getInstance()
                .addDeferredTask(
                        mCallbackController.makeCancelable(
                                () -> {
                                    InAppUpdateRestartScheduler.getInstance().start();
                                    InAppUpdateController controller =
                                            getOrCreateInAppUpdateController();
                                    if (controller != null) {
                                        Log.i(
                                                InAppUpdateController.TAG,
                                                "TabbedRootUiCoordinator: initiating in-app update"
                                                        + " check");
                                        controller.checkAndStartUpdateFlow();
                                    }
                                }));
    }

    private void initUndoGroupSnackbarController() {
        mUndoGroupSnackbarController =
                new UndoGroupSnackbarController(
                        mActivity,
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mSnackbarManagerSupplier.asNonNull().get());
    }

    private void initStatusIndicatorCoordinator(LayoutManagerImpl layoutManager) {
        // TODO(crbug.com/40112282): Disable on tablets for now as we need to do one or two extra
        // things for tablets.
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)) {
            return;
        }

        mStatusIndicatorCoordinator =
                new StatusIndicatorCoordinator(
                        mActivity,
                        mCompositorViewHolderSupplier.asNonNull().get().getResourceManager(),
                        mBrowserControlsManager,
                        mTabObscuringHandlerSupplier.get(),
                        mStatusBarColorController::getStatusBarColorWithoutStatusIndicator,
                        mCanAnimateBrowserControls,
                        layoutManager::requestUpdate,
                        mTopControlsStacker);
        layoutManager.addSceneOverlay(mStatusIndicatorCoordinator.getSceneLayer());
        mStatusIndicatorObserver =
                new StatusIndicatorObserver() {
                    @Override
                    public void onStatusIndicatorHeightChanged(int indicatorHeight) {
                        mStatusIndicatorHeight = indicatorHeight;
                        updateTopControlsHeight();
                        HubManager hubManager = mHubManagerSupplier.get();
                        if (hubManager != null) {
                            hubManager.setStatusIndicatorHeight(indicatorHeight);
                        }
                        // Disable edge-to-edge on top when the status indicator is visible
                        // to avoid the indicator being obscured by the status bar in e2e
                        // mode.
                        if (EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled()
                                && mEdgeToEdgeController != null) {
                            mEdgeToEdgeController.setStatusIndicatorVisible(indicatorHeight > 0);
                        } else if (mTopInsetCoordinator != null) {
                            mTopInsetCoordinator.setStatusIndicatorVisible(indicatorHeight > 0);
                        }
                    }
                };
        mStatusIndicatorCoordinator.addObserver(mStatusIndicatorObserver);
        mStatusIndicatorCoordinator.addObserver(mStatusBarColorController);
        mHubManagerSupplier.onAvailable(
                hubManager -> {
                    hubManager.setStatusIndicatorHeight(mStatusIndicatorHeight);
                });

        // mToolbarManager is initialized in initializeToolbar() which happens during
        // inflation.
        SettableNonNullObservableSupplier<Boolean> isUrlBarFocusedSupplier =
                ObservableSuppliers.createNonNull(assumeNonNull(mToolbarManager).isUrlBarFocused());
        mUrlFocusChangeListener =
                new UrlFocusChangeListener() {
                    @Override
                    public void onUrlFocusChange(boolean hasFocus) {
                        // Offline indicator should assume the UrlBar is focused if it's focusing.
                        if (hasFocus) {
                            isUrlBarFocusedSupplier.set(true);
                        }
                    }

                    @Override
                    public void onUrlAnimationFinished(boolean hasFocus) {
                        // Wait for the animation to finish before notifying that UrlBar is
                        // unfocused.
                        if (!hasFocus) {
                            isUrlBarFocusedSupplier.set(false);
                        }
                    }
                };

        maybeInitOfflineIndicatorController(mStatusIndicatorCoordinator, isUrlBarFocusedSupplier);

        if (mToolbarManager.getOmniboxStub() != null) {
            mToolbarManager.getOmniboxStub().addUrlFocusChangeListener(mUrlFocusChangeListener);
        }
    }

    @VisibleForTesting
    void maybeInitOfflineIndicatorController(
            StatusIndicatorCoordinator statusIndicatorCoordinator,
            NonNullObservableSupplier<Boolean> isUrlBarFocusedSupplier) {
        if (OfflineIndicatorControllerV2.isDisabledByCommandLine()) {
            return;
        }
        mOfflineIndicatorController =
                new OfflineIndicatorControllerV2(
                        mActivity,
                        statusIndicatorCoordinator,
                        isUrlBarFocusedSupplier,
                        mCanAnimateBrowserControls);
    }

    /**
     * When the browser positions the controls (Controls-in-Browser), the Read Aloud mini player's
     * Android view slides in and out with the bottom controls. Move its stub right before the
     * bottom chin, the earliest of the bottom control layers that sit below the player in the
     * BottomControlsStacker (chin, tab group bar, bottom toolbar, bottom app bar), so those draw on
     * top of it while layers above it (progress bar, bottom sheet) still do too.
     *
     * <p>TODO(peilinwang): This is done at runtime only because layout XML can't check a feature
     * flag. Once Controls-in-Browser launches, move readaloud_mini_player_stub to just before
     * edge_to_edge_bottom_chin in main.xml and main_forked_with_secondary_ui_container.xml, and
     * remove this.
     */
    private void maybeMoveMiniPlayerBehindLowerBottomControls() {
        if (!BrowserControlsUtils.isBrowserPositioningControls()) return;
        View stub = mActivity.findViewById(R.id.readaloud_mini_player_stub);
        View chin = mActivity.findViewById(R.id.edge_to_edge_bottom_chin);
        if (stub == null || chin == null) return;
        if (!(stub.getParent() instanceof ViewGroup parent) || chin.getParent() != parent) return;
        parent.removeView(stub);
        parent.addView(stub, parent.indexOfChild(chin));
    }

    @Override
    protected Destroyable createEdgeToEdgeBottomChin() {
        boolean defaultVisibility =
                !DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity)
                        || EdgeToEdgeUtils.shouldShowBottomChinByDefaultOnTablet(mActivity);
        assert mWindowAndroid != null;
        assert mLayoutManager != null;
        SystemBarColorHelper bottomChinColorHelper =
                EdgeToEdgeControllerFactory.createBottomChin(
                        mActivity.findViewById(R.id.edge_to_edge_bottom_chin),
                        mWindowAndroid.getKeyboardDelegate(),
                        mInsetObserver,
                        mLayoutManager,
                        mLayoutManager::requestUpdate,
                        mEdgeToEdgeControllerSupplier.get(),
                        mBottomControlsStacker,
                        mFullscreenManager,
                        defaultVisibility);
        mSystemBarColorHelperSupplier.set(bottomChinColorHelper);
        return bottomChinColorHelper;
    }

    @Override
    protected @Nullable Destroyable createEdgeToEdgeTopScalp() {
        if (!EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                || !EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)) {
            return null;
        }
        assert mLayoutManager != null;
        EdgeToEdgeController edgeToEdgeController = mEdgeToEdgeControllerSupplier.get();
        assert edgeToEdgeController != null;
        @Nullable SystemBarColorHelper topScalpColorHelper =
                EdgeToEdgeControllerFactory.createTopScalp(
                        mLayoutManager,
                        mTopControlsStacker,
                        edgeToEdgeController,
                        mFullscreenManager);
        if (topScalpColorHelper != null) {
            mTopScalpColorHelperSupplier.set(topScalpColorHelper);
        }
        return topScalpColorHelper;
    }

    /**
     * Initializes the CoBrowseViewFactory. This is called early during Activity initialization to
     * ensure the factory is available before any reparented tabs are inserted and trigger view
     * recreation.
     */
    public void initializeCoBrowseViewFactory() {
        if (TabBottomSheetUtils.isTabBottomSheetEnabled()
                || GlicUtils.isSidePanelFormFactor(mActivity)
                || ContextualTasksUtils.isContextualTasksUiEnabled()) {
            ContextMenuPopulatorFactory contextMenuPopulatorFactory =
                    new ChromeContextMenuPopulatorFactory(
                            /* itemDelegate= */ null,
                            mShareDelegateSupplier,
                            ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW,
                            /* customContentActions= */ Collections.emptyList());
            mCoBrowseViewFactory =
                    new CoBrowseViewFactory(
                            mActivity,
                            mProfileSupplier.asNonNull(),
                            mWindowAndroid,
                            mActivityLifecycleDispatcher,
                            mSnackbarManagerSupplier.asNonNull().get(),
                            contextMenuPopulatorFactory,
                            new ChromeSelectionDropdownMenuDelegate(mActivity),
                            mActivityTabProvider.asObservable(),
                            mTabModelSelectorSupplier,
                            PriceDropNotificationManagerFactory.create(
                                    mProfileSupplier.asNonNull().get()),
                            new BookmarkManagerOpenerImpl());
        }
    }

    private void initializeTabBottomSheetManagers() {
        if (TabBottomSheetUtils.isTabBottomSheetEnabled()) {
            BooleanSupplier canCoverBottomControlsSupplier =
                    () ->
                            !mBottomControlsStacker.hasVisibleLayersOtherThan(
                                    Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET));
            mTabBottomSheetManager =
                    new TabBottomSheetManagerImpl(
                            mActivity,
                            mWindowAndroid,
                            assertNonNull(getBottomSheetController()),
                            canCoverBottomControlsSupplier,
                            mLayoutStateProviderOneShotSupplier,
                            SupplierUtils.asNonNull(mCompositorViewHolderSupplier).get(),
                            getOmniboxFocusStateSupplier());
            Callback<ReadAloudController> callback =
                    mCallbackController.makeCancelable(
                            (ReadAloudController readAloudController) -> {
                                if (mTabBottomSheetManager != null) {
                                    mTabBottomSheetManager.initReadAloudIntegration(
                                            readAloudController.getActivePlaybackTabSupplier(),
                                            () -> {
                                                readAloudController.maybeStopPlayback(
                                                        null,
                                                        ReasonForStoppingPlayback.MANUAL_CLOSE);
                                            });
                                }
                                assert mTabBottomSheetReadAloudControllerCallback != null;
                                mReadAloudControllerSupplier.removeObserver(
                                        mTabBottomSheetReadAloudControllerCallback);
                                mTabBottomSheetReadAloudControllerCallback = null;
                            });
            mTabBottomSheetReadAloudControllerCallback = callback;
            mReadAloudControllerSupplier.addSyncObserverAndCallIfNonNull(callback);
        }
    }

    /**
     * Creates a {@link NonNullObservableSupplier} for the Hub overview color tied to the {@link
     * HubManager} lifecycle.
     */
    private static NonNullObservableSupplier<Integer> initHubOverviewColorSupplier(
            OneshotSupplier<HubManager> hubManagerSupplier,
            Function<HubManager, NonNullObservableSupplier<Integer>> supplierGetter) {
        SettableNonNullObservableSupplier<Integer> overviewColorSupplier =
                ObservableSuppliers.createNonNull(Color.TRANSPARENT);
        hubManagerSupplier.onAvailable(
                (hubManager) -> {
                    NonNullObservableSupplier<Integer> hubOverviewColorSupplier =
                            supplierGetter.apply(hubManager);
                    hubOverviewColorSupplier.addSyncObserverAndPostIfNonNull(
                            overviewColorSupplier::set);
                });
        return overviewColorSupplier;
    }

    @SuppressWarnings("NewApi") // OS version check is done via helper method.
    private static @Nullable AppHeaderCoordinator initAppHeaderCoordinator(
            AppCompatActivity activity,
            @Nullable Bundle savedInstanceState,
            @Nullable PersistableBundle persistentState,
            EdgeToEdgeStateProvider edgeToEdgeStateProvider,
            BrowserControlsManager browserControlsManager,
            InsetObserver insetObserver,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            @Nullable MultiInstanceManager multiInstanceManager) {
        boolean isTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity);
        if (!ToolbarFeatures.isAppHeaderCustomizationSupported(
                isTablet, DisplayUtil.isContextInDefaultDisplay(activity))) {
            return null;
        }

        return new AppHeaderCoordinator(
                activity,
                activity.getWindow().getDecorView().getRootView(),
                browserControlsManager.getBrowserVisibilityDelegate(),
                insetObserver,
                activityLifecycleDispatcher,
                savedInstanceState,
                persistentState,
                edgeToEdgeStateProvider,
                () ->
                        multiInstanceManager == null
                                ? TabWindowManager.INVALID_WINDOW_ID
                                : multiInstanceManager.getCurrentInstanceId());
    }

    private void initCollaborationDelegatesOnProfile(Profile profile) {
        if (!TabUiUtils.isDataSharingFunctionalityEnabled()) return;

        // We must use the original non-OTR profile here.
        Profile originalProfile = profile.getOriginalProfile();

        CollaborationService collaborationService =
                CollaborationServiceFactory.getForProfile(originalProfile);

        mDataSharingTabManager.initWithProfile(
                originalProfile,
                DataSharingServiceFactory.getForProfile(originalProfile),
                MessagingBackendServiceFactory.getForProfile(originalProfile),
                collaborationService);

        TabModelUtils.onInitializedTabModelSelector(mTabModelSelectorSupplier)
                .runSyncOrOnAvailable(
                        selector -> {
                            TabModel tabModel = selector.getModel(/* incognito= */ false);
                            if (tabModel instanceof StubTabModel) return;
                            mInstantMessageDelegateImpl =
                                    InstantMessageDelegateFactory.getForProfile(originalProfile);
                            DataSharingNotificationManager dataSharingNotificationManager =
                                    new DataSharingNotificationManager(mActivity);
                            mInstantMessageDelegateImpl.attachWindow(
                                    mWindowAndroid,
                                    tabModel,
                                    dataSharingNotificationManager,
                                    mDataSharingTabManager,
                                    () -> {
                                        return MultiWindowUtils.getInstanceCount(
                                                                PersistedInstanceType.ANY)
                                                        <= 1
                                                || ApplicationStatus.getLastTrackedFocusedActivity()
                                                        == mActivity;
                                    });
                        });
    }

    @VisibleForTesting
    DataSharingTabGroupsDelegate createDataSharingTabGroupsDelegate() {
        return new DataSharingTabGroupsDelegate() {
            @Override
            public void openTabGroup(@Nullable TabGroupId tabGroupId) {
                TabModel tabModel = mTabModelSelectorSupplier.asNonNull().get().getModel(false);
                if (!tabModel.containsTabGroup(tabGroupId)) {
                    // This method is only supposed to be called when the tab group is in the local
                    // model. However it's possible that something has recently changed. In which
                    // case just be defensive and give up.
                    return;
                }

                if (TabSwitcherUtils.isGridTabSwitcherDisabled()) {
                    Tab tab = TabGroupUtils.getSelectedOrFirstTabInGroup(tabModel, tabGroupId);
                    if (tab != null) {
                        tabModel.setIndex(tabModel.indexOf(tab), TabSelectionType.FROM_USER);
                    }
                    return;
                }
                // Due to crbug.com/396159718 (see also crbug.com/395847973) it was possible to
                // reach this method without the tab switcher being open. For now this will
                // remain as a safeguard against bugs as internally it will noop if the tab switcher
                // is already opened. It could be removed in the future with some care taken to add
                // an assert and verify no callers are using it in an unexpected flow.
                assert mLayoutManager != null;
                TabSwitcherUtils.navigateToTabSwitcher(
                        mLayoutManager,
                        /* animate= */ false,
                        HubShowReason.DATA_SHARING,
                        () -> {
                            var tabSwitcher = mTabSwitcherSupplier.get();
                            assert tabSwitcher != null;
                            tabSwitcher.requestOpenTabGroupDialog(assumeNonNull(tabGroupId));
                        });
            }

            @Override
            public void openUrlInChromeCustomTab(Context context, GURL gurl) {
                CustomTabActivity.showInfoPage(context, gurl.getSpec());
            }

            @Override
            public void hideTabSwitcherAndShowTab(int tabId) {
                TabSwitcherUtils.hideTabSwitcherAndShowTab(
                        tabId, mTabModelSelectorSupplier.get(), mLayoutManager);
            }

            @Override
            public void getPreviewBitmap(
                    String collaborationId, int size, Callback<@Nullable Bitmap> callback) {
                Profile originalProfile = mProfileSupplier.asNonNull().get().getOriginalProfile();
                @Nullable TabGroupSyncService tabGroupSyncService =
                        TabGroupSyncServiceFactory.getForProfile(originalProfile);
                if (tabGroupSyncService == null) {
                    callback.onResult(null);
                    return;
                }

                @Nullable SavedTabGroup savedTabGroup =
                        DataSharingTabGroupUtils.getTabGroupForCollabIdFromSync(
                                collaborationId, tabGroupSyncService);
                if (savedTabGroup == null) {
                    callback.onResult(null);
                    return;
                }

                TabListFaviconProvider tabListFaviconProvider =
                        new TabListFaviconProvider(
                                mActivity,
                                TabListMode.GRID,
                                R.dimen.default_favicon_corner_radius,
                                TabFavicon::getBitmap);
                FaviconResolver faviconResolver =
                        TabGroupListFaviconResolverFactory.build(
                                mActivity, originalProfile, tabListFaviconProvider);

                Callback<@Nullable Bitmap> cleanUpAndContinue =
                        (@Nullable Bitmap bitmap) -> {
                            tabListFaviconProvider.destroy();
                            callback.onResult(bitmap);
                        };
                TabGroupFaviconCluster.createBitmapFrom(
                        savedTabGroup, mActivity, faviconResolver, cleanUpAndContinue);
            }

            @Override
            public @WindowId int findWindowIdForTabGroup(TabGroupId tabGroupId) {
                return TabWindowManagerSingleton.getForProfile(
                                mProfileSupplier.asNonNull().get().getOriginalProfile())
                        .findWindowIdForTabGroup(tabGroupId);
            }

            @Override
            public void launchIntentInMaybeClosedWindow(Intent intent, @WindowId int windowId) {
                MultiWindowUtils.launchIntentInMaybeClosedWindow(mActivity, intent, windowId);
            }
        };
    }

    @Override
    public void initContextualSearchManager() {
        super.initContextualSearchManager();
        if (AndroidSidePanelEnabledFn.isEnabled()) {
            mContextualSearchManagerSupplier
                    .asNonNull()
                    .get()
                    .setSideUiStateProviderSupplier(mSideUiStateProviderSupplier);
        }
    }

    private void initializeWebContentHairline() {
        // The hairline observes SideUiCoordinator, so it can only be created if side UI exists.
        if (mSideUiCoordinator == null) return;

        ViewStub webContentHairlineContainerStub =
                mActivity.findViewById(R.id.web_content_hairline_container_stub);
        mWebContentHairlineCoordinator =
                WebContentHairlineCoordinatorFactory.create(
                        mBrowserControlsManager,
                        mSideUiCoordinator,
                        mIncognitoStateProvider,
                        mTopControlsStacker,
                        assumeNonNull(webContentHairlineContainerStub));
    }

    private void initializeSideUi(Profile currentlySelectedProfile) {
        ViewGroup anchorContainerParent = mActivity.findViewById(R.id.constrained_views_container);
        ViewStub sideUiStartAnchorContainerStub =
                mActivity.findViewById(R.id.side_ui_left_anchor_container_stub);
        ViewStub sideUiEndAnchorContainerStub =
                mActivity.findViewById(R.id.side_ui_right_anchor_container_stub);
        ViewStub sideUiResizeHandleContainerStub =
                mActivity.findViewById(R.id.side_ui_resize_handle_container_stub);

        if (TabUiUtils.isTabSearchForDesktopEligible(mActivity)) {
            mTabSearchOverlayCoordinator =
                    new TabSearchOverlayCoordinator(
                            mActivity,
                            mWindowAndroid,
                            mProfileSupplier,
                            assumeNonNull(mSnackbarManagerSupplier.get()),
                            mModalDialogManagerSupplier,
                            mActivityLifecycleDispatcher,
                            mTabModelSelectorSupplier,
                            mBackPressManager,
                            mCompositorViewHolderSupplier,
                            mTabGroupUiActionHandlerSupplier,
                            getDesktopWindowStateManager(),
                            mTabObscuringHandlerSupplier.get(),
                            mToolbarManager);
        }

        mSideUiCoordinator =
                SideUiCoordinatorFactory.create(
                        mActivity,
                        mActivityLifecycleDispatcher,
                        mLayoutStateProviderOneShotSupplier,
                        mBrowserControlsManager,
                        mFullscreenManager,
                        mTopControlsStacker,
                        anchorContainerParent,
                        sideUiStartAnchorContainerStub,
                        sideUiEndAnchorContainerStub,
                        sideUiResizeHandleContainerStub,
                        mTabModelSelectorSupplier.asNonNull().get());

        if (mSideUiCoordinator == null) {
            return;
        }

        mSidePanelContainerCoordinator =
                SidePanelContainerCoordinatorFactory.create(
                        mWindowAndroid,
                        mSideUiCoordinator,
                        mTabModelSelectorSupplier.asNonNull().get(),
                        mTopControlsStacker,
                        mIncognitoStateProvider);
        if (mSidePanelContainerCoordinator != null) {
            mSidePanelContainerCoordinator.init();
            mBackPressManager.addHandler(
                    mSidePanelContainerCoordinator, BackPressHandler.Type.SIDE_PANEL);

            var chromeAndroidTask = mChromeAndroidTaskSupplier.get();
            assert chromeAndroidTask != null
                    : "ChromeAndroidTask shouldn't be null when side panel is enabled";

            chromeAndroidTask.addFeature(
                    new ChromeAndroidTaskFeatureKey(
                            ExtensionSidePanelManagerBridge.class,
                            currentlySelectedProfile,
                            mWindowAndroid),
                    ExtensionSidePanelManagerBridgeFactory::create);

            // TODO(crbug.com/489548570): Remove SidePanelDevFeature when it's not needed.
            mSidePanelDevFeature =
                    SidePanelDevFeatureFactory.create(
                            chromeAndroidTask,
                            currentlySelectedProfile,
                            mWindowAndroid,
                            mActivityTabProvider);
        }

        if (VerticalTabUtils.isVerticalTabsEligible(mActivity)) {
            // Read now, since the current profile can be an incognito one that is destroyed later.
            Profile originalProfile = currentlySelectedProfile.getOriginalProfile();
            mVerticalTabsSideUiCoordinator =
                    new VerticalTabsSideUiCoordinator(
                            mActivity,
                            mWindowAndroid,
                            mSideUiCoordinator,
                            collapseController ->
                                    new VerticalTabListCoordinator(
                                            mActivity,
                                            assumeNonNull(mTabModelSelectorSupplier.get()),
                                            originalProfile,
                                            mVerticalTabsActionDelegate,
                                            mWindowAndroid,
                                            mActivityResultTracker,
                                            assumeNonNull(mMultiInstanceManager),
                                            assumeNonNull(mSnackbarManagerSupplier.get()),
                                            getDesktopWindowStateManager(),
                                            mShareDelegateSupplier,
                                            mDataSharingTabManager,
                                            mIsVerticalTabsActiveSupplier,
                                            mVerticalTabsWidthSupplier,
                                            canActivateTabLayoutToggleMenu(),
                                            mActivity.findViewById(
                                                    R.id.vertical_tab_hover_card_holder_stub),
                                            mActivity.findViewById(
                                                    R.id.vertical_tab_group_hover_card_holder_stub),
                                            mTabContentManagerSupplier,
                                            mUndoGroupSnackbarController,
                                            mBrowserControlsManager,
                                            mBackPressManager,
                                            mDragHandlerManager,
                                            TabWindowManagerSingleton::getInstance,
                                            collapseController),
                            mIsVerticalTabsActiveSupplier,
                            originalProfile);
            if (mToolbarManager != null) {
                mToolbarManager.setVerticalTabsAutoHiddenSupplier(
                        mVerticalTabsSideUiCoordinator.getIsAutoHiddenSupplier());
            }
        }

        mSideUiStateProviderSupplier.onAvailable(
                provider -> {
                    maybeInitializeVerticalTabs(currentlySelectedProfile);
                    mOnTabLayoutAvailable.run();
                });
        mSideUiStateProviderSupplier.onAvailable(
                mCallbackController.makeCancelable(
                        provider -> {
                            if (mHistoryNavigationCoordinator != null) {
                                mHistoryNavigationCoordinator.setSideUiStateProvider(provider);
                            }
                        }));
        mSideUiStateProviderSupplier.onAvailable(
                provider -> mRootUiTabObserver.setSideUiStateProvider(provider));
        mSideUiStateProviderSupplier.set(mSideUiCoordinator);
        if (mTopControlsLockCoordinator != null) {
            mTopControlsLockCoordinator.setSideUiStateProvider(mSideUiCoordinator);
        }

        // TODO(crbug.com/510890983): Add render tests for the secondary container adjustment.
        View secondaryUiContainer = mActivity.findViewById(R.id.secondary_ui_container);
        mSecondaryUiContainerMarginAdjuster = new ViewMarginAdjusterForSideUi(secondaryUiContainer);
        mSideUiCoordinator.addObserver(mSecondaryUiContainerMarginAdjuster);

        // TODO(crbug.com/559728179): Clean this up.
        View tabModalContainer = mActivity.findViewById(R.id.secondary_ui_container_tab_modal);
        if (tabModalContainer != null) {
            mTabModalContainerMarginAdjuster = new ViewMarginAdjusterForSideUi(tabModalContainer);
            mSideUiCoordinator.addObserver(mTabModalContainerMarginAdjuster);
        }

        if (ChromeFeatureList.sBottomSheetOnDesktopWindowing.isEnabled()) {
            View sheetContainer = mActivity.findViewById(R.id.sheet_container);
            if (sheetContainer != null) {
                var adjuster =
                        new BottomSheetContainerMarginAdjusterForSideUi(
                                sheetContainer, () -> mSideUiCoordinator);
                mBottomSheetContainerMarginAdjuster = adjuster;
                mSideUiCoordinator.addObserver(adjuster);
                mLayoutStateProviderOneShotSupplier.onAvailable(
                        layoutStateProvider -> layoutStateProvider.addObserver(adjuster));
            }
        }
    }

    private void maybeInitializeVerticalTabs(Profile profile) {
        if (mActivity == null) return;
        if (!VerticalTabUtils.isVerticalTabsEligible(mActivity)) return;

        // Restore the user's saved tab layout preference upon browser cold launch.
        boolean useVerticalLayoutOnLaunch = VerticalTabUtils.isVerticalTabsEnabled(mActivity);

        mVerticalTabsActiveObserver = this::onVerticalTabsActiveChanged;
        mIsVerticalTabsActiveSupplier.addSyncObserver(mVerticalTabsActiveObserver);

        var transitionCoordinator =
                assumeNonNull(mToolbarManager).getTabStripTransitionCoordinator();
        if (transitionCoordinator != null) {
            transitionCoordinator.addObserver(
                    success -> {
                        if (!success || mVerticalTabsSideUiCoordinator == null) {
                            setTabLayoutSwitchingInProgress(false);
                            return;
                        }

                        boolean active = VerticalTabUtils.isVerticalTabsEnabled(mActivity);
                        // Defer the request here to let SideUiCoordinatorImpl finish processing
                        // other events also triggered by tab strip transition - namely
                        // BrowserControlsStateProvider.Observer#onTopControlsHeightChanged/
                        // onControlsOffsetChanged. Otherwise these event cancel the animation
                        // started by the request in the middle, causing the regression.
                        new Handler().post(() -> showVerticalTabs(active));
                    });
        }

        mVerticalTabsPreferenceObserver =
                VerticalTabUtils.observeVerticalTabsEnabled(
                        mActivity,
                        () -> {
                            boolean shouldShowVerticalTabs =
                                    VerticalTabUtils.isVerticalTabsEnabled(mActivity);
                            maybeRecordTabCountsOnToggle(shouldShowVerticalTabs);
                            setTabLayoutSwitchingInProgress(true);
                            if (shouldShowVerticalTabs) {
                                if (mPendingUnsuppressTabStripObserver != null) {
                                    maybeClearPendingTabStripUnsuppression();
                                    showVerticalTabs(true);
                                }
                                if (mControlContainer != null) {
                                    mControlContainer.updateToolbarHorizontalMargins();
                                }
                                var transitionCoord =
                                        assumeNonNull(mToolbarManager)
                                                .getTabStripTransitionCoordinator();
                                assumeNonNull(transitionCoord).suppressTabStrip(true);
                            } else {
                                assumeNonNull(mVerticalTabsSideUiCoordinator)
                                        .setVisible(
                                                /* show= */ false, /* suppressAnimations= */ false);
                            }
                        });

        if (useVerticalLayoutOnLaunch) {
            assumeNonNull(mVerticalTabsSideUiCoordinator)
                    .setVisible(/* show= */ true, /* suppressAnimations= */ true);
        }

        // Set up vertical tabs + pinned Glic visibility interaction.
        if (profile != null && profile.isNativeInitialized()) {
            Profile originalProfile = profile.getOriginalProfile();
            // Need to pass originalProfile here for the glic button to show in incognito at all.
            if (originalProfile != null
                    && originalProfile.isNativeInitialized()
                    && GlicUtils.isTabStripGlicSupported(mActivity, originalProfile)) {

                mIsGlicPinnedSupplier.set(GlicUtils.isButtonPinnedToTabStrip(originalProfile));

                if (mPrefChangeRegistrar != null) {
                    mPrefChangeRegistrar.destroy();
                    mPrefChangeRegistrar = null;
                }

                // Register PrefChangeRegistrar using the current profile (regular or incognito).
                mPrefChangeRegistrar = UserPrefs.get(profile).createPrefChangeRegistrar();
                mPrefChangeRegistrar.addObserver(
                        GlicPrefNames.GLIC_PINNED_TO_TABSTRIP,
                        () -> {
                            if (profile.isNativeInitialized()) {
                                mIsGlicPinnedSupplier.set(
                                        GlicUtils.isButtonPinnedToTabStrip(profile));
                            }
                        });
            }
        }

        var toolbar = assumeNonNull(getToolbarManagerSupplier().get()).getTopToolbarCoordinator();
        toolbar.observeGlicVerticalTabs(
                mIsVerticalTabsActiveSupplier,
                mIsGlicPinnedSupplier,
                mIncognitoStateProvider,
                anchorView -> {
                    if (profile == null) return false;
                    ViewRectProvider rectProvider = new ViewRectProvider(anchorView);

                    if (mGlicButtonContextMenuCoordinator == null) {
                        mGlicButtonContextMenuCoordinator =
                                new GlicButtonContextMenuCoordinator(
                                        mActivity, TabStripLayoutType.VERTICAL);
                    }

                    // Build and show the "Unpin" context menu for the VT toolbar Gemini button. Use
                    // getOriginalProfile() here so unpinning in Incognito updates the main profile
                    // PrefService.
                    mGlicButtonContextMenuCoordinator.showMenu(
                            rectProvider,
                            mActivity,
                            profile.getOriginalProfile(),
                            /* menuWidth= */ 0f);
                    return true;
                });
    }

    private void setTabLayoutSwitchingInProgress(boolean inProgress) {
        if (ApplicationStatus.getLastTrackedFocusedActivity() == mActivity) {
            VerticalTabUtils.setTabLayoutSwitchingInProgress(inProgress);
        }
    }

    private void onVerticalTabsActiveChanged(boolean active) {
        var transitionCoordinator =
                assumeNonNull(mToolbarManager).getTabStripTransitionCoordinator();
        assumeNonNull(transitionCoordinator);
        maybeClearPendingTabStripUnsuppression();
        setTabLayoutSwitchingInProgress(false);
        if (active) {
            transitionCoordinator.suppressTabStrip(true);
        } else {
            int activityState = ApplicationStatus.getStateForActivity(mActivity);
            boolean isPaused =
                    activityState == ActivityState.PAUSED || activityState == ActivityState.STOPPED;
            if (!isPaused) {
                transitionCoordinator.suppressTabStrip(false);
            } else {
                // Until the activity is resumed, defer the transition of the tab strip back
                // to horizontal.
                mPendingUnsuppressTabStripObserver =
                        new PauseResumeWithNativeObserver() {
                            @Override
                            public void onResumeWithNative() {
                                transitionCoordinator.suppressTabStrip(false);
                                mActivityLifecycleDispatcher.unregister(this);
                                mPendingUnsuppressTabStripObserver = null;
                            }

                            @Override
                            public void onPauseWithNative() {}
                        };
                mActivityLifecycleDispatcher.register(mPendingUnsuppressTabStripObserver);
            }
        }
    }

    private void maybeClearPendingTabStripUnsuppression() {
        if (mPendingUnsuppressTabStripObserver == null) return;

        mActivityLifecycleDispatcher.unregister(mPendingUnsuppressTabStripObserver);
        mPendingUnsuppressTabStripObserver = null;
    }

    private void showVerticalTabs(boolean show) {
        if (mVerticalTabsSideUiCoordinator != null) {
            mVerticalTabsSideUiCoordinator.setVisible(show, /* suppressAnimations= */ false);
        }
    }

    /**
     * Records tab and tab group counts for a Vertical Tabs layout toggle. The Vertical Tabs
     * preference listener runs in every window, so only the most recently used window, where the
     * user toggled the layout or opened settings from, records the metrics.
     *
     * @param isEnabling Whether Vertical Tabs was enabled (true) or disabled (false).
     */
    private void maybeRecordTabCountsOnToggle(boolean isEnabling) {
        // Android always runs SharedPreferences listeners on the UI thread, but the in-memory
        // SharedPreferences used by tests runs them on whichever thread wrote the preference.
        // The tab model must only be read on the UI thread.
        if (!ThreadUtils.runningOnUiThread()) return;
        if (!isLastAccessedWindow()) return;
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null || !selector.isTabStateInitialized()) return;
        TabModel regularModel = selector.getModel(/* incognito= */ false);
        // Incognito-only windows have a stub regular model that always reports zero tabs. Skip
        // them so they don't inflate the zero bucket.
        if (regularModel instanceof StubTabModel) return;
        VerticalTabUtils.recordTabCountOnToggle(regularModel.getCount(), isEnabling);
        VerticalTabUtils.recordTabGroupCountOnToggle(regularModel.getTabGroupCount(), isEnabling);
    }

    /** Returns whether this window is the most recently accessed Chrome window. */
    private boolean isLastAccessedWindow() {
        int lastAccessedWindowId = MultiWindowUtils.getLastAccessedWindowId();
        // An invalid ID means multi-instance is not supported, so this is the only window.
        if (lastAccessedWindowId == TabWindowManager.INVALID_WINDOW_ID) return true;
        return mMultiInstanceManager != null
                && mMultiInstanceManager.getCurrentInstanceId() == lastAccessedWindowId;
    }

    /** Toggle the visibility between horizontal tab strip and vertical tab list. */
    public void toggleTabStrip() {
        boolean shouldShowVerticalTabs = !VerticalTabUtils.isVerticalTabsEnabled(mActivity);
        VerticalTabUtils.setVerticalTabsEnabled(mActivity, shouldShowVerticalTabs);

        Profile profile = mProfileSupplier.get();
        if (shouldShowVerticalTabs) {
            if (mSideUiCoordinator != null
                    && mSideUiCoordinator.isSideUiShowing(SideUiId.SIDE_PANEL)) {
                RecordUserAction.record("Android.VerticalTabs.EnabledWithSidePanel");
            }
            if (profile != null) {
                TrackerFactory.getTrackerForProfile(profile)
                        .notifyEvent(EventConstants.ANDROID_VERTICAL_TABS_PROMO_USED);
                UserPrefs.get(profile.getOriginalProfile())
                        .setLong(
                                Pref.VERTICAL_TABS_ENABLED_TIMESTAMP,
                                TimeUtils.currentTimeMillis());
            }
        } else if (profile != null) {
            PrefService prefs = UserPrefs.get(profile.getOriginalProfile());
            long startTime = prefs.getLong(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP);
            if (startTime > 0) {
                long durationMs = TimeUtils.currentTimeMillis() - startTime;
                if (durationMs > 0) {
                    RecordHistogram.recordLongTimesHistogram(
                            "Android.VerticalTabs.DurationEnabled", durationMs);
                }
            }
            prefs.clearPref(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP);
        }

        if (VerticalTabUtils.isVerticalTabsEligible(mActivity)) {
            UmaSessionStats.registerSyntheticFieldTrial(
                    "VerticalTabsAndroid", shouldShowVerticalTabs ? "Enabled" : "Disabled");
        }
    }

    private void destroyWebContentHairline() {
        if (mWebContentHairlineCoordinator != null) {
            mWebContentHairlineCoordinator.destroy();
            mWebContentHairlineCoordinator = null;
        }
    }

    private void destroySideUi() {
        // The destruction order matters:
        //
        // Each SideUiContainer implementation that's registered with SideUiCoordinator should be
        // destroyed before SideUiCoordinator.

        // The CompositorViewHolder itself is a SideUiObserver and queries its reference of the
        // SideUiCoordinator. It's expected to be null by this point.
        assert mCompositorViewHolderSupplier.get() == null;

        // TODO(crbug.com/489548570): Remove SidePanelDevFeature when it's not needed.
        mSidePanelDevFeature = null;

        if (mSidePanelContainerCoordinator != null) {
            mBackPressManager.removeHandler(mSidePanelContainerCoordinator);
            mSidePanelContainerCoordinator.destroy();
            mSidePanelContainerCoordinator = null;
        }

        if (mVerticalTabsSideUiCoordinator != null) {
            if (mVerticalTabsActiveObserver != null) {
                mIsVerticalTabsActiveSupplier.removeObserver(mVerticalTabsActiveObserver);
            }
            mVerticalTabsSideUiCoordinator.destroy();
            mVerticalTabsSideUiCoordinator = null;
        }

        if (mSideUiCoordinator != null) {
            if (mSecondaryUiContainerMarginAdjuster != null) {
                mSideUiCoordinator.removeObserver(mSecondaryUiContainerMarginAdjuster);
            }
            if (mTabModalContainerMarginAdjuster != null) {
                mSideUiCoordinator.removeObserver(mTabModalContainerMarginAdjuster);
            }
            if (mBottomSheetContainerMarginAdjuster != null) {
                mSideUiCoordinator.removeObserver(mBottomSheetContainerMarginAdjuster);
            }
            mSideUiCoordinator.destroy();
            mSideUiCoordinator = null;
        }

        if (mLayoutStateProvider != null && mBottomSheetContainerMarginAdjuster != null) {
            mLayoutStateProvider.removeObserver(mBottomSheetContainerMarginAdjuster);
        }
        mBottomSheetContainerMarginAdjuster = null;
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }

        if (mTabSearchOverlayCoordinator != null) {
            mTabSearchOverlayCoordinator.destroy();
            mTabSearchOverlayCoordinator = null;
        }
    }

    @Override
    protected @Nullable View getSidePanelContentView() {
        return mSidePanelContainerCoordinator != null
                ? mSidePanelContainerCoordinator.getContentView()
                : null;
    }

    public @Nullable SidePanelContainerCoordinator getSidePanelContainerCoordinatorForTesting() {
        return mSidePanelContainerCoordinator;
    }

    public @Nullable MessageContainerCoordinator getMessageContainerCoordinatorForTesting() {
        return mMessageContainerCoordinator;
    }

    public @Nullable SidePanelDevFeature getSidePanelDevFeatureForTesting() {
        return mSidePanelDevFeature;
    }

    /** Returns the {@link TabGroupSyncControllerImpl} if it has been created yet. */
    public TabGroupSyncController getTabGroupSyncController() {
        assert mTabGroupSyncController != null;
        return mTabGroupSyncController;
    }

    @Override
    protected Supplier<@Nullable TabGroupUiActionHandler> getTabGroupUiActionHandlerSupplier() {
        return mTabGroupUiActionHandlerSupplier;
    }

    /**
     * Returns a supplier fulfilled with {@code true} once tab group sync initialization and startup
     * group reconciliation have completed for this activity, or once setup finishes if tab group
     * sync is disabled or not used.
     */
    public OneshotSupplier<Boolean> getTabGroupSyncReadySupplier() {
        return mTabGroupSyncReadySupplier;
    }

    @Override
    protected boolean supportsEdgeToEdge() {
        // EdgeToEdgeController is needed either for the bottom chin (gesture nav) or for top
        // edge-to-edge on phones (migrated from TopInsetCoordinator, which supports 3-button nav).
        return EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(mActivity)
                || EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity);
    }

    @Override
    protected boolean supportsTopInset() {
        return true;
    }

    @Override
    protected boolean shouldSuppressTabStripAtStart() {
        return VerticalTabUtils.isVerticalTabsEnabled(mActivity);
    }

    @Override
    protected boolean isBottomSheetAsBrowserControlsEnabled() {
        return ChromeFeatureList.sBottomSheetAsBrowserControls.isEnabled();
    }

    public @Nullable StatusIndicatorCoordinator getStatusIndicatorCoordinatorForTesting() {
        return mStatusIndicatorCoordinator;
    }

    public @Nullable OfflineIndicatorControllerV2 getOfflineIndicatorControllerForTesting() {
        return mOfflineIndicatorController;
    }

    public @Nullable HistoryNavigationCoordinator getHistoryNavigationCoordinatorForTesting() {
        return mHistoryNavigationCoordinator;
    }

    public @Nullable NavigationSheet getNavigationSheetForTesting() {
        return mNavigationSheet;
    }

    public @Nullable TabbedSystemUiCoordinator getTabbedSystemUiCoordinatorForTesting() {
        return mSystemUiCoordinator;
    }

    public @Nullable ActorOverlayCoordinator getActorOverlayCoordinatorForTesting() {
        return mGlicUiCoordinator != null
                ? mGlicUiCoordinator.getActorOverlayCoordinatorForTesting() // IN-TEST
                : null;
    }

    public @Nullable GlicUiCoordinator getGlicUiCoordinatorForTesting() {
        return mGlicUiCoordinator;
    }

    /** Notifies the Glic UI that a pending actor task trigger was received. */
    public void onPendingActorTaskTrigger() {
        if (mGlicUiCoordinator != null) {
            mGlicUiCoordinator.onPendingActorTaskTrigger();
        }
    }

    /**
     * Evaluates foreground promos after {@link ChromeTabbedActivity#onResumeWithNative} completes.
     */
    public void onResumeWithNativeCompleted() {
        if (mForegroundPromoController != null) {
            mForegroundPromoController.onResumeWithNativeCompleted();
        }
    }

    public @Nullable TabBottomSheetManager getTabBottomSheetManagerForTesting() {
        return mTabBottomSheetManager;
    }

    /** Called when a link is copied through context menu. */
    public void onContextMenuCopyLink() {
        // The iph controller will be null before tracker fully initialized.
        if (mReadLaterIphController == null) return;
        // TODO(crbug.com/40732234): Find a better way of passing event for IPH.
        mReadLaterIphController.onCopyContextMenuItemClicked();
    }

    /**
     * Triggers the display of an appropriate required prompt or promo if any.
     *
     * <p>Check and trigger here "required prompts", the ones that are very important for Chrome
     * usage, or for privacy, regulatory etc. reasons. For less critical ones, for example
     * suggestions to enable features, prefer adding them to {@link #maybeShowPromo}, which can be
     * skipped via command line, prefs or other Chrome state.
     *
     * @param profile The current active profile.
     * @param intentWithEffect Whether the launching intent had an effect.
     * @return whether a prompt or promo is actually displayed.
     */
    private boolean maybeShowRequiredPromptsAndPromos(Profile profile, boolean intentWithEffect) {
        if (TabbedStartupCoordinator.maybeShowCrashRecoveryPrompt(
                mModalDialogManagerSupplier, mActivity)) {
            return true;
        }

        if (mEnterpriseSignalsDisclaimerController != null
                && !CommandLine.getInstance().hasSwitch(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
                && !CommandLine.getInstance().hasSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS)
                && mEnterpriseSignalsDisclaimerController.maybeShowOnStartup()) {
            return true;
        }

        if (ChoiceDialogCoordinator.maybeShow(
                mActivity,
                mModalDialogManagerSupplier.get(),
                mActivityLifecycleDispatcher,
                profile)) {
            return true;
        }

        // The controller is always created, even if no prompt is displayed now, since it observes
        // sign-out events for the lifetime of the activity.
        assert mForcedSigninController == null;
        mForcedSigninController =
                new ForcedSigninController(
                        mActivity,
                        mProfileSupplier.asNonNull().get().getOriginalProfile(),
                        SigninAndHistorySyncActivityLauncherImpl.get(),
                        mActivityLifecycleDispatcher);
        if (mForcedSigninController.showFullscreenSigninPromptIfRequired()) {
            return true;
        }

        final Supplier<RationaleDelegate> rationaleUIDelegateSupplier =
                () ->
                        new NotificationPermissionRationaleDialogController(
                                mActivity, mModalDialogManagerSupplier.get());
        mNotificationPermissionController =
                new NotificationPermissionController(
                        mWindowAndroid, rationaleUIDelegateSupplier, profile);
        NotificationPermissionController.attach(mWindowAndroid, mNotificationPermissionController);
        if (mNotificationPermissionController.requestPermissionIfNeeded(/* contextual= */ false)) {
            return true;
        }

        assert mAdvancedProtectionCoordinator != null;
        if (mAdvancedProtectionCoordinator.showMessageOnStartupIfNeeded()) {
            return true;
        }

        return triggerPromo(profile, intentWithEffect);
    }

    /**
     * Triggers the display of an appropriate promo, if any, returning true if a promo is actually
     * displayed.
     */
    private boolean triggerPromo(Profile profile, boolean intentWithEffect) {
        try (TraceEvent e = TraceEvent.scoped("TabbedRootUiCoordinator.triggerPromo")) {
            if (CommandLine.getInstance().hasSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS)) {
                return false;
            }

            SharedPreferencesManager preferenceManager = ChromeSharedPreferences.getInstance();
            // Promos can only be shown when we start with ACTION_MAIN intent and
            // after FRE is complete. Native initialization can finish before the FRE flow is
            // complete, and this will only show promos on the second opportunity. This is
            // because the FRE is shown on the first opportunity, and we don't want to show such
            // content back to back.
            //
            // TODO(https://crbug.com/40585866, pnoland): Unify promo dialog logic and move into a
            // single PromoDialogCoordinator.
            boolean isShowingPromo =
                    LocaleManager.getInstance().hasShownSearchEnginePromoThisSession();
            isShowingPromo |= maybeForceShowPromoAtStartup(profile);

            if (!isShowingPromo
                    && !intentWithEffect
                    && FirstRunStatus.getFirstRunFlowComplete()
                    && preferenceManager.readBoolean(
                            ChromePreferenceKeys.PROMOS_SKIPPED_ON_FIRST_START, false)) {
                isShowingPromo = maybeShowPromo(profile);
            } else {
                preferenceManager.writeBoolean(
                        ChromePreferenceKeys.PROMOS_SKIPPED_ON_FIRST_START, true);
            }

            return isShowingPromo;
        }
    }

    /** Runs any promos set by feature flag to force show at every startup. */
    private boolean maybeForceShowPromoAtStartup(Profile profile) {
        // Any promo that has a force-show feature flag should be added to this list (and of course
        // any promo that you want to trigger at every startup (temporarily for debugging and/or
        // development).
        if (FullscreenSigninPromoLauncher.launchPromoIfForced(
                mActivity, profile, SigninAndHistorySyncActivityLauncherImpl.get())) {
            return true;
        }

        return false;
    }

    private boolean maybeShowPromo(Profile profile) {
        // NOTE: Only one promo can be shown in one run to avoid nagging users too much.

        if (mToolbarManager != null && mToolbarManager.maybeShowBottomBarPromo(profile)) {
            UserEducationUtils.recordOptionalPromoType(OptionalPromoType.BOTTOM_BAR_PROMO);
            return true;
        }
        if (FullscreenSigninPromoLauncher.launchPromoIfNeeded(
                mActivity,
                profile,
                SigninAndHistorySyncActivityLauncherImpl.get(),
                VersionInfo.getProductMajorVersion())) {
            UserEducationUtils.recordOptionalPromoType(OptionalPromoType.FULLSCREEN_SIGNIN_PROMO);
            return true;
        }
        if (DefaultBrowserPromoUtils.getInstance()
                .prepareLaunchPromoIfNeeded(
                        mActivity,
                        mWindowAndroid,
                        TrackerFactory.getTrackerForProfile(profile),
                        DefaultBrowserPromoUtils.DefaultBrowserPromoEntryPoint.CHROME_STARTUP)) {
            UserEducationUtils.recordOptionalPromoType(OptionalPromoType.DEFAULT_BROWSER_PROMO);
            return true;
        }
        if (AppLanguagePromoDialog.maybeShowPrompt(
                mActivity,
                profile,
                mModalDialogManagerSupplier.get(),
                () -> ApplicationLifetime.terminate(true))) {
            UserEducationUtils.recordOptionalPromoType(OptionalPromoType.APP_LANGUAGE_PROMO);
            return true;
        }

        @AppRatingPromoController.PromoResult
        int appRatingResult =
                AppRatingPromoController.maybeShowPromo(
                        profile,
                        mActivity,
                        ChromeActivitySessionTracker.getInstance().getVariationsLatestCountry(),
                        mCallbackController.makeCancelable(
                                shown -> onAppRatingPromoResult(profile, shown)));
        if (appRatingResult == AppRatingPromoController.PromoResult.SHOWN) {
            UserEducationUtils.recordOptionalPromoType(OptionalPromoType.APP_RATING_PROMPT);
            return true;
        }
        if (appRatingResult == AppRatingPromoController.PromoResult.PENDING) {
            mAppRatingPromoPending = true;
            return false;
        }

        UserEducationUtils.recordOptionalPromoType(OptionalPromoType.NONE_SHOWN);
        return false;
    }

    /** Records the App Rating outcome and finishes the startup promo flow it held back. */
    private void onAppRatingPromoResult(Profile profile, boolean shown) {
        mAppRatingPromoPending = false;
        UserEducationUtils.recordOptionalPromoType(
                shown ? OptionalPromoType.APP_RATING_PROMPT : OptionalPromoType.NONE_SHOWN);
        if (mActivity == null || mActivity.isFinishing() || mActivity.isDestroyed()) return;
        finishStartupPromoFlow(profile, shown);
    }

    private void createBookmarkBarIfNecessary() {
        if (mBookmarkOpener == null) {
            mBookmarkOpener =
                    new BookmarkOpenerImpl(
                            mProfileSupplier,
                            mActivity,
                            mActivity.getComponentName(),
                            mMultiInstanceManager,
                            mActivityTabProvider);
        }

        if (mBookmarkBarCoordinator == null) {
            assert mLayoutManager != null;
            mBookmarkBarCoordinator =
                    new BookmarkBarCoordinator(
                            mActivity,
                            mWindowAndroid,
                            mChromeAndroidTaskSupplier,
                            mActivityLifecycleDispatcher,
                            mLayoutManager,
                            mLayoutManager::requestUpdate,
                            mFullscreenManager,
                            mCompositorViewHolderSupplier.asNonNull().get().getResourceManager(),
                            mBrowserControlsManager,
                            result -> updateTopControlsHeight(false),
                            mProfileSupplier,
                            mActivity.findViewById(R.id.bookmark_bar_stub),
                            mActivityTabProvider.get(),
                            mBookmarkOpener,
                            mBookmarkManagerOpenerSupplier,
                            mTopControlsStacker,
                            mActivityTabProvider.asObservable(),
                            getTopUiThemeColorProvider(),
                            mSideUiStateProviderSupplier,
                            mTabObscuringHandlerSupplier.get(),
                            mModalDialogManagerSupplier,
                            mSnackbarManagerSupplier,
                            mXrSpaceModeObservableSupplier);
            if (mBookmarkBarVisibilityProvider != null) {
                mBookmarkBarVisibilityProvider.addObserver(mBookmarkBarCoordinator);
            }
            mBookmarkBarHeightSupplier = mBookmarkBarCoordinator::getTopControlHeight;
            mLayoutManager.addSceneOverlay(mBookmarkBarCoordinator.getSceneLayer());
            mLayoutManager.requestUpdate();

            // Requesting a layer update must come after the heightSupplier has been set.
            if (mToolbarManager != null) {
                mToolbarManager.setBookmarkBarHeightSupplier(mBookmarkBarHeightSupplier);
            }
            mTopControlsStacker.requestLayerUpdateSync(false);
        } else {
            mBookmarkBarCoordinator.setVisibility(true);
            // When toggling the visibility of the existing view, the LayoutChangeListener will not
            // be triggered as it is on instantiation, so we update the top controls height here.
            // The height supplier should already be set since the coordinator was not destroyed,
            // and the following method will also request a layer update.
            updateTopControlsHeight(false);
        }
    }

    private void updateBookmarkBarIfNecessary(boolean visible) {
        if (visible) {
            // We create the BookmarkBar, but we do not update the Top Controls height here since
            // the view's height requires a layout pass to be correct (until then it will return the
            // intrinsic height, and being a LinearLayout inside a WRAP_CONTENT ViewStub, this will
            // be 0). The BookmarkBarCoordinator adds a LayoutChangeListener to the view; during
            // onLayoutChange we will have the correct height and update the top controls then.
            createBookmarkBarIfNecessary();
        } else {
            if (mBookmarkBarCoordinator == null) return;
            mBookmarkBarCoordinator.setVisibility(false);
            updateTopControlsHeight(false);
        }
    }

    private void updateBookmarkBarVisibility() {
        // Because tab events can arrive before native initialization finishes (or after
        // destruction), verify that the provider and profile are available before updating.
        if (mBookmarkBarVisibilityProvider == null || mProfileSupplier.get() == null) {
            return;
        }

        updateBookmarkBarIfNecessary(getBookmarkBarVisibility());
    }

    @Override
    public boolean getBookmarkBarVisibility() {
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.BOOKMARKS_BAR_NTP)) {
            return BookmarkBarUtils.isBookmarkBarVisible(
                    mActivity, mProfileSupplier.get(), mXrSpaceModeObservableSupplier.get());
        }
        return BookmarkBarUtils.isBookmarkBarVisibleForState(
                mActivity,
                mProfileSupplier.get(),
                mXrSpaceModeObservableSupplier.get(),
                mActivityTabProvider.get());
    }

    public int getBookmarkBarHeight() {
        return mBookmarkBarCoordinator != null && mBookmarkBarCoordinator.isVisible()
                ? mBookmarkBarCoordinator.getTopControlHeight()
                : 0;
    }

    public static void setDisableTopControlsAnimationsForTesting(boolean disable) {
        boolean oldValue = sDisableTopControlsAnimationForTesting;
        sDisableTopControlsAnimationForTesting = disable;
        ResettersForTesting.register(() -> sDisableTopControlsAnimationForTesting = oldValue);
    }

    /* package */ void initializeBookmarkBarCoordinatorForTesting() {
        createBookmarkBarIfNecessary();
    }

    private void destroyInAppUpdate() {
        if (mInAppUpdateActivityResultObserver != null) {
            mActivityLifecycleDispatcher.unregister(mInAppUpdateActivityResultObserver);
            mInAppUpdateActivityResultObserver = null;
        }
        if (mInAppUpdateResumeObserver != null) {
            mActivityLifecycleDispatcher.unregister(mInAppUpdateResumeObserver);
            mInAppUpdateResumeObserver = null;
        }
        if (mInAppUpdateController != null) {
            mInAppUpdateController.destroy();
            mInAppUpdateController = null;
        }
        mInAppUpdateStartupCheckScheduled = false;
    }

    // MenuOrKeyboardActionHandler implementation
    @Override
    public boolean handleMenuOrKeyboardAction(int id, boolean fromMenu) {
        if (super.handleMenuOrKeyboardAction(id, fromMenu)) return true;
        if (id == R.id.update_menu_id) {
            Profile originalProfile = mProfileSupplier.asNonNull().get().getOriginalProfile();
            UpdateMenuItemHelper.getInstance(originalProfile)
                    .onMenuItemClicked(mActivity, getOrCreateInAppUpdateController());
            return true;
        } else if (id == R.id.switch_keyboard_focus_row) {
            mKeyboardFocusRowManager.onKeyboardFocusRowSwitch(/* forward= */ true);
            return true;
        } else if (id == R.id.switch_keyboard_focus_row_reverse) {
            mKeyboardFocusRowManager.onKeyboardFocusRowSwitch(/* forward= */ false);
            return true;
        } else if (id == R.id.focus_web_contents_pane) {
            mKeyboardFocusRowManager.focusWebContentsPane();
            return true;
        } else if (id == R.id.open_tab_strip_context_menu) {
            return mVerticalTabsSideUiCoordinator != null
                    && mVerticalTabsSideUiCoordinator.openKeyboardFocusedContextMenu();
        } else if (id == R.id.toggle_vertical_tabs_collapse) {
            if (mVerticalTabsSideUiCoordinator == null || !mIsVerticalTabsActiveSupplier.get()) {
                return false;
            }
            mVerticalTabsSideUiCoordinator.toggleCollapseState();
            return true;
        } else if (id == R.id.focus_bookmarks) {
            if (mBookmarkBarCoordinator != null && mBookmarkBarCoordinator.isVisible()) {
                mBookmarkBarCoordinator.requestFocus();
            }
            return true;
        } else if (id == R.id.toggle_bookmark_bar) {
            if (BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity)) {
                // When the tri-state feature flag is not enabled, we use the v1 simple boolean.
                if (!ChromeFeatureList.isEnabled(ChromeFeatureList.BOOKMARKS_BAR_NTP)) {
                    BookmarkBarUtils.toggleShowBookmarksBar(
                            mProfileSupplier.asNonNull().get(), /* fromKeyboardShortcut= */ true);
                    return true;
                }

                // We will only switch back and forth between ALWAYS_SHOW and ALWAYS_HIDE, there is
                // no keyboard shortcut to go to ONLY_SHOW_ON_NTP, but if already in that state, the
                // user will be put into the ALWAYS_SHOW state.
                @BookmarkBarVisibilityState
                int currentState =
                        BookmarkBarUtils.getBookmarkBarVisibilityState(
                                mActivity,
                                mProfileSupplier.asNonNull().get(),
                                mXrSpaceModeObservableSupplier.get());
                @BookmarkBarVisibilityState
                int newState =
                        currentState == BookmarkBarVisibilityState.ALWAYS_SHOW
                                ? BookmarkBarVisibilityState.ALWAYS_HIDE
                                : BookmarkBarVisibilityState.ALWAYS_SHOW;

                BookmarkBarUtils.setBookmarkBarVisibilityState(
                        mProfileSupplier.asNonNull().get(),
                        newState,
                        BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT);
                return true;
            }
        } else if (id == R.id.bookmark_bar_state_only_ntp_menu_id) {
            if (!BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity)) {
                return false;
            }
            Profile profile = mProfileSupplier.asNonNull().get();
            if (BookmarkBarUtils.getBookmarkBarVisibilityState(
                            mActivity, profile, mXrSpaceModeObservableSupplier.get())
                    != BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP) {
                BookmarkBarUtils.setBookmarkBarVisibilityState(
                        profile,
                        BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                        BookmarkBarSettingChangeOrigin.APP_MENU);
                RecordUserAction.record("MobileMenuBookmarkBarOnlyNtp");
            }
            return true;
        } else if (id == R.id.bookmark_bar_state_always_show_menu_id) {
            if (!BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity)) {
                return false;
            }
            Profile profile = mProfileSupplier.asNonNull().get();
            if (BookmarkBarUtils.getBookmarkBarVisibilityState(
                            mActivity, profile, mXrSpaceModeObservableSupplier.get())
                    != BookmarkBarVisibilityState.ALWAYS_SHOW) {
                BookmarkBarUtils.setBookmarkBarVisibilityState(
                        profile,
                        BookmarkBarVisibilityState.ALWAYS_SHOW,
                        BookmarkBarSettingChangeOrigin.APP_MENU);
                RecordUserAction.record("MobileMenuBookmarkBarAlwaysShow");
            }
            return true;
        } else if (id == R.id.bookmark_bar_state_always_hide_menu_id) {
            if (!BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity)) {
                return false;
            }
            Profile profile = mProfileSupplier.asNonNull().get();
            if (BookmarkBarUtils.getBookmarkBarVisibilityState(
                            mActivity, profile, mXrSpaceModeObservableSupplier.get())
                    != BookmarkBarVisibilityState.ALWAYS_HIDE) {
                BookmarkBarUtils.setBookmarkBarVisibilityState(
                        profile,
                        BookmarkBarVisibilityState.ALWAYS_HIDE,
                        BookmarkBarSettingChangeOrigin.APP_MENU);
                RecordUserAction.record("MobileMenuBookmarkBarAlwaysHide");
            }
            return true;
        } else if (id == R.id.close_window) {
            if (mMultiInstanceManager != null && MultiWindowUtils.isMultiInstanceApi31Enabled()) {
                mMultiInstanceManager.closeWindows(
                        Collections.singletonList(mMultiInstanceManager.getCurrentInstanceId()),
                        fromMenu
                                ? CloseWindowAppSource.MENU
                                : CloseWindowAppSource.KEYBOARD_SHORTCUT);
            } else {
                mActivity.finishAndRemoveTask();
            }
            return true;
        } else if (id == R.id.glic_menu_id) {
            return toggleGlic(false, GlicInvocationSource.THREE_DOTS_MENU);
        } else if (id == R.id.ttc_menu_id) {
            if (mTtcSessionCoordinator == null) return false;
            mTtcSessionCoordinator.toggleSession();
            return true;
        }
        return false;
    }

    /**
     * Toggles the Glic UI.
     *
     * @param preventClose whether to prevent closing the Glic UI if it's already open.
     * @param invocationSource How the UI was triggered.
     * @return whether the UI was successfully toggled.
     */
    @Override
    public boolean toggleGlic(boolean preventClose, @GlicInvocationSource int invocationSource) {
        Profile profile =
                mTabModelSelectorSupplier.asNonNull().get().getCurrentModel().getProfile();

        // Handle Incognito click. Show the snackbar and return early.
        if (profile != null && profile.isOffTheRecord()) {
            GlicHelper.showNotAvailableInIncognitoSnackbar(mActivity);
            return false;
        }

        if (profile == null || !GlicEnabling.isEnabledForProfile(profile)) {
            return false;
        }

        Tab currentTab = mActivityTabProvider.get();
        boolean isNtp = currentTab != null && UrlUtilities.isNtpUrl(currentTab.getUrl());
        GlicMetrics.recordEntryPointClick(profile, invocationSource, isNtp);
        // TODO(crbug.com/489548570): Remove this entry point into SidePanelDevFeature.
        if (mSidePanelDevFeature != null) {
            mSidePanelDevFeature.toggle();
            return true;
        }

        if (mTabBottomSheetManager != null && mTabBottomSheetManager.isInPeekMode()) {
            mTabBottomSheetManager.setSheetExpanded(true);
            return true;
        }

        boolean success =
                GlicKeyedServiceHandler.toggleGlic(
                        profile,
                        mChromeAndroidTaskSupplier.get(),
                        mActivity,
                        preventClose,
                        invocationSource);
        if (!success) {
            GlicHelper.showUnavailableSnackbar(mActivity);
        }
        return success;
    }

    /* package */ KeyboardFocusRowManager getKeyboardFocusRowManagerForTesting() {
        return mKeyboardFocusRowManager;
    }

    private void setActivityTitle(@Nullable Tab tab, boolean isHub) {
        // Do not update title after Activity destruction.
        if (mActivity == null) {
            return;
        }

        String title =
                TextUtils.isEmpty(mApplicationLabel)
                        ? mActivity
                                .getResources()
                                .getString(R.string.accessibility_default_app_label)
                        : mApplicationLabel.toString();
        String subTitle;
        if (isHub) {
            subTitle =
                    mActivity.getResources().getString(R.string.accessibility_tab_switcher_title);
        } else if (tab != null) {
            subTitle = tab.getTitle();
        } else {
            subTitle = "";
        }

        if (TextUtils.isEmpty(subTitle)) {
            mActivity.setTitle(title);
        } else {
            mActivity.setTitle(title + ": " + subTitle);
        }
    }

    private void waitForTrackerInit(Profile profile) {
        Tracker trackerForProfile = TrackerFactory.getTrackerForProfile(profile);
        if (trackerForProfile.isInitialized()) {
            mTrackerInitializedOneshotSupplier.set(Boolean.TRUE);
        } else {
            trackerForProfile.addOnInitializedCallback(
                    result -> {
                        mTrackerInitializedOneshotSupplier.set(true);
                    });
        }
    }

    /**
     * Shows the tab search overlay if it has been initialized. This overlay provides a floating
     * container anchored on the left with an embedded search UI as a side panel.
     *
     * @param entryPoint The entry point from which Tab Search is being invoked.
     * @return Whether the overlay is available in this window. It is not when TabSearchForDesktop
     *     is disabled or the display is not tablet-sized.
     */
    public boolean showTabSearchOverlay(@TabSearchEntryPoint int entryPoint) {
        if (mTabSearchOverlayCoordinator == null) return false;
        mTabSearchOverlayCoordinator.show(entryPoint);
        return true;
    }

    /**
     * Returns the {@link OneshotSupplier} for the {@link SideUiStateProvider}. This is non-null in
     * tabbed mode.
     */
    @Override
    public OneshotSupplier<SideUiStateProvider> getSideUiStateProviderSupplier() {
        return mSideUiStateProviderSupplier;
    }

    @Override
    protected @Nullable OneshotSupplier<HubManager> getHubManagerSupplier() {
        return mHubManagerSupplier;
    }

    /**
     * Returns a {@link BooleanSupplier} that indicates whether tab layout toggle menu can be
     * activated.
     */
    public BooleanSupplier canActivateTabLayoutToggleMenu() {
        return () ->
                mVerticalTabsSideUiCoordinator != null
                        && mVerticalTabsSideUiCoordinator.canActivateTabLayoutToggleMenu()
                        && !VerticalTabUtils.isTabLayoutSwitchingInProgress();
    }

    /** Returns the {@link TabSearchOverlayCoordinator} for testing. */
    public @Nullable TabSearchOverlayCoordinator getTabSearchOverlayCoordinatorForTesting() {
        return mTabSearchOverlayCoordinator;
    }

    /** Returns the {@link ChromeTabbedOnDragListener} for testing. */
    public @Nullable ChromeTabbedOnDragListener getChromeTabbedOnDragListenerForTesting() {
        return mChromeTabbedOnDragListener;
    }

    CharSequence getApplicationLabelForTesting() {
        return mApplicationLabel;
    }

    @Nullable InAppUpdateController getInAppUpdateControllerForTesting() {
        return mInAppUpdateController;
    }

    void setInAppUpdateControllerForTesting(@Nullable InAppUpdateController controller) {
        mInAppUpdateController = controller;
    }

    @Nullable ActivityResultWithNativeObserver getActivityResultObserverForTesting() {
        return mInAppUpdateActivityResultObserver;
    }

    @Nullable PauseResumeWithNativeObserver getResumeObserverForTesting() {
        return mInAppUpdateResumeObserver;
    }
}
