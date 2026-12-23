// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.incognito.reauth.IncognitoReauthControllerImpl.KEY_IS_INCOGNITO_REAUTH_PENDING;
import static org.chromium.chrome.browser.incognito.reauth.IncognitoReauthControllerImpl.PREVIOUS_VERSION_CODE;
import static org.chromium.chrome.browser.incognito.reauth.IncognitoReauthControllerImpl.isFromUpdate;
import static org.chromium.chrome.browser.multiwindow.MultiWindowUtils.PERSISTENT_STATE_ID;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;
import static org.chromium.chrome.browser.tips.TipsPromoCoordinator.INVALID_TIPS_NOTIFICATION_FEATURE_TYPE;
import static org.chromium.chrome.browser.ui.IncognitoRestoreAppLaunchDrawBlocker.IS_INCOGNITO_SELECTED;
import static org.chromium.chrome.browser.ui.IncognitoRestoreAppLaunchDrawBlocker.SUPPORTED_PROFILE_TYPE;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.app.Activity;
import android.app.ApplicationStartInfo;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ShortcutManager;
import android.content.res.Configuration;
import android.net.Uri;
import android.os.BaseBundle;
import android.os.Build;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.os.SystemClock;
import android.provider.Browser;
import android.text.TextUtils;
import android.text.format.DateUtils;
import android.util.Pair;
import android.view.KeyEvent;
import android.view.KeyboardShortcutGroup;
import android.view.Menu;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.Window;
import android.view.WindowManager;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;
import android.window.SystemOnBackInvokedCallbacks;

import androidx.annotation.IntDef;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.lifecycle.Lifecycle;
import androidx.lifecycle.LifecycleObserver;
import androidx.lifecycle.LifecycleRegistry;

import org.chromium.base.ActivityState;
import org.chromium.base.ApkInfo;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.CallbackUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.MemoryPressureListener;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.Token;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.build.annotations.UsedByReflection;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler.ExternalAppId;
import org.chromium.chrome.browser.accessibility.settings.CaretBrowsingDialog;
import org.chromium.chrome.browser.actor.ActorIntentRoutingHelper;
import org.chromium.chrome.browser.actor.background_tabs.ActorTabStateHelper;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationService;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.app.appmenu.AppMenuPropertiesDelegateImpl;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.app.metrics.TabbedActivityLaunchCauseMetrics;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabmodel.ChromeNextTabPolicySupplier;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.TabbedModeTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.autofill.settings.SettingsNavigationHelper;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchController;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchController.AuxiliarySearchHostType;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchControllerFactory;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchMetrics;
import org.chromium.chrome.browser.auxiliary_search.module.AuxiliarySearchModuleBuilder;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.back_press.MinimizeAppAndCloseTabBackPressHandler;
import org.chromium.chrome.browser.back_press.MinimizeAppAndCloseTabBackPressHandler.MinimizeAppAndCloseTabType;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkPane;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChrome;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChromePhone;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerChromeTablet;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager.TabModelStartupInfo;
import org.chromium.chrome.browser.compositor.overlays.strip.WebUiPreloadManager;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulatorFactory;
import org.chromium.chrome.browser.cookies.CookiesFetcher;
import org.chromium.chrome.browser.data_sharing.DataSharingIntentUtils;
import org.chromium.chrome.browser.data_sharing.DataSharingTabGroupUtils;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.data_sharing.ui.versioning.VersioningMessageBanner;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.download.DownloadActivityTabHelper;
import org.chromium.chrome.browser.download.DownloadNotificationService;
import org.chromium.chrome.browser.download.DownloadOpenSource;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.dragdrop.ChromeDragAndDropBrowserDelegate;
import org.chromium.chrome.browser.dragdrop.ChromeDragDropUtils;
import org.chromium.chrome.browser.educational_tip.EducationTipModuleActionDelegate;
import org.chromium.chrome.browser.educational_tip.HomeTipsModulesProvider;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feed.FeedSurfaceTracker;
import org.chromium.chrome.browser.feed.FeedUma;
import org.chromium.chrome.browser.finds.FindsFeatures;
import org.chromium.chrome.browser.finds.FindsManager;
import org.chromium.chrome.browser.finds.FindsService;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.gesturenav.NavigationSheet;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.toolbar_button.GlicButtonDelegate;
import org.chromium.chrome.browser.handoff.HandoffController;
import org.chromium.chrome.browser.history.CriticalActionLinkoutLauncherImpl;
import org.chromium.chrome.browser.history.HistoryFeatures;
import org.chromium.chrome.browser.history.HistoryManagerUtils;
import org.chromium.chrome.browser.history.HistoryPane;
import org.chromium.chrome.browser.history.HistoryTabHelper;
import org.chromium.chrome.browser.history.HistoryUrlOpenerImpl;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.hub.DefaultPaneOrderController;
import org.chromium.chrome.browser.hub.HubColorMixer.OverviewModeAlphaObserver;
import org.chromium.chrome.browser.hub.HubLayoutDependencyHolder;
import org.chromium.chrome.browser.hub.HubManager;
import org.chromium.chrome.browser.hub.HubProvider;
import org.chromium.chrome.browser.hub.HubShowPaneHelper;
import org.chromium.chrome.browser.hub.Pane;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.incognito.IncognitoNotificationManager;
import org.chromium.chrome.browser.incognito.IncognitoNotificationPresenceController;
import org.chromium.chrome.browser.incognito.IncognitoProfileDestroyer;
import org.chromium.chrome.browser.incognito.IncognitoStartup;
import org.chromium.chrome.browser.incognito.IncognitoTabLauncher;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoWindowNightModeStateProvider;
import org.chromium.chrome.browser.incognito_window.PreAttachIntentObserver;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils.TabOpenType;
import org.chromium.chrome.browser.latency_injection.StartupLatencyInjector;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.NativeInitObserver;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.metrics.AndroidSessionDurationsServiceState;
import org.chromium.chrome.browser.metrics.LaunchMetrics;
import org.chromium.chrome.browser.metrics.MainIntentBehaviorMetrics;
import org.chromium.chrome.browser.metrics.StartupMetricsTracker;
import org.chromium.chrome.browser.metrics.StartupMetricsTracker.AndroidStartupTemperature;
import org.chromium.chrome.browser.modaldialog.ChromeTabModalPresenter;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.AllocatedIdInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.InstanceAllocationType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManagerFactory;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.multiwindow.TabbedStartupCoordinator;
import org.chromium.chrome.browser.multiwindow.TabbedWindowStateTracker;
import org.chromium.chrome.browser.multiwindow.UiUtils.NameWindowDialogSource;
import org.chromium.chrome.browser.native_page.NativePageAssassin;
import org.chromium.chrome.browser.navigation_predictor.NavigationPredictorBridge;
import org.chromium.chrome.browser.new_tab_url.DseNewTabUrlManager;
import org.chromium.chrome.browser.night_mode.NightModeStateProvider;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPageUma;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinatorFactory;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationMetricsUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationSidePanel;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpSyncedThemeManager;
import org.chromium.chrome.browser.ntp_customization.theme.daily_refresh.NtpThemeDailyRefreshManager;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxFeatureUtils;
import org.chromium.chrome.browser.paint_preview.StartupPaintPreviewHelper;
import org.chromium.chrome.browser.paint_preview.StartupPaintPreviewHelperSupplier;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerLauncher;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_change.PriceChangeModuleBuilder;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerFactory;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.quick_delete.QuickDeleteController;
import org.chromium.chrome.browser.quick_delete.QuickDeleteControllerProvider;
import org.chromium.chrome.browser.quick_delete.QuickDeleteDelegateImpl;
import org.chromium.chrome.browser.quick_delete.QuickDeleteMetricsDelegate;
import org.chromium.chrome.browser.read_later.ReadingListBackPressHandler;
import org.chromium.chrome.browser.recent_tabs.CrossDevicePaneFactory;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManager;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManagerTrackerFactory;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedGroup;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedTab;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedWindow;
import org.chromium.chrome.browser.reengagement.ReengagementNotificationController;
import org.chromium.chrome.browser.safety_hub.SafetyHubMagicStackBuilder;
import org.chromium.chrome.browser.search_engines.SearchEngineChoiceNotification;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.searchwidget.SearchActivityClientImpl;
import org.chromium.chrome.browser.selection.ChromeSelectionDropdownMenuDelegate;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.setup_list.SetupListModuleUtils;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.qrcode.QrCodeCoordinator;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfBackPressHandler;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfMetricsRecorder;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.single_tab.SingleTabModuleBuilder;
import org.chromium.chrome.browser.survey.ChromeSurveyController;
import org.chromium.chrome.browser.sync.ui.SyncErrorMessage;
import org.chromium.chrome.browser.tab.RedirectHandlerTabHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabAttributeKeys;
import org.chromium.chrome.browser.tab.TabAttributes;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabLaunchTypeUtils;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.tab_restore.HistoricalTabModelObserver;
import org.chromium.chrome.browser.tab_group_suggestion.GroupSuggestionsPromotionCoordinator;
import org.chromium.chrome.browser.tab_group_suggestion.SuggestionEventObserver;
import org.chromium.chrome.browser.tab_group_suggestion.SuggestionMetricsService;
import org.chromium.chrome.browser.tab_group_suggestion.SuggestionMetricsServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncUtils;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tab_ui.TabGridIphDialogCoordinator;
import org.chromium.chrome.browser.tab_ui.TabSwitcher;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tab_ui.close_all_tabs.CloseAllTabsDialog;
import org.chromium.chrome.browser.tab_ui.close_all_tabs.CloseAllTabsHelper;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.TabUndoBarController;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarController;
import org.chromium.chrome.browser.tabbed_mode.TabbedAppMenuPropertiesDelegate;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.ChromeTabCreator;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHost;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.MultiTabMetadata;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.RedirectTabCreator;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabCreatorUtil;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabObserver;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.document.ChromeAsyncTabLauncher;
import org.chromium.chrome.browser.tabstrip.StripVisibilityState;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.tasks.HomeSurfaceTracker;
import org.chromium.chrome.browser.tasks.ReturnToChromeUtil;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupCreationDialogManager;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupMenuActionHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUi;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupsPaneFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabSearchOverlayCoordinator.TabSearchEntryPoint;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherBackPressHandlerManager;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherPaneBase;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherPaneFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabsSettings;
import org.chromium.chrome.browser.tasks.tab_management.archived_tabs_auto_delete_promo.ArchivedTabsAutoDeletePromoManager;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabModelNotificationDotManager;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabsActionDelegate;
import org.chromium.chrome.browser.tips.TipsNotificationsFeatureType;
import org.chromium.chrome.browser.tips.TipsPromoCoordinator;
import org.chromium.chrome.browser.tips.TipsUtils;
import org.chromium.chrome.browser.toolbar.ToolbarIntentMetadata;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.extensions.ExtensionsToolbarCoordinator;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.ui.AppLaunchDrawBlocker;
import org.chromium.chrome.browser.ui.IncognitoRestoreAppLaunchDrawBlockerFactory;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.activity_recreation.ActivityRecreationController;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarEnabledChangeObserver;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.browser_instant_controller.BrowserInstantControllerBridge;
import org.chromium.chrome.browser.ui.browser_instant_controller.BrowserInstantControllerBridgeFactory;
import org.chromium.chrome.browser.ui.browser_window.BrowserWindowType;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeatureKey;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.TransitiveTopInsetProvider;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.ResolutionType;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninSurveyController;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.LayoutSwitchEntryPoint;
import org.chromium.chrome.browser.url_constants.ExtensionsUrlOverrideRegistry;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.chrome.browser.usage_stats.UsageStatsService;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.chrome.browser.util.ChromeAccessibilityUtil;
import org.chromium.chrome.browser.util.DefaultBrowserInfo;
import org.chromium.chrome.browser.xr.scenecore.XrModule;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.util.ComposedBrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.util.FirstDrawDetector;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.external_intents.ExternalNavigationHandler;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.supervised_user.SupervisedUserConstants;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.webapps.ShortcutSource;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.SelectFileDialog;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragAndDropDelegate;
import org.chromium.ui.dragdrop.DragAndDropDelegateImpl;
import org.chromium.ui.dragdrop.DragDropMetricUtils;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;
import org.chromium.ui.edge_to_edge.ChromeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.SystemBarColorHelper;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.ui.widget.Toast;
import org.chromium.ui.xr.scenecore.XrSceneCoreSessionInitializer;
import org.chromium.ui.xr.scenecore.XrSceneCoreSessionManager;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Supplier;

/**
 * This is the main activity for ChromeMobile when not running in document mode. All the tabs are
 * accessible via a chrome specific tab switching UI.
 */
@NullMarked
public class ChromeTabbedActivity extends ChromeActivity implements PreAttachIntentObserver {
    public static final Set<String> TABBED_MODE_COMPONENT_NAMES =
            Set.of(
                    ChromeTabbedActivity.class.getName(),
                    ChromeTabbedActivity2.class.getName(),
                    BrowserIntentUtils.MAIN_LAUNCHER_ACTIVITY_NAME);

    public static final String HISTOGRAM_DRAGGED_TAB_OPENED_NEW_WINDOW =
            "Android.MultiWindowMode.DraggedTabOpenedNewWindow";

    protected static final String WINDOW_INDEX = "window_index";

    static final String HISTOGRAM_EXPLICIT_VIEW_INTENT_FINISHED_NEW_ACTIVITY =
            "Android.ExplicitViewIntentFinishedNewTabbedActivity";

    private static final String TAG = "ChromeTabbedActivity";

    // How long to delay closing the current tab when our app is minimized.  Have to delay this
    // so that we don't show the contents of the next tab while minimizing.
    private static final long CLOSE_TAB_ON_MINIMIZE_DELAY_MS = 500;

    // Maximum delay for initial tab creation. This is for homepage and NTP, not previous tabs
    // restore. This is needed because we do not know when reading PartnerBrowserCustomizations
    // provider will be finished.
    private static final int INITIAL_TAB_CREATION_TIMEOUT_MS = 500;

    /**
     * Sending an intent with this action to Chrome will cause it to close all tabs (iff the
     * --enable-test-intents command line flag is set). If a URL is supplied in the intent data,
     * this will be loaded and unaffected by the close all action.
     */
    private static final String ACTION_CLOSE_TABS =
            "com.google.android.apps.chrome.ACTION_CLOSE_TABS";

    private static final String TAG_MULTI_INSTANCE = "MultiInstance";

    private static final String HISTOGRAM_MAIN_INTENT_TIME_TO_FIRST_DRAW_WARM_MS =
            "Startup.Android.Warm.MainIntentTimeToFirstDraw";
    private static final String PIXEL_LAUNCHER_NAME = "PixelLauncher";
    private static final String THIRD_PARTY_LAUNCHER_NAME = "ThirdPartyLauncher";
    private static final boolean INITIAL_XR_FULL_SPACE_MODE = false;

    /**
     * This class is used to warm up the chrome split ClassLoader. See SplitChromeApplication for
     * more info
     */
    @UsedByReflection("SplitChromeApplication.java")
    public static class Preload extends ChromeTabbedActivity {
        private @MonotonicNonNull LifecycleRegistry mLifecycleRegistry;

        @Override
        public Lifecycle getLifecycle() {
            if (mLifecycleRegistry == null) {
                // LifecycleRegistry normally enforces it is called on the main thread, but this
                // class will be preloaded in a background thread. The only method that gets called
                // in the activity constructor is addObserver(), so just override that.
                mLifecycleRegistry =
                        new LifecycleRegistry(this) {
                            @Override
                            public void addObserver(LifecycleObserver observer) {}
                        };
            }
            return mLifecycleRegistry;
        }
    }

    /**
     * A {@link SessionStateCryptor} instance that is shared among all {@link ChromeTabbedActivity}
     * instances.
     */
    private static class SessionStateCryptorLazyHolder {
        private static final SessionStateCryptor sSessionStateCryptor = new SessionStateCryptor();
    }

    private static @Nullable SessionStateCryptor sSessionStateCryptorForTesting;

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        ActivityRestoreState.NO_SAVED_OR_PERSISTENT_STATE,
        ActivityRestoreState.SAVED_OR_PERSISTENT_STATE_NO_CIPHER,
        ActivityRestoreState.SAVED_OR_PERSISTENT_STATE_WITH_CIPHER,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface ActivityRestoreState {
        int NO_SAVED_OR_PERSISTENT_STATE = 0;
        int SAVED_OR_PERSISTENT_STATE_NO_CIPHER = 1;
        int SAVED_OR_PERSISTENT_STATE_WITH_CIPHER = 2;

        // Be sure to also update enums.xml when updating these values
        int NUM_ENTRIES = 3;
    }

    /**
     * Identifies a histogram to use in {@link #maybeDispatchExplicitMainViewIntent(Intent, int)}.
     */
    @IntDef({DispatchedBy.ON_CREATE, DispatchedBy.ON_NEW_INTENT})
    @Retention(RetentionPolicy.SOURCE)
    private @interface DispatchedBy {
        int ON_CREATE = 1;
        int ON_NEW_INTENT = 2;
    }

    private final TabModelNotificationDotManager mTabModelNotificationDotManager =
            new TabModelNotificationDotManager(this);
    // Supplier for a dependency to inform about the type of intent used to launch Chrome.
    private final OneshotSupplierImpl<ToolbarIntentMetadata> mIntentMetadataOneshotSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<StartupPaintPreviewHelper>
            mStartupPaintPreviewHelperSupplier = ObservableSuppliers.createMonotonic();
    private final OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<TabSwitcher> mTabSwitcherSupplier =
            new OneshotSupplierImpl<>();
    // Held as a field so the same instance can be detached from the window on destroy.
    private final Supplier<QuickDeleteController> mQuickDeleteControllerFactory =
            this::createQuickDeleteController;
    private final OneshotSupplierImpl<TabSwitcher> mIncognitoTabSwitcherSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<HubManager> mHubManagerSupplier = new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<ModuleRegistry> mModuleRegistrySupplier =
            new OneshotSupplierImpl<>();
    private final TransitiveTopInsetProvider mTransitiveTopInsetProvider =
            new TransitiveTopInsetProvider();

    private final IncognitoTabHost mIncognitoTabHost =
            new IncognitoTabHost() {
                @Override
                public boolean hasIncognitoTabs(@Nullable Profile otrProfile) {
                    if (!areTabModelsInitialized() || mTabModelSelector == null) {
                        return false;
                    }
                    // Do not check isActivityFinishingOrDestroyed() here: the host must continue
                    // reporting tabs until destroyTabModels() destroys them, preventing premature
                    // profile cleanup by IncognitoProfileDestroyer.
                    if (mTabModelSelector.getModel(/* incognito= */ true).getCount() == 0) {
                        return false;
                    }
                    return otrProfile == null
                            || IncognitoTabHostUtils.matchesProfile(
                                    getProfileProviderSupplier().get(), otrProfile);
                }

                @Override
                public void closeAllIncognitoTabs(
                        @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId) {
                    assert originalProfile != null || otrProfileId == null;
                    if (otrProfileId != null && !otrProfileId.isPrimaryOtrId()) {
                        return;
                    }
                    if (!didFinishNativeInitialization()) {
                        closeAllIncognitoTabsOnInit(originalProfile, otrProfileId);
                        return;
                    }

                    if (originalProfile != null
                            && !IncognitoTabHostUtils.matchesOriginalProfile(
                                    getProfileProviderSupplier().get(), originalProfile)) {
                        return;
                    }

                    if (areTabModelsInitialized() && mTabModelSelector != null) {
                        terminateIncognitoSession();
                        return;
                    }

                    if (isActivityFinishingOrDestroyed()) {
                        return;
                    }

                    // If the tabbed activity has not yet initialized, then finish the activity to
                    // avoid lingering in the background.
                    finish();
                }

                @Override
                public void closeAllIncognitoTabsOnInit(
                        @Nullable Profile originalProfile, @Nullable OtrProfileId otrProfileId) {
                    assert originalProfile != null || otrProfileId == null;
                    if (isActivityFinishingOrDestroyed()
                            || (otrProfileId != null && !otrProfileId.isPrimaryOtrId())) {
                        return;
                    }
                    if (!didFinishNativeInitialization() || mTabModelSelector == null) {
                        // TODO(https://crbug.com/429478269): This approach creates a gap where
                        // incognito tabs might briefly appear until native init is finished. A
                        // better approach might be to not create the incognito tab model
                        // orchestrator at all or drop it as soon as the signal to close all
                        // incognito tabs is received.
                        ActivityLifecycleDispatcher dispatcher = getLifecycleDispatcher();
                        dispatcher.register(
                                new NativeInitObserver() {
                                    @Override
                                    public void onFinishNativeInitialization() {
                                        dispatcher.unregister(this);
                                        closeAllIncognitoTabsOnInit(originalProfile, otrProfileId);
                                    }
                                });
                        return;
                    }
                    if (originalProfile != null
                            && !IncognitoTabHostUtils.matchesOriginalProfile(
                                    getProfileProviderSupplier().get(), originalProfile)) {
                        return;
                    }
                    if (!mTabModelSelector.isTabStateInitialized()) {
                        TabModelUtils.runOnTabStateInitialized(
                                mTabModelSelector,
                                _ -> closeAllIncognitoTabs(originalProfile, otrProfileId));
                    } else {
                        terminateIncognitoSession();
                    }
                }

                @Override
                public boolean isActiveModel(Profile otrProfile) {
                    if (!areTabModelsInitialized() || mTabModelSelector == null) {
                        return false;
                    }
                    if (!mTabModelSelector.getModel(/* incognito= */ true).isActiveModel()) {
                        return false;
                    }
                    return IncognitoTabHostUtils.matchesProfile(
                            getProfileProviderSupplier().get(), otrProfile);
                }
            };

    private final OnClickListener mNewTabButtonClickListener = this::onNewTabButtonClick;
    private final MismatchedIndicesHandler mMismatchedIndicesHandler =
            new TabbedMismatchedIndicesHandler(
                    this::getOnCreateTimestampMs, !MultiWindowUtils.isMultiInstanceApi31Enabled());
    private final SearchActivityClient mHubSearchClient =
            new SearchActivityClientImpl(this, IntentOrigin.HUB, this::getCurrentInstanceId);
    private final OneshotSupplierImpl<SystemBarColorHelper> mBottomChinSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<SystemBarColorHelper> mTopScalpSupplier =
            new OneshotSupplierImpl<>();

    private final MainIntentBehaviorMetrics mMainIntentMetrics;
    private final AppLaunchDrawBlocker mAppLaunchDrawBlocker;

    private MultiInstanceManager mMultiInstanceManager;
    private @Nullable TabUndoBarController mUndoBarPopupController;
    private boolean mHadCipherData;
    private @MonotonicNonNull LayoutManagerChrome mLayoutManager;
    private @MonotonicNonNull ViewGroup mContentContainer;
    private @Nullable ToolbarControlContainer mControlContainer;
    private TabbedModeTabModelOrchestrator mTabModelOrchestrator;
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;
    private TabModelSelectorBase mTabModelSelector;
    private @Nullable TabModelSelectorObserver mTabModelSelectorObserver;
    private @Nullable TabModelSelectorTabObserver mNavigationFinishedObserver;
    private TabModelSelectorTabModelObserver mTabModelObserver;
    private HistoricalTabModelObserver mHistoricalTabModelObserver;
    private UndoRefocusHelper mUndoRefocusHelper;
    private @Nullable BrowserControlsVisibilityDelegate mVrBrowserControlsVisibilityDelegate;
    private boolean mUiWithNativeInitialized;
    private LocaleManager mLocaleManager;
    private @Nullable Runnable mShowHistoryRunnable;
    private @MonotonicNonNull CompositorViewHolder mCompositorViewHolder;
    private @Nullable IncognitoWindowNightModeStateProvider mIncognitoWindowNightModeStateProvider;

    /** Keeps track of whether or not a specific tab was created based on the startup intent. */
    private boolean mCreatedTabOnStartup;

    /** Keeps track if intent has incognito extra. */
    private boolean mHasIncognitoExtra;

    // Whether or not the initial tab is being created.
    private boolean mPendingInitialTabCreation;

    // Pending Actor fallback to run once #createInitialTab finishes.
    private @Nullable Runnable mPendingActorFallbackRunnable;

    /** Keeps track of the pref for the last time since this activity was stopped. */
    private final OneshotSupplierImpl<ChromeInactivityTracker> mInactivityTrackerSupplier =
            new OneshotSupplierImpl<>();

    /** The controller for the auxiliary search. */
    private @Nullable AuxiliarySearchController mAuxiliarySearchController;

    // This is the cached value of IntentHandler#shouldIgnoreIntent and shouldn't be read directly.
    // Use #shouldIgnoreIntent instead.
    private @MonotonicNonNull Boolean mShouldIgnoreIntent;

    // Whether the activity is staring from a resumption. False if the activity is starting from
    // onCreate(), a cold startup.
    private boolean mFromResumption;

    private NextTabPolicySupplier mNextTabPolicySupplier;
    private HubProvider mHubProvider;
    private @Nullable BottomBarHostManager mBottomBarHostManager;
    private @Nullable SettableMonotonicObservableSupplier<TabModelStartupInfo>
            mTabModelStartupInfoSupplier;
    private CallbackController mCallbackController = new CallbackController();
    private @MonotonicNonNull TabbedModeTabDelegateFactory mTabDelegateFactory;
    private @Nullable ReadingListBackPressHandler mReadingListBackPressHandler;
    private @Nullable SendTabToSelfBackPressHandler mSendTabToSelfBackPressHandler;
    private @Nullable MinimizeAppAndCloseTabBackPressHandler
            mMinimizeAppAndCloseTabBackPressHandler;
    private @Nullable OnBackInvokedCallback mMoveTaskToBackCallback;
    private @Nullable HomeSurfaceTracker mHomeSurfaceTracker;
    private final TabSwitcherBackPressHandlerManager mDragHandlerManager =
            new TabSwitcherBackPressHandlerManager();

    // ID assigned to each ChromeTabbedActivity instance in Android S+ where multi-instance feature
    // is supported. This can be explicitly set in the incoming Intent or internally assigned.
    private int mWindowId;

    // The URL of the last active Tab read from the Tab metadata file during cold startup.
    private @Nullable String mLastActiveTabUrl;

    private DseNewTabUrlManager mDseNewTabUrlManager;

    // Time at which an intent was received and handled.
    private long mIntentHandlingTimeMs;

    // The time it took for the first draw on a warm start.
    private long mTimeToFirstDrawAfterStartMs;

    // Delegate to handle drag and drop features for tablets.
    private @Nullable DragAndDropDelegate mDragDropDelegate;

    private @Nullable CookiesFetcher mIncognitoCookiesFetcher;

    private @Nullable SuggestionEventObserver mSuggestionEventObserver;
    private @Nullable GroupSuggestionsPromotionCoordinator mGroupSuggestionsPromotionCoordinator;
    private @Nullable ArchivedTabsAutoDeletePromoManager mArchivedTabsAutoDeletePromoManager;

    private final LazyOneshotSupplier<@Nullable XrSceneCoreSessionManager>
            mXrSceneCoreSessionManagerSupplier =
                    LazyOneshotSupplier.fromSupplier(this::createXrSceneCoreSessionManager);
    private final Callback<Boolean> mOnXrSpaceModeChanged = this::onXrSpaceModeChanged;
    private @Nullable XrSceneCoreSessionInitializer mXrSceneCoreSessionInitializer;
    private @SupportedProfileType int mSupportedProfileType = SupportedProfileType.UNSET;

    private @Nullable TipsPromoCoordinator mTipsPromoCoordinator;
    private @MonotonicNonNull RecentlyClosedEntriesManager mRecentlyClosedEntriesManager;
    private @Nullable FindsManager mFindsManager;

    private final Supplier<Boolean> mUrlBarVisibleSupplier =
            () -> {
                if (isInOverviewMode()) {
                    return false;
                }
                if (isTablet()) {
                    TabModel model = getCurrentTabModel();
                    return model != null && model.getCount() != 0;
                }
                return true;
            };

    /** Constructs a ChromeTabbedActivity. */
    public ChromeTabbedActivity() {
        mIntentHandlingTimeMs = SystemClock.uptimeMillis();
        mMainIntentMetrics = new MainIntentBehaviorMetrics();

        // AppLaunchDrawBlocker may block drawing the Activity content until the initial tab is
        // available.
        mAppLaunchDrawBlocker =
                new AppLaunchDrawBlocker(
                        getLifecycleDispatcher(),
                        () -> findViewById(android.R.id.content),
                        this::getIntent,
                        this::shouldIgnoreIntent,
                        this::isTablet,
                        this::isFromRecreating,
                        () -> mIsRecreating,
                        mTabModelProfileSupplier,
                        new IncognitoRestoreAppLaunchDrawBlockerFactory(
                                this::getSavedInstanceState,
                                this::getPersistentInstanceState,
                                getTabModelSelectorSupplier(),
                                getSessionStateCryptor()),
                        this::shouldBlockDrawForTabLayout);
    }

    @Initializer
    @Override
    protected void onPreCreate() {
        // Window features must be requested before adding content. super.onCreate() may restore
        // fragments that install the window decor (e.g. via setHasOptionsMenu()), so request the
        // feature early here.
        supportRequestWindowFeature(Window.FEATURE_ACTION_MODE_OVERLAY);
        super.onPreCreate();
        mMultiInstanceManager =
                MultiInstanceManagerFactory.create(
                        this,
                        getTabModelOrchestratorSupplier(),
                        getMultiWindowModeStateDispatcher(),
                        getLifecycleDispatcher(),
                        getModalDialogManagerSupplier(),
                        this,
                        () ->
                                mRootUiCoordinator != null
                                        ? mRootUiCoordinator.getDesktopWindowStateManager()
                                        : null);
        // On desktop Android, OS back presses should not close tabs or minimize the Chrome app.
        if (!shouldUseDesktopBackConventions()) {
            mBackPressManager.setFallbackOnBackPressed(
                    () -> minimizeAppAndCloseTabOnBackPress(getActivityTab()));
            maybeRegisterPredictiveBackToHomeCallback();
        }

        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && !mHasIncognitoExtra) {
            // Ensure that Incognito extras have been checked.
            setHasIncognitoExtra(getIntent());
        }
    }

    @Override
    protected void attachBaseContext(Context newBase) {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow() && getIntent() != null) {
            // Check for incognito extras here if intent is available to allow for override
            // day/night theme.
            setHasIncognitoExtra(getIntent());
        }
        super.attachBaseContext(newBase);
    }

    @Override
    protected @LaunchIntentDispatcher.Action int maybeDispatchLaunchIntent(
            Intent intent, @Nullable Bundle savedInstanceState) {
        // Detect if incoming intent is a result of Chrome recreating itself. For now, restrict this
        // path to reparenting to ensure the launching logic isn't disrupted.
        if (savedInstanceState != null
                && AsyncTabParamsManagerSingleton.getInstance().hasParamsWithTabToReparent()) {
            return LaunchIntentDispatcher.Action.CONTINUE;
        }

        if (getClass().equals(ChromeTabbedActivity.class)
                && Intent.ACTION_MAIN.equals(intent.getAction())) {
            // Call dispatchToTabbedActivity() for MAIN intents to activate proper multi-window
            // TabbedActivity (i.e. if CTA2 is currently running and Chrome is started, CTA2
            // should be brought to front). Don't call dispatchToTabbedActivity() for non-MAIN
            // intents to avoid breaking cases where CTA is started explicitly (e.g. to handle
            // 'Move to other window' command from CTA2).
            return LaunchIntentDispatcher.dispatchToTabbedActivity(this, intent);
        }
        @LaunchIntentDispatcher.Action
        int action = maybeDispatchExplicitMainViewIntent(intent, DispatchedBy.ON_CREATE);
        if (action != LaunchIntentDispatcher.Action.CONTINUE) {
            Log.i(TAG_MULTI_INSTANCE, "Dispatched explicit .Main (CTA) VIEW intent to CCT.");
            return action;
        }
        return super.maybeDispatchLaunchIntent(intent, savedInstanceState);
    }

    // We know of at least one app that explicitly specifies .Main activity in custom tab
    // intents. The app shouldn't be doing that, but until it's updated, we need to support
    // such use case.
    //
    // This method attempts to treat VIEW intents explicitly sent to .Main as custom tab
    // intents, and dispatch them accordingly. If the intent was not dispatched, the method
    // returns Action.CONTINUE.
    //
    // The method also updates the supplied boolean histogram with the dispatching result,
    // but only if the intent is a VIEW intent sent explicitly to .Main activity.
    private @LaunchIntentDispatcher.Action int maybeDispatchExplicitMainViewIntent(
            Intent intent, @DispatchedBy int dispatchedBy) {
        // The first check ensures that this is .Main activity alias (we can't check exactly, but
        // this gets us sufficiently close).
        if (getClass().equals(ChromeTabbedActivity.class)
                && Intent.ACTION_VIEW.equals(intent.getAction())
                && intent.getComponent() != null
                && BrowserIntentUtils.MAIN_LAUNCHER_ACTIVITY_NAME.equals(
                        intent.getComponent().getClassName())) {
            @LaunchIntentDispatcher.Action
            int action =
                    LaunchIntentDispatcher.dispatchToCustomTabActivity(
                            this, intent, dispatchedBy == DispatchedBy.ON_NEW_INTENT);
            switch (dispatchedBy) {
                case DispatchedBy.ON_CREATE:
                case DispatchedBy.ON_NEW_INTENT:
                    break;
                default:
                    assert false : "Unknown dispatchedBy value " + dispatchedBy;
            }
            if (action == LaunchIntentDispatcher.Action.CONTINUE) {
                // Crash if intent came from us, but only in debug builds and only if we weren't
                // explicitly told not to. Hopefully we'll get enough reports to find where
                // these intents come from.
                if (IntentHandler.isExternalIntentSourceChrome(intent)
                        && ApkInfo.isDebugApp()
                        && !CommandLine.getInstance()
                                .hasSwitch(ChromeSwitches.DONT_CRASH_ON_VIEW_MAIN_INTENTS)) {
                    String intentInfo = intent.toString();
                    Bundle extras = intent.getExtras();
                    if (extras != null) {
                        intentInfo +=
                                ", extras.keySet = [" + TextUtils.join(", ", extras.keySet()) + "]";
                    }
                    String message =
                            String.format(
                                    """
                                    VIEW intent sent to .Main activity alias was not dispatched. \
                                    PLEASE report the following info to crbug.com/40552210: \
                                    "%s". Use --%s flag to disable this check.\
                                    """,
                                    intentInfo, ChromeSwitches.DONT_CRASH_ON_VIEW_MAIN_INTENTS);
                    throw new IllegalStateException(message);
                }
            }
            return action;
        }
        return LaunchIntentDispatcher.Action.CONTINUE;
    }

    @Initializer
    @Override
    public void initializeCompositor() {
        try {
            TraceEvent.begin("ChromeTabbedActivity.initializeCompositor");
            super.initializeCompositor();

            // LocaleManager can only function after the native library is loaded.
            mLocaleManager = LocaleManager.getInstance();
            mLocaleManager.showSearchEnginePromoIfNeeded(this, getOriginalProfile(), null);

            // Initialize TabModel.
            mTabModelOrchestrator.onNativeLibraryReady(getTabContentManager());

            // CoBrowseViewFactory must be initialized synchronously after the TabModel to
            // ensure the native CoBrowseViewsBridge won't miss the first "did insert tab"
            // event.
            // This is important for processing reparenting intents, which inserts tabs
            // and requires re-creating Java CoBrowseViews.
            ((TabbedRootUiCoordinator) mRootUiCoordinator).initializeCoBrowseViewFactory();

            mTabModelNotificationDotManager.initWithNative(mTabModelSelector);
            initializeChromeAndroidTask(
                    BrowserWindowType.NORMAL,
                    mTabModelSelector,
                    mSupportedProfileType,
                    mMultiInstanceManager);

            // For saving non-incognito tab closures for Recent Tabs.
            TabModel regularTabModel = mTabModelSelector.getModel(/* incognito= */ false);
            mHistoricalTabModelObserver = new HistoricalTabModelObserver(regularTabModel);
            Profile profile = regularTabModel.getProfile();
            mHistoricalTabModelObserver.addSecondaryTabModelSupplier(
                    () -> {
                        ArchivedTabModelOrchestrator orchestrator =
                                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(profile);
                        return orchestrator != null ? orchestrator.getTabModel() : null;
                    });

            // Defer creation of this helper so it triggers after TabModel observers.
            mUndoRefocusHelper =
                    new UndoRefocusHelper(
                            mTabModelSelector, getLayoutManagerSupplier(), isTablet());

            mTabModelObserver =
                    new TabModelSelectorTabModelObserver(mTabModelSelector) {
                        @Override
                        public void onFinishingTabClosure(
                                Tab tab, @TabClosingSource int closingSource) {
                            closeIfNoTabsAndHomepageEnabled(
                                    false, shouldRemoveWindowWithZeroTabs(closingSource));
                        }

                        @Override
                        public void onTabClosePending(
                                List<Tab> tabs,
                                boolean isAllTabs,
                                @TabClosingSource int closingSource) {
                            closeIfNoTabsAndHomepageEnabled(
                                    true, shouldRemoveWindowWithZeroTabs(closingSource));
                        }

                        @Override
                        public void tabRemoved(Tab tab) {
                            closeIfNoTabsAndHomepageEnabled(
                                    false,
                                    mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD);
                        }

                        private void closeIfNoTabsAndHomepageEnabled(
                                boolean isPendingClosure, boolean shouldRemoveWindowWithZeroTabs) {
                            if (getTabModelSelector().getTotalTabCount() == 0) {
                                if (shouldRemoveWindowWithZeroTabs) {
                                    mMultiInstanceManager.closeChromeWindowIfEmpty(mWindowId);
                                } else if (HomepageManager.getForProfile(
                                                assertNonNull(getProfileProviderSupplier().get())
                                                        .getOriginalProfile())
                                        .shouldCloseAppWithZeroTabs()) {
                                    // If the last tab is closed, and homepage is enabled, then exit
                                    // Chrome.
                                    finish();
                                } else if (isPendingClosure) {
                                    NewTabPageUma.recordNtpImpression(
                                            NewTabPageUma.NTP_IMPRESSION_POTENTIAL_NO_TAB);
                                }
                            }
                        }

                        @Override
                        public void didAddTab(
                                Tab tab,
                                @TabLaunchType int type,
                                @TabCreationState int creationState,
                                boolean markedForSelection) {
                            if (TabLaunchTypeUtils.shouldShowOpenInNewTabToast(
                                    type, DeviceClassManager.enableAnimations())) {
                                // Post the toast to allow the browser controls to start to update.
                                PostTask.postTask(
                                        TaskTraits.UI_DEFAULT,
                                        ChromeTabbedActivity.this::showOpenInNewTabToast);
                            }
                            // If tab was marked as in the fullscreen mode, restore it. Used for
                            // Fullscreen to screen feature during activity recreation.
                            if (ChromeFeatureList.isEnabled(
                                    ChromeFeatureList.DISPLAY_EDGE_TO_EDGE_FULLSCREEN)) {
                                if (type != TabLaunchType.FROM_RESTORE
                                        || (creationState != TabCreationState.LIVE_IN_FOREGROUND
                                                && creationState
                                                        != TabCreationState.LIVE_IN_BACKGROUND)) {
                                    TabAttributes attrs = TabAttributes.from(tab);
                                    if (attrs.get(TabAttributeKeys.FULLSCREEN_OPTIONS) != null) {
                                        attrs.clear(TabAttributeKeys.FULLSCREEN_OPTIONS);
                                    }
                                    if (attrs.get(TabAttributeKeys.FULLSCREEN_START_POSITION)
                                            != null) {
                                        attrs.clear(TabAttributeKeys.FULLSCREEN_START_POSITION);
                                    }
                                }
                            }
                        }
                    };
        } finally {
            TraceEvent.end("ChromeTabbedActivity.initializeCompositor");
        }
    }

    @Override
    protected void addWindowingFeatures(
            ChromeAndroidTask chromeAndroidTask,
            Profile profile,
            ActivityWindowAndroid activityWindowAndroid) {
        super.addWindowingFeatures(chromeAndroidTask, profile, activityWindowAndroid);

        chromeAndroidTask.addFeature(
                new ChromeAndroidTaskFeatureKey(
                        TabbedWindowStateTracker.class,
                        /* profile= */ null,
                        /* activityWindowAndroid= */ null),
                () -> TabbedWindowStateTracker.create(mWindowId));

        // Reloads this window's New Tab Pages when the default search engine changes. Keyed on
        // the original profile: incognito NTPs don't depend on the default search engine, and the
        // regular-profile browser window always exists for a tabbed activity. The native bridge
        // decides whether the window actually needs a controller (WebUI NTP and third-party NTPs
        // enabled); otherwise the feature stays inert. Added for Desktop Android devices only.
        if (DeviceInfo.isDesktop()) {
            chromeAndroidTask.addFeature(
                    new ChromeAndroidTaskFeatureKey(
                            BrowserInstantControllerBridge.class,
                            profile.getOriginalProfile(),
                            activityWindowAndroid),
                    BrowserInstantControllerBridgeFactory::create);
        }
    }

    boolean shouldRemoveWindowWithZeroTabs(@TabClosingSource int closingSource) {
        // Close incognito window when the last tab is closed.
        if (mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD) {
            return true;
        }

        // Allowlist closing sources GRID_TAB_SWITCHER, BOTTOM_TAB_GROUP_STRIP. For
        // CLEAR_BROWSING_DATA, and QUICK_DELETE only when the Grid Tab Switcher is enabled.
        if (closingSource == TabClosingSource.QUICK_DELETE
                || closingSource == TabClosingSource.CLEAR_BROWSING_DATA) {
            return TabSwitcherUtils.isGridTabSwitcherDisabled();
        }
        return closingSource != TabClosingSource.GRID_TAB_SWITCHER
                && closingSource != TabClosingSource.BOTTOM_TAB_GROUP_STRIP;
    }

    void setSupportedProfileTypeForTesting(@SupportedProfileType int type) {
        mSupportedProfileType = type;
    }

    void setIncognitoCookiesFetcherForTesting(@Nullable CookiesFetcher cookiesFetcher) {
        mIncognitoCookiesFetcher = cookiesFetcher;
    }

    private void onNewTabButtonClick(View view) {
        getTabModelSelector().getModel(false).commitAllTabClosures();
        // This assumes that the keyboard can not be seen at the same time as the
        // new tab button on the toolbar.
        int tabLaunchType =
                (getLayoutManager().getActiveLayoutType() == LayoutType.HUB)
                        ? TabLaunchType.FROM_TAB_SWITCHER_UI
                        : TabLaunchType.FROM_CHROME_UI;
        getCurrentTabCreator().launchNtp(tabLaunchType);
        mLocaleManager.showSearchEnginePromoIfNeeded(
                ChromeTabbedActivity.this, getOriginalProfile(), null);
        if (getTabModelSelector().isIncognitoSelected()) {
            RecordUserAction.record("MobileToolbarStackViewNewIncognitoTab");
        } else {
            RecordUserAction.record("MobileToolbarStackViewNewTab");
        }
        RecordUserAction.record("MobileTopToolbarNewTabButton");

        RecordUserAction.record("MobileNewTabOpened");
    }

    private void showOpenInNewTabToast() {
        Toast toast = Toast.makeText(this, R.string.open_in_new_tab_toast, Toast.LENGTH_SHORT);
        Runnable showToast =
                () -> {
                    int yMargin =
                            getResources()
                                    .getDimensionPixelSize(R.dimen.background_tab_toast_y_margin);
                    var browserControlsManager = getBrowserControlsManager();
                    int offsetFromControls =
                            browserControlsManager.getBottomControlsHeight()
                                    - browserControlsManager.getBottomControlOffset();
                    int bottomInset =
                            mEdgeToEdgeControllerSupplier != null
                                            && mEdgeToEdgeControllerSupplier.get() != null
                                    ? mEdgeToEdgeControllerSupplier.get().getBottomInsetPx()
                                    : 0;
                    toast.setGravity(
                            toast.getGravity(),
                            toast.getXOffset(),
                            Math.max(
                                    toast.getYOffset(),
                                    offsetFromControls - bottomInset + yMargin));
                    toast.show();
                };

        var browserControlsManager = getBrowserControlsManager();
        if (browserControlsManager.hasBottomControlsHeightAnimation()) {
            browserControlsManager.addObserver(
                    new BrowserControlsStateProvider.Observer() {
                        @Override
                        public void onBottomControlsHeightAnimationEnded() {
                            browserControlsManager.removeObserver(this);
                            showToast.run();
                        }
                    });
        } else {
            showToast.run();
        }
    }

    private HubLayoutDependencyHolder createHubLayoutDependencyHolder() {
        // The tab_switcher_view_holder can be used on both tablet and phone because Hub's
        // animations don't depend on the compositor. This differs from the current tab switcher
        // behavior on phones.
        LazyOneshotSupplier<ViewGroup> rootViewSupplier =
                LazyOneshotSupplier.fromSupplier(
                        () -> {
                            ViewStub stub = findViewById(R.id.tab_switcher_view_holder_stub);
                            return (ViewGroup) stub.inflate();
                        });

        NonNullObservableSupplier<Boolean> incognitoSupplier =
                mTabModelSelector
                        .getCurrentTabModelSupplier()
                        .createDerivedNonNull(
                                tabModel -> tabModel != null && tabModel.isIncognito());
        HubLayoutDependencyHolder hubLayoutDependencyHolder =
                new HubLayoutDependencyHolder(
                        mHubProvider.getHubManagerSupplier(),
                        rootViewSupplier,
                        mRootUiCoordinator.getScrimManager(),
                        rootViewSupplier::get,
                        incognitoSupplier,
                        adaptOnOverviewColorAlphaChange(),
                        getXrSpaceModeObservableSupplier());

        return hubLayoutDependencyHolder;
    }

    private LayoutManagerChrome createLayoutManagerForPhone() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.createLayoutManagerForPhone")) {
            CompositorViewHolder compositorViewHolder =
                    assertNonNull(getCompositorViewHolderSupplier().get());

            assert mContentContainer != null;
            var toolbarManager = assertNonNull(getToolbarManager());
            return new LayoutManagerChromePhone(
                    compositorViewHolder,
                    mContentContainer,
                    mTabSwitcherSupplier,
                    getTabModelSelectorSupplier().asNonNull(),
                    getTabContentManagerSupplier(),
                    createHubLayoutDependencyHolder(),
                    getCompositorViewHolderSupplier(),
                    getContentView().findViewById(R.id.coordinator),
                    toolbarManager,
                    mRootUiCoordinator.getScrimManager().getScrimVisibilitySupplier(),
                    mTransitiveTopInsetProvider,
                    mEdgeToEdgeControllerSupplier);
        }
    }

    private LayoutManagerChrome createLayoutManagerForTablet() {
        try (TraceEvent e =
                TraceEvent.scoped("ChromeTabbedActivity.createLayoutManagerForTablet")) {
            CompositorViewHolder compositorViewHolder =
                    assertNonNull(getCompositorViewHolderSupplier().get());

            ViewStub tabHoverCardViewStub = findViewById(R.id.tab_hover_card_holder_stub);
            ViewStub tabGroupHoverCardViewStub =
                    findViewById(R.id.tab_group_hover_card_holder_stub);
            View controlContainerView = findViewById(R.id.control_container);
            mDragDropDelegate = new DragAndDropDelegateImpl();
            mDragDropDelegate.setDragAndDropBrowserDelegate(
                    new ChromeDragAndDropBrowserDelegate(() -> this));

            var toolbarManager = assertNonNull(getToolbarManager());
            TabbedRootUiCoordinator tabbedRootUiCoordinator =
                    (TabbedRootUiCoordinator) mRootUiCoordinator;

            ActionConfirmationManager actionConfirmationManager = null;
            if (!isIncognitoWindow()) {
                // Use the original profile: this manager lives as long as the activity, while the
                // current tab model's profile may be an incognito profile destroyed mid-session.
                var profile = getOriginalProfile();
                var modalDialogManager = assertNonNull(getModalDialogManagerSupplier().get());
                actionConfirmationManager =
                        new ActionConfirmationManager(profile, this, modalDialogManager);
            }

            GlicButtonDelegate glicClickHandler = tabbedRootUiCoordinator::toggleGlic;

            assert mContentContainer != null;
            assert mTabModelStartupInfoSupplier != null;
            var windowAndroid = assertNonNull(getWindowAndroid());
            var dataSharingTabManager =
                    assertNonNull(mRootUiCoordinator.getDataSharingTabManager());
            var bottomSheetController =
                    assertNonNull(mRootUiCoordinator.getBottomSheetController());
            var startupMetricsTracker = getStartupMetricsTracker();
            long activityCreationUptimeMs =
                    startupMetricsTracker != null
                            ? startupMetricsTracker.getActivityStartTimeMs()
                            : 0;
            return new LayoutManagerChromeTablet(
                    compositorViewHolder,
                    mContentContainer,
                    mTabSwitcherSupplier,
                    getTabModelSelectorSupplier().asNonNull(),
                    getBrowserControlsManager(),
                    getTabContentManagerSupplier(),
                    mTabModelStartupInfoSupplier,
                    getLifecycleDispatcher(),
                    createHubLayoutDependencyHolder(),
                    mMultiInstanceManager,
                    mDragDropDelegate,
                    controlContainerView,
                    tabHoverCardViewStub,
                    tabGroupHoverCardViewStub,
                    windowAndroid,
                    toolbarManager,
                    mRootUiCoordinator.getDesktopWindowStateManager(),
                    getMultiWindowModeStateDispatcher(),
                    actionConfirmationManager,
                    dataSharingTabManager,
                    bottomSheetController,
                    mRootUiCoordinator.getShareDelegateSupplier(),
                    mTabBookmarkerSupplier.asNonNull(),
                    mXrSceneCoreSessionManagerSupplier.get(),
                    mBackPressManager,
                    getSnackbarManager(),
                    getActivityResultTracker(),
                    glicClickHandler,
                    tabbedRootUiCoordinator.getLeadingButtonDelegate(),
                    tabbedRootUiCoordinator.getSideUiStateProviderSupplier(),
                    mRootUiCoordinator.getTabObscuringHandler(),
                    tabbedRootUiCoordinator.canActivateTabLayoutToggleMenu(),
                    getMenuOrKeyboardActionController(),
                    activityCreationUptimeMs,
                    TabWindowManagerSingleton::getInstance);
        }
    }

    /** Returns the supplier for the {@link HubManager} for testing. */
    public OneshotSupplier<HubManager> getHubManagerSupplierForTesting() {
        return mHubManagerSupplier;
    }

    private HubProvider createHubProvider() {
        boolean defaultToIncognitoPane =
                IncognitoUtils.shouldOpenIncognitoAsWindow()
                        && mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD;
        @PaneId
        int defaultPaneId =
                defaultToIncognitoPane ? PaneId.INCOGNITO_TAB_SWITCHER : PaneId.TAB_SWITCHER;
        HubProvider hubProvider =
                new HubProvider(
                        this,
                        getProfileProviderSupplier(),
                        new DefaultPaneOrderController(),
                        mBackPressManager,
                        getMenuOrKeyboardActionController(),
                        this::getSnackbarManager,
                        mRootUiCoordinator::getBottomSheetController,
                        getBottomBarHostManager(),
                        () -> mTabModelSelector,
                        () ->
                                assumeNonNull(getToolbarManager())
                                        .getOverviewModeMenuButtonCoordinator(),
                        mEdgeToEdgeControllerSupplier,
                        mHubSearchClient,
                        getXrSpaceModeObservableSupplier(),
                        defaultPaneId);
        // TODO(crbug.com/444024982): Preserve default pane via PaneListBuilder.
        var builder = hubProvider.getPaneListBuilder();
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()
                || mSupportedProfileType == SupportedProfileType.REGULAR) {
            builder.registerPane(
                    PaneId.TAB_SWITCHER,
                    LazyOneshotSupplier.fromSupplier(() -> createTabSwitcherPane(false)));
            builder.registerPane(
                    PaneId.TAB_GROUPS, LazyOneshotSupplier.fromSupplier(this::createTabGroupsPane));
        }
        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()
                || mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD) {
            builder.registerPane(
                    PaneId.INCOGNITO_TAB_SWITCHER,
                    LazyOneshotSupplier.fromSupplier(() -> createTabSwitcherPane(true)));
        }
        if (!defaultToIncognitoPane) {
            if (ChromeFeatures.CrossDeviceTabPaneAndroid.isEnabled()) {
                builder.registerPane(
                        PaneId.CROSS_DEVICE,
                        LazyOneshotSupplier.fromSupplier(this::createCrossDevicePane));
            }
            if (ChromeFeatureList.sHistoryPaneAndroid.isEnabled()) {
                builder.registerPane(
                        PaneId.HISTORY, LazyOneshotSupplier.fromSupplier(this::createHistoryPane));
            }
            // TODO(crbug.com/444744105): Adapt the bookmark pane for incognito windows.
            if (ChromeFeatures.BookmarkPaneAndroid.isEnabled()) {
                builder.registerPane(
                        PaneId.BOOKMARKS,
                        LazyOneshotSupplier.fromSupplier(this::createBookmarkPane));
            }
        }

        hubProvider.getHubManagerSupplier().onAvailable(mHubManagerSupplier::set);
        return hubProvider;
    }

    private Pane createTabSwitcherPane(boolean isIncognito) {
        var modalDialogManager = assertNonNull(getModalDialogManager());
        var tabCreatorManager = assertNonNull(getTabCreatorManagerSupplier().get());
        var dataSharingTabManager = assertNonNull(mRootUiCoordinator.getDataSharingTabManager());
        var bottomSheetController = assertNonNull(mRootUiCoordinator.getBottomSheetController());
        assert mUndoBarPopupController != null;
        Pair<TabSwitcher, Pane> result =
                TabSwitcherPaneFactory.createTabSwitcherPane(
                        this,
                        assertNonNull(getWindowAndroid()),
                        getLifecycleDispatcher(),
                        getProfileProviderSupplier(),
                        getTabModelSelector(),
                        getTabContentManager(),
                        tabCreatorManager,
                        getBrowserControlsManager(),
                        getMultiWindowModeStateDispatcher(),
                        mRootUiCoordinator.getScrimManager(),
                        getSnackbarManager(),
                        modalDialogManager,
                        bottomSheetController,
                        dataSharingTabManager,
                        mRootUiCoordinator.getIncognitoReauthControllerSupplier(),
                        mNewTabButtonClickListener,
                        isIncognito,
                        adaptOnOverviewColorAlphaChange(),
                        mBackPressManager,
                        mEdgeToEdgeControllerSupplier,
                        mRootUiCoordinator.getDesktopWindowStateManager(),
                        mTabModelNotificationDotManager.getNotificationDotObservableSupplier(),
                        getCompositorViewHolderSupplier(),
                        getShareDelegateSupplier(),
                        mTabBookmarkerSupplier,
                        mUndoBarPopupController,
                        mHubProvider.getHubManagerSupplier(),
                        getArchivedTabsAutoDeletePromoManager(),
                        () ->
                                ((TabbedRootUiCoordinator) mRootUiCoordinator)
                                        .getTabGroupSyncController(),
                        mLayoutStateProviderSupplier,
                        getXrSpaceModeObservableSupplier(),
                        mMultiInstanceManager,
                        mDragDropDelegate,
                        mDragHandlerManager,
                        TabWindowManagerSingleton::getInstance);
        if (didFinishNativeInitialization()) {
            result.first.initWithNative();
        }
        if (isIncognito) {
            mIncognitoTabSwitcherSupplier.set(result.first);
        } else {
            mTabSwitcherSupplier.set(result.first);
        }
        return result.second;
    }

    private Pane createTabGroupsPane() {
        var dataSharingTabManager = assertNonNull(mRootUiCoordinator.getDataSharingTabManager());
        return TabGroupsPaneFactory.createTabGroupsPane(
                this,
                getTabModelSelector(),
                adaptOnOverviewColorAlphaChange(),
                getProfileProviderSupplier(),
                mHubProvider.getHubManagerSupplier(),
                () -> ((TabbedRootUiCoordinator) mRootUiCoordinator).getTabGroupSyncController(),
                getModalDialogManagerSupplier(),
                mEdgeToEdgeControllerSupplier,
                dataSharingTabManager);
    }

    @VisibleForTesting
    Pane createHistoryPane() {
        var windowAndroid = assertNonNull(getWindowAndroid());
        return new HistoryPane(
                getProfileProviderSupplier(),
                adaptOnOverviewColorAlphaChange(),
                windowAndroid,
                this,
                getSnackbarManager(),
                mRootUiCoordinator.getBottomSheetControllerSupplier().asNonNull(),
                getModalDialogManagerSupplier().asNonNull(),
                getActivityResultTracker(),
                getTabModelSelector().getModel(/* incognito= */ false).getCurrentTabSupplier(),
                new ChromeAsyncTabLauncher(/* incognito= */ false, this),
                new ChromeAsyncTabLauncher(/* incognito= */ true, this),
                new HistoryUrlOpenerImpl(this, /* launchedForApp= */ false),
                CriticalActionLinkoutLauncherImpl::new,
                SigninAndHistorySyncActivityLauncherImpl.get(),
                DeviceLockActivityLauncherImpl.get());
    }

    private Pane createBookmarkPane() {
        var windowAndroid = assertNonNull(getWindowAndroid());
        return new BookmarkPane(
                adaptOnOverviewColorAlphaChange(),
                windowAndroid,
                this,
                getSnackbarManager(),
                mRootUiCoordinator.getBottomSheetControllerSupplier().asNonNull(),
                getActivityResultTracker(),
                getProfileProviderSupplier(),
                (profile) ->
                        new BookmarkOpenerImpl(
                                () -> profile,
                                this,
                                getComponentName(),
                                /* multiInstanceManager= */ null,
                                getActivityTabProvider()),
                new BookmarkManagerOpenerImpl(),
                PriceDropNotificationManagerFactory::create,
                SigninAndHistorySyncActivityLauncherImpl.get(),
                DeviceLockActivityLauncherImpl.get());
    }

    private Pane createCrossDevicePane() {
        return CrossDevicePaneFactory.create(
                this, adaptOnOverviewColorAlphaChange(), mEdgeToEdgeControllerSupplier);
    }

    private void setupCompositorContent() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.setupCompositorContent")) {
            if (mLayoutManager == null) {
                mLayoutManager =
                        isTablet() ? createLayoutManagerForTablet() : createLayoutManagerForPhone();
                mLayoutStateProviderSupplier.set(mLayoutManager);
            }

            mLayoutManager.setEnableAnimations(DeviceClassManager.enableAnimations());
        }
    }

    private void initializeCompositorContent() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.initializeCompositorContent")) {
            // TODO(yusufo): get rid of findViewById(R.id.url_bar).
            assert mControlContainer != null;
            initializeCompositorContent(
                    assumeNonNull(mLayoutManager), findViewById(R.id.url_bar), mControlContainer);
        }
    }

    private void onTabSwitcherClicked(@HubShowReason int reason) {
        assert !TabSwitcherUtils.isGridTabSwitcherDisabled()
                : "Tab switcher button clicked when GTS is disabled.";

        Profile profile = mTabModelProfileSupplier.get();
        if (profile != null) {
            TrackerFactory.getTrackerForProfile(profile)
                    .notifyEvent(EventConstants.TAB_SWITCHER_BUTTON_CLICKED);
        }

        if (getFullscreenManager().getPersistentFullscreenMode()) {
            return;
        }

        boolean isBottomBarEnabledOnGts =
                BottomBarConfigUtils.shouldShowOnGts()
                        && BottomBarConfigUtils.isBottomBarEnabled(this);
        if (isBottomBarEnabledOnGts) {
            if (mLayoutManager != null
                    && (mLayoutManager.isLayoutStartingToHide(LayoutType.HUB)
                            || mLayoutManager.isLayoutStartingToShow(LayoutType.HUB))) {
                return;
            }
        }

        boolean isExit = isBottomBarEnabledOnGts && isInOverviewMode();
        BrowserUiUtils.recordTabSwitcherButtonClicked(
                isExit, isTabRegularNtp(getTabModelSelector().getCurrentTab()));

        if (isExit) {
            hideOverview(/* animate= */ true);
        } else {
            showOverview(reason);
        }
    }

    private void initializeToolbarManager() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.initializeToolbarManager")) {
            assert mUndoBarPopupController != null;
            mUndoBarPopupController.initialize();

            OnClickListener bookmarkClickHandler =
                    v -> {
                        var bookmarker = mTabBookmarkerSupplier.get();
                        var tab = getActivityTab();
                        if (bookmarker == null || tab == null) return;
                        bookmarker.addOrEditBookmark(tab, v);
                    };

            NonNullObservableSupplier<Integer> archivedTabCountSupplier =
                    TabArchiveSettings.getInstance().getArchivedTabCountSupplier();
            ContextMenuPopulatorFactory contextMenuPopulatorFactory =
                    new ChromeContextMenuPopulatorFactory(
                            /* itemDelegate= */ null,
                            getShareDelegateSupplier(),
                            ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW,
                            /* customContentActions= */ Collections.emptyList());
            var toolbarManager = assumeNonNull(getToolbarManager());
            assumeNonNull(mLayoutManager);
            toolbarManager.initializeWithNative(
                    mLayoutManager,
                    mLayoutManager.getStripLayoutHelperManager(),
                    this::onTabSwitcherClicked,
                    bookmarkClickHandler,
                    /* customTabsBackClickHandler= */ null,
                    archivedTabCountSupplier,
                    mTabModelNotificationDotManager.getNotificationDotObservableSupplier(),
                    mUndoBarPopupController,
                    contextMenuPopulatorFactory,
                    new ChromeSelectionDropdownMenuDelegate(this));

            // TODO(crbug.com/40828084): Fix this assert which is tripping on unrelated
            // tests.
            // assert !(mOverviewModeController != null
            //         && mOverviewModeController.overviewVisible());
        }
    }

    private void maybeCreateIncognitoTabSnapshotController() {
        try (TraceEvent e =
                TraceEvent.scoped(
                        "ChromeTabbedActivity.maybeCreateIncognitoTabSnapshotController")) {
            mScreenshotProtectionControllerSupplier.addSyncObserverAndCallIfNonNull(
                    _ -> mUiWithNativeInitialized = true);

            // Check for incognito tabs to handle the case where Chrome was swiped away in the
            // background.
            if (!IncognitoTabHostUtils.doIncognitoTabsExist()) {
                IncognitoNotificationManager.dismissIncognitoNotification();
                DownloadNotificationService.getInstance().cancelOffTheRecordDownloads();
            }
        }
    }

    private void maybeGetFeedAppLifecycleAndMaybeCreatePageViewObserver() {
        try (TraceEvent e =
                TraceEvent.scoped(
                        "ChromeTabbedActivity."
                                + "maybeGetFeedAppLifecycleAndMaybeCreatePageViewObserver")) {
            getProfileProviderSupplier()
                    .runSyncOrOnAvailable(
                            mCallbackController.makeCancelable(
                                    (ProfileProvider profileProvider) -> {
                                        Profile originalProfile =
                                                profileProvider.getOriginalProfile();
                                        FeedSurfaceTracker.getForProfile(originalProfile).startup();
                                        UsageStatsService.createPageViewObserverIfEnabled(
                                                this,
                                                getLifecycleDispatcher(),
                                                originalProfile,
                                                getActivityTabProvider(),
                                                getTabContentManagerSupplier().asNonNull());
                                    }));
        }
    }

    // Determine if the launch cause was due to the main Chrome launcher icon, or a shortcut being
    // pressed before ChromeActivity#onResumeWithNative has run.
    private boolean isMainIntentLaunchPreOnResume() {
        @ActivityState int state = ApplicationStatus.getStateForActivity(this);
        assert state < ActivityState.RESUMED : "This method should only be used pre onResume";

        Intent launchIntent = getIntent();
        if (launchIntent == null) return false;

        // Ignore if launched from recents.
        if (0 != (launchIntent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY)) {
            return false;
        }

        if (IntentUtils.isMainIntentFromLauncher(launchIntent)) {
            return true;
        }

        if (IntentUtils.safeGetBooleanExtra(
                        launchIntent, IntentHandler.EXTRA_INVOKED_FROM_SHORTCUT, false)
                && IntentHandler.wasIntentSenderChrome(launchIntent)) {
            return true;
        }

        return false;
    }

    // Determine if the launch cause was due to the main Chrome launcher icon, or a shortcut being
    // pressed after ChromeActivity#onResumeWithNative has run. Note: A distinction between pre and
    // post onResume is made because LaunchCauseMetrics can only be used after that event has run,
    // and the values returned can differ based on the method used.
    private boolean isMainIntentLaunchPostOnResume() {
        @ActivityState int state = ApplicationStatus.getStateForActivity(this);
        assert state >= ActivityState.RESUMED : "This method can only be used post onResume";

        int launchCause = getLaunchCause();
        assert launchCause != LaunchCauseMetrics.LaunchCause.UNINITIALIZED
                : "Launch Cause has not been computed for this start yet.";
        return (launchCause == LaunchCauseMetrics.LaunchCause.MAIN_LAUNCHER_ICON
                || launchCause == LaunchCauseMetrics.LaunchCause.MAIN_LAUNCHER_ICON_SHORTCUT);
    }

    @Override
    protected OneshotSupplier<ProfileProvider> createProfileProvider() {
        String intentToken = ProfileTokenUtils.getProfileToken(getIntent());
        String persistedToken = null;
        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            assert mWindowId != INVALID_WINDOW_ID;
            persistedToken = MultiWindowUtils.getProfileTokenForWindow(mWindowId);
        }
        return new ActivityProfileProvider(
                getLifecycleDispatcher(), resolveProfileToken(intentToken, persistedToken));
    }

    @VisibleForTesting
    static @Nullable String resolveProfileToken(
            @Nullable String intentToken, @Nullable String persistedToken) {
        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()
                || TextUtils.isEmpty(persistedToken)) {
            return intentToken;
        }
        ProfileToken persistedProto = ProfileTokenUtils.parseProfileToken(persistedToken);
        if (persistedProto == null || !persistedProto.getOtrProfileId().isEmpty()) {
            Log.e(TAG, "Persisted window profile token is invalid or off-the-record.");
            assert false : "Persisted window profile token is invalid or off-the-record.";
            return intentToken;
        }
        String persistedBaseName = persistedProto.getRelativePath();
        if (intentToken != null) {
            String intentBaseName = ProfileTokenUtils.getOriginalProfileBaseName(intentToken);
            if (!persistedBaseName.equals(intentBaseName)) {
                Log.e(TAG, "Intent profile token does not match persisted window profile token.");
            }
        }
        return persistedToken;
    }

    @Override
    public void startNativeInitialization() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.startNativeInitialization")) {
            startUmaSession();
            // This is on the critical path so don't delay.
            setupCompositorContent();
            if (!isTablet()) {
                PostTask.postTask(
                        TaskTraits.UI_DEFAULT,
                        mCallbackController.makeCancelable(this::initializeCompositorContent));
            } else {
                // TODO(crbug.com/40853081): Enable split compositor task on tablets.
                initializeCompositorContent();
            }

            // All this initialization can be expensive so it's split into multiple tasks.
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(this::initializeToolbarManager));
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(
                            this::maybeCreateIncognitoTabSnapshotController));
            // Always call into this function, even if BackPressManager is disabled to initialize
            // back press managers which reduce code duplication in this class.
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::initializeBackPressHandlers);
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(
                            this::maybeGetFeedAppLifecycleAndMaybeCreatePageViewObserver));
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::maybeInitializeXrSceneCoreSession);
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    mCallbackController.makeCancelable(this::finishNativeInitialization));
        }
    }

    @Override
    public void finishNativeInitialization() {
        try (TraceEvent te = TraceEvent.scoped("ChromeTabbedActivity.finishNativeInitialization")) {
            var profileProvider = assertNonNull(getProfileProviderSupplier().get());
            var originalProfile = profileProvider.getOriginalProfile();
            new NavigationPredictorBridge(
                    originalProfile, getLifecycleDispatcher(), this::isWarmOnResume);

            super.finishNativeInitialization();

            TabbedStartupCoordinator.onNativeInitialized(originalProfile);

            // Observe BOTTOM_BAR_ENABLED when the Settings toggle or the education flow (where
            // tapping "Try it now" in the opt-in dialog enables the bottom bar) can change it, so
            // the activity recreates to inflate or remove the bottom bar. The observer registers
            // itself with ActivityLifecycleDispatcher and unregisters on destroy.
            if (BottomBarConfigUtils.shouldObserveBottomBarEnabledChanges(this)) {
                new BottomBarEnabledChangeObserver(
                        this,
                        originalProfile,
                        getLifecycleDispatcher(),
                        mBottomBarHostManager != null,
                        this::doRecreateActivity);
            }

            // Deliberately not deferred to onDeferredStartup(): this timestamp is not just a
            // metric, it gates feature eligibility (e.g. the Setup List time window, which treats
            // a missing timestamp as "inactive"), and deferred startup is not guaranteed to run.
            recordFirstAppLaunchTimestampIfNeeded();

            // TODO(jinsukkim): Let these classes handle the registration by themselves.
            mCompositorViewHolder = assertNonNull(getCompositorViewHolderSupplier().get());
            mRootUiCoordinator.getTabObscuringHandler().addObserver(mCompositorViewHolder);

            ChromeAccessibilityUtil.get().addObserver(assumeNonNull(mLayoutManager));
            if (isTablet()) {
                ChromeAccessibilityUtil.get().addObserver(mCompositorViewHolder);
            }

            TabSwitcher switcher = mTabSwitcherSupplier.get();
            if (switcher != null) {
                switcher.initWithNative();
            }
            TabSwitcher incognitoSwitcher = mIncognitoTabSwitcherSupplier.get();
            if (incognitoSwitcher != null) {
                incognitoSwitcher.initWithNative();
            }

            assumeNonNull(mInactivityTrackerSupplier.get())
                    .setLastVisibleTimeMsAndRecord(System.currentTimeMillis());
            initializeSuggestionMetricsTracker();
            if (!(mTabModelSelector.getModel(false) instanceof StubTabModel)
                    && ChromeFeatureList.isEnabled(ChromeFeatureList.GROUP_SUGGESTION_SERVICE)) {
                mSuggestionEventObserver =
                        new SuggestionEventObserver(mTabModelSelector, mHubManagerSupplier);
            }

            if (!ChromeFeatureList.sChromeNativeUrlOverriding.isEnabled()) {
                ExtensionsUrlOverrideRegistry.resetRegistry();
            }
        }
    }

    @Override
    public void onResumeWithNative() {
        // While the super#onResumeWithNative call below also invokes #startUmaSession, we call
        // it here (early) as well to setup the UMA activity state for any metrics emitted prior
        // to call to super#onResumeWithNative below. It's safe to call #startUmaSession in both
        // places as a session will only be started if one is not already running.
        startUmaSession();

        // On warm startup, call setInitialOverviewState in onResume() instead of onStart(). This is
        // because onResume() is guaranteed to called after onNewIntent() and thus have the updated
        // Intent which is used by shouldShowOverviewPageOnStart(). See https://crbug.com/40223961.
        if (mFromResumption) {
            setInitialOverviewState();
        } else {
            // Set mFromResumption to be true to skip the call of setInitialOverviewState() in
            // onStart() when the next time onStart() is called, since it is no longer a cold start.
            mFromResumption = true;
        }

        super.onResumeWithNative();

        DefaultBrowserPromoUtils.getInstance().maybeRecordDeepLinkOutcome();

        if (!isColdStart() && isMainIntentLaunchPostOnResume()) {
            StartupLatencyInjector startupLatencyInjector = new StartupLatencyInjector();
            startupLatencyInjector.maybeInjectLatency();
        }

        assert getProfileProviderSupplier().get() != null;
        getProfileProviderSupplier()
                .runSyncOrOnAvailable(
                        (profileProvider) -> {
                            if (mIncognitoCookiesFetcher == null) {
                                mIncognitoCookiesFetcher =
                                        new CookiesFetcher(
                                                profileProvider, getSessionStateCryptor());
                            }
                            IncognitoStartup.onResumeWithNative(
                                    profileProvider,
                                    mIncognitoCookiesFetcher,
                                    getTabModelSelectorSupplier(),
                                    TABBED_MODE_COMPONENT_NAMES);
                        });

        mLocaleManager.setSnackbarManager(getSnackbarManager());
        mLocaleManager.startObservingPhoneChanges();

        // This call is not guarded by a feature flag.
        getProfileProviderSupplier()
                .runSyncOrOnAvailable(
                        profileProvider -> {
                            Profile profile = profileProvider.getOriginalProfile();
                            SearchEngineChoiceNotification.handleSearchEngineChoice(
                                    this,
                                    getSnackbarManager(),
                                    profile,
                                    TemplateUrlServiceFactory.getForProfile(profile));
                        });

        if (!isWarmOnResume()) {
            getProfileProviderSupplier()
                    .runSyncOrOnAvailable(
                            (profileProvider) -> {
                                boolean isArticlesListVisible =
                                        UserPrefs.get(profileProvider.getOriginalProfile())
                                                .getBoolean(Pref.ARTICLES_LIST_VISIBLE);
                                FeedUma.recordArticlesListVisible(isArticlesListVisible);
                            });
        } else {
            assumeNonNull(mInactivityTrackerSupplier.get())
                    .setLastVisibleTimeMsAndRecord(System.currentTimeMillis());
        }

        // Must run after setInitialOverviewState() and super.onResumeWithNative(), which records
        // the launch cause.
        if (mRootUiCoordinator != null) {
            ((TabbedRootUiCoordinator) mRootUiCoordinator).onResumeWithNativeCompleted();
        }
    }

    @Override
    public void onPauseWithNative() {
        mTabModelSelector.commitAllTabClosures();

        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)
                && mIncognitoCookiesFetcher != null) {
            mIncognitoCookiesFetcher.persistCookies();
        }

        mLocaleManager.setSnackbarManager(null);
        mLocaleManager.stopObservingPhoneChanges();

        // Always track the last backgrounded time in case others are using the pref.
        assumeNonNull(mInactivityTrackerSupplier.get())
                .setLastBackgroundedTimeInPrefs(System.currentTimeMillis());

        MultiWindowUtils.recordTabCountForRelaunchWhenActivityPaused(
                mTabModelSelector, mWindowId, mIsRecreating);

        super.onPauseWithNative();
    }

    @Override
    public void onStopWithNative() {
        super.onStopWithNative();

        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            saveState();
        }
    }

    @Override
    public void flushPersistentState() {
        super.flushPersistentState();
        assumeNonNull(mIncognitoCookiesFetcher);
        mIncognitoCookiesFetcher.persistCookies();
        saveState();
    }

    @Override
    public void onStartWithNative() {
        // While the super#onStartWithNative call below also invokes #startUmaSession, we call
        // it here (early) as well to setup the UMA activity state for any metrics emitted prior
        // to call to super#onStartWithNative below. It's safe to call #startUmaSession in both
        // places as a session will only be started if one is not already running.
        startUmaSession();

        mMainIntentMetrics.logLaunchBehavior();

        super.onStartWithNative();

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)) {
            TabModelSelector tabModelSelector = getTabModelSelector();
            assert tabModelSelector != null;
            boolean isColdStart = !tabModelSelector.isTabStateInitialized();
            long waitStartTimeMs = TimeUtils.uptimeMillis();
            TabModelUtils.runOnTabStateInitialized(
                    tabModelSelector,
                    (selector) -> {
                        long waitDurationMs = TimeUtils.uptimeMillis() - waitStartTimeMs;
                        var windowAndroid = assertNonNull(getWindowAndroid());
                        ActorForegroundServiceController.get()
                                .restoreActiveWindowBackgroundTabs(
                                        selector,
                                        windowAndroid,
                                        getTabDelegateFactory(),
                                        waitDurationMs,
                                        isColdStart);
                    });
        }

        assert mContentContainer != null;
        FirstDrawDetector.waitForFirstDrawStrict(
                mContentContainer,
                () -> {
                    if (!isColdStart()) {
                        mTimeToFirstDrawAfterStartMs =
                                SystemClock.uptimeMillis() - getOnStartTimestampMs();
                    }
                });

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            PostTask.postTask(
                    TaskTraits.BEST_EFFORT_MAY_BLOCK,
                    ChromeTabbedActivity::recordStartupTemperature);
        }

        // Don't call setInitialOverviewState if 1) we're waiting for the tab's creation or we risk
        // showing a glimpse of the tab selector during start up. 2) on warm startup from an
        // resumption. Defer it to onResumeWitheNative() since it needs to check the latest Intent
        // which is only guaranteed to be updated onResume() if onNewIntent() is called.
        if (!mPendingInitialTabCreation && !mFromResumption) {
            setInitialOverviewState();
        }

        Bundle savedInstanceState = getSavedInstanceState();
        PersistableBundle persistentState = getPersistentInstanceState();
        if (shouldPersistAcrossReboots()
                && persistentState != null
                && persistentState.getBoolean(IS_INCOGNITO_SELECTED, false)) {
            // This will be executed only once since SavedInstanceState will be reset a few lines
            // later.
            var profile = assumeNonNull(getCurrentTabModel().getProfile());
            Profile otrProfile =
                    assertNonNull(profile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
            AndroidSessionDurationsServiceState.restoreNativeFromSerialized(
                    persistentState, otrProfile);
        } else if (savedInstanceState != null
                && savedInstanceState.getBoolean(IS_INCOGNITO_SELECTED, false)) {
            // This will be executed only once since SavedInstanceState will be reset a few lines
            // later.
            var profile = assumeNonNull(getCurrentTabModel().getProfile());
            Profile otrProfile =
                    assertNonNull(profile.getPrimaryOtrProfile(/* createIfNeeded= */ true));
            AndroidSessionDurationsServiceState.restoreNativeFromSerialized(
                    savedInstanceState, otrProfile);
        }

        resetSavedInstanceState();
        resetPersistentInstanceState();
        BookmarkUtils.maybeExpireLastBookmarkLocationForReadLater(
                assertNonNull(getProfileProviderSupplier().get()).getOriginalProfile(),
                assumeNonNull(mInactivityTrackerSupplier.get()).getTimeSinceLastBackgroundedMs());
    }

    @Override
    public void onNewIntent(Intent newIntent, Intent oldIntent) {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onNewIntent")) {
            mIntentHandlingTimeMs = SystemClock.uptimeMillis();

            // The intent to use in maybeDispatchExplicitMainViewIntent(). We're explicitly
            // adding NEW_TASK flag to make sure backing from CCT brings up the caller activity,
            // and not Chrome
            Intent intentForDispatching = new Intent(newIntent);
            intentForDispatching.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            @LaunchIntentDispatcher.Action
            int action =
                    maybeDispatchExplicitMainViewIntent(
                            intentForDispatching, DispatchedBy.ON_NEW_INTENT);
            if (action != LaunchIntentDispatcher.Action.CONTINUE) {
                // Pressing back button in CCT should bring user to the caller activity.
                moveTaskToBack(true);
                // Intent was dispatched to CustomTabActivity, consume it.
                return;
            }

            super.onNewIntent(newIntent, oldIntent);

            boolean shouldShowRegularOverviewMode =
                    IntentUtils.safeGetBooleanExtra(
                            newIntent, IntentHandler.EXTRA_OPEN_REGULAR_OVERVIEW_MODE, false);
            if (shouldShowRegularOverviewMode && IntentHandler.wasIntentSenderChrome(newIntent)) {
                mTabModelSelector.selectModel(/* incognito= */ false);
                // On Desktop Android, selecting the regular model displays the desktop tab strip
                // and active tab in LayoutType.BROWSING; opening LayoutType.HUB is suppressed.
                if (!TabSwitcherUtils.isGridTabSwitcherDisabled()) {
                    TabSwitcherUtils.showHubLayout(
                            assumeNonNull(mLayoutManager),
                            /* animate= */ false,
                            HubShowReason.INTENT);
                }
            }
            // Launch history on an already running instance of Chrome.
            maybeLaunchHistory();
        }
    }

    @Override
    public void onNewIntentWithNative(Intent intent) {
        try {
            TraceEvent.begin("ChromeTabbedActivity.onNewIntentWithNative");
            super.onNewIntentWithNative(intent);

            if (!IntentHandler.shouldIgnoreIntent(intent, this, /* isCustomTab= */ false)) {
                maybeHandleOpenTabGroupIntent(intent);
                maybeHandleUrlIntent(intent);
            }
            if (IntentHandler.hasPendingActorTaskExtra(intent)) {
                if (mRootUiCoordinator != null) {
                    ((TabbedRootUiCoordinator) mRootUiCoordinator).onPendingActorTaskTrigger();
                }
            }

            if (IntentUtils.isMainIntentFromLauncher(intent)) {
                logMainIntentBehavior(intent);
            }

            if (CommandLine.getInstance().hasSwitch(ContentSwitches.ENABLE_TEST_INTENTS)) {
                handleDebugIntent(intent);
            }

            // Launch tab switcher if it is a data sharing intent.
            maybeShowTabSwitcherAfterTabModelLoad(intent);
        } finally {
            TraceEvent.end("ChromeTabbedActivity.onNewIntentWithNative");
        }
    }

    /**
     * @param intent The received intent.
     */
    @VisibleForTesting
    void maybeHandleOpenTabGroupIntent(Intent intent) {
        @TabOpenType int tabOpenType = IntentHandler.getTabOpenType(intent);
        if (tabOpenType != TabOpenType.BRING_TAB_GROUP_TO_FRONT) return;
        // Incognito-only windows do not host regular tab groups or register the regular
        // tab switcher pane. Guard here because their regular TabModel is only EMPTY when
        // EnforceIncognitoIsolation is enabled.
        if (isIncognitoWindow()) return;
        @Nullable String tabGroupId = IntentHandler.getBringTabGroupToFrontId(intent);
        Profile originalProfile = getOriginalProfile();
        @Nullable TabGroupSyncService tabGroupSyncService =
                TabGroupSyncServiceFactory.getForProfile(originalProfile);
        // The following logic does not support operations for tab groups in incognito.
        // TODO(crbug.com/435227138): Update the PaneId and conversion of dependence on
        // TabGroupSyncService to the TabModel when opening the tab group dialog.
        if (tabGroupSyncService == null || tabGroupId == null) return;

        @Nullable SavedTabGroup syncGroup = tabGroupSyncService.getGroup(tabGroupId);
        TabModel tabModel = mTabModelSelector.getModel(/* incognito= */ false);
        if (syncGroup == null || tabModel.getTabModelType() == TabModelType.EMPTY) return;

        // If the tab group does not exist locally or is in the current window, open it locally.
        if (syncGroup.localId == null) {
            openTabGroupFromHubSearchSuggestion(tabGroupId, tabGroupSyncService, tabModel);
        } else {
            TabModelUtils.runOnTabStateInitialized(
                    mTabModelSelector,
                    (ignored) -> {
                        assert syncGroup.localId != null;
                        if (TabGroupSyncUtils.isInCurrentWindow(tabModel, syncGroup.localId)) {
                            openTabGroupFromHubSearchSuggestion(
                                    tabGroupId, tabGroupSyncService, tabModel);
                        } else {
                            final @WindowId int windowId =
                                    TabWindowManagerSingleton.getForProfile(originalProfile)
                                            .findWindowIdForTabGroup(syncGroup.localId.tabGroupId);
                            if (windowId == INVALID_WINDOW_ID) return;

                            MultiWindowUtils.launchIntentInMaybeClosedWindow(
                                    this, intent, windowId);
                        }
                    });
        }
    }

    private void openTabGroupFromHubSearchSuggestion(
            String tabGroupId, TabGroupSyncService tabGroupSyncService, TabModel tabModel) {
        Runnable openTabGroupRunnable =
                () -> {
                    HubManager hubManager = mHubProvider.getHubManagerSupplier().get();
                    assumeNonNull(hubManager);
                    PaneManager paneManager = hubManager.getPaneManager();
                    TabSwitcherPaneBase tabSwitcherPaneBase =
                            (TabSwitcherPaneBase) paneManager.getDefaultPane();
                    TabSwitcherUtils.focusTabGroup(
                            tabGroupId,
                            tabGroupSyncService,
                            ((TabbedRootUiCoordinator) mRootUiCoordinator)
                                    .getTabGroupSyncController(),
                            tabModel,
                            (localTabGroupId) -> {
                                Pane curPane =
                                        assumeNonNull(paneManager.getFocusedPaneSupplier().get());
                                if (curPane.getPaneId() != PaneId.TAB_SWITCHER) {
                                    paneManager.focusPane(PaneId.TAB_SWITCHER);
                                }
                                assumeNonNull(tabSwitcherPaneBase);
                                tabSwitcherPaneBase.requestOpenTabGroupDialog(localTabGroupId);
                            });
                };
        // Navigate to the tab switcher while waiting for the layout and tab model to be available.
        doRunnableOnTabSwitcher(openTabGroupRunnable, HubShowReason.HUB_SEARCH_TAB_GROUP);
        RecordUserAction.record("TabGroups.HubSearchTabGroupSuggestionClicked");
    }

    /**
     * @param intent The received intent.
     * @return Whether the Intent was successfully handled.
     */
    private boolean maybeHandleUrlIntent(Intent intent) {
        if (intent.hasExtra(IntentHandler.EXTRA_MULTI_TAB_REPARENTING_METADATA)) {
            return maybeHandleMultipleUrlIntent(intent);
        }
        @Nullable TabGroupMetadata tabGroupMetadata = IntentHandler.getTabGroupMetadata(intent);
        if (tabGroupMetadata != null) {
            return maybeHandleGroupUrlsIntent(intent, tabGroupMetadata);
        }
        return maybeHandleSingleUrlIntent(intent);
    }

    /**
     * @param intent The received intent.
     * @return Whether the Intent was successfully handled.
     */
    private boolean maybeHandleSingleUrlIntent(Intent intent) {
        String url = IntentHandler.getUrlFromIntent(intent);
        @TabOpenType int tabOpenType = IntentHandler.getTabOpenType(intent);
        int tabIdToBringToFront = IntentHandler.getBringTabToFrontId(intent);
        int tabId = IntentHandler.getTabId(intent);
        boolean hasTabWaitingForReparenting =
                AsyncTabParamsManagerSingleton.getInstance().hasParamsForTabId(tabId);
        String glicConversationId =
                ChromeFeatureList.sActorNotificationIntentRouting.isEnabled()
                        ? IntentHandler.getGlicConversationId(intent)
                        : null;
        if (IntentHandler.isActorBringToFrontIntent(intent)) {
            ActorNotificationService.maybeDismissNotificationFromIntent(
                    intent, mTabModelProfileSupplier.get());
            if (tabIdToBringToFront == Tab.INVALID_TAB_ID) {
                ActorTabStateHelper.listenAndSelectTabOnAdded(
                        getTabModelSelector(),
                        getLayoutManager(),
                        tabIdToBringToFront,
                        /* onTabSelected= */ null,
                        ActorForegroundServiceController.getActorRoutingSource(intent));
                if (url == null && !hasTabWaitingForReparenting) {
                    // Return false below so cold-start createInitialTab() still runs and executes
                    // mPendingActorFallbackRunnable after creating the initial tab.
                    TabModelUtils.runOnTabStateInitialized(
                            getTabModelSelector(),
                            (unused) -> selectFallbackRegularTabOrCreateNew(glicConversationId));
                }
            }
        }
        if (url == null
                && tabIdToBringToFront == Tab.INVALID_TAB_ID
                && !hasTabWaitingForReparenting) {
            return false;
        }

        LoadUrlParams loadUrlParams =
                IntentHandler.createLoadUrlParamsForIntent(
                        assumeNonNull(url), intent, mIntentHandlingTimeMs);

        if ((ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()
                        ? IntentHandler.isIntentForMhtmlFileOrContent(intent, url)
                        : IntentHandler.isIntentForMhtmlFileOrContent(intent))
                && tabOpenType == TabOpenType.OPEN_NEW_TAB
                && loadUrlParams.getReferrer() == null
                && loadUrlParams.getVerbatimHeaders() == null) {
            getProfileProviderSupplier()
                    .runSyncOrOnAvailable(
                            (ProfileProvider profileProvider) ->
                                    handleMhtmlFileOrContentIntent(
                                            profileProvider.getOriginalProfile(), url, intent));
            return true;
        }
        Tab tab =
                processUrlViewIntent(
                        loadUrlParams,
                        tabOpenType,
                        IntentUtils.safeGetStringExtra(intent, Browser.EXTRA_APPLICATION_ID),
                        tabIdToBringToFront,
                        intent,
                        glicConversationId);
        if (tab != null) {
            postProcessOpenedTab(tab, intent, glicConversationId);
            return true;
        }
        boolean isActorBringToFront =
                tabOpenType == TabOpenType.BRING_TAB_TO_FRONT
                        && IntentHandler.isActorBringToFrontIntent(intent);
        if (isActorBringToFront) {
            return true;
        }
        Log.e(TAG, "processUrlViewIntent returned null, failing to handle intent.");
        return false;
    }

    private void postProcessOpenedTab(Tab tab, Intent intent, @Nullable String glicConversationId) {
        if (IntentHandler.getPinnedState(intent) && !tab.getIsPinned()) {
            getTabModelSelector()
                    .getModel(tab.isIncognito())
                    .pinTab(tab.getId(), /* showUngroupDialog= */ false);
        }
        maybeScheduleTabGroupMerge(intent, Collections.singletonList(tab));
        GlicKeyedService.maybeInvokeGlic(
                this, getTabModelSelector(), getProfileProviderSupplier(), tab, glicConversationId);
    }

    /**
     * Merges incoming reparented tabs into their destination tab group. When {@link
     * ChromeFeatureList#CROSS_WINDOW_TAB_GROUP_OPERATIONS} is enabled, schedules a deferred merge
     * once tab state restoration and startup tab group sync reconciliation have completed on cold
     * start. Otherwise, performs an immediate merge.
     */
    @VisibleForTesting
    void maybeScheduleTabGroupMerge(Intent intent, List<Tab> tabs) {
        @TabId int destTabId = IntentHandler.getDestTabId(intent);
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_DEST_TAB_ID);
        if (destTabId == Tab.INVALID_TAB_ID || tabs.isEmpty()) {
            return;
        }

        boolean isIncognito = tabs.get(0).isIncognito();
        if (!ChromeFeatureList.sCrossWindowTabGroupOperations.isEnabled()) {
            TabGroupUtils.mergeTabsToDest(
                    tabs,
                    destTabId,
                    getTabModelSelector().getModel(isIncognito),
                    /* tabMovedCallback= */ null);
            return;
        }

        TabModelUtils.runOnTabStateInitialized(
                getTabModelSelector(),
                mCallbackController.makeCancelable(
                        selector ->
                                mergeValidTabsToDestAfterSyncInit(
                                        selector, tabs, destTabId, isIncognito)));
    }

    private void mergeValidTabsToDestAfterSyncInit(
            TabModelSelector selector, List<Tab> tabs, @TabId int destTabId, boolean isIncognito) {
        if (isActivityFinishingOrDestroyed()) {
            return;
        }
        if (!isIncognito
                && mRootUiCoordinator instanceof TabbedRootUiCoordinator tabbedRootUiCoordinator) {
            tabbedRootUiCoordinator
                    .getTabGroupSyncReadySupplier()
                    .runSyncOrOnAvailable(
                            mCallbackController.makeCancelable(
                                    ignored -> {
                                        if (!isActivityFinishingOrDestroyed()) {
                                            mergeValidTabsToDest(
                                                    selector, tabs, destTabId, isIncognito);
                                        }
                                    }));
            return;
        }
        mergeValidTabsToDest(selector, tabs, destTabId, isIncognito);
    }

    private static void mergeValidTabsToDest(
            TabModelSelector selector, List<Tab> tabs, @TabId int destTabId, boolean isIncognito) {
        TabModel model = selector.getModel(isIncognito);
        Tab destTab = model.getTabById(destTabId);
        if (destTab == null || destTab.isDestroyed() || destTab.isClosing()) {
            return;
        }

        List<Tab> validTabs = new ArrayList<>();
        for (Tab tab : tabs) {
            if (!tab.isDestroyed()
                    && !tab.isClosing()
                    && model.indexOf(tab) != TabModel.INVALID_TAB_INDEX) {
                validTabs.add(tab);
            }
        }
        if (validTabs.isEmpty()) {
            return;
        }

        TabGroupUtils.mergeTabsToDest(validTabs, destTabId, model, /* tabMovedCallback= */ null);
    }

    /**
     * Handles an intent that contains data for reparenting multiple tabs from another window. This
     * method checks for the {@link IntentHandler#EXTRA_MULTI_TAB_REPARENTING_METADATA} extra. If
     * present, it extracts the lists of tab IDs and URLs and processes each one to create a
     * corresponding tab in the current activity. The extra is removed from the intent after
     * processing to prevent it from being handled again.
     *
     * @param intent The {@link Intent} to process.
     * @return {@code true} if the intent contained multi-tab reparenting data and was handled,
     *     {@code false} otherwise.
     */
    private boolean maybeHandleMultipleUrlIntent(Intent intent) {
        @TabOpenType int tabOpenType = IntentHandler.getTabOpenType(intent);
        MultiTabMetadata multiTabMetadata = IntentHandler.getMultiTabMetadata(intent);
        if (multiTabMetadata == null) return false;
        ArrayList<Integer> tabIds = multiTabMetadata.tabIds;
        ArrayList<String> urls = multiTabMetadata.urls;
        boolean[] isPinned = multiTabMetadata.isPinned;
        TabModel tabModel = getTabModelSelector().getModel(multiTabMetadata.isIncognito);
        List<Tab> tabs = new ArrayList<>();

        for (int i = 0; i < urls.size(); i++) {
            int tabId = tabIds.get(i);
            String url = urls.get(i);
            assert tabId != Tab.INVALID_TAB_ID : "Invalid tab ID";
            assert url != null : "URL is null";
            assert !url.isEmpty() : "URL is empty";

            Tab tab = processTabIntentAndLoadTab(intent, tabId, url, tabOpenType);
            if (tab == null) {
                continue;
            }

            if (isPinned[i] && !tab.getIsPinned()) {
                tabModel.pinTab(tab.getId(), /* showUngroupDialog= */ false);
            }
            tabs.add(tab);
        }

        if (tabs.isEmpty()) {
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_DEST_TAB_ID);
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_MULTI_TAB_REPARENTING_METADATA);
            return false;
        }

        maybeScheduleTabGroupMerge(intent, tabs);
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_MULTI_TAB_REPARENTING_METADATA);
        return true;
    }

    /**
     * @param intent The received intent.
     * @param tabGroupMetadata The metadata of the tab group being processed.
     * @return Whether the Intent was successfully handled.
     */
    private boolean maybeHandleGroupUrlsIntent(Intent intent, TabGroupMetadata tabGroupMetadata) {
        @TabOpenType int tabOpenType = IntentHandler.getTabOpenType(intent);

        ArrayList<Tab> tabs = new ArrayList<>();
        for (Map.Entry<Integer, String> entry : tabGroupMetadata.tabIdsToUrls) {
            int tabId = entry.getKey();
            String url = entry.getValue();
            assert tabId != Tab.INVALID_TAB_ID : "Invalid tab ID";
            assert url != null : "URL is null";
            assert !url.isEmpty() : "URL is empty";

            Tab tab = processTabIntentAndLoadTab(intent, tabId, url, tabOpenType);
            if (tab == null) {
                continue;
            }

            // Restores the correct tab order by adding the tab to the front. `tabIdsToUrls` were
            // stored in reverse to preserve open positions (see {@link
            // TabGroupMetadataExtractor#extractTabGroupMetadata}).
            tabs.add(0, tab);
        }

        if (tabs.isEmpty()) {
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_REPARENT_START_TIME);
            IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_TAB_GROUP_METADATA);
            return false;
        }

        // 4. Regroup tabs and restore the original group properties(e.g. color, title, collapsed
        // state).
        TabModel tabModel = mTabModelSelector.getModel(tabGroupMetadata.isIncognito);

        boolean isTabStripVisible = true;
        if (mLayoutManager != null) {
            StripLayoutHelperManager layoutHelperManager =
                    mLayoutManager.getStripLayoutHelperManager();
            isTabStripVisible =
                    layoutHelperManager != null
                            && layoutHelperManager.getStripVisibilityStateSupplier().get()
                                    == StripVisibilityState.VISIBLE;
        }
        int dropIndex =
                intent.getIntExtra(IntentHandler.EXTRA_TAB_INDEX, TabModel.INVALID_TAB_INDEX);
        TabGroupUtils.regroupTabs(
                tabModel,
                tabs,
                tabGroupMetadata,
                TabGroupUtils.shouldApplyCollapsedState(
                        getCurrentTabModel(),
                        tabGroupMetadata.tabGroupCollapsed,
                        isTabStripVisible,
                        dropIndex));

        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_REPARENT_START_TIME);
        IntentUtils.safeRemoveExtra(intent, IntentHandler.EXTRA_TAB_GROUP_METADATA);
        return true;
    }

    /**
     * Helper method to process and load a single tab from a set of reparenting data. This method
     * modifies the passed-in intent with the specific tab's data before processing.
     *
     * @param intent The master {@link Intent} for the operation, which will be modified with this
     *     tab's specific data.
     * @param tabId The ID of the tab to process.
     * @param url The URL of the tab to load.
     * @param tabOpenType The {@link TabOpenType} to use for the new tab.
     * @return The newly created and loaded {@link Tab}, or {@code null} if creation failed.
     */
    private @Nullable Tab processTabIntentAndLoadTab(
            Intent intent, int tabId, String url, @TabOpenType int tabOpenType) {
        // 1. Set intent tabId and url for each iteration.
        IntentHandler.setTabId(intent, tabId);
        intent.setData(Uri.parse(url));
        assert !(ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()
                        ? IntentHandler.isIntentForMhtmlFileOrContent(intent, url)
                        : IntentHandler.isIntentForMhtmlFileOrContent(intent))
                : "Attempt to drop a TabGroup/MultiSelected tabs with a MHTML tab";

        // 2. Create LoadUrlParams for the given URL.
        LoadUrlParams loadUrlParams =
                IntentHandler.createLoadUrlParamsForIntent(url, intent, mIntentHandlingTimeMs);

        // 3. Process the intent and open a new tab for the URL.
        return processUrlViewIntent(
                loadUrlParams,
                tabOpenType,
                IntentUtils.safeGetStringExtra(intent, Browser.EXTRA_APPLICATION_ID),
                Tab.INVALID_TAB_ID,
                intent,
                /* glicConversationId= */ null);
    }

    private void handleMhtmlFileOrContentIntent(
            final Profile profile, final String url, final Intent intent) {
        OfflinePageUtils.getLoadUrlParamsForOpeningMhtmlFileOrContent(
                url,
                (loadUrlParams) -> {
                    loadUrlParams.setVerbatimHeaders(
                            IntentHandler.maybeAddAdditionalContentHeaders(
                                    intent, url, loadUrlParams.getVerbatimHeaders()));
                    processUrlViewIntent(
                            loadUrlParams,
                            TabOpenType.OPEN_NEW_TAB,
                            null,
                            Tab.INVALID_TAB_ID,
                            intent,
                            /* glicConversationId= */ null);
                },
                profile);
    }

    @Override
    public @ActivityType int getActivityType() {
        return ActivityType.TABBED;
    }

    @Override
    public ChromeTabCreator getTabCreator(boolean incognito) {
        return (ChromeTabCreator) super.getTabCreator(incognito);
    }

    @Override
    public ChromeTabCreator getCurrentTabCreator() {
        return (ChromeTabCreator) super.getCurrentTabCreator();
    }

    @Override
    public boolean shouldPersistAcrossReboots() {
        return DeviceInfo.isDesktop() && ChromeFeatureList.sPersistAcrossReboots.isEnabled();
    }

    private void handleDebugIntent(Intent intent) {
        if (ACTION_CLOSE_TABS.equals(intent.getAction())) {
            TabModelSelector tabModelSelector = assertNonNull(getTabModelSelectorSupplier().get());
            CloseAllTabsHelper.closeAllTabsHidingTabGroups(
                    tabModelSelector,
                    ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(tabModelSelector),
                    /* allowUndo= */ true,
                    TabClosingSource.UNKNOWN,
                    /* closePinnedTabs= */ true);
        } else if (MemoryPressureListener.handleDebugIntent(
                ChromeTabbedActivity.this, intent.getAction())) {
            // Handled.
        }
    }

    private void setTrackColdStartupMetrics(boolean shouldTrackColdStartupMetrics) {
        assert getStartupMetricsTracker() != null;

        if (shouldTrackColdStartupMetrics) {
            getStartupMetricsTracker().setHistogramSuffix(ActivityType.TABBED);
        }
    }

    private void setInitialOverviewState() {
        if (mFromResumption) {
            setInitialOverviewStateWithNtp();
        }
    }

    /**
     * Called on warm startup to show a home surface NTP instead of the last active Tab if the user
     * has left Chrome for a while.
     */
    private void setInitialOverviewStateWithNtp() {
        assert mHomeSurfaceTracker != null;
        boolean showedNtp =
                ReturnToChromeUtil.setInitialOverviewStateOnResumeWithNtp(
                        mTabModelSelector.isIncognitoSelected(),
                        shouldShowNtpHomeSurfaceOnStartup(),
                        getCurrentTabModel(),
                        getTabCreator(false),
                        mHomeSurfaceTracker);
        if (showedNtp && assumeNonNull(mLayoutManager).isLayoutVisible(LayoutType.HUB)) {
            mLayoutManager.showLayout(LayoutType.BROWSING, /* animate= */ false);
        }
    }

    private void logMainIntentBehavior(Intent intent) {
        assert IntentUtils.isMainIntentFromLauncher(intent);
        // TODO(tedchoc): We should cache the last visible time and reuse it to avoid different
        //                values of this depending on when it is called after the activity was
        //                shown.

        // Temporary safety check to make sure none of this code runs if the feature is
        // disabled.
        if (ReengagementNotificationController.isEnabled()) {
            if (mCallbackController != null) {
                new OneShotCallback<>(
                        mTabModelProfileSupplier,
                        mCallbackController.makeCancelable(
                                profile -> {
                                    assert profile != null
                                            : "Unexpectedly null profile from TabModel.";
                                    if (profile == null) return;

                                    TrackerFactory.getTrackerForProfile(profile)
                                            .notifyEvent(EventConstants.STARTED_FROM_MAIN_INTENT);
                                }));
            }
        }

        mMainIntentMetrics.onMainIntentWithNative(
                assumeNonNull(mInactivityTrackerSupplier.get()).getTimeSinceLastBackgroundedMs());
    }

    /** Access the main intent metrics for test validation. */
    public MainIntentBehaviorMetrics getMainIntentBehaviorMetricsForTesting() {
        return mMainIntentMetrics;
    }

    public @Nullable ChromeInactivityTracker getInactivityTrackerForTesting() {
        return mInactivityTrackerSupplier.get();
    }

    void setInactivityTrackerForTesting(ChromeInactivityTracker tracker) {
        mInactivityTrackerSupplier.set(tracker);
    }

    @SuppressWarnings("UnsafeIntentLaunch")
    @Override
    public void initializeState() {
        // This method goes through 3 steps:
        // 1. Load the saved tab state (but don't start restoring the tabs yet).
        // 2. Process the Intent that this activity received and if that should result in any
        //    new tabs, create them.  This is done after step 1 so that the new tab gets
        //    created after previous tab state was restored.
        // 3. If no tabs were created in any of the above steps, create an NTP, otherwise
        //    start asynchronous tab restore (loading the previously active tab synchronously
        //    if no new tabs created in step 2).

        // Only look at the original intent if this is not a "restoration" and we are allowed to
        // process intents. Any subsequent intents are carried through onNewIntent.
        try {
            TraceEvent.begin("ChromeTabbedActivity.initializeState");

            super.initializeState();
            if (isActivityFinishingOrDestroyed()) return;
            Log.i(TAG, "#initializeState");
            Intent intent = getIntent();

            PersistableBundle persistentState = getPersistentInstanceState();

            boolean hasSavedOrPersistentInstanceState =
                    getSavedInstanceState() != null || persistentState != null;
            @ActivityRestoreState
            int restoreState = ActivityRestoreState.NO_SAVED_OR_PERSISTENT_STATE;
            if (hasSavedOrPersistentInstanceState) {
                restoreState =
                        mHadCipherData
                                ? ActivityRestoreState.SAVED_OR_PERSISTENT_STATE_WITH_CIPHER
                                : ActivityRestoreState.SAVED_OR_PERSISTENT_STATE_NO_CIPHER;
            }
            RecordHistogram.recordEnumeratedHistogram(
                    "MobileStartup.RestoreActivityState",
                    restoreState,
                    ActivityRestoreState.NUM_ENTRIES);
            if (isIncognitoWindow()) {
                RecordHistogram.recordEnumeratedHistogram(
                        "MobileStartup.RestoreActivityState.Incognito",
                        restoreState,
                        ActivityRestoreState.NUM_ENTRIES);
            }

            boolean noRestoreState =
                    CommandLine.getInstance().hasSwitch(ChromeSwitches.NO_RESTORE_STATE);
            if (shouldRedirectToIncognitoWindow()
                    && enforceIncognitoForcedPolicy(
                            /* isStartup= */ true, intent, hasSavedOrPersistentInstanceState)) {
                if (noRestoreState) {
                    mTabModelOrchestrator.clearState();
                } else {
                    mTabModelOrchestrator.loadState(
                            /* ignoreIncognitoFiles= */ true,
                            /* ignoreRegularFiles= */ true,
                            /* onStandardActiveIndexRead= */ null);
                    if (!mTabModelSelector.isTabStateInitialized()) {
                        mTabModelOrchestrator.restoreTabs(/* setActiveTab= */ false);
                    }
                }
                return;
            }
            boolean shouldShowNtpAsHomeSurfaceAtStartup = false;
            final AtomicBoolean isActiveUrlNtp = new AtomicBoolean(false);
            if (noRestoreState) {
                // Clear the state files because they are inconsistent and useless from now on.
                mTabModelOrchestrator.clearState();
            } else {
                // State should be clear when we start first run and hence we do not need to load
                // a previous state. This may change the current Model, watch out for initialization
                // based on the model.
                // Never attempt to restore incognito tabs when this activity was previously swiped
                // away in Recents. http://crbug.com/40475851
                boolean ignoreIncognitoFiles = shouldIgnoreIncognitoFiles(mHadCipherData);
                boolean ignoreRegularFiles = shouldIgnoreRegularFiles();

                // If the home surface should be shown on startup, check if the active tab restored
                // from disk is an NTP that can be reused for Start.
                Callback<String> onStandardActiveIndexRead = null;
                shouldShowNtpAsHomeSurfaceAtStartup = shouldShowNtpHomeSurfaceOnStartup();
                mHomeSurfaceTracker = new HomeSurfaceTracker();
                if (shouldShowNtpAsHomeSurfaceAtStartup) {
                    onStandardActiveIndexRead =
                            url -> {
                                mLastActiveTabUrl = url;
                                if (UrlUtilities.isNtpUrl(url)) {
                                    assert !mTabModelSelector.isIncognitoSelected();
                                    isActiveUrlNtp.set(true);
                                }
                            };
                }
                mTabModelOrchestrator.loadState(
                        ignoreIncognitoFiles, ignoreRegularFiles, onStandardActiveIndexRead);
            }

            getProfileProviderSupplier()
                    .onAvailable(
                            (profileProvider) -> {
                                if (isActivityFinishingOrDestroyed()) return;

                                // Startup redirect ran above; onAvailable() posts asynchronously.
                                if (enforceIncognitoForcedPolicy(
                                        /* isStartup= */ false,
                                        intent,
                                        /* hasSavedOrPersistentInstanceState= */ false)) {
                                    return;
                                }

                                mPrefChangeRegistrar =
                                        UserPrefs.get(profileProvider.getOriginalProfile())
                                                .createPrefChangeRegistrar();
                                mPrefChangeRegistrar.addObserver(
                                        Pref.INCOGNITO_MODE_AVAILABILITY,
                                        this::onIncognitoModeAvailabilityChanged);

                                // The AuxiliarySearchControllerFactory#setIsTablet() must be called
                                // before creating the controller which checks
                                // AuxiliarySearchControllerFactory#isEnabled().
                                var windowAndroid = assertNonNull(getWindowAndroid());
                                AuxiliarySearchControllerFactory.getInstance()
                                        .setIsTablet(
                                                DeviceFormFactor.isWindowOnTablet(windowAndroid));
                                mAuxiliarySearchController =
                                        AuxiliarySearchControllerFactory.getInstance()
                                                .createAuxiliarySearchController(
                                                        this,
                                                        profileProvider.getOriginalProfile(),
                                                        mTabModelSelector,
                                                        AuxiliarySearchHostType.CTA);
                                if (mAuxiliarySearchController != null) {
                                    mAuxiliarySearchController.register(
                                            this.getLifecycleDispatcher());
                                }
                            });

            assumeNonNull(mInactivityTrackerSupplier.get()).register(this.getLifecycleDispatcher());
            boolean isIntentWithEffect = false;
            boolean isMainIntentFromLauncher = false;
            boolean isLaunchingDraggedTabOrGroup = false;

            if (getSavedInstanceState() == null
                    && mTabModelOrchestrator.getRestoredTabCount() == 0) {
                boolean incognito = mTabModelSelector.isIncognitoSelected();
                List<String> startupUrls = TabbedStartupCoordinator.resolveStartupUrls(incognito);
                if (!startupUrls.isEmpty()) {
                    LoadUrlParams loadUrlParams = new LoadUrlParams(startupUrls.get(0));
                    getTabCreator(incognito)
                            .createNewTabs(
                                    loadUrlParams,
                                    startupUrls.subList(1, startupUrls.size()),
                                    TabLaunchType.FROM_SESSION_STARTUP_WITH_URLS_PREF,
                                    /* parent= */ null,
                                    /* openInTabGroup= */ false,
                                    /* intent= */ null);
                }
            }

            if (getSavedInstanceState() == null && intent != null) {
                if (!shouldIgnoreIntent()) {
                    isLaunchingDraggedTabOrGroup = maybeLaunchDraggedTabOrGroupInWindow(intent);
                    // If launching tab or group drag was successful, ignore handling url intent.
                    isIntentWithEffect =
                            isLaunchingDraggedTabOrGroup || maybeHandleUrlIntent(intent);
                    maybeHandleOpenTabGroupIntent(intent);
                }

                if (IntentUtils.isMainIntentFromLauncher(intent)) {
                    isMainIntentFromLauncher = true;
                    logMainIntentBehavior(intent);
                }
            }

            mIntentMetadataOneshotSupplier.set(
                    new ToolbarIntentMetadata(isMainIntentFromLauncher, isIntentWithEffect));

            // If we have tabs to reparent and getSavedInstanceState() is non-null, then the tabs
            // are coming from night mode tab reparenting. In this case, reparenting happens
            // synchronously along with tab restoration so there are no tabs waiting for
            // reparenting like there are for other tab reparenting operations.
            // Reparenting is also triggered when the intent launches the current window from a
            // dragged tab.
            // We use a specific tabId check rather than a global check to be robust
            // against stale parameters left by abandoned flows.
            int tabId = IntentHandler.getTabId(intent);
            boolean hasMatchingParams =
                    AsyncTabParamsManagerSingleton.getInstance().hasParamsWithTabToReparent(tabId);

            boolean hasTabWaitingForReparenting =
                    (hasMatchingParams && getSavedInstanceState() == null)
                            || isLaunchingDraggedTabOrGroup;

            mCreatedTabOnStartup =
                    getCurrentTabModel().getCount() > 0
                            || mTabModelOrchestrator.getRestoredTabCount() > 0
                            || isIntentWithEffect
                            || hasTabWaitingForReparenting;

            // We always need to try to restore tabs. The set of tabs might be empty, but at least
            // it will trigger the notification that tab restore is complete which is needed by
            // other parts of Chrome such as sync.
            boolean activeTabBeingRestored = !isIntentWithEffect;

            if (shouldShowNtpAsHomeSurfaceAtStartup
                    && !isIntentWithEffect
                    && !hasTabWaitingForReparenting) {
                // If a home surface should be shown at startup on tablets and the last active Tab
                // is a NTP, we will reuse it to show the home surface UI. Otherwise, we'll create
                // one, and set it as the active Tab. |mLastActiveTabUrl| is null when there isn't
                // any Tab.
                if (!isActiveUrlNtp.get() && mLastActiveTabUrl != null) {
                    assert mHomeSurfaceTracker != null;
                    ReturnToChromeUtil.createNewTabAndShowHomeSurfaceUi(
                            getTabCreator(false),
                            mHomeSurfaceTracker,
                            mTabModelSelector,
                            mLastActiveTabUrl,
                            null);
                    activeTabBeingRestored = false;
                    mCreatedTabOnStartup = true;
                    mLastActiveTabUrl = null;
                }
                ReturnToChromeUtil.recordHomeSurfaceShownAtStartup();
                ReturnToChromeUtil.recordHomeSurfaceShown();
            }

            if (!mCreatedTabOnStartup) {
                mPendingInitialTabCreation = true;
            }
            mTabModelOrchestrator.restoreTabs(activeTabBeingRestored);

            // Only create an initial tab if no tabs were restored, no startup URLs were loaded, and
            // no intent was handled. Also, check whether the active tab was supposed to be restored
            // and that the total tab count is now non zero.  If this is not the case, tab restore
            // failed and we need to create a new tab as well.
            if (!mCreatedTabOnStartup
                    || (!hasTabWaitingForReparenting
                            && activeTabBeingRestored
                            && getTabModelSelector().getTotalTabCount() == 0)) {
                // Do not restore the Hub over the newly created initial tab before it has drawn a
                // thumbnail.
                ActivityRecreationController.clearSavedTabSwitcherState(
                        getSavedInstanceState(), getPersistentInstanceState());
                // If homepage URI is not determined, due to PartnerBrowserCustomizations provider
                // async reading, then create a tab at the async reading finished. If it takes
                // too long, just create NTP.
                mPendingInitialTabCreation = true;
                PartnerBrowserCustomizations.getInstance()
                        .setOnInitializeAsyncFinished(
                                () -> {
                                    if (!isActivityFinishingOrDestroyed()) {
                                        createInitialTab();
                                    }
                                },
                                INITIAL_TAB_CREATION_TIMEOUT_MS);
            }

            // If initial tab creation is pending, this will instead be handled when we create the
            // initial tab in #createInitialTab.
            if (!mPendingInitialTabCreation) {
                Tab currentTab = getActivityTab();
                boolean isTabNtp = isTabRegularNtp(currentTab);
                boolean isTabWebUiNtp = UrlOverrideUtils.isWebUiNtpOverrideEnabled();
                assumeNonNull(currentTab);
                if (isTabNtp && !currentTab.isNativePage() && !isTabWebUiNtp) {
                    // This will be a NTP, but the native page hasn't been created yet. Need to wait
                    // for this to be created before allowing the toolbar to draw. The WebUI NTP is
                    // not a native Tab, so we don't wait for it to be created, otherwise it hangs
                    // the rendering thread.
                    currentTab.addObserver(
                            new TabObserver() {
                                @Override
                                public void onContentChanged(Tab tab) {
                                    tab.removeObserver(this);
                                    mAppLaunchDrawBlocker.onActiveTabAvailable();
                                }
                            });
                } else {
                    mAppLaunchDrawBlocker.onActiveTabAvailable();
                }

                // During Activity recreation, delay unblocking pre-draw until the native
                // compositor swaps the first frame to avoid a blank page flash.
                if (isFromRecreating()) {
                    getCompositorViewHolderSupplier()
                            .addSyncObserverAndCallIfNonNull(
                                    cvh ->
                                            cvh.addDidSwapBuffersCallback(
                                                    mAppLaunchDrawBlocker
                                                            ::onActiveTabAvailableForRecreation));
                } else {
                    mAppLaunchDrawBlocker.onActiveTabAvailableForRecreation();
                }

                // Launch history as a resumption of a previous Chrome journey.
                maybeLaunchHistory();
            }

            if (getSavedInstanceState() != null) {
                long unfoldLatencyBeginTime =
                        getSavedInstanceState()
                                .getLong(ChromeActivity.UNFOLD_LATENCY_BEGIN_TIMESTAMP);
                if (unfoldLatencyBeginTime != 0) {
                    assumeNonNull(getWindowAndroid())
                            .setUnfoldLatencyBeginTime(unfoldLatencyBeginTime);
                }
            }

            maybeShowTabSwitcherAfterTabModelLoad(intent);
        } finally {
            TraceEvent.end("ChromeTabbedActivity.initializeState");
        }
    }

    /**
     * Checks SharedPreferences for the first launch timestamp. If not set, records the current
     * time.
     */
    private void recordFirstAppLaunchTimestampIfNeeded() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        if (prefs.readLong(ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP, -1L) == -1L) {
            // Timestamp does not exist
            long currentTimestamp = System.currentTimeMillis();
            prefs.writeLong(ChromePreferenceKeys.FIRST_CTA_START_TIMESTAMP, currentTimestamp);
        }
    }

    /**
     * Uses ApplicationStartInfo to record the temperature (Cold, Warm, Hot, Unset) of the current
     * start.
     */
    @RequiresApi(35)
    private static void recordStartupTemperature() {
        ApplicationStartInfo startInfo = StartupMetricsTracker.getCurrentApplicationStartInfo();
        if (startInfo == null) return;

        int androidStartupTemperature = startInfo.getStartType();
        @AndroidStartupTemperature int temperature;
        switch (androidStartupTemperature) {
            case ApplicationStartInfo.START_TYPE_COLD:
                temperature = AndroidStartupTemperature.COLD;
                break;
            case ApplicationStartInfo.START_TYPE_WARM:
                temperature = AndroidStartupTemperature.WARM;
                break;
            case ApplicationStartInfo.START_TYPE_HOT:
                temperature = AndroidStartupTemperature.HOT;
                break;
            case ApplicationStartInfo.START_TYPE_UNSET:
            default:
                temperature = AndroidStartupTemperature.UNSET;
                break;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "Startup.Android.Temperature", temperature, AndroidStartupTemperature.NUM_ENTRIES);
    }

    private boolean hasStartWithNativeBeenCalled() {
        int activityState = getLifecycleDispatcher().getCurrentActivityState();
        return activityState == ActivityLifecycleDispatcher.ActivityState.STARTED_WITH_NATIVE
                || activityState == ActivityLifecycleDispatcher.ActivityState.RESUMED_WITH_NATIVE;
    }

    /** Create an initial tab for cold start without restored tabs. */
    private void createInitialTab() {
        Log.i(TAG, "#createInitialTab executed.");
        mPendingInitialTabCreation = false;
        boolean incognito = mTabModelSelector.isIncognitoSelected();

        ProfileProvider profileProvider = getProfileProviderSupplier().get();
        assumeNonNull(profileProvider);
        Profile profile =
                incognito
                        ? profileProvider.getOffTheRecordProfile()
                        : profileProvider.getOriginalProfile();
        HomepageManager homepageManager =
                HomepageManager.getForProfile(profileProvider.getOriginalProfile());
        String url = null;
        GURL homepageGurl = homepageManager.getHomepageGurlForZeroTabs(incognito);

        UrlConstantResolver urlConstantResolver = UrlConstantResolverFactory.getForProfile(profile);
        // Migrate legacy NTP URLs (chrome://newtab) to the newer format
        // (chrome-native://newtab).
        if (homepageGurl.isEmpty() || UrlUtilities.isNtpUrl(homepageGurl)) {
            url = urlConstantResolver.getNtpUrl();
        } else {
            url = homepageGurl.getSpec();
        }
        getTabCreator(incognito).launchUrl(url, TabLaunchType.FROM_STARTUP);
        PartnerBrowserCustomizations.getInstance()
                .onCreateInitialTab(
                        url,
                        getLifecycleDispatcher(),
                        homepageManager::getHomepageCharacterizationHelper);

        // If we didn't call setInitialOverviewState() in onStartWithNative() because
        // mPendingInitialTabCreation was true then do so now.
        if (hasStartWithNativeBeenCalled()) {
            setInitialOverviewState();
        }

        mAppLaunchDrawBlocker.onActiveTabAvailable();
        mAppLaunchDrawBlocker.onActiveTabAvailableForRecreation();
        // Launch history as a fresh instance of Chrome.
        maybeLaunchHistory();
        if (mPendingActorFallbackRunnable != null) {
            Runnable actorFallback = mPendingActorFallbackRunnable;
            mPendingActorFallbackRunnable = null;
            actorFallback.run();
        }
    }

    private void recordExternalIntentSourceUMA(Intent intent) {
        @IntentHandler.ExternalAppId
        int externalId = IntentHandler.determineExternalIntentSource(intent, this);

        // Don't record external app page loads for intents we sent.
        if (externalId == IntentHandler.ExternalAppId.CHROME) return;
        RecordHistogram.recordEnumeratedHistogram(
                "MobileIntent.PageLoadDueToExternalApp",
                externalId,
                IntentHandler.ExternalAppId.NUM_ENTRIES);

        maybeRecordExternalAppClickInfo(externalId, intent);
    }

    private void maybeRecordExternalAppClickInfo(
            @IntentHandler.ExternalAppId int externalId, Intent intent) {
        if (externalId != ExternalAppId.PIXEL_LAUNCHER
                && externalId != ExternalAppId.SAMSUNG_LAUNCHER) {
            return;
        }

        AuxiliarySearchMetrics.maybeRecordExternalAppClickInfo(
                externalId == ExternalAppId.PIXEL_LAUNCHER
                        ? PIXEL_LAUNCHER_NAME
                        : THIRD_PARTY_LAUNCHER_NAME,
                intent);
    }

    /**
     * Records an action when a user chose to handle a URL in Chrome that could have been handled by
     * an application installed on the phone. Also records the name of that application. This
     * doesn't include generic URL handlers, such as browsers.
     */
    private static void recordAppHandlersForIntent(Intent intent) {
        List<String> packages =
                IntentUtils.safeGetStringArrayListExtra(
                        intent, ExternalNavigationHandler.EXTRA_EXTERNAL_NAV_PACKAGES);
        if (packages != null && packages.size() > 0) {
            RecordUserAction.record("MobileExternalNavigationReceived");
        }
    }

    private static void maybeRecordShareOrigin(Intent intent) {
        int shareOrigin = IntentUtils.safeGetIntExtra(intent, ShareParams.EXTRA_SHARE_ORIGIN, -1);
        if (shareOrigin >= 0) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Sharing.Android.Origin", shareOrigin, ShareDelegate.ShareOrigin.COUNT);
        }
    }

    /** Processes a url view intent. */
    private @Nullable Tab processUrlViewIntent(
            LoadUrlParams loadUrlParams,
            @TabOpenType int tabOpenType,
            @Nullable String externalAppId,
            int tabIdToBringToFront,
            Intent intent,
            @Nullable String glicConversationId) {
        if (isActivityFinishingOrDestroyed()) {
            return null;
        }
        if (isProbablyFromChrome(intent, externalAppId)) {
            RecordUserAction.record("MobileTabbedModeViewIntentFromChrome");
        } else {
            RecordUserAction.record("MobileTabbedModeViewIntentFromApp");
        }

        recordExternalIntentSourceUMA(intent);
        recordAppHandlersForIntent(intent);
        maybeRecordShareOrigin(intent);

        final String url = loadUrlParams.getUrl();
        boolean fromLauncherShortcut =
                IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_INVOKED_FROM_SHORTCUT, false);
        boolean fromAppWidget =
                IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_INVOKED_FROM_APP_WIDGET, false);
        @TipsNotificationsFeatureType
        int fromTipsNotifications =
                IntentUtils.safeGetIntExtra(
                        intent,
                        IntentHandler.EXTRA_TIPS_NOTIFICATION_FEATURE_TYPE,
                        INVALID_TIPS_NOTIFICATION_FEATURE_TYPE);
        boolean focus = false;

        // TODO(crbug.com/418106849): We should use regular tab model in case the url
        // will open in a regular tab even if the current tab model is incognito.
        TabModel tabModel = getCurrentTabModel();
        final Tab resultTab;
        switch (tabOpenType) {
            case TabOpenType.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB:
                mTabModelOrchestrator.tryToRestoreTabStateForUrl(url);
                int tabToBeClobberedIndex = TabModelUtils.getTabIndexByUrl(tabModel, url);
                Tab tabToBeClobbered = tabModel.getTabAt(tabToBeClobberedIndex);
                if (tabToBeClobbered != null) {
                    TabModelUtils.setIndex(tabModel, tabToBeClobberedIndex);
                    tabToBeClobbered.reload();
                    resultTab = tabToBeClobbered;
                } else {
                    resultTab = launchIntent(loadUrlParams, externalAppId, true, intent);
                }
                int shortcutSource =
                        intent.getIntExtra(WebappConstants.EXTRA_SOURCE, ShortcutSource.UNKNOWN);
                LaunchMetrics.recordHomeScreenLaunchIntoTab(url, shortcutSource);
                if (fromAppWidget && UrlConstants.CHROME_DINO_URL.equals(url)) {
                    RecordUserAction.record("QuickActionSearchWidget.StartDinoGame");
                }

                // Launch the tips promo, tied with the intent extra set in TipsAgent.java.
                if (fromTipsNotifications != INVALID_TIPS_NOTIFICATION_FEATURE_TYPE
                        && TipsUtils.isSupportedDeviceType()) {
                    var windowAndroid = assertNonNull(getWindowAndroid());
                    var bottomSheetController =
                            assertNonNull(mRootUiCoordinator.getBottomSheetController());
                    Profile originalProfile = getOriginalProfile();
                    mTipsPromoCoordinator =
                            new TipsPromoCoordinator(
                                    this,
                                    bottomSheetController,
                                    this::createQuickDeleteController,
                                    createBottomSheetSigninCoordinator(
                                            originalProfile,
                                            new BottomSheetSigninAndHistorySyncCoordinator
                                                    .Delegate() {},
                                            SigninAccessPoint.TIPS_NOTIFICATION),
                                    getTabCreator(/* incognito= */ false),
                                    windowAndroid,
                                    getCurrentTabModel().isIncognito(),
                                    originalProfile,
                                    () -> assumeNonNull(mLayoutManager),
                                    fromTipsNotifications);
                    mTipsPromoCoordinator.showBottomSheet();
                }
                break;
            case TabOpenType.BRING_TAB_TO_FRONT:
                // Hub search will allow archived tabs to be passed through here. In this case, CTA
                // should be warm and be in a PAUSED state in the background. This is best-effort
                // and may fail if that's not the case.
                var profile = assertNonNull(mTabModelProfileSupplier.get());
                boolean isActorIntent = IntentHandler.isActorBringToFrontIntent(intent);
                if (!isActorIntent) {
                    // For Actor bring-to-front intents on cold start, the background tab is
                    // restored and attached into TabModel asynchronously during tab state
                    // initialization.
                    // Standard tryToRestoreTabStateForId is only needed for non-Actor intents.
                    mTabModelOrchestrator.tryToRestoreTabStateForId(tabIdToBringToFront);
                    Tab selectedTab =
                            ActorTabStateHelper.selectTabAndShow(
                                    getTabModelSelector(), getLayoutManager(), tabIdToBringToFront);
                    if (selectedTab == null) {
                        final AtomicReference<@Nullable Tab> rescuedTab =
                                new AtomicReference<>(null);
                        ActorIntentRoutingHelper.maybeRescueArchivedTab(
                                this::isActivityFinishingOrDestroyed,
                                getTabModelSelector(),
                                getTabCreator(/* incognito= */ false),
                                profile,
                                tabIdToBringToFront,
                                (rescued) -> {
                                    if (rescued) {
                                        rescuedTab.set(
                                                ActorTabStateHelper.selectTabAndShow(
                                                        getTabModelSelector(),
                                                        getLayoutManager(),
                                                        tabIdToBringToFront));
                                    }
                                });
                        selectedTab = rescuedTab.get();
                    }
                    resultTab = selectedTab;
                } else {
                    resultTab = null;
                    if (tabIdToBringToFront != Tab.INVALID_TAB_ID) {
                        ActorIntentRoutingHelper.coordinateActorTabSelectionAndRescue(
                                this,
                                this::isActivityFinishingOrDestroyed,
                                getTabModelSelector(),
                                getLayoutManager(),
                                getProfileProviderSupplier(),
                                isIncognitoWindow() ? profile : profile.getOriginalProfile(),
                                tabIdToBringToFront,
                                glicConversationId,
                                ActorForegroundServiceController.getActorRoutingSource(intent),
                                getTabCreator(/* incognito= */ false),
                                () -> selectFallbackRegularTabOrCreateNew(glicConversationId));
                    }
                }
                break;
            case TabOpenType.CLOBBER_CURRENT_TAB:
                // The browser triggered the intent. This happens when clicking links which
                // can be handled by other applications (e.g. www.youtube.com links).
                Tab currentTab = getActivityTab();
                if (currentTab != null) {
                    RedirectHandlerTabHelper.updateIntentInTab(
                            currentTab, intent, /* isCustomTab= */ false);
                    currentTab.loadUrl(loadUrlParams);
                    resultTab = currentTab;
                } else {
                    resultTab = launchIntent(loadUrlParams, externalAppId, true, intent);
                }
                break;
            case TabOpenType.REUSE_APP_ID_MATCHING_TAB_ELSE_NEW_TAB:
                resultTab = launchIntent(loadUrlParams, externalAppId, false, intent);
                break;
            case TabOpenType.REUSE_TAB_MATCHING_ID_ELSE_NEW_TAB:
                int tabId =
                        IntentUtils.safeGetIntExtra(
                                intent,
                                TabOpenType.REUSE_TAB_MATCHING_ID_STRING,
                                Tab.INVALID_TAB_ID);
                if (tabId != Tab.INVALID_TAB_ID) {
                    mTabModelOrchestrator.tryToRestoreTabStateForId(tabId);
                    Tab tab = tabModel.getTabById(tabId);
                    if (tab != null) {
                        String spec = tab.getUrl().getSpec();
                        if (spec.equals(url)
                                || spec.equals(
                                        IntentUtils.safeGetStringExtra(
                                                intent,
                                                TabOpenType.REUSE_TAB_ORIGINAL_URL_STRING))) {
                            tabModel.setIndex(tabModel.indexOf(tab), TabSelectionType.FROM_USER);
                            tab.loadUrl(loadUrlParams);
                            resultTab = tab;
                        } else {
                            resultTab = launchIntent(loadUrlParams, externalAppId, false, intent);
                        }
                    } else {
                        resultTab = launchIntent(loadUrlParams, externalAppId, false, intent);
                    }
                } else {
                    resultTab = null;
                }
                break;
            case TabOpenType.OPEN_NEW_TAB:
                if (fromLauncherShortcut) {
                    recordLauncherShortcutAction(false);
                    reportNewTabShortcutUsed(false);
                }

                resultTab = launchIntent(loadUrlParams, externalAppId, true, intent);
                break;
            case TabOpenType.OPEN_NEW_INCOGNITO_TAB:
                if (!TextUtils.equals(externalAppId, getPackageName())) {
                    assert false : "Only Chrome is allowed to open incognito tabs";
                    Log.e(TAG, "Only Chrome is allowed to open incognito tabs");
                    return null;
                }

                if (!IncognitoUtils.isIncognitoModeEnabled(getOriginalProfile())) {
                    // The incognito launcher shortcut is manipulated in #onDeferredStartup(),
                    // so it's possible for a user to invoke the shortcut before it's disabled.
                    // Quick actions search widget is installed on the home screen and may
                    // need to be updated before the incognito button is removed.
                    // Opening an incognito tab while incognito mode is disabled from somewhere
                    // besides the launcher shortcut of from quick action search widget is an
                    // error.
                    if (fromAppWidget || fromLauncherShortcut) {
                        // We are using the message introduced for quick action search widget
                        // for both the widget and the launcher shortcut here.
                        Toast.makeText(
                                        ChromeTabbedActivity.this,
                                        R.string.incognito_not_available_message,
                                        Toast.LENGTH_LONG)
                                .show();
                    } else {
                        assert false : "Tried to open incognito tab while incognito disabled";
                        Log.e(TAG, "Tried to open incognito tab while incognito disabled");
                    }

                    return null;
                }

                if (url == null || url.equals(getOriginalNativeNtpUrl())) {
                    UrlConstantResolver incognitoResolver =
                            UrlConstantResolverFactory.getIncognitoResolver();
                    if (fromLauncherShortcut) {
                        resultTab =
                                getTabCreator(true)
                                        .launchUrl(
                                                incognitoResolver.getNtpUrl(),
                                                TabLaunchType.FROM_LAUNCHER_SHORTCUT);
                        recordLauncherShortcutAction(true);
                        reportNewTabShortcutUsed(true);
                    } else if (fromAppWidget) {
                        RecordUserAction.record("QuickActionSearchWidget.StartIncognito");
                        resultTab =
                                getTabCreator(true)
                                        .launchUrl(
                                                incognitoResolver.getNtpUrl(),
                                                TabLaunchType.FROM_APP_WIDGET);
                    } else if (IncognitoTabLauncher.didCreateIntent(intent)) {
                        resultTab =
                                getTabCreator(true)
                                        .launchUrl(
                                                incognitoResolver.getNtpUrl(),
                                                TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB);
                        if (IncognitoTabLauncher.shouldFocusOmnibox(intent)) {
                            // Since the Tab is created in the foreground, its View will gain
                            // focus, and since the Tab and the URL bar are not yet in the same
                            // View hierarchy, setting the URL bar's focus here won't clear the
                            // Tab's focus. When the Tab is added to the hierarchy, we want the
                            // URL bar to retain focus, so we clear the Tab's focus here.
                            assumeNonNull(resultTab);
                            assumeNonNull(resultTab.getView()).clearFocus();
                            focus = true;
                        }

                        IncognitoTabLauncher.recordUse();
                    } else {
                        // Used by the Account management screen to open a new incognito tab.
                        // Account management screen collects its metrics separately.
                        resultTab =
                                getTabCreator(true)
                                        .launchUrl(
                                                incognitoResolver.getNtpUrl(),
                                                TabLaunchType.FROM_CHROME_UI,
                                                intent,
                                                mIntentHandlingTimeMs);
                    }
                } else {
                    resultTab = launchIntent(loadUrlParams, externalAppId, true, intent);
                }
                break;
            default:
                assert false : "Unknown TabOpenType: " + tabOpenType;
                resultTab = null;
                break;
        }

        var toolbarManager = assumeNonNull(getToolbarManager());
        if (focus) {
            toolbarManager.beginFuseboxInput(
                    new AutocompleteInput(OmniboxFocusReason.LAUNCH_NEW_INCOGNITO_TAB));
        } else {
            toolbarManager.endFuseboxInput();
        }

        if (tabModel.getCount() > 0 && isInOverviewMode() && !isTablet()) {
            // Hides the overview page to ensure proper layout change signals are sent.
            hideOverview(/* animate= */ false);
        }
        maybeAttachSendTabToSelfObservers(resultTab, intent, loadUrlParams);
        HandoffController.maybeRestoreHandoffState(resultTab, intent, loadUrlParams);

        return resultTab;
    }

    private void maybeAttachSendTabToSelfObservers(
            @Nullable Tab resultTab, Intent intent, LoadUrlParams loadUrlParams) {
        if (resultTab != null
                && IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_FROM_SEND_TAB_TO_SELF, false)
                && IntentUtils.isTrustedIntentFromSelf(intent)) {
            SendTabToSelfMetricsRecorder.attachScrollObserverToTab(
                    resultTab, loadUrlParams.getInternalScrollToTextFragment());
            byte[] pageContext =
                    IntentUtils.safeGetByteArrayExtra(
                            intent, IntentHandler.EXTRA_SEND_TAB_TO_SELF_PAGE_CONTEXT);
            if (pageContext != null) {
                SendTabToSelfAndroidBridge.fillWebContents(
                        resultTab, pageContext, loadUrlParams.getUrl());
            }
        }
    }

    private void selectFallbackRegularTabOrCreateNew(@Nullable String glicConversationId) {
        if (isActivityFinishingOrDestroyed() || isIncognitoWindow()) return;
        if (mPendingInitialTabCreation) {
            mPendingActorFallbackRunnable =
                    () -> selectFallbackRegularTabOrCreateNew(glicConversationId);
            return;
        }

        ActorIntentRoutingHelper.selectFallbackRegularTabAndInvokeGlic(
                this,
                getTabModelSelector(),
                getLayoutManager(),
                getProfileProviderSupplier(),
                getTabCreator(/* incognito= */ false),
                glicConversationId);
    }

    private boolean isProbablyFromChrome(Intent intent, @Nullable String externalAppId) {
        // To determine if the processed intent is from Chrome, check for any of the following:
        // 1.) The authentication token that will be added to trusted intents.
        // 2.) The app ID matches Chrome.  This value can be spoofed by other applications, but
        //     in cases where we were not able to add the authentication token this is our only
        //     indication the intent was from Chrome.
        return IntentHandler.wasIntentSenderChrome(intent)
                || TextUtils.equals(externalAppId, getPackageName());
    }

    private void maybeLaunchHistory() {
        // Can be launched as (1) a fresh instance of Chrome (2) a new intent on an already running
        // instance of Chrome or (3) a resumption of a previous Chrome journey.
        if (!HistoryFeatures.isAppSpecificHistoryEnabled()) return;

        boolean shouldLaunchHistory =
                IntentUtils.safeGetBooleanExtra(
                        getIntent(), IntentHandler.EXTRA_OPEN_HISTORY, false);
        if (!shouldLaunchHistory) return;

        getProfileProviderSupplier()
                .runSyncOrOnAvailable(
                        (ProfileProvider provider) ->
                                // History page is always empty if the current tab is incognito.
                                // Ensure the profile flips to the regular one when showing the
                                // history page.
                                HistoryManagerUtils.showHistoryManager(
                                        getWindowAndroid(),
                                        getActivityTab(),
                                        provider.getOriginalProfile()));
    }

    private boolean maybeLaunchDraggedTabOrGroupInWindow(Intent intent) {
        @Nullable TabGroupMetadata tabGroupMetadata = IntentHandler.getTabGroupMetadata(intent);
        if (tabGroupMetadata != null) {
            return maybeLaunchDraggedTabGroupInWindow(intent, tabGroupMetadata);
        }
        if (intent.hasExtra(IntentHandler.EXTRA_MULTI_TAB_REPARENTING_METADATA)) {
            return maybeLaunchDraggedMultiTabInWindow(intent);
        }
        return maybeLaunchDraggedTabInWindow(intent);
    }

    private boolean maybeLaunchDraggedTabInWindow(Intent intent) {
        int draggedTabId =
                IntentUtils.safeGetIntExtra(
                        intent, IntentHandler.EXTRA_DRAGGED_TAB_ID, Tab.INVALID_TAB_ID);
        if (draggedTabId == Tab.INVALID_TAB_ID) return false;
        if (!IntentHandler.wasIntentSenderChrome(intent)) return false;
        if (mMultiInstanceManager == null) return false;

        // |draggedTabId| is retrieved from the activity the tab is being dragged from.
        int windowId =
                IntentUtils.safeGetIntExtra(
                        intent, IntentHandler.EXTRA_DRAGDROP_TAB_WINDOW_ID, INVALID_WINDOW_ID);
        Tab tab = TabWindowManagerSingleton.getInstance().getTabById(draggedTabId, windowId);
        if (tab == null) {
            RecordHistogram.recordBooleanHistogram(HISTOGRAM_DRAGGED_TAB_OPENED_NEW_WINDOW, false);
            return false;
        }
        boolean isTabInGroup = tab.getTabGroupId() != null;

        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabsToWindowByIdChecked(
                        mWindowId,
                        Collections.singletonList(tab),
                        /* destTabIndex= */ 0,
                        /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                        /* bringToFront= */ true);

        if (isTabInGroup) RecordUserAction.record("MobileToolbarReorderTab.TabRemovedFromGroup");
        RecordHistogram.recordBooleanHistogram(HISTOGRAM_DRAGGED_TAB_OPENED_NEW_WINDOW, true);
        DragDropMetricUtils.recordDragDropType(
                ChromeDragDropUtils.getDragDropTypeFromIntent(intent),
                /* isTabGroup= */ false,
                /* isMultiTab= */ false);
        return true;
    }

    private boolean maybeLaunchDraggedMultiTabInWindow(Intent intent) {
        MultiTabMetadata multiTabMetadata = IntentHandler.getMultiTabMetadata(intent);
        assumeNonNull(multiTabMetadata);
        ArrayList<Integer> draggedTabIds = multiTabMetadata.tabIds;
        if (draggedTabIds.isEmpty()) return false;

        if (!IntentHandler.wasIntentSenderChrome(intent)) return false;
        if (mMultiInstanceManager == null) return false;

        // |draggedTabId| is retrieved from the activity the tab is being dragged from.
        int windowId =
                IntentUtils.safeGetIntExtra(
                        intent, IntentHandler.EXTRA_DRAGDROP_TAB_WINDOW_ID, INVALID_WINDOW_ID);
        List<Tab> tabs = new ArrayList<>();
        TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstance();
        for (int draggedTabId : draggedTabIds) {
            Tab tab = tabWindowManager.getTabById(draggedTabId, windowId);
            if (tab != null) {
                tabs.add(tab);
            }
        }

        if (tabs.isEmpty()) {
            return false;
        }

        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabsToWindowByIdChecked(
                        mWindowId,
                        tabs,
                        /* destTabIndex= */ 0,
                        /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                        /* bringToFront= */ true);

        DragDropMetricUtils.recordDragDropType(
                ChromeDragDropUtils.getDragDropTypeFromIntent(intent),
                /* isTabGroup= */ false,
                /* isMultiTab= */ true);
        return true;
    }

    private boolean maybeLaunchDraggedTabGroupInWindow(
            Intent intent, TabGroupMetadata tabGroupMetadata) {
        @UrlIntentSource
        int intentSource =
                IntentUtils.safeGetIntExtra(
                        intent, IntentHandler.EXTRA_URL_DRAG_SOURCE, UrlIntentSource.UNKNOWN);
        if (intentSource != UrlIntentSource.TAB_GROUP_IN_STRIP) return false;
        if (mMultiInstanceManager == null) return false;

        // The metadata was attached as part of a drag and drop operation, so detach the target
        // group and reparent them to this instance now.
        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabGroupToWindowByIdChecked(
                        mWindowId,
                        tabGroupMetadata,
                        /* destTabIndex= */ 0,
                        /* bringToFront= */ true);
        DragDropMetricUtils.recordDragDropType(
                ChromeDragDropUtils.getDragDropTypeFromIntent(intent),
                /* isTabGroup= */ true,
                /* isMultiTab= */ false);
        return true;
    }

    @Override
    protected @Nullable Bundle transformSavedInstanceStateForOnCreate(
            @Nullable Bundle savedInstanceState) {
        if (!ProfileManager.isInitialized()) {
            // Pass null to Activity.onCreate() so that it doesn't automatically restore the
            // FragmentManager state before native is initialized, as restored fragments (such as
            // SettingsPage) may depend on native/profile and crash during onCreate(). This is the
            // same approach used by FirstRunActivity. Fragments will be recreated when tabs are
            // restored after asynchronous native initialization completes. The original saved
            // instance state is still available via getSavedInstanceState().
            return null;
        }
        return savedInstanceState;
    }

    boolean getHadCipherDataForTesting() {
        return mHadCipherData;
    }

    @VisibleForTesting
    void restoreSessionStateCryptor() {
        SessionStateCryptor sessionStateCryptor = getSessionStateCryptor();
        boolean hadCipherData = false;
        if (shouldPersistAcrossReboots()) {
            PersistableBundle persistentState = getPersistentInstanceState();
            if (persistentState != null) {
                // Only restore incognito state if the data was persisted for an app update.
                // It is possible for an app update to follow a device reboot, before the app is
                // restored by the OS. In this case, the OS drops and clears the PersistableBundle
                // from the device reboot when applying the app update. This ensures that state
                // should not be restored incorrectly if an app update immediately after a reboot
                // "hides" the occurrence of the reboot, as incognito state should not be restored
                // after a reboot.
                if (isFromUpdate(persistentState)) {
                    hadCipherData =
                            sessionStateCryptor.restoreFromPersistableBundle(persistentState);
                    if (ChromeFeatureList.sPersistAcrossRebootsDebugLogs.isEnabled()) {
                        Log.i(TAG_PERSIST_ACROSS_REBOOTS, "Restored persistent incognito cipher.");
                    }
                } else {
                    // TODO(crbug.com/474346053): Refactor where the keys are declared and which
                    //  classes handle cleaning up incognito state.
                    sessionStateCryptor.clearPersistentIncognitoState(persistentState);
                    persistentState.remove(KEY_IS_INCOGNITO_REAUTH_PENDING);
                    persistentState.remove(IS_INCOGNITO_SELECTED);
                    if (ChromeFeatureList.sPersistAcrossRebootsDebugLogs.isEnabled()) {
                        Log.i(TAG_PERSIST_ACROSS_REBOOTS, "Cleared persistent incognito cipher.");
                    }
                }
            }
        }
        if (!hadCipherData) {
            hadCipherData = sessionStateCryptor.restoreFromBundle(getSavedInstanceState());
        }
        mHadCipherData = hadCipherData;
    }

    @Initializer
    @Override
    public void performPreInflationStartup() {
        // Restore encryption keys before super.performPreInflationStartup() so RootUiCoordinator
        // sees cleaned persistent incognito state after non-update launches. Restoring here also
        // ensures ActiveTabCache and TabStateStore see restored keys before initializeState()
        // runs, rather than relying on IncognitoRestoreAppLaunchDrawBlocker on Android R+.
        restoreSessionStateCryptor();
        super.performPreInflationStartup();

        if (isMainIntentLaunchPreOnResume()) {
            StartupLatencyInjector startupLatencyInjector = new StartupLatencyInjector();
            startupLatencyInjector.maybeInjectLatency();
        }

        if (isColdStart()) {
            // Decide whether to record startup UMA histograms. This is done early in the main
            // Activity.onCreate() to avoid recording navigation delays when they require user input
            // to proceed.
            setTrackColdStartupMetrics(true);
            // Enable Paint Preview only on a cold start. This way the Paint preview is most useful
            // by being much faster than the real load of the page. Also cold start detection
            // excludes user interactions changing the course of restoring the page.
            StartupPaintPreviewHelper.enableShowOnRestore();
        }

        maybeRegisterIncognitoTabHost();
        StartupPaintPreviewHelperSupplier.attach(
                assumeNonNull(getWindowAndroid()).getUnownedUserDataHost(),
                mStartupPaintPreviewHelperSupplier);
        QuickDeleteControllerProvider.attach(
                assumeNonNull(getWindowAndroid()), mQuickDeleteControllerFactory);
        mDseNewTabUrlManager = new DseNewTabUrlManager(mTabModelProfileSupplier);

        mHubProvider = createHubProvider();

        Intent intent = getIntent();
        int newWindowAppSource =
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN);
        TabbedStartupCoordinator.onWindowCreated(mWindowId, newWindowAppSource);
    }

    @Override
    protected RootUiCoordinator createRootUiCoordinator() {
        var windowAndroid = assertNonNull(getWindowAndroid());
        var edgeToEdgeManager = assertNonNull(getEdgeToEdgeManager());
        return new TabbedRootUiCoordinator(
                this,
                this::onOmniboxFocusChanged,
                getShareDelegateSupplier(),
                getActivityTabProvider(),
                mTabModelProfileSupplier,
                mBookmarkModelSupplier,
                mTabBookmarkerSupplier,
                getTabModelSelectorSupplier(),
                mTabSwitcherSupplier,
                mIncognitoTabSwitcherSupplier,
                mHubManagerSupplier,
                mIntentMetadataOneshotSupplier,
                mLayoutStateProviderSupplier,
                getBrowserControlsManager(),
                windowAndroid,
                getActivityResultTracker(),
                getChromeAndroidTaskSupplier(),
                getLifecycleDispatcher(),
                getMultiWindowModeStateDispatcher(),
                getLayoutManagerSupplier(),
                /* menuOrKeyboardActionController= */ this,
                this::getActivityThemeColor,
                getModalDialogManagerSupplier().asNonNull(),
                /* appMenuBlocker= */ this,
                this::supportsAppMenu,
                getTabCreatorManagerSupplier(),
                getFullscreenManager(),
                getCompositorViewHolderSupplier(),
                getTabContentManagerSupplier(),
                getSnackbarManagerSupplier(),
                mEdgeToEdgeControllerSupplier,
                mTransitiveTopInsetProvider,
                mBottomChinSupplier,
                mTopScalpSupplier,
                getActivityType(),
                this::isInOverviewMode,
                /* appMenuDelegate= */ this,
                /* statusBarColorProvider= */ this,
                getEphemeralTabCoordinatorSupplier(),
                getIntentRequestTracker(),
                getInsetObserver(),
                this::backShouldCloseTab,
                this::sendToBackground,
                // TODO(sinansahin): This currently only checks for incognito extras in the intent.
                // We should make it more robust by using more signals.
                IntentHandler.hasAnyIncognitoExtra(getIntent().getExtras()),
                mBackPressManager,
                mDragHandlerManager,
                getSavedInstanceState(),
                getPersistentInstanceState(),
                mMultiInstanceManager,
                mManualFillingComponentSupplier,
                edgeToEdgeManager,
                mBookmarkManagerOpenerSupplier,
                getXrSpaceModeObservableSupplier(),
                mInactivityTrackerSupplier,
                getBottomBarHostManager(),
                createVerticalTabsActionDelegate(),
                mUrlBarVisibleSupplier,
                mAppLaunchDrawBlocker::onTabLayoutAvailable,
                this::isWarmOnResume,
                this::getLaunchCause);
    }

    @Override
    protected OneshotSupplier<SystemBarColorHelper> createSystemBarColorHelperSupplier() {
        if (EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()) {
            mSystemBarColorHelperSupplier.set(
                    new ChromeSystemBarColorHelper(
                            ensureEdgeToEdgeLayoutCoordinator(),
                            mBottomChinSupplier,
                            mTopScalpSupplier));
            return mSystemBarColorHelperSupplier;
        }
        return mBottomChinSupplier;
    }

    @Override
    protected int getControlContainerLayoutId() {
        return R.layout.control_container;
    }

    @Override
    protected int getToolbarLayoutId() {
        return isTablet() ? R.layout.toolbar_tablet : R.layout.toolbar_phone;
    }

    @Override
    protected int getToolbarLayoutHeightResId() {
        return R.dimen.toolbar_height_no_shadow;
    }

    @Override
    public void performPostInflationStartup() {
        super.performPostInflationStartup();

        if (isFinishing()) return;

        TabModelSelector tabModelSelector = getTabModelSelector();
        IncognitoProfileDestroyer.observeTabModelSelector(tabModelSelector);
        IncognitoNotificationPresenceController.observeTabModelSelector(tabModelSelector);

        // Don't show the keyboard until user clicks in.
        getWindow()
                .setSoftInputMode(
                        WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN
                                | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);

        mContentContainer = findViewById(android.R.id.content);
        mControlContainer = findViewById(R.id.control_container);
        if (mControlContainer != null) {
            mControlContainer.setXrSpaceModeObservableSupplierMaybe(
                    getXrSpaceModeObservableSupplier());
        }

        Supplier<Boolean> dialogVisibilitySupplier =
                () -> {
                    // Return true if dialog from either tab switcher or tab strip is visible.
                    ToolbarManager toolbarManager = getToolbarManager();
                    assumeNonNull(toolbarManager);
                    TabGroupUi tabGroupUi = toolbarManager.getTabGroupUi();
                    boolean isDialogVisible =
                            tabGroupUi != null && tabGroupUi.isTabGridDialogVisible();

                    TabSwitcher switcher = mTabSwitcherSupplier.get();
                    if (switcher == null) {
                        // The grid tab switcher may be lazily initialized; early out if it isn't
                        // ready.
                        return isDialogVisible;
                    }

                    Supplier<Boolean> tabSwitcherDialogVisibilitySupplier =
                            switcher.getTabGridDialogVisibilitySupplier();

                    if (tabSwitcherDialogVisibilitySupplier != null) {
                        isDialogVisible |= tabSwitcherDialogVisibilitySupplier.get();
                    }
                    var incognitoTabSwitcher = mIncognitoTabSwitcherSupplier.get();
                    if (incognitoTabSwitcher != null) {
                        var incognitoDialogVisibilitySupplier =
                                incognitoTabSwitcher.getTabGridDialogVisibilitySupplier();
                        if (incognitoDialogVisibilitySupplier != null) {
                            isDialogVisible |= incognitoDialogVisibilitySupplier.get();
                        }
                    }
                    return isDialogVisible;
                };

        mUndoBarPopupController =
                new TabUndoBarController(
                        this,
                        mTabModelSelector,
                        this,
                        dialogVisibilitySupplier,
                        this::getTabGroupUiActionHandler);

        mInactivityTrackerSupplier.set(
                new ChromeInactivityTracker(
                        ChromePreferenceKeys.TABBED_ACTIVITY_LAST_BACKGROUNDED_TIME_MS_PREF));
        TabUsageTracker.initialize(this.getLifecycleDispatcher(), tabModelSelector);
        TabGroupUsageTracker.initialize(
                this.getLifecycleDispatcher(), tabModelSelector, this::isWarmOnResume);

        var windowAndroid = assertNonNull(getWindowAndroid());
        StartupPaintPreviewHelper paintPreviewHelper =
                new StartupPaintPreviewHelper(
                        windowAndroid,
                        getOnCreateTimestampMs(),
                        getBrowserControlsManager(),
                        getTabModelSelector(),
                        () ->
                                getToolbarManager() == null
                                        ? null
                                        : getToolbarManager().getProgressBarCoordinator());
        mStartupPaintPreviewHelperSupplier.set(paintPreviewHelper);
        assumeNonNull(getStartupMetricsTracker()).registerPaintPreviewObserver(paintPreviewHelper);
        maybeRegisterHomeModules();
        WebUiPreloadManager.maybePreload(
                getLifecycleDispatcher(),
                getWindowAndroid(),
                getProfileProviderSupplier(),
                getSupportedProfileType(),
                isTablet(),
                assumeNonNull(getStartupMetricsTracker()).getActivityStartTimeMs());
    }

    private void maybeRegisterHomeModules() {
        ModuleRegistry moduleRegistry = new ModuleRegistry(getLifecycleDispatcher());
        SingleTabModuleBuilder singleTabModuleBuilder =
                new SingleTabModuleBuilder(
                        this,
                        getTabModelSelectorSupplier(),
                        getTabContentManagerSupplier(),
                        SetupListModuleUtils::isSetupListActive);
        moduleRegistry.registerModule(ModuleType.SINGLE_TAB, singleTabModuleBuilder);

        PriceChangeModuleBuilder priceChangeModuleBuilder =
                new PriceChangeModuleBuilder(this, mTabModelSelector);
        moduleRegistry.registerModule(ModuleType.PRICE_CHANGE, priceChangeModuleBuilder);

        SafetyHubMagicStackBuilder safetyHubMagicStackBuilder =
                new SafetyHubMagicStackBuilder(
                        this,
                        getProfileProviderSupplier(),
                        mTabModelSelector,
                        getModalDialogManagerSupplier().asNonNull());
        moduleRegistry.registerModule(ModuleType.SAFETY_HUB, safetyHubMagicStackBuilder);

        // Fetch and register the appropriate collection of educational tip or setup list modules.
        HomeTipsModulesProvider.registerTipModules(
                createEducationTipModuleActionDelegate(), moduleRegistry);

        // The AuxiliarySearchControllerFactory#setIsTablet() must be called before using the
        // builder which checks AuxiliarySearchControllerFactory#isEnabled().
        var windowAndroid = assertNonNull(getWindowAndroid());
        AuxiliarySearchControllerFactory.getInstance()
                .setIsTablet(DeviceFormFactor.isWindowOnTablet(windowAndroid));
        AuxiliarySearchModuleBuilder auxiliarySearchModuleBuilder =
                new AuxiliarySearchModuleBuilder(
                        this,
                        () ->
                                SettingsNavigationFactory.createSettingsNavigation()
                                        .startSettings(this, TabsSettings.class));
        moduleRegistry.registerModule(ModuleType.AUXILIARY_SEARCH, auxiliarySearchModuleBuilder);

        mModuleRegistrySupplier.set(moduleRegistry);
    }

    @VisibleForTesting
    EducationTipModuleActionDelegate createEducationTipModuleActionDelegate() {
        return new EducationTipModuleActionDelegate() {
            @Override
            public Context getContext() {
                return ChromeTabbedActivity.this;
            }

            @Override
            public TabModelSelector getTabModelSelector() {
                return mTabModelSelector;
            }

            @Override
            public BottomSheetController getBottomSheetController() {
                return assertNonNull(mRootUiCoordinator.getBottomSheetController());
            }

            @Override
            public void openHubPane(int paneId) {
                if (mLayoutManager == null || TabSwitcherUtils.isGridTabSwitcherDisabled()) return;

                // Opens the tab switcher and displays a specific pane.
                HubShowPaneHelper hubShowPaneHelper = mHubProvider.getHubShowPaneHelper();
                hubShowPaneHelper.setPaneToShow(paneId);
                TabSwitcherUtils.showHubLayout(
                        mLayoutManager, /* animate= */ false, HubShowReason.EDUCATIONAL_TIP);
            }

            @Override
            public void openTabGroupIphDialog() {
                if (TabSwitcherUtils.isGridTabSwitcherDisabled()) return;

                var modalDialogManager = assertNonNull(getModalDialogManager());
                TabGridIphDialogCoordinator tabGridIphDialogCoordinator =
                        new TabGridIphDialogCoordinator(
                                ChromeTabbedActivity.this, modalDialogManager);
                tabGridIphDialogCoordinator.setParentView(mCompositorViewHolder);

                TabSwitcherUtils.showHubLayout(
                        assumeNonNull(mLayoutManager),
                        /* animate= */ false,
                        HubShowReason.EDUCATIONAL_TIP);
                tabGridIphDialogCoordinator.showIph();
            }

            @Override
            public void openAndHighlightQuickDeleteMenuItem() {
                // Opens the app menu and highlights the quick delete menu item.
                assumeNonNull(mRootUiCoordinator.getAppMenuHandler())
                        .setMenuHighlight(R.id.quick_delete_menu_id);
                getMenuOrKeyboardActionController()
                        .onMenuOrKeyboardAction(R.id.show_menu, /* fromMenu= */ false);
            }

            @Override
            public void openNtpThemeCustomizationBottomSheet(Profile profile) {
                var bottomSheetController =
                        assertNonNull(mRootUiCoordinator.getBottomSheetController());
                var windowAndroid = assertNonNull(getWindowAndroid());
                NtpCustomizationCoordinator coordinator =
                        NtpCustomizationCoordinatorFactory.getInstance()
                                .create(
                                        ChromeTabbedActivity.this,
                                        bottomSheetController,
                                        () -> profile,
                                        NtpCustomizationCoordinator.BottomSheetType.THEME,
                                        windowAndroid,
                                        mModuleRegistrySupplier.get(),
                                        getSnackbarManager());
                coordinator.showBottomSheet();
            }

            @Override
            public void optInToTipsNotifications() {
                TipsUtils.acceptOptIn(
                        ChromeTabbedActivity.this,
                        ChromeSharedPreferences.getInstance(),
                        enabled -> {
                            if (isActivityFinishingOrDestroyed()) return;

                            if (enabled) {
                                TipsUtils.showOptInSnackbar(
                                        ChromeTabbedActivity.this, getSnackbarManager());
                            } else {
                                TipsUtils.launchTipsNotificationsSettings(
                                        ChromeTabbedActivity.this);
                            }
                        });
            }

            @Override
            public void showHistorySyncOptInLegacy(
                    Profile profile, Runnable dismissHistorySyncModuleCallback) {
                BottomSheetSigninAndHistorySyncConfig bottomSheetConfig =
                        createHistorySyncBottomSheetConfig();

                @Nullable Intent intent =
                        SigninAndHistorySyncActivityLauncherImpl.get()
                                .createBottomSheetSigninIntentOrShowErrorLegacy(
                                        ChromeTabbedActivity.this,
                                        profile,
                                        bottomSheetConfig,
                                        SigninAccessPoint.HISTORY_SYNC_EDUCATIONAL_TIP);

                if (intent != null) {
                    WindowAndroid windowAndroid = ChromeTabbedActivity.this.getWindowAndroid();
                    assumeNonNull(windowAndroid);
                    windowAndroid.showIntent(
                            intent,
                            (_, _) -> {
                                if (getContext() != null) {
                                    dismissHistorySyncModuleCallback.run();
                                }
                            },
                            null);
                }
            }

            @Override
            public BottomSheetSigninAndHistorySyncConfig createHistorySyncBottomSheetConfig() {
                return new BottomSheetSigninAndHistorySyncConfig.Builder(
                                createAccountPickerStrings(),
                                BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode.NO_SIGNIN,
                                BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode
                                        .DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.REQUIRED,
                                getContext().getString(R.string.history_sync_title),
                                getContext().getString(R.string.history_sync_subtitle))
                        .build();
            }

            private AccountPickerBottomSheetStrings createAccountPickerStrings() {
                String title = getString(R.string.signin_account_picker_bottom_sheet_title);
                String subtitle =
                        getString(R.string.signin_account_picker_bottom_sheet_benefits_subtitle);
                return new AccountPickerBottomSheetStrings.Builder(title)
                        .setSubtitleString(subtitle)
                        .build();
            }

            @Override
            public int getTabCountForRelaunchFromPersistentStore() {
                return MultiWindowUtils.getTabCountForRelaunchFromPersistentStore(mWindowId);
            }

            @Override
            public BottomSheetSigninAndHistorySyncCoordinator
                    createBottomSheetSigninAndHistorySyncCoordinator(
                            Profile profile,
                            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate,
                            @SigninAccessPoint int accessPoint) {
                return createBottomSheetSigninCoordinator(profile, delegate, accessPoint);
            }

            @Override
            public boolean supportCustomizedNtpTheme() {
                var windowAndroid = assertNonNull(getWindowAndroid());
                return NtpCustomizationPromoManager.canTriggerCustomizationPromo(
                        windowAndroid, getTabletMode().isTablet);
            }

            @Override
            public boolean isFuseboxGuidedTourEligible(Profile profile) {
                return FuseboxFeatureUtils.isFuseboxGuidedTourEligible(
                        ChromeTabbedActivity.this, profile);
            }

            @Override
            public void startFuseboxGuidedTour() {
                assumeNonNull(getToolbarManager())
                        .beginFuseboxInput(
                                new AutocompleteInput(OmniboxFocusReason.FUSEBOX_GUIDED_TOUR));
            }
        };
    }

    private VerticalTabsActionDelegate createVerticalTabsActionDelegate() {
        return new VerticalTabsActionDelegate() {
            @Override
            public void openTabSearch() {
                if (mRootUiCoordinator != null) {
                    ((TabbedRootUiCoordinator) mRootUiCoordinator)
                            .showTabSearchOverlay(TabSearchEntryPoint.VERTICAL_TABS);
                }
            }

            @Override
            public void openHubSearch() {
                if (TabSwitcherUtils.isGridTabSwitcherDisabled()) return;
                showHubSearch();
            }
        };
    }

    /** Opens tab search in the hub. */
    private void showHubSearch() {
        mHubSearchClient.requestOmniboxForResult(
                mHubSearchClient
                        .newIntentBuilder()
                        .setPageUrl(new GURL(UrlConstantResolver.getOriginalNtpUrl()))
                        .setIncognito(mTabModelSelector.isIncognitoSelected())
                        .setProfile(mTabModelSelector.getCurrentModel().getProfile())
                        .setResolutionType(ResolutionType.OPEN_IN_CHROME)
                        .build());
        RecordUserAction.record("MobileMenuTabSearch");
    }

    private BottomSheetSigninAndHistorySyncCoordinator createBottomSheetSigninCoordinator(
            Profile profile,
            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate,
            @SigninAccessPoint int accessPoint) {
        OneshotSupplierImpl<Profile> profileSupplier = new OneshotSupplierImpl<>();
        profileSupplier.set(profile);
        var windowAndroid = assertNonNull(getWindowAndroid());
        return SigninAndHistorySyncActivityLauncherImpl.get()
                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                        windowAndroid,
                        ChromeTabbedActivity.this,
                        getActivityResultTracker(),
                        delegate,
                        DeviceLockActivityLauncherImpl.get(),
                        profileSupplier,
                        mRootUiCoordinator.getBottomSheetControllerSupplier().asNonNull(),
                        getModalDialogManagerSupplier().asNonNull(),
                        SupplierUtils.of(getSnackbarManager()),
                        accessPoint);
    }

    private boolean shouldIgnoreIntent() {
        if (mShouldIgnoreIntent == null) {
            // We call this only once to give a consistent view of whether the intent should be
            // ignored during startup as this function depends on transient state like whether the
            // screen is on.
            mShouldIgnoreIntent = IntentHandler.shouldIgnoreIntent(getIntent(), this);
        }
        return mShouldIgnoreIntent;
    }

    @Initializer
    @Override
    protected TabModelOrchestrator createTabModelOrchestrator() {
        boolean tabMergingEnabled =
                mMultiInstanceManager != null && mMultiInstanceManager.isTabModelMergingEnabled();
        mTabModelOrchestrator =
                new TabbedModeTabModelOrchestrator(
                        tabMergingEnabled,
                        getLifecycleDispatcher(),
                        getSessionStateCryptor(),
                        () -> mIsRecreating,
                        isFromRecreating(),
                        getDeferredStartupPostedSupplier());
        mTabModelStartupInfoSupplier = ObservableSuppliers.createMonotonic();
        mTabModelOrchestrator.setStartupInfoObservableSupplier(mTabModelStartupInfoSupplier);
        return mTabModelOrchestrator;
    }

    @Initializer
    @Override
    protected void createTabModels() {
        assert mTabModelSelector == null;
        assert mWindowId != INVALID_WINDOW_ID;
        assert mSupportedProfileType != SupportedProfileType.UNSET;

        Bundle savedInstanceState = getSavedInstanceState();
        PersistableBundle persistentState = getPersistentInstanceState();

        // We determine SupportedProfileType in onPreCreate().
        // We determine the model as soon as possible so every systems get initialized coherently.
        boolean isIncognitoSelectedInSavedState =
                savedInstanceState != null
                        && savedInstanceState.getBoolean(IS_INCOGNITO_SELECTED, false);
        boolean isIncognitoSelectedInPersistentState =
                shouldPersistAcrossReboots()
                        && persistentState != null
                        && persistentState.getBoolean(IS_INCOGNITO_SELECTED, false);
        Intent intent = getIntent();
        boolean startedAsNewIncognitoWindow =
                savedInstanceState == null
                        && persistentState == null
                        && intent != null
                        && IntentHandler.wasIntentSenderChrome(intent)
                        && IntentUtils.safeGetBooleanExtra(
                                intent, BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false);
        boolean startIncognito =
                (mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD)
                        || (mSupportedProfileType == SupportedProfileType.MIXED
                                && (isIncognitoSelectedInSavedState
                                        || isIncognitoSelectedInPersistentState
                                        || startedAsNewIncognitoWindow));

        mNextTabPolicySupplier = new ChromeNextTabPolicySupplier(mLayoutStateProviderSupplier);

        var modalDialogManager = assertNonNull(getModalDialogManager());
        boolean tabModelWasCreated =
                mTabModelOrchestrator.createTabModels(
                        this,
                        modalDialogManager,
                        (ActivityProfileProvider) getProfileProviderSupplier(),
                        this,
                        mNextTabPolicySupplier,
                        mMismatchedIndicesHandler,
                        mWindowId,
                        mSupportedProfileType);
        if (!tabModelWasCreated) {
            finishAndRemoveTask();
            return;
        }

        if (mMultiInstanceManager != null) {
            int assignedIndex = TabWindowManagerSingleton.getInstance().getIdForWindow(this);
            int taskId = ApplicationStatus.getTaskId(this);
            mMultiInstanceManager.initialize(assignedIndex, taskId, mSupportedProfileType);
        }

        mTabModelSelector = assertNonNull(mTabModelOrchestrator.getTabModelSelector());
        mTabModelSelectorObserver =
                new TabModelSelectorObserver() {
                    @Override
                    public void onTabStateInitialized() {
                        if (mMultiInstanceManager != null) {
                            mMultiInstanceManager.onTabStateInitialized();
                        }
                    }
                };
        mTabModelSelector.addObserver(mTabModelSelectorObserver);

        mNavigationFinishedObserver =
                new TabModelSelectorTabObserver(mTabModelSelector) {
                    @Override
                    public void onDidFinishNavigationInPrimaryMainFrame(
                            Tab tab, NavigationHandle navigation) {
                        if (!navigation.hasCommitted()) return;

                        // Show the sync error message even if the navigation happened on incognito.
                        Profile profile = getOriginalProfile();

                        try (TraceEvent e =
                                TraceEvent.scoped("CheckSyncErrorOnDidFinishNavigation")) {
                            var windowAndroid = assertNonNull(getWindowAndroid());
                            SyncErrorMessage.maybeShowMessageUi(windowAndroid, profile);
                        }
                    }
                };
        if (startIncognito) mTabModelSelector.selectModel(true);
    }

    public @Nullable TabModelSelectorObserver getTabModelSelectorObserverForTesting() {
        return mTabModelSelectorObserver;
    }

    public boolean getCreatedTabOnStartupForTesting() {
        return mCreatedTabOnStartup;
    }

    public void setCreatedTabOnStartupForTesting(boolean createdTabOnStartup) {
        mCreatedTabOnStartup = createdTabOnStartup;
    }

    @Override
    protected LaunchCauseMetrics createLaunchCauseMetrics() {
        return new TabbedActivityLaunchCauseMetrics(this);
    }

    @Override
    public AppMenuPropertiesDelegate createAppMenuPropertiesDelegate() {
        var toolbarManager = assertNonNull(getToolbarManager());
        var modalDialogManager = assertNonNull(getModalDialogManager());
        return new TabbedAppMenuPropertiesDelegate(
                this,
                getActivityTabProvider(),
                getMultiWindowModeStateDispatcher(),
                getTabModelSelector(),
                toolbarManager,
                getWindow().getDecorView(),
                this,
                mLayoutStateProviderSupplier,
                mBookmarkModelSupplier,
                modalDialogManager,
                getSnackbarManager(),
                mRootUiCoordinator.getIncognitoReauthControllerSupplier(),
                mRootUiCoordinator.getReadAloudControllerSupplier(),
                mRootUiCoordinator.getPageZoomManager(),
                mHubManagerSupplier,
                mRootUiCoordinator.getOpenInAppMenuItemProvider(),
                () -> mRecentlyClosedEntriesManager,
                ((TabbedRootUiCoordinator) mRootUiCoordinator).getSideUiStateProviderSupplier(),
                getXrSpaceModeObservableSupplier(),
                ((TabbedRootUiCoordinator) mRootUiCoordinator).canActivateTabLayoutToggleMenu());
    }

    private TabDelegateFactory getTabDelegateFactory() {
        if (mTabDelegateFactory == null) {
            var startupMetricsTracker = assertNonNull(getStartupMetricsTracker());
            var windowAndroid = assertNonNull(getWindowAndroid());
            var bottomSheetController =
                    assertNonNull(mRootUiCoordinator.getBottomSheetController());
            var toolbarManager = assertNonNull(getToolbarManager());
            mRecentlyClosedEntriesManager =
                    RecentlyClosedEntriesManagerTrackerFactory.getInstance()
                            .obtainManager(mMultiInstanceManager, mTabModelSelector);
            mTabDelegateFactory =
                    new TabbedModeTabDelegateFactory(
                            this,
                            getAppBrowserControlsVisibilityDelegate(),
                            getShareDelegateSupplier(),
                            mRootUiCoordinator.getEphemeralTabCoordinatorSupplier(),
                            ((TabbedRootUiCoordinator) mRootUiCoordinator)::onContextMenuCopyLink,
                            bottomSheetController,
                            /* chromeActivityNativeDelegate= */ this,
                            getBrowserControlsManager(),
                            getFullscreenManager(),
                            /* tabCreatorManager= */ this,
                            getTabModelSelectorSupplier().asNonNull(),
                            getCompositorViewHolderSupplier(),
                            getModalDialogManagerSupplier().asNonNull(),
                            this::getSnackbarManager,
                            getActivityResultTracker(),
                            getBrowserControlsManager(),
                            getActivityTabProvider(),
                            getLifecycleDispatcher(),
                            windowAndroid,
                            toolbarManager::getToolbar,
                            mHomeSurfaceTracker,
                            toolbarManager.getTabStripHeightSupplier(),
                            mModuleRegistrySupplier,
                            mEdgeToEdgeControllerSupplier,
                            mTransitiveTopInsetProvider,
                            ((TabbedRootUiCoordinator) mRootUiCoordinator)
                                    .getSideUiStateProviderSupplier(),
                            startupMetricsTracker,
                            mRootUiCoordinator.getExclusiveAccessManager(),
                            mBackPressManager,
                            mRecentlyClosedEntriesManager);
        }
        return mTabDelegateFactory;
    }

    @Override
    protected Pair<ChromeTabCreator, ChromeTabCreator> createTabCreators() {
        ChromeTabCreator regularCreator =
                createTabCreator(
                        false, mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD);
        ChromeTabCreator incognitoCreator =
                createTabCreator(true, mSupportedProfileType == SupportedProfileType.REGULAR);
        return Pair.create(regularCreator, incognitoCreator);
    }

    /**
     * Creates a ChromeTabCreator or RedirectTabCreator instance with common arguments.
     *
     * @param isIncognito Whether the created tab creator is for incognito mode.
     * @param useRedirectTabCreator If true, creates a RedirectTabCreator; otherwise,
     *     ChromeTabCreator.
     */
    private ChromeTabCreator createTabCreator(boolean isIncognito, boolean useRedirectTabCreator) {
        Activity activity = this;
        WindowAndroid windowAndroid = assertNonNull(getWindowAndroid());
        Supplier<TabDelegateFactory> tabDelegateFactorySupplier = this::getTabDelegateFactory;
        OneshotSupplier<ProfileProvider> profileProviderSupplier = getProfileProviderSupplier();
        AsyncTabParamsManager asyncTabParamsManager = AsyncTabParamsManagerSingleton.getInstance();
        Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier =
                getTabModelSelectorSupplier();
        Supplier<@Nullable CompositorViewHolder> compositorViewHolderSupplier =
                getCompositorViewHolderSupplier();

        if (useRedirectTabCreator) {
            return new RedirectTabCreator(
                    activity,
                    windowAndroid,
                    tabDelegateFactorySupplier,
                    profileProviderSupplier,
                    isIncognito,
                    asyncTabParamsManager,
                    tabModelSelectorSupplier,
                    compositorViewHolderSupplier);
        } else {
            return new ChromeTabCreator(
                    activity,
                    windowAndroid,
                    tabDelegateFactorySupplier,
                    profileProviderSupplier,
                    isIncognito,
                    asyncTabParamsManager,
                    tabModelSelectorSupplier,
                    compositorViewHolderSupplier);
        }
    }

    @Override
    protected void initDeferredStartupForActivity() {
        super.initDeferredStartupForActivity();
        DeferredStartupHandler.getInstance().addDeferredTask(this::onDeferredStartup);
    }

    private void onDeferredStartup() {
        if (isActivityFinishingOrDestroyed()) {
            return;
        }

        Activity activity = ChromeTabbedActivity.this;
        Profile profile = assertNonNull(mTabModelProfileSupplier.get());
        var windowAndroid = assertNonNull(getWindowAndroid());
        MessageDispatcher messageDispatcher =
                assertNonNull(MessageDispatcherProvider.from(windowAndroid));

        LauncherShortcutActivity.updateDynamicLauncherShortcuts(profile);

        ChromeSurveyController.initialize(
                mTabModelSelector, getLifecycleDispatcher(), activity, messageDispatcher, profile);

        SigninSurveyController.initialize(
                profile, mTabModelSelector, getLifecycleDispatcher(), activity, messageDispatcher);

        Profile originalProfile = getOriginalProfile();
        TabWindowManagerSingleton.getInstance()
                .keepAllTabModelsLoaded(
                        MultiWindowUtils.getUsableInstanceIds(PersistedInstanceType.ANY),
                        originalProfile);

        var modalDialogManager = assertNonNull(getModalDialogManager());
        VersioningMessageBanner.maybeShow(activity, messageDispatcher, modalDialogManager, profile);

        if (mAuxiliarySearchController != null) {
            mAuxiliarySearchController.onDeferredStartup();
        }

        if (isColdStart()) {
            NtpCustomizationMetricsUtils.recordNtpThemeType();
            NtpCustomizationMetricsUtils.recordMvtUserEngagement();
            NtpCustomizationPolicyManager.getInstance().onDeferredStartup();
        }

        if (NtpCustomizationUtils.isNtpThemeEditableByUser()) {
            NtpThemeDailyRefreshManager.getInstance().maybeSaveDailyRefreshAndReset();
            NtpSyncedThemeManager.getInstance().maybeFetchNextThemeCollectionImage();
        }

        TipsUtils.scheduleOrCancelTipsNotification(getProfileProviderSupplier(), windowAndroid);
        TipsUtils.updateTipsNotificationsOptInEligibilityPref(
                ChromeSharedPreferences.getInstance());

        if (FindsFeatures.sChromeFinds.isEnabled()) {
            // FindsManager keeps the original (never off-the-record) profile for pref writes, which
            // must not land on the incognito overlay, and an off-the-record profile is destroyed
            // with the last incognito tab.
            FindsService findsService = FindsService.getForProfile(originalProfile);
            if (findsService != null) {
                mFindsManager =
                        new FindsManager(
                                this,
                                originalProfile,
                                assertNonNull(mRootUiCoordinator.getBottomSheetController()),
                                getSnackbarManager(),
                                findsService);
            }
        }
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.GROUP_SUGGESTION_SERVICE)) {
            TabModel regularModel = mTabModelSelector.getModel(/* incognito= */ false);
            if (!(regularModel instanceof StubTabModel)
                    && ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                            ChromeFeatureList.GROUP_SUGGESTION_SERVICE,
                            GroupSuggestionsPromotionCoordinator
                                    .CREATE_SUGGESTIONS_PROMOTION_UI_PARAM,
                            /* defaultValue= */ false)) {
                mGroupSuggestionsPromotionCoordinator =
                        new GroupSuggestionsPromotionCoordinator(
                                this,
                                assertNonNull(mRootUiCoordinator.getBottomSheetController()),
                                regularModel);
            }
        }
    }

    @Override
    protected void recordIntentToCreationTime(long timeMs) {
        super.recordIntentToCreationTime(timeMs);
        RecordHistogram.recordCustomTimesHistogram(
                "MobileStartup.IntentToCreationTime2.TabbedMode",
                timeMs,
                1,
                DateUtils.MINUTE_IN_MILLIS,
                50);
    }

    @Override
    protected void verifyPersistentState(@Nullable PersistableBundle persistentState) {
        MultiWindowUtils.verifyLatestPersistentStateId(
                persistentState != null
                        ? persistentState.getInt(WINDOW_INDEX, INVALID_WINDOW_ID)
                        : INVALID_WINDOW_ID,
                persistentState);
    }

    @Override
    protected boolean isStartedUpCorrectly(Intent intent) {
        mWindowId = 0;
        PersistableBundle persistentState = getPersistentInstanceState();
        Bundle savedInstanceState = getSavedInstanceState();
        int windowId = getExtraWindowIdFromIntent(intent);

        // Record a metric to track the app source that triggered the creation of this activity.
        if (intent.hasExtra(IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE)
                && IntentHandler.wasIntentSenderChrome(intent)) {
            RecordHistogram.recordEnumeratedHistogram(
                    MultiInstanceManager.NEW_WINDOW_APP_SOURCE_HISTOGRAM,
                    intent.getIntExtra(
                            IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN),
                    NewWindowAppSource.NUM_ENTRIES);
        }

        // For persistentState, also verify that a valid profile type exists for this window
        // in protobuf. This handles cases where instance data was deleted in protobuf, but
        // leaving stale data in the persistent state (in which case we should not load data
        // from  persistentState, but go into `else` clause to open a new window instead).
        // `savedInstanceState` doesn't need this, since it would be cleared when activity is
        // destroyed.
        if (persistentState != null
                && persistentState.containsKey(WINDOW_INDEX)
                && MultiWindowUtils.readProfileType(
                                persistentState.getInt(WINDOW_INDEX, INVALID_WINDOW_ID))
                        != SupportedProfileType.UNSET) {
            mWindowId = persistentState.getInt(WINDOW_INDEX, INVALID_WINDOW_ID);
            Log.i(TAG_MULTI_INSTANCE, "Retrieved windowId from persistent state.");
            assert mWindowId != INVALID_WINDOW_ID;
            if (mWindowId == INVALID_WINDOW_ID) mWindowId = 0;
            mSupportedProfileType = MultiWindowUtils.readProfileType(mWindowId);
        } else if (savedInstanceState != null && savedInstanceState.containsKey(WINDOW_INDEX)) {
            // Activity is recreated after destruction. |windowId| must not be valid in this case.
            assert windowId == INVALID_WINDOW_ID;
            Log.i(TAG_MULTI_INSTANCE, "Retrieved windowId from saved instance state.");
            mWindowId = savedInstanceState.getInt(WINDOW_INDEX, 0);
            mSupportedProfileType = MultiWindowUtils.readProfileType(mWindowId);
        } else {
            // |allocInstanceId| doesn't do any disk I/O that would add a long-running task
            // to pre-inflation startup.
            boolean preferNew = MultiWindowUtils.getExtraPreferNewFromIntent(intent);
            AllocatedIdInfo instanceIdInfo =
                    mMultiInstanceManager.allocInstanceId(
                            windowId,
                            ApplicationStatus.getTaskId(this),
                            preferNew,
                            mHasIncognitoExtra);
            mWindowId = instanceIdInfo.instanceId;
            mSupportedProfileType = instanceIdInfo.profileType;
            logIntentInfo(intent);
            // If a new instance ID was allocated for the newly created activity, potentially
            // dispatch it to an existing activity under special circumstances. See
            // |#maybeDispatchIntentInExistingActivity(Intent)| for details.
            if (instanceIdInfo.allocationType == InstanceAllocationType.NEW_INSTANCE_NEW_TASK
                    && maybeDispatchIntentInExistingActivity(intent)) {
                return false;
            }
        }
        if (mWindowId == INVALID_WINDOW_ID) {
            Log.i(TAG, "Window ID not allocated. Finishing the activity");
            MultiWindowUtils.showInstanceCreationLimitToast(this);
            recordMaxWindowLimitExceededHistogram(/* limitExceeded= */ true);
            return false;
        }

        assert mSupportedProfileType != SupportedProfileType.UNSET;

        if (mMultiInstanceManager != null
                && !mMultiInstanceManager.isStartedUpCorrectly(ApplicationStatus.getTaskId(this))) {
            return false;
        }
        recordMaxWindowLimitExceededHistogram(/* limitExceeded= */ false);

        return super.isStartedUpCorrectly(intent);
    }

    /** Returns the allocated windowId of the activity. */
    public int getWindowId() {
        return mWindowId;
    }

    /**
     * Returns the instance ID of this window, or {@link TabWindowManager#INVALID_WINDOW_ID} when
     * multi-instance is not supported.
     */
    private @WindowId int getCurrentInstanceId() {
        return mMultiInstanceManager != null
                ? mMultiInstanceManager.getCurrentInstanceId()
                : INVALID_WINDOW_ID;
    }

    private void logIntentInfo(Intent intent) {
        var logMessage =
                "Intent routed via ChromeLauncherActivity: "
                        + IntentUtils.safeGetBooleanExtra(
                                intent,
                                IntentHandler.EXTRA_LAUNCHED_VIA_CHROME_LAUNCHER_ACTIVITY,
                                false)
                        + "\nActivity referrer: "
                        + getReferrer()
                        + "\nIntent referrer extra: "
                        + IntentUtils.safeGetStringExtra(
                                intent, IntentHandler.EXTRA_ACTIVITY_REFERRER)
                        + "\nIntent contains LAUNCHER category: "
                        + intent.hasCategory(Intent.CATEGORY_LAUNCHER)
                        + "\nIntent contains FLAG_ACTIVITY_MULTIPLE_TASK: "
                        + ((intent.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0)
                        + "\nIntent contains FLAG_ACTIVITY_NEW_TASK: "
                        + ((intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0)
                        + "\nIntent component: "
                        + (intent.getComponent() == null
                                ? "N/A"
                                : intent.getComponent().getClassName())
                        + "\nIntent hash: "
                        + System.identityHashCode(intent);
        Log.i(TAG_MULTI_INSTANCE, logMessage);
    }

    // It is possible that an undesired attempt is made to launch a VIEW intent in a new
    // ChromeTabbedActivity by an external app. When a new activity is created using such an intent,
    // we will try to launch it in an existing ChromeTabbedActivity instead, and finish the newly
    // created ChromeTabbedActivity.
    private boolean maybeDispatchIntentInExistingActivity(Intent intent) {
        if (!MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            return false;
        }

        // Check if the intent creating a new ChromeTabbedActivity was a VIEW intent launched via
        // ChromeLauncherActivity, in which case continue to launch in the current activity.
        boolean isExplicitViewIntent =
                Intent.ACTION_VIEW.equals(intent.getAction())
                        && !IntentUtils.safeGetBooleanExtra(
                                intent,
                                IntentHandler.EXTRA_LAUNCHED_VIA_CHROME_LAUNCHER_ACTIVITY,
                                false);
        if (!isExplicitViewIntent) return false;

        // If the intent sender is Chrome, continue to launch in the current activity.
        if (IntentHandler.wasIntentSenderChrome(intent)) {
            return false;
        }

        // Find an instance to launch the intent in.
        int instanceId = MultiWindowUtils.getInstanceIdForViewIntent();

        // If there is no running ChromeTabbedActivity, continue to launch in the current activity.
        if (instanceId == INVALID_WINDOW_ID) {
            return false;
        }

        intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, instanceId);
        return MultiWindowUtils.launchIntentInInstance(intent, instanceId);
    }

    private void recordMaxWindowLimitExceededHistogram(boolean limitExceeded) {
        RecordHistogram.recordBooleanHistogram(
                "Android.MultiInstance.MaxWindowLimitExceeded", limitExceeded);
    }

    private static int getExtraWindowIdFromIntent(Intent intent) {
        int windowId =
                IntentUtils.safeGetIntExtra(
                        intent, BrowserIntentUtils.EXTRA_WINDOW_ID, INVALID_WINDOW_ID);
        return IntentUtils.isTrustedIntentFromSelf(intent) ? windowId : INVALID_WINDOW_ID;
    }

    @Override
    public void terminateIncognitoSession() {
        getTabModelSelector()
                .getModel(true)
                .getTabRemover()
                .closeTabs(TabClosureParams.closeAllTabs().build(), /* allowDialog= */ false);
    }

    @Override
    public boolean onMenuOrKeyboardAction(
            final int id,
            boolean fromMenu,
            @Nullable Bundle menuItemData,
            @Nullable MotionEventInfo triggeringMotion) {
        final Tab currentTab = getActivityTab();
        boolean currentTabIsNtp = isTabNtp(currentTab);
        if (id == R.id.new_tab_menu_id) {
            if (!mTabModelSelector.isTabStateInitialized()) {
                RecordUserAction.record("MobileMenuNewTab.BeforeTabRestore");
            }

            getTabModelSelector().getModel(false).commitAllTabClosures();
            RecordUserAction.record("MobileMenuNewTab");
            RecordUserAction.record("MobileNewTabOpened");
            reportNewTabShortcutUsed(false);
            if (isFromAppMenu(fromMenu, menuItemData)) {
                RecordUserAction.record("MobileMenuNewTab.AppMenu");
            }
            TabCreatorUtil.launchNtp(getTabCreator(/* incognito= */ false));

            mLocaleManager.showSearchEnginePromoIfNeeded(this, getOriginalProfile(), null);
        } else if (id == R.id.new_incognito_tab_menu_id) {
            if (!mTabModelSelector.isTabStateInitialized()) {
                RecordUserAction.record("MobileMenuNewIncognitoTab.BeforeTabRestore");
            }

            Profile profile = assertNonNull(mTabModelSelector.getCurrentModel().getProfile());
            if (IncognitoUtils.isIncognitoModeEnabled(profile)) {
                getTabModelSelector().getModel(false).commitAllTabClosures();
                // This action must be recorded before opening the incognito tab since UMA actions
                // are dropped when an incognito tab is open.
                RecordUserAction.record("MobileMenuNewIncognitoTab");
                RecordUserAction.record("MobileNewTabOpened");
                reportNewTabShortcutUsed(true);
                if (isFromAppMenu(fromMenu, menuItemData)) {
                    RecordUserAction.record("MobileMenuNewIncognitoTab.AppMenu");
                }
                TabCreatorUtil.launchNtp(getTabCreator(/* incognito= */ true));
                Tracker tracker = TrackerFactory.getTrackerForProfile(profile);
                tracker.notifyEvent(EventConstants.APP_MENU_NEW_INCOGNITO_TAB_CLICKED);
            }
        } else if (id == R.id.google_password_manager_menu_id) {
            var modalDialogManager = assertNonNull(getModalDialogManager());
            PasswordManagerLauncher.showPasswordSettings(
                    this,
                    getOriginalProfile(),
                    ManagePasswordsReferrer.CHROME_SETTINGS,
                    modalDialogManager,
                    /* managePasskeys= */ false);
            RecordUserAction.record("MobileMenuGooglePasswordManager");
            return true;
        } else if (id == R.id.payment_methods_menu_id) {
            SettingsNavigationHelper.showAutofillCreditCardSettings(this);
            RecordUserAction.record("MobileMenuPaymentMethods");
            return true;
        } else if (id == R.id.addresses_and_more_menu_id) {
            SettingsNavigationHelper.showAutofillProfileSettings(this);
            RecordUserAction.record("MobileMenuAddressesAndMore");
            return true;
        } else if (id == R.id.copy_link_menu_id) {
            assert currentTab != null;
            Clipboard.getInstance()
                    .setText(
                            currentTab.getTitle(),
                            currentTab.getUrl().getSpec(),
                            /* notifyOnSuccess= */ true);
            RecordUserAction.record("MobileMenuCopyLink");
            return true;
        } else if (id == R.id.send_to_devices_menu_id) {
            assert currentTab != null;
            ShareDelegate shareDelegate = getShareDelegateSupplier().get();
            if (shareDelegate != null) {
                shareDelegate.sendTabToSelf(currentTab);
                RecordUserAction.record("MobileMenuSendToDevices");
                return true;
            }
            return false;
        } else if (id == R.id.qr_code_menu_id) {
            assert currentTab != null;
            var windowAndroid = assertNonNull(getWindowAndroid());
            QrCodeCoordinator qrCodeCoordinator =
                    new QrCodeCoordinator(
                            this,
                            currentTab.getUrl().getSpec(),
                            windowAndroid,
                            currentTab.getProfile());
            qrCodeCoordinator.show();
            RecordUserAction.record("MobileMenuQRCode");
            return true;
        } else if (id == R.id.name_window_menu_id) {
            assert mMultiInstanceManager != null;
            mMultiInstanceManager.showNameWindowDialog(NameWindowDialogSource.APP_MENU);
            RecordUserAction.record("MobileMenuNameWindow");
            return true;
        } else if (id == R.id.add_to_group_menu_id
                || id == R.id.add_tab_to_group_menu_id
                || id == R.id.add_tab_to_new_group_menu_id) {
            if (!mTabModelSelector.isTabStateInitialized()) {
                RecordUserAction.record("MobileMenuAddAnyGroup.BeforeTabRestore");
                return false;
            }
            if (currentTab == null) return true;

            Profile profile = assertNonNull(mTabModelProfileSupplier.get());
            if (id == R.id.add_to_group_menu_id) {
                TrackerFactory.getTrackerForProfile(profile)
                        .notifyEvent("menu_add_to_group_clicked");
            }

            List<Tab> targetTabs =
                    id == R.id.add_to_group_menu_id && !isInOverviewMode()
                            ? mTabModelSelector.getCurrentModel().getOrderedMultiSelectedTabs()
                            : List.of(currentTab);
            boolean existingGroupsPresent =
                    createTabGroupMenuActionHandler().handleAddToGroupAction(targetTabs);
            if (id == R.id.add_to_group_menu_id) {
                RecordUserAction.record(
                        existingGroupsPresent ? "MobileMenuAddToGroup" : "MobileMenuAddToNewGroup");
            }
        } else if (id == R.id.add_to_existing_group_menu_item_id) {
            if (!mTabModelSelector.isTabStateInitialized() || currentTab == null) {
                return false;
            }

            assert menuItemData != null;
            boolean hasLocalGroupId =
                    menuItemData.containsKey(AppMenuPropertiesDelegateImpl.TAB_GROUP_ID_BUNDLE_KEY);
            boolean hasSyncGroupId =
                    menuItemData.containsKey(
                            AppMenuPropertiesDelegateImpl.SYNC_GROUP_ID_BUNDLE_KEY);
            assert hasLocalGroupId || hasSyncGroupId;

            Bundle groupBundle =
                    menuItemData.getBundle(AppMenuPropertiesDelegateImpl.TAB_GROUP_ID_BUNDLE_KEY);
            TabGroupId groupId =
                    TabGroupId.fromOptionalToken(Token.maybeCreateFromBundle(groupBundle));
            String syncGroupId =
                    menuItemData.getString(AppMenuPropertiesDelegateImpl.SYNC_GROUP_ID_BUNDLE_KEY);
            if (groupId == null && syncGroupId == null) {
                return false;
            }

            List<Tab> targetTabs =
                    !isInOverviewMode()
                            ? mTabModelSelector.getCurrentModel().getOrderedMultiSelectedTabs()
                            : List.of(currentTab);
            return createTabGroupMenuActionHandler()
                    .handleAddToExistingGroupAction(targetTabs, groupId, syncGroupId);
        } else if (id == R.id.tab_group_open_group_menu_id
                || id == R.id.tab_group_open_in_new_window_menu_id
                || id == R.id.tab_group_delete_group_menu_id) {
            if (menuItemData == null) {
                return false;
            }
            if (!ChromeFeatureList.sTabGroupActionsSubmenus.isEnabled()
                    || !mTabModelSelector.isTabStateInitialized()) {
                return false;
            }

            Bundle groupBundle =
                    menuItemData.getBundle(AppMenuPropertiesDelegateImpl.TAB_GROUP_ID_BUNDLE_KEY);
            TabGroupId groupId =
                    TabGroupId.fromOptionalToken(Token.maybeCreateFromBundle(groupBundle));
            String syncGroupId =
                    menuItemData.getString(AppMenuPropertiesDelegateImpl.SYNC_GROUP_ID_BUNDLE_KEY);

            TabGroupMenuActionHandler handler = createTabGroupMenuActionHandler();
            if (id == R.id.tab_group_open_group_menu_id) {
                return handler.handleOpenGroupAction(syncGroupId);
            } else if (id == R.id.tab_group_open_in_new_window_menu_id) {
                return handler.handleOpenGroupInNewWindowAction(
                        groupId, syncGroupId, mMultiInstanceManager);
            } else {
                return handler.handleDeleteGroupAction(groupId, syncGroupId);
            }
        } else if (id == R.id.create_new_tab_group_menu_id) {
            RecordUserAction.record("MobileMenuCreateTabGroup");
            return handleCreateNewTabGroupAction(currentTab);
        } else if (id == R.id.all_bookmarks_menu_id) {
            assumeNonNull(getCompositorViewHolderSupplier().get())
                    .hideKeyboard(
                            () -> {
                                var bookmarkManagerOpener =
                                        assumeNonNull(mBookmarkManagerOpenerSupplier.get());
                                var profile = assertNonNull(getCurrentTabModel().getProfile());
                                bookmarkManagerOpener.showBookmarkManager(
                                        ChromeTabbedActivity.this, currentTab, profile);
                            });
            if (currentTabIsNtp) {
                NewTabPageUma.recordAction(NewTabPageUma.ACTION_OPENED_BOOKMARKS_MANAGER);
            }

            RecordUserAction.record("MobileMenuAllBookmarks");
        } else if (id == R.id.show_reading_list_menu_id) {
            assumeNonNull(getCompositorViewHolderSupplier().get())
                    .hideKeyboard(
                            () -> {
                                BookmarkId folderId =
                                        BookmarkUtils.getDefaultReadingListFolder(
                                                mBookmarkModelSupplier.get());
                                var bookmarkManagerOpener =
                                        assumeNonNull(mBookmarkManagerOpenerSupplier.get());
                                var profile = assertNonNull(getCurrentTabModel().getProfile());
                                bookmarkManagerOpener.showBookmarkManager(
                                        ChromeTabbedActivity.this, currentTab, profile, folderId);
                            });
            RecordUserAction.record("MobileMenuShowReadingList");
        } else if (id == R.id.recent_tabs_menu_id) {
            LoadUrlParams params =
                    new LoadUrlParams(UrlConstants.RECENT_TABS_URL, PageTransition.AUTO_BOOKMARK);
            boolean isInOverviewMode = isInOverviewMode();
            getTabCreator(getCurrentTabModel().isIncognito())
                    .createNewTab(params, TabLaunchType.FROM_CHROME_UI, currentTab);

            if (isInOverviewMode) {
                assumeNonNull(mLayoutManager).showLayout(LayoutType.BROWSING, true);
            }

            if (currentTabIsNtp) {
                NewTabPageUma.recordAction(NewTabPageUma.ACTION_OPENED_RECENT_TABS_MANAGER);
            }
            RecordUserAction.record("MobileMenuRecentTabs");
            if (MultiWindowUtils.getInstanceCount(PersistedInstanceType.INACTIVE) > 0) {
                var profile = assertNonNull(getCurrentTabModel().getProfile());
                TrackerFactory.getTrackerForProfile(profile)
                        .notifyEvent(EventConstants.RECENT_TABS_USED_WITH_CLOSED_WINDOWS);
            }
        } else if (id == R.id.recent_entry_tab_menu_item) {
            assert menuItemData != null;
            assert menuItemData.get(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY)
                    != null;

            int sessionId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY);
            assumeNonNull(mRecentlyClosedEntriesManager);
            var entry =
                    mRecentlyClosedEntriesManager.findRecentlyClosedEntry(
                            sessionId, /* isInstanceId= */ false);
            if (entry != null && entry instanceof RecentlyClosedTab) {
                mRecentlyClosedEntriesManager.openRecentlyClosedTab(
                        (RecentlyClosedTab) entry, WindowOpenDisposition.NEW_FOREGROUND_TAB);
                RecordUserAction.record("MobileMenuRecentEntry");
            }
        } else if (id == R.id.recent_entry_foreign_tab_menu_item) {
            assert menuItemData != null;
            assert menuItemData.get(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_TAG_BUNDLE_KEY)
                    != null;
            assert menuItemData.get(AppMenuPropertiesDelegateImpl.RECENT_ENTRY_TAB_ID_BUNDLE_KEY)
                    != null;

            String sessionTag =
                    assertNonNull(
                            menuItemData.getString(
                                    AppMenuPropertiesDelegateImpl
                                            .RECENT_ENTRY_SESSION_TAG_BUNDLE_KEY));
            int tabId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_TAB_ID_BUNDLE_KEY);

            openForeignSessionTab(sessionTag, tabId);
            RecordUserAction.record("MobileMenuRecentEntry");
        } else if (id == R.id.recent_entry_window_tab_menu_item) {
            assert menuItemData != null;
            assert menuItemData.get(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY)
                    != null;
            assert menuItemData.containsKey(
                    AppMenuPropertiesDelegateImpl.RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY);

            int sessionId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY);
            int windowId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY);
            RecentlyClosedEntriesManager.recordReopen(getOriginalProfile());
            if (restoreTabFromClosedWindow(windowId, sessionId)) {
                RecordUserAction.record("MobileMenuRecentEntry");
            }
        } else if (id == R.id.recent_entry_group_menu_item) {
            assert menuItemData != null;
            assert menuItemData.get(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY)
                    != null;

            int sessionId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY);
            assumeNonNull(mRecentlyClosedEntriesManager);
            var entry =
                    mRecentlyClosedEntriesManager.findRecentlyClosedEntry(
                            sessionId, /* isInstanceId= */ false);
            if (entry != null && entry instanceof RecentlyClosedGroup) {
                mRecentlyClosedEntriesManager.openRecentlyClosedEntry(entry);
                RecordUserAction.record("MobileMenuRecentEntry");
            }
        } else if (id == R.id.recent_entry_window_menu_item) {
            assert menuItemData != null
                    && menuItemData.get(
                                    AppMenuPropertiesDelegateImpl
                                            .RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY)
                            != null;
            int instanceId =
                    menuItemData.getInt(
                            AppMenuPropertiesDelegateImpl.RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY);
            assumeNonNull(mRecentlyClosedEntriesManager);
            var entry =
                    mRecentlyClosedEntriesManager.findRecentlyClosedEntry(
                            instanceId, /* isInstanceId= */ true);
            if (entry != null) {
                assert entry instanceof RecentlyClosedWindow;
                mRecentlyClosedEntriesManager.openRecentlyClosedEntry(entry);
                RecordUserAction.record("MobileMenuRecentEntry");
            }
        } else if (id == R.id.extensions_menu_menu_id) {
            ExtensionsToolbarCoordinator coordinator =
                    assumeNonNull(getToolbarManager()).getExtensionsToolbarCoordinator();
            assumeNonNull(coordinator);
            coordinator.showExtensionsMenu();
            RecordUserAction.record("MobileMenuExtensionsMenu");
        } else if (id == R.id.manage_extensions_menu_id) {
            LoadUrlParams params =
                    new LoadUrlParams(
                            UrlConstants.CHROME_EXTENSIONS_URL, PageTransition.AUTO_TOPLEVEL);
            getTabCreator(/* incognito= */ false)
                    .createNewTab(
                            params,
                            TabLaunchType.FROM_CHROME_UI,
                            getCurrentTabModel().isIncognito() ? null : currentTab);
            RecordUserAction.record("MobileMenuManageExtensions");
            Profile profile = mTabModelProfileSupplier.get();
            if (profile != null) {
                TrackerFactory.getTrackerForProfile(profile)
                        .notifyEvent(EventConstants.EXTENSIONS_ROW_IN_APP_MENU_CLICKED);
            }
        } else if (id == R.id.extensions_webstore_menu_id) {
            LoadUrlParams params =
                    new LoadUrlParams(
                            UrlConstants.CHROME_WEBSTORE_URL, PageTransition.AUTO_TOPLEVEL);
            getTabCreator(getCurrentTabModel().isIncognito())
                    .createNewTab(params, TabLaunchType.FROM_CHROME_UI, currentTab);
            RecordUserAction.record("MobileMenuChromeWebstore");
        } else if (id == R.id.close_all_tabs_menu_id) {
            boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(triggeringMotion);

            // Close both incognito and normal tabs.
            TabModelSelector tabModelSelector = assertNonNull(getTabModelSelectorSupplier().get());
            Callback<Boolean> closeAllTabsCallback =
                    CloseAllTabsHelper.buildCloseAllTabsCallback(
                            tabModelSelector,
                            ArchivedTabModelOrchestrator.createCloseAllTabsDelegate(
                                    tabModelSelector),
                            allowUndo);
            CloseAllTabsDialog.show(
                    this,
                    getModalDialogManagerSupplier().asNonNull(),
                    tabModelSelector,
                    closeAllTabsCallback,
                    /* isIncognitoOnly= */ false);
            RecordUserAction.record("MobileMenuCloseAllTabs");
        } else if (id == R.id.close_all_incognito_tabs_menu_id) {
            boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(triggeringMotion);

            // Close only incognito tabs
            TabModelSelector tabModelSelector = assertNonNull(getTabModelSelectorSupplier().get());
            Callback<Boolean> closeAllTabsCallback =
                    CloseAllTabsHelper.buildCloseAllIncognitoTabsCallback(
                            tabModelSelector, allowUndo);
            CloseAllTabsDialog.show(
                    this,
                    getModalDialogManagerSupplier().asNonNull(),
                    tabModelSelector,
                    closeAllTabsCallback,
                    /* isIncognitoOnly= */ true);
            RecordUserAction.record("MobileMenuCloseAllIncognitoTabs");
        } else if (id == R.id.focus_url_bar) {
            if (isCurrentTabVisible()) {
                assumeNonNull(getToolbarManager())
                        .focusAndSelectAllUrlBarText(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION);
            }
        } else if (id == R.id.focus_and_clear_url_bar) {
            if (isCurrentTabVisible()) {
                assumeNonNull(getToolbarManager())
                        .beginFuseboxInput(
                                new AutocompleteInput(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION)
                                        .setUserText(""));
            }
        } else if (id == R.id.downloads_menu_id) {
            OtrProfileId otrProfileId = null;
            if (currentTab != null) {
                otrProfileId = currentTab.getProfile().getOtrProfileId();
            }
            DownloadUtils.showDownloadManager(
                    this, currentTab, otrProfileId, DownloadOpenSource.MENU);
            if (currentTabIsNtp) {
                NewTabPageUma.recordAction(NewTabPageUma.ACTION_OPENED_DOWNLOADS_MANAGER);
            }
            RecordUserAction.record("MobileMenuDownloadManager");
        } else if (id == R.id.open_recently_closed_tab) {
            TabModel currentModel = mTabModelSelector.getCurrentModel();
            if (!currentModel.isIncognito()) {
                assumeNonNull(mRecentlyClosedEntriesManager);
                mRecentlyClosedEntriesManager.openMostRecentlyClosedEntry(
                        fromMenu ? NewWindowAppSource.MENU : NewWindowAppSource.KEYBOARD_SHORTCUT);
            }
            RecordUserAction.record("MobileTabClosedUndoShortCut");
        } else if (id == R.id.quick_delete_menu_id) {
            if (mTabModelSelector.getCurrentModel().isIncognito()) return false;
            if (getLayoutManager().getActiveLayoutType() == LayoutType.HUB) {
                QuickDeleteMetricsDelegate.recordHistogram(
                        QuickDeleteMetricsDelegate.QuickDeleteAction
                                .TAB_SWITCHER_MENU_ITEM_CLICKED);
            } else {
                QuickDeleteMetricsDelegate.recordHistogram(
                        QuickDeleteMetricsDelegate.QuickDeleteAction.MENU_ITEM_CLICKED);
            }

            createQuickDeleteController().showDialog();
            if (fromMenu) {
                RecordUserAction.record("MobileMenuQuickDelete");
            }
        } else if (id == R.id.ntp_customization_id) {
            openCustomizeChrome();
        } else if (id == R.id.menu_item_content_filter_help_center_id) {
            assumeNonNull(currentTab);
            currentTab.loadUrl(
                    new LoadUrlParams(
                            SupervisedUserConstants.DEVICE_FILTERS_HELP_CENTER_URL,
                            PageTransition.AUTO_TOPLEVEL));
            if (fromMenu) {
                RecordUserAction.record("MobileMenuContentFilterHelpCenter");
            }
        } else if (id == R.id.listen_to_feed_id) {
            assumeNonNull(currentTab);
            if (currentTab.getNativePage() instanceof NewTabPage newTabPage) {
                newTabPage.listenToFeed(mRootUiCoordinator.getReadAloudControllerSupplier());
                RecordUserAction.record("MobileMenuListenToFeed");
            }
        } else if (id == R.id.select_next_tab || id == R.id.select_previous_tab) {
            TabModelUtils.selectRelativeTab(
                    getCurrentTabModel(), /* forward= */ id == R.id.select_next_tab);
        } else if (id == R.id.select_tab_0
                || id == R.id.select_tab_1
                || id == R.id.select_tab_2
                || id == R.id.select_tab_3
                || id == R.id.select_tab_4
                || id == R.id.select_tab_5
                || id == R.id.select_tab_6
                || id == R.id.select_tab_7) {
            // Note: we always expect (CTRL or ALT) + [1-9] to be a "go to tab" shortcut and return
            // true from onMenuOrKeyboardAction, even if the tab index is out of range.
            TabModelUtils.selectTabByVisibleIndex(
                    getCurrentTabModel(), getTabIndexForSelectTabAction(id));
        } else if (id == R.id.select_last_tab) {
            TabModelUtils.selectLastTab(getCurrentTabModel());
        } else if (id == R.id.toggle_caret_browsing) {
            var profile = assertNonNull(getCurrentTabModel().getProfile());
            if (CaretBrowsingDialog.shouldShowDialogForKeyboardShortcut(profile)) {
                var modalDialogManager = assertNonNull(getModalDialogManager());
                CaretBrowsingDialog caretDialog =
                        new CaretBrowsingDialog(this, modalDialogManager, profile);
                caretDialog.show();
            }

        } else if (id == R.id.default_browser_promo_menu_id) {
            // This menu item is not visible if Chrome is already set as default.
            var windowAndroid = assertNonNull(getWindowAndroid());
            DefaultBrowserPromoUtils.getInstance()
                    .onMenuItemClick(
                            this,
                            windowAndroid,
                            DefaultBrowserPromoUtils.DefaultBrowserPromoEntryPoint.APP_MENU);
            RecordUserAction.record("MobileMenuDefaultBrowserPromo");
        } else if (id == R.id.homepage_menu_id) {
            var tabCreatorManager = assertNonNull(getTabCreatorManagerSupplier().get());
            HomepageManager.getForProfile(
                            assertNonNull(getProfileProviderSupplier().get()).getOriginalProfile())
                    .openHomepage(
                            getActivityTab(),
                            tabCreatorManager,
                            getCurrentTabModel().isIncognito());
            RecordUserAction.record("MobileMenuHomepage");
        } else if (id == R.id.tab_search) {
            // Prefer the tab search overlay. It is only created on tablet-sized displays with
            // TabSearchForDesktop enabled, see TabbedRootUiCoordinator#initializeSideUi().
            boolean overlayShown =
                    mRootUiCoordinator != null
                            && ((TabbedRootUiCoordinator) mRootUiCoordinator)
                                    .showTabSearchOverlay(TabSearchEntryPoint.KEYBOARD_SHORTCUT);
            if (!overlayShown) {
                // No overlay in this window (e.g. phone-sized display or feature disabled), so
                // fall back to tab search in the hub.
                showHubSearch();
            }
        } else if (id == R.id.toggle_tab_layout_menu_id) {
            if (fromMenu) {
                RecordUserAction.record("MobileMenuToggleTabLayout");
                boolean isEnabling = !VerticalTabUtils.isVerticalTabsEnabled(this);
                VerticalTabUtils.recordLayoutToggle(
                        this, LayoutSwitchEntryPoint.APP_MENU, isEnabling);
            }
            ((TabbedRootUiCoordinator) mRootUiCoordinator).toggleTabStrip();
        } else if (id == R.id.open_file_id) {
            Tab tab = getActivityTab();
            if (tab != null) {
                WindowAndroid window = tab.getWindowAndroid();
                if (window != null && !SelectFileDialog.isSelectingFile(window)) {
                    tab.openFile();
                }
            }
        } else if (id == R.id.duplicate_tab_menu_id) {
            if (currentTab == null) return false;
            return getCurrentTabModel().duplicateTab(currentTab) != null;
        } else {
            return super.onMenuOrKeyboardAction(id, fromMenu, menuItemData, triggeringMotion);
        }
        return true;
    }

    private static boolean isFromAppMenu(boolean fromMenu, @Nullable Bundle menuItemData) {
        return fromMenu
                && (menuItemData == null
                        || !menuItemData.getBoolean(
                                ToolbarManager.FROM_TAB_SWITCHER_LONG_TAP_MENU_BUNDLE_KEY));
    }

    private static int getTabIndexForSelectTabAction(int id) {
        if (id == R.id.select_tab_0) return 0;
        if (id == R.id.select_tab_1) return 1;
        if (id == R.id.select_tab_2) return 2;
        if (id == R.id.select_tab_3) return 3;
        if (id == R.id.select_tab_4) return 4;
        if (id == R.id.select_tab_5) return 5;
        if (id == R.id.select_tab_6) return 6;
        if (id == R.id.select_tab_7) return 7;
        return TabList.INVALID_TAB_INDEX;
    }

    private void openForeignSessionTab(String sessionTag, int tabId) {
        Profile profile = assertNonNull(getTabModelSelector().getCurrentModel().getProfile());
        if (profile.shutdownStarted()) return;
        var activityTab = assertNonNull(getActivityTab());
        ForeignSessionHelper helper = new ForeignSessionHelper(profile);
        helper.openForeignSessionTab(
                activityTab, sessionTag, tabId, WindowOpenDisposition.NEW_FOREGROUND_TAB);
        helper.destroy();
    }

    /**
     * Restores a single tab from a closed window by moving it to the current activity.
     *
     * @param windowId The instance ID of the closed window.
     * @param sessionId The session ID of the tab to restore.
     * @return True if the tab was successfully restored, false otherwise.
     */
    boolean restoreTabFromClosedWindow(int windowId, int sessionId) {
        // TODO(crbug.com/509065811): Consider moving this to {@link TabWindowManager}.
        TabModelSelectorImpl headlessSelector =
                (TabModelSelectorImpl)
                        TabWindowManagerSingleton.getInstance().getTabModelSelectorById(windowId);
        if (headlessSelector == null) {
            return false;
        }

        TabModel normalModel = headlessSelector.getModel(/* incognito= */ false);

        Tab tab = normalModel.getTabById(sessionId);
        if (tab == null) {
            return false;
        }
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            return;
                        }

                        if (tab.getWebContents() == null) {
                            tab.loadIfNeeded(/* forceBackingSize= */ false);
                        }
                        tab.removeObserver(this);
                    }
                };
        tab.addObserver(observer);
        if (!headlessSelector.moveTabToWindow(tab, this, TabModel.INVALID_TAB_INDEX)) {
            tab.removeObserver(observer);
            return false;
        }
        return true;
    }

    @VisibleForTesting
    boolean handleCreateNewTabGroupAction(@Nullable Tab currentTab) {
        if (!mTabModelSelector.isTabStateInitialized() || currentTab == null) {
            return false;
        }

        TabModel tabModel = mTabModelSelector.getCurrentModel();
        Tab tabForGroup = currentTab;
        if (currentTab.getTabGroupId() != null) {
            // Open a new tab if the current tab is already in a tab group.
            Profile profile = assertNonNull(mTabModelProfileSupplier.get());
            tabForGroup =
                    getTabCreator(tabModel.isIncognito())
                            .createNewTab(
                                    new LoadUrlParams(
                                            UrlConstantResolverFactory.getForProfile(profile)
                                                    .getNtpUrl()),
                                    TabLaunchType.FROM_CHROME_UI,
                                    currentTab);
            if (tabForGroup == null) {
                return false;
            }
        }

        tabModel.createSingleTabGroup(tabForGroup);
        TabGroupId groupId = tabForGroup.getTabGroupId();
        if (groupId != null) {
            var modalDialogManager = assertNonNull(getModalDialogManager());
            TabGroupCreationDialogManager manager =
                    new TabGroupCreationDialogManager(this, modalDialogManager, null);
            manager.showDialog(groupId, tabModel);
        }
        return true;
    }

    private TabGroupMenuActionHandler createTabGroupMenuActionHandler() {
        Profile profile = assertNonNull(mTabModelProfileSupplier.get());
        var modalDialogManager = assertNonNull(getModalDialogManager());
        var bottomSheetController = assertNonNull(mRootUiCoordinator.getBottomSheetController());
        TabModel tabModel = mTabModelSelector.getCurrentModel();
        return new TabGroupMenuActionHandler(
                this,
                tabModel,
                bottomSheetController,
                modalDialogManager,
                getTabGroupUiActionHandler(),
                profile);
    }

    private @Nullable TabGroupUiActionHandler getTabGroupUiActionHandler() {
        if (mRootUiCoordinator == null) return null;
        DataSharingTabManager dataSharingTabManager = mRootUiCoordinator.getDataSharingTabManager();
        return dataSharingTabManager != null
                ? dataSharingTabManager.getTabGroupUiActionHandler()
                : null;
    }

    @VisibleForTesting
    QuickDeleteController createQuickDeleteController() {
        Profile profile = assertNonNull(mTabModelProfileSupplier.get());
        var modalDialogManager = assertNonNull(getModalDialogManager());
        return QuickDeleteDelegateImpl.createController(
                this,
                profile,
                mTabSwitcherSupplier,
                modalDialogManager,
                getSnackbarManager(),
                getLayoutManager(),
                mTabModelSelector);
    }

    @Contract("null -> false")
    private boolean isTabNtp(@Nullable Tab tab) {
        return tab != null && UrlUtilities.isNtpUrl(tab.getUrl());
    }

    @Contract("null -> false")
    private boolean isTabRegularNtp(@Nullable Tab tab) {
        return isTabNtp(tab) && !tab.isIncognito();
    }

    private void onOmniboxFocusChanged(boolean hasFocus) {
        assumeNonNull(getTabModalLifetimeHandler()).onOmniboxFocusChanged(hasFocus);
    }

    private void recordLauncherShortcutAction(boolean isIncognito) {
        if (isIncognito) {
            RecordUserAction.record("Android.LauncherShortcut.NewIncognitoTab");
        } else {
            RecordUserAction.record("Android.LauncherShortcut.NewTab");
        }
    }

    private boolean minimizeAppAndCloseTabOnBackPress(@Nullable Tab currentTab) {
        if (currentTab == null) {
            BackPressManager.record(BackPressHandler.Type.MINIMIZE_APP_AND_CLOSE_TAB);
            MinimizeAppAndCloseTabBackPressHandler.record(MinimizeAppAndCloseTabType.MINIMIZE_APP);
            moveTaskToBack(true);
            return true;
        }
        // TAB history handler has a higher priority and should navigate page back before
        // minimizing app and closing tab.
        assert !currentTab.canGoBack()
                : "Tab should be navigated back before closing or exiting app";
        final boolean shouldCloseTab = backShouldCloseTab(currentTab);
        final WebContents webContents = currentTab.getWebContents();

        // Minimize the app if either:
        // - we decided not to close the tab
        // - we decided to close the tab, but it was opened by an external app or launcher
        //   shortcut, so we will exit Chrome on top of closing the tab
        final boolean minimizeApp = !shouldCloseTab || minimizationShouldCloseTab(currentTab);

        BackPressManager.record(BackPressHandler.Type.MINIMIZE_APP_AND_CLOSE_TAB);

        if (minimizeApp) {
            if (shouldCloseTab) {
                MinimizeAppAndCloseTabBackPressHandler.record(
                        MinimizeAppAndCloseTabType.MINIMIZE_APP_AND_CLOSE_TAB);
                sendToBackground(currentTab);
            } else {
                MinimizeAppAndCloseTabBackPressHandler.record(
                        MinimizeAppAndCloseTabType.MINIMIZE_APP);
                sendToBackground(null);
            }
            return true;
        } else if (shouldCloseTab) {
            MinimizeAppAndCloseTabBackPressHandler.record(MinimizeAppAndCloseTabType.CLOSE_TAB);
            if (webContents != null) webContents.dispatchBeforeUnload(false);
            return true;
        }
        return false;
    }

    private boolean shouldUseDesktopBackConventions() {
        return ChromeFeatureList.sBackGestureReflectsDesktopBehavior.isEnabled()
                && DeviceInfo.isDesktop();
    }

    private void initializeBackPressHandlers() {
        // Initialize some back press handlers early to reduce code duplication.
        mReadingListBackPressHandler =
                new ReadingListBackPressHandler(
                        /* activity= */ this,
                        getActivityTabProvider(),
                        mBookmarkModelSupplier,
                        mBookmarkManagerOpenerSupplier);

        mBackPressManager.setHasSystemBackArm(true);
        if (!isTablet()) {
            mBackPressManager.addHandler(
                    mReadingListBackPressHandler, BackPressHandler.Type.SHOW_READING_LIST);
        }
        // On desktop Android, OS back presses should not change which tab is focused, so this
        // handler is neither created nor registered there.
        if (!shouldUseDesktopBackConventions()
                && ChromeFeatureList.sSendTabToSelfSwitchToParentOnBack.isEnabled()) {
            mSendTabToSelfBackPressHandler =
                    new SendTabToSelfBackPressHandler(
                            getActivityTabProvider().asObservable(), this::getTabModelSelector);
            mBackPressManager.addHandler(
                    mSendTabToSelfBackPressHandler, BackPressHandler.Type.SEND_TAB_TO_SELF);
        }
        // On desktop Android, OS back presses should not close tabs or minimize the Chrome app,
        // so we skip creating and registering this handler.
        if (!shouldUseDesktopBackConventions() && mMinimizeAppAndCloseTabBackPressHandler == null) {
            mMinimizeAppAndCloseTabBackPressHandler =
                    new MinimizeAppAndCloseTabBackPressHandler(
                            getActivityTabProvider().asObservable(),
                            this::backShouldCloseTab,
                            this::minimizationShouldCloseTab,
                            this::closeTabUponMinimization,
                            this::sendToBackground);
            mBackPressManager.addHandler(
                    mMinimizeAppAndCloseTabBackPressHandler,
                    BackPressHandler.Type.MINIMIZE_APP_AND_CLOSE_TAB);
            if (MinimizeAppAndCloseTabBackPressHandler.supportCloseTabUponMinimization()) {
                mBackPressManager.addOnSystemNavigationObserver(
                        mMinimizeAppAndCloseTabBackPressHandler);
            }
        }
    }

    /**
     * On Android 16+ (Baklava), registers {@link
     * SystemOnBackInvokedCallbacks#moveTaskToBackCallback} at {@link
     * OnBackInvokedDispatcher#PRIORITY_DEFAULT} during {@link #onPreCreate()} before any {@link
     * androidx.activity.OnBackPressedCallback} is enabled. This ensures that when {@link
     * BackPressManager} has enabled handlers, AndroidX's {@link
     * androidx.activity.OnBackPressedDispatcher} callback is registered on top of {@code
     * mMoveTaskToBackCallback}, and when no handler is enabled (e.g. on a root NTP without back
     * stack history), {@code mMoveTaskToBackCallback} is the top callback so the activity is
     * minimized (moveTaskToBack) with the system back-to-home animation rather than finished,
     * preserving Incognito sessions when opened via launcher shortcuts (crbug.com/579576444).
     */
    @VisibleForTesting
    void maybeRegisterPredictiveBackToHomeCallback() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && !shouldUseDesktopBackConventions()
                && mMoveTaskToBackCallback == null) {
            mMoveTaskToBackCallback = SystemOnBackInvokedCallbacks.moveTaskToBackCallback(this);
            getOnBackInvokedDispatcher()
                    .registerOnBackInvokedCallback(
                            OnBackInvokedDispatcher.PRIORITY_DEFAULT, mMoveTaskToBackCallback);
        }
    }

    @VisibleForTesting
    void maybeUnregisterPredictiveBackToHomeCallback() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && mMoveTaskToBackCallback != null) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(mMoveTaskToBackCallback);
            mMoveTaskToBackCallback = null;
        }
    }

    /**
     * Returns the handler that switches back to the parent tab when the back gesture is used on a
     * tab opened from the Send Tab To Self message banner, or null if the feature is disabled or
     * this device uses desktop back conventions.
     */
    public @Nullable SendTabToSelfBackPressHandler getSendTabToSelfBackPressHandler() {
        return mSendTabToSelfBackPressHandler;
    }

    /**
     * [true]: Reached the bottom of the back stack on a tab the user did not explicitly create
     * (i.e. it was created by an external app or opening a link in background, etc). [false]:
     * Reached the bottom of the back stack on a tab that the user explicitly created (e.g.
     * selecting "new tab" from menu). Also applies if the close action would result in the
     * destruction of a collaboration.
     *
     * @return Whether pressing the back button on the provided Tab should close the Tab.
     */
    @Override
    public boolean backShouldCloseTab(Tab tab) {
        if (!tab.isInitialized() || tab.isClosing() || tab.isDestroyed()) {
            return false;
        }
        TabModel tabModel = mTabModelSelector.getModel(tab.isOffTheRecord());
        if (!DataSharingTabGroupUtils.getSyncedGroupsDestroyedByTabRemoval(
                        tabModel, Collections.singletonList(tab))
                .collaborationGroupsDestroyed
                .isEmpty()) {
            return false;
        }

        return TabLaunchTypeUtils.shouldCloseTabOnBackPress(tab);
    }

    /**
     * Returns whether the provided {@link Tab} should be closed when Chrome is minimized to the
     * background via system back press (e.g. tabs opened from an external app or launcher
     * shortcut).
     */
    @VisibleForTesting
    boolean minimizationShouldCloseTab(Tab tab) {
        if (!backShouldCloseTab(tab)) return false;
        return tab.getLaunchType() == TabLaunchType.FROM_LAUNCHER_SHORTCUT
                || TabAssociatedApp.isOpenedFromExternalApp(tab);
    }

    /**
     * Sends this Activity to the background.
     *
     * @param tabToClose Tab that will be closed once the app is not visible.
     */
    private void sendToBackground(@Nullable final Tab tabToClose) {
        Log.i(TAG, "sendToBackground(): %s", tabToClose);
        moveTaskToBack(true);
        if (tabToClose != null) closeTabUponMinimization(tabToClose);
    }

    private void closeTabUponMinimization(Tab tabToClose) {
        // In the case of closing a tab upon minimization, don't allow the close action to
        // happen until after our app is minimized to make sure we don't get a brief glimpse of
        // the newly active tab before we exit Chrome.
        //
        // If the runnable doesn't run before the Activity dies, Chrome won't crash but the tab
        // won't be closed (crbug.com/40457356).
        if (MinimizeAppAndCloseTabBackPressHandler.supportCloseTabUponMinimization()) {
            // TODO(crbug.com/450560278): closing the tab synchronously may introduce visual jank.
            // Might require improvements.
            closeTabUponMinimizationInternalSync(tabToClose);
            return;
        }
        mHandler.postDelayed(
                () -> closeTabUponMinimizationInternalSync(tabToClose),
                CLOSE_TAB_ON_MINIMIZE_DELAY_MS);
    }

    private void closeTabUponMinimizationInternalSync(Tab tabToClose) {
        if (mTabModelSelector == null || tabToClose.isClosing() || tabToClose.isDestroyed()) {
            return;
        }

        final TabModel currentModel = mTabModelSelector.getCurrentModel();
        final TabModel tabToCloseModel = mTabModelSelector.getModel(tabToClose.isIncognito());
        if (currentModel != tabToCloseModel) {
            // This seems improbable; however, crbug.com/40067139 suggests otherwise. If
            // this happens, remain on the current tab and close the tab in the
            // other model.
            tabToCloseModel
                    .getTabRemover()
                    .closeTabs(
                            TabClosureParams.closeTab(tabToClose)
                                    .uponExit(true)
                                    .allowUndo(false)
                                    .build(),
                            /* allowDialog= */ false);
            return;
        }

        Tab nextTab = currentModel.getNextTabIfClosed(tabToClose.getId(), /* uponExit= */ true);
        tabToCloseModel
                .getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTab(tabToClose)
                                .recommendedNextTab(nextTab)
                                .uponExit(true)
                                .allowUndo(false)
                                .build(),
                        /* allowDialog= */ false);
    }

    @Override
    public boolean moveTaskToBack(boolean nonRoot) {
        try {
            return super.moveTaskToBack(nonRoot);
        } catch (NullPointerException e) {
            // Work around framework bug described in https://crbug.com/41373943.
            finish();
            return true;
        }
    }

    /**
     * Launch a URL from an intent.
     *
     * @param loadUrlParams Parameters specifying the url to load.
     * @param externalAppId External app id.
     * @param forceNewTab Whether to force the URL to be launched in a new tab or to fall back to
     *     the default behavior for making that determination.
     * @param intent The original intent.
     */
    private @Nullable Tab launchIntent(
            LoadUrlParams loadUrlParams,
            @Nullable String externalAppId,
            boolean forceNewTab,
            Intent intent) {
        if (mUiWithNativeInitialized
                && (IntentUtils.safeHasExtra(intent, IntentHandler.EXTRA_URL_DRAG_SOURCE)
                        || !UrlUtilities.isNtpUrl(loadUrlParams.getUrl()))) {
            getLayoutManager().showLayout(LayoutType.BROWSING, false);
            assumeNonNull(getToolbarManager()).finishAnimations();
        }
        boolean isIncognitoForced = isIncognitoModeForced();

        if (IntentHandler.wasIntentSenderChrome(intent)) {
            // If the intent was launched by chrome, open the new tab in the appropriate model.
            boolean isIncognito =
                    isIncognitoForced
                            || IntentUtils.safeGetBooleanExtra(
                                    intent, BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false);
            @TabLaunchType Integer launchType = IntentHandler.getTabLaunchType(intent);
            if (launchType == null) {
                if (IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_INVOKED_FROM_SHORTCUT, false)) {
                    launchType = TabLaunchType.FROM_LAUNCHER_SHORTCUT;
                } else if (IntentUtils.safeGetBooleanExtra(
                        intent, IntentHandler.EXTRA_INVOKED_FROM_APP_WIDGET, false)) {
                    launchType = TabLaunchType.FROM_APP_WIDGET;
                } else if (IncognitoTabLauncher.didCreateIntent(intent)) {
                    launchType = TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB;
                } else {
                    // Using FROM_LINK ensures the tab is parented to the current tab, which allows
                    // the back button to close these tabs and restore selection to the previous
                    // tab.
                    launchType = TabLaunchType.FROM_LINK;
                }
            }

            ChromeTabCreator tabCreator = getTabCreator(isIncognito);
            Tab parentTab = null;
            if (launchType == TabLaunchType.FROM_CHROME_UI) {
                int parentIdFromIntent =
                        IntentUtils.safeGetIntExtra(
                                intent, BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID);
                if (parentIdFromIntent != Tab.INVALID_TAB_ID && mTabModelSelector != null) {
                    parentTab = mTabModelSelector.getTabById(parentIdFromIntent);
                }
            }

            List<String> additionalUrls =
                    IntentUtils.safeGetSerializableExtra(
                            intent, BrowserIntentUtils.EXTRA_ADDITIONAL_URLS);
            boolean openAdditionalUrlsInTabGroup =
                    IntentUtils.safeGetBooleanExtra(
                            intent,
                            BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP,
                            false);

            Tab firstTab =
                    tabCreator.createNewTabs(
                            loadUrlParams,
                            additionalUrls,
                            launchType,
                            parentTab,
                            openAdditionalUrlsInTabGroup,
                            intent);

            TabModel tabModel =
                    mTabModelSelector != null && firstTab != null
                            ? mTabModelSelector.getModel(firstTab.isIncognito())
                            : null;
            if (tabModel != null) {
                // If a tab group was created for the new tabs, apply any requested group title.
                assumeNonNull(firstTab);
                TabGroupId groupId = firstTab.getTabGroupId();
                if (groupId != null) {
                    String groupTitle =
                            IntentUtils.safeGetStringExtra(
                                    intent, BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE);
                    if (groupTitle != null) {
                        tabModel.setTabGroupTitle(groupId, groupTitle);
                    }
                }
            }
            return firstTab;
        }

        Tab tab =
                getTabCreator(isIncognitoForced)
                        .launchUrlFromExternalApp(
                                loadUrlParams, externalAppId, forceNewTab, intent);
        maybeSetAppIdForViewIntent(tab, intent);
        return tab;
    }

    private void maybeSetAppIdForViewIntent(@Nullable Tab tab, Intent intent) {
        if (!ChromeFeatures.AppSpecificHistoryViewIntent.isEnabled()) return;
        // The tab object might be null if the tab is not created in current window.
        if (tab == null) return;

        String appId =
                IntentUtils.safeGetStringExtra(intent, IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE);
        if (!TextUtils.isEmpty(appId)) {
            var webContents = assertNonNull(tab.getWebContents());
            HistoryTabHelper.from(tab).setAppIdForViewIntent(appId, webContents);
        }
    }

    private void showOverview(@HubShowReason int reason) {
        if (mLayoutManager == null || TabSwitcherUtils.isGridTabSwitcherDisabled()) return;

        LayoutManagerChrome layoutManager = mLayoutManager;
        if (isInOverviewMode()) {
            if (didFinishNativeInitialization()) {
                assumeNonNull(getCompositorViewHolderSupplier().get())
                        .hideKeyboard(CallbackUtils.emptyRunnable());
            }
        }

        Tab currentTab = getActivityTab();

        // If we don't have a current tab, show the overview mode.
        if (currentTab == null) {
            TabSwitcherUtils.showHubLayout(layoutManager, /* animate= */ false, reason);
        } else {
            assumeNonNull(getCompositorViewHolderSupplier().get())
                    .hideKeyboard(
                            () -> {
                                if (isActivityFinishingOrDestroyed()) return;
                                TabSwitcherUtils.showHubLayout(
                                        layoutManager, /* animate= */ true, reason);
                            });
        }
    }

    private void hideOverview(boolean animate) {
        assert isInOverviewMode();
        if (getCurrentTabModel().getCount() != 0) {
            // Don't hide overview if current tab stack is empty()
            assumeNonNull(mLayoutManager).showLayout(LayoutType.BROWSING, animate);
        }
    }

    @Override
    public void onSaveInstanceState(Bundle outState) {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onSaveInstanceState")) {
            super.onSaveInstanceState(outState);
            getSessionStateCryptor().saveToBundle(outState);
            saveToBaseBundle(outState);
        }
    }

    @Override
    public void onSaveInstanceState(Bundle outState, PersistableBundle outPersistentState) {
        if (ChromeFeatureList.sPersistAcrossRebootsDebugLogs.isEnabled()) {
            Log.i(TAG_PERSIST_ACROSS_REBOOTS, "onSaveInstanceState()");
        }
        super.onSaveInstanceState(outState, outPersistentState);
        if (shouldPersistAcrossReboots()) {
            saveToBaseBundle(outPersistentState);
            getSessionStateCryptor().saveToPersistableBundle(outPersistentState);
            outPersistentState.putLong(
                    PREVIOUS_VERSION_CODE, ApkInfo.getPackageVersionCodeAsLong());

            // Store a unique id to verify the state that is restored later. The bundle's hashCode
            // works fine here, though note that it only reflects the object id, not the bundle's
            // contents.
            int persistentStateId = outPersistentState.hashCode();
            MultiWindowUtils.writeLatestPersistentStateId(mWindowId, persistentStateId);
            outPersistentState.putInt(PERSISTENT_STATE_ID, persistentStateId);
        }
    }

    private void saveToBaseBundle(BaseBundle bundle) {
        bundle.putInt(WINDOW_INDEX, TabWindowManagerSingleton.getInstance().getIdForWindow(this));

        Boolean isIncognito = getCurrentTabModel().isIncognito();
        bundle.putBoolean(IS_INCOGNITO_SELECTED, isIncognito);
        bundle.putInt(SUPPORTED_PROFILE_TYPE, mSupportedProfileType);
        // If it's Incognito and native is initialized and profile exists, serialize duration
        // service state.
        if (isIncognito && ProfileManager.isInitialized()) {
            var profile = assertNonNull(getCurrentTabModel().getProfile());
            AndroidSessionDurationsServiceState.serializeFromNative(bundle, profile);
        }
    }

    @Override
    @SuppressWarnings("NullAway")
    public void onDestroyInternal() {
        mPendingActorFallbackRunnable = null;

        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }

        if (mReadingListBackPressHandler != null) {
            mReadingListBackPressHandler.destroy();
            mReadingListBackPressHandler = null;
        }
        if (mSendTabToSelfBackPressHandler != null) {
            mSendTabToSelfBackPressHandler.destroy();
            mSendTabToSelfBackPressHandler = null;
        }
        if (mMinimizeAppAndCloseTabBackPressHandler != null) {
            mMinimizeAppAndCloseTabBackPressHandler.destroy();
            mMinimizeAppAndCloseTabBackPressHandler = null;
        }
        maybeUnregisterPredictiveBackToHomeCallback();

        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }

        if (mNavigationFinishedObserver != null) {
            mNavigationFinishedObserver.destroy();
            mNavigationFinishedObserver = null;
        }

        mTabModelNotificationDotManager.destroy();

        if (mHistoricalTabModelObserver != null) mHistoricalTabModelObserver.destroy();

        if (mUndoRefocusHelper != null) mUndoRefocusHelper.destroy();

        if (mTabModelObserver != null) mTabModelObserver.destroy();

        if (mTabModelSelectorObserver != null && mTabModelSelector != null) {
            mTabModelSelector.removeObserver(mTabModelSelectorObserver);
            mTabModelSelectorObserver = null;
        }

        if (mUndoBarPopupController != null) {
            mUndoBarPopupController.destroy();
            mUndoBarPopupController = null;
        }

        StartupPaintPreviewHelper startupPaintPreviewHelper =
                mStartupPaintPreviewHelperSupplier.get();
        if (startupPaintPreviewHelper != null) {
            startupPaintPreviewHelper.destroy();
        }
        StartupPaintPreviewHelperSupplier.destroy(mStartupPaintPreviewHelperSupplier);
        QuickDeleteControllerProvider.detach(mQuickDeleteControllerFactory);

        var moduleRegistry = mModuleRegistrySupplier.get();
        if (moduleRegistry != null) {
            moduleRegistry.destroy();
        }

        // When sDestroyOtrProfileOnWindowClose is enabled, defer destroying
        // mIncognitoCookiesFetcher to onPostDestroy() after maybeDestroyOtrProfile() so it remains
        // registered as a ProfileManager.Observer to delete persisted incognito cookies if closing
        // this window destroys the OTR profile.
        if (!ChromeFeatureList.sDestroyOtrProfileOnWindowClose.isEnabled()) {
            destroyIncognitoCookiesFetcher();
        }

        TabObscuringHandler tabObscuringHandler = getTabObscuringHandler();
        if (tabObscuringHandler != null) {
            tabObscuringHandler.removeObserver(mCompositorViewHolder);
        }

        if (isTablet()) ChromeAccessibilityUtil.get().removeObserver(mCompositorViewHolder);
        ChromeAccessibilityUtil.get().removeObserver(mLayoutManager);

        if (mTabDelegateFactory != null) mTabDelegateFactory.destroy();

        mAppLaunchDrawBlocker.destroy();

        if (mAuxiliarySearchController != null) {
            mAuxiliarySearchController.destroy(getLifecycleDispatcher());
        }

        if (mDragDropDelegate != null) {
            mDragDropDelegate.destroy();
        }

        if (mHubProvider != null) mHubProvider.destroy();

        if (mDseNewTabUrlManager != null) {
            mDseNewTabUrlManager.destroy();
        }

        if (mSuggestionEventObserver != null) {
            mSuggestionEventObserver.destroy();
            mSuggestionEventObserver = null;
        }

        if (mGroupSuggestionsPromotionCoordinator != null) {
            mGroupSuggestionsPromotionCoordinator.destroy();
            mGroupSuggestionsPromotionCoordinator = null;
        }

        if (mXrSceneCoreSessionManagerSupplier.hasValue()) {
            var xrSceneCoreSessionManager = mXrSceneCoreSessionManagerSupplier.get();
            if (xrSceneCoreSessionManager != null) {
                xrSceneCoreSessionManager
                        .getXrSpaceModeObservableSupplier()
                        .removeObserver(mOnXrSpaceModeChanged);
                xrSceneCoreSessionManager.destroy();
            }
        }

        if (mXrSceneCoreSessionInitializer != null) {
            mXrSceneCoreSessionInitializer.destroy();
        }

        if (mTipsPromoCoordinator != null) {
            mTipsPromoCoordinator.destroy();
            mTipsPromoCoordinator = null;
        }

        if (mRecentlyClosedEntriesManager != null) {
            RecentlyClosedEntriesManagerTrackerFactory.getInstance()
                    .destroy(mRecentlyClosedEntriesManager);
        }

        if (mFindsManager != null) {
            mFindsManager.destroy();
            mFindsManager = null;
        }

        super.onDestroyInternal();
    }

    @Override
    protected @TabDestroyStatus int destroyTabModels() {
        @TabDestroyStatus int status = TabDestroyStatus.NO_SHUTDOWN;
        try {
            if (mIsRecreating) {
                TabWindowManager tabWindowManager =
                        TabWindowManagerSingleton.getInstanceIfCreated();
                if (tabWindowManager != null) {
                    tabWindowManager.notifyActivityRecreating(this);
                }
            }
            TabModelOrchestrator orchestrator =
                    mTabModelOrchestrator != null
                            ? mTabModelOrchestrator
                            : getTabModelOrchestratorSupplier().get();
            if (orchestrator != null) {
                status = orchestrator.destroy();
            }
        } finally {
            IncognitoTabHostRegistry.getInstance().unregister(mIncognitoTabHost);
        }
        return status;
    }

    private void destroyIncognitoCookiesFetcher() {
        if (mIncognitoCookiesFetcher != null) {
            mIncognitoCookiesFetcher.destroy();
            mIncognitoCookiesFetcher = null;
        }
    }

    @Override
    protected void onPostDestroy() {
        super.onPostDestroy();
        if (isFinishing() && didFinishNativeInitialization()) {
            if (ChromeFeatureList.sDestroyOtrProfileOnWindowClose.isEnabled()) {
                // Runs after mIncognitoTabHost is unregistered in destroyTabModels() and
                // before mIncognitoCookiesFetcher is destroyed below.
                if (mSupportedProfileType != SupportedProfileType.REGULAR
                        && !mIsRecreating
                        && maybeDestroyOtrProfile(/* checkUnloadedTasks= */ true)
                        && !IncognitoTabHostUtils.doIncognitoTabsExist()) {
                    // Dismiss the incognito notification if there are no incognito tabs.
                    IncognitoNotificationManager.dismissIncognitoNotification();
                }
            } else if (mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD
                    && ChromeFeatureList.sEnforceIncognitoIsolation.isEnabled()) {
                maybeDestroyOtrProfile(/* checkUnloadedTasks= */ false);
            }
        }
        destroyIncognitoCookiesFetcher();
    }

    /**
     * Requests destruction of the OTR profile if it is no longer in use.
     *
     * @param checkUnloadedTasks Whether to skip destruction if other unloaded tasks may still hold
     *     incognito tabs.
     * @return Whether destruction of the OTR profile was requested.
     */
    private boolean maybeDestroyOtrProfile(boolean checkUnloadedTasks) {
        ProfileProvider profileProvider = getProfileProviderSupplier().get();
        Profile otrProfile =
                profileProvider != null ? profileProvider.getOffTheRecordProfile() : null;
        if (otrProfile == null || !IncognitoProfileDestroyer.canDestroyProfile(otrProfile)) {
            return false;
        }
        // ChromeActivity#onPreCreate() registers the orchestrator before any ChromeTabbedActivity
        // is created, so it has observed this activity's destruction and recorded its task as
        // closed. getInstance() throws if the orchestrator was never registered.
        if (checkUnloadedTasks
                && MultiInstanceOrchestratorFactory.getInstance().mayHaveUnloadedIncognitoTabs()) {
            return false;
        }
        ProfileManager.destroyWhenAppropriate(otrProfile);
        return true;
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        if (ChromeApplicationImpl.isSevereMemorySignal(level)) {
            NativePageAssassin.getInstance().freezeAllHiddenPages();
        }
    }

    @Override
    protected boolean isCurrentTabVisible() {
        return !isInOverviewMode() && getCurrentTabModel().getCount() != 0;
    }

    @Override
    protected boolean supportsTabbedBrowserCommands() {
        return true;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        Boolean result =
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        mUiWithNativeInitialized,
                        getFullscreenManager(),
                        /* menuOrKeyboardActionController= */ this,
                        this);

        if (Boolean.TRUE.equals(result)) return result;

        if (!UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
            @Nullable ToolbarManager toolbarManager =
                    mRootUiCoordinator.getToolbarManagerSupplier().get();
            ExtensionsToolbarCoordinator extensionsToolbarCoordinator =
                    toolbarManager == null
                            ? null
                            : toolbarManager.getExtensionsToolbarCoordinator();
            if (extensionsToolbarCoordinator != null) {
                // Handle extension shortcuts.
                if (extensionsToolbarCoordinator.dispatchKeyEvent(event)) {
                    result = true;
                }
            }
        }

        return result != null ? result : super.dispatchKeyEvent(event);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (!mUiWithNativeInitialized) {
            return super.onKeyDown(keyCode, event);
        }
        // Detecting a long press of the back button via onLongPress is broken in Android N.
        // To work around this, use a postDelayed, which is supported in all versions.
        if (keyCode == KeyEvent.KEYCODE_BACK
                && !isTablet()
                && !getFullscreenManager().getPersistentFullscreenMode()) {
            if (mShowHistoryRunnable == null) mShowHistoryRunnable = this::showFullHistorySheet;
            mHandler.postDelayed(mShowHistoryRunnable, ViewConfiguration.getLongPressTimeout());
            return super.onKeyDown(keyCode, event);
        }
        boolean keyboardShortcutHandled =
                KeyboardShortcuts.onKeyDown(
                        event,
                        isCurrentTabVisible(),
                        true,
                        getTabModelSelector(),
                        /* menuOrKeyboardActionController= */ this);
        if (keyboardShortcutHandled) {
            RecordUserAction.record("MobileKeyboardShortcutUsed");
        }
        return keyboardShortcutHandled || super.onKeyDown(keyCode, event);
    }

    private void showFullHistorySheet() {
        ((TabbedRootUiCoordinator) mRootUiCoordinator).showFullHistorySheet();
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_BACK && !isTablet()) {
            assumeNonNull(mShowHistoryRunnable);
            mHandler.removeCallbacks(mShowHistoryRunnable);
            mShowHistoryRunnable = null;
            if (event.getEventTime() - event.getDownTime()
                            >= ViewConfiguration.getLongPressTimeout()
                    && NavigationSheet.isInstanceShowing(
                            assertNonNull(mRootUiCoordinator.getBottomSheetController()))) {
                // If tab history popup is showing, do not process the keyUp event
                // which will dismiss it immediately.
                return true;
            }
        }
        return super.onKeyUp(keyCode, event);
    }

    public boolean hasPendingNavigationRunnableForTesting() {
        ThreadUtils.assertOnUiThread();
        return mShowHistoryRunnable != null;
    }

    public @Nullable RecentlyClosedEntriesManager getRecentlyClosedEntriesManagerForTesting() {
        return mRecentlyClosedEntriesManager;
    }

    @Override
    public void onProvideKeyboardShortcuts(
            List<KeyboardShortcutGroup> data, Menu menu, int deviceId) {
        data.addAll(KeyboardShortcuts.createShortcutGroup(this));
    }

    public @Nullable View getTabsViewForTesting() {
        return getCompositorViewHolderSupplier().get();
    }

    @VisibleForTesting
    public LayoutManagerChrome getLayoutManager() {
        return (LayoutManagerChrome)
                assumeNonNull(getCompositorViewHolderSupplier().get()).getLayoutManager();
    }

    @VisibleForTesting
    public OneshotSupplier<LayoutStateProvider> getLayoutStateProviderSupplier() {
        return mLayoutStateProviderSupplier;
    }

    public OneshotSupplier<TabSwitcher> getTabSwitcherSupplierForTesting() {
        return mTabSwitcherSupplier;
    }

    @VisibleForTesting
    void maybeRegisterIncognitoTabHost() {
        if (mSupportedProfileType != SupportedProfileType.REGULAR
                || !ChromeFeatureList.sEnforceIncognitoIsolation.isEnabled()) {
            IncognitoTabHostRegistry.getInstance().register(mIncognitoTabHost);
        }
    }

    public IncognitoTabHost getIncognitoTabHostForTesting() {
        return mIncognitoTabHost;
    }

    public void setTabModelSelectorForTesting(TabModelSelectorBase tabModelSelector) {
        mTabModelSelector = tabModelSelector;
    }

    public void setLocaleManagerForTesting(LocaleManager localeManager) {
        mLocaleManager = localeManager;
    }

    public @Nullable OnBackInvokedCallback getMoveTaskToBackCallbackForTesting() {
        return mMoveTaskToBackCallback;
    }

    @Override
    // mTabModelOrchestrator is non-null in production, but this test-only setter nulls it out
    // when given a non-tabbed orchestrator.
    @SuppressWarnings("NullAway")
    public void setTabModelOrchestratorForTesting(TabModelOrchestrator tabModelOrchestrator) {
        super.setTabModelOrchestratorForTesting(tabModelOrchestrator);
        if (tabModelOrchestrator instanceof TabbedModeTabModelOrchestrator tabbedOrchestrator) {
            mTabModelOrchestrator = tabbedOrchestrator;
        } else {
            mTabModelOrchestrator = null;
        }
    }

    private ComposedBrowserControlsVisibilityDelegate getAppBrowserControlsVisibilityDelegate() {
        return mRootUiCoordinator.getAppBrowserControlsVisibilityDelegate();
    }

    // App Menu related code -----------------------------------------------------------------------

    @Override
    public boolean canShowAppMenu() {
        // The popup menu relies on the model created during the full UI initialization, so do not
        // attempt to show the menu until the UI creation has finished.
        if (!mUiWithNativeInitialized) return false;

        // If the current active tab is showing a tab modal dialog, an app menu shouldn't be shown
        // in any cases, e.g. when a hardware menu button is clicked.
        Tab tab = getActivityTab();
        if (tab != null && ChromeTabModalPresenter.isDialogShowing(tab)) return false;

        return super.canShowAppMenu();
    }

    @Override
    public boolean isInOverviewMode() {
        return mLayoutManager != null && mLayoutManager.isLayoutVisible(LayoutType.HUB);
    }

    @Override
    public void onStart() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onStart")) {
            super.onStart();
        }
    }

    @Override
    public void onStop() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onStop")) {
            super.onStop();
        }
    }

    @Override
    public void onPause() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onPause")) {

            // isColdStart() relies on {@link SimpleStartupForegroundSessionDetector} and the
            // session is discarded during AsyncInitializationActivity's onPause so the metric has
            // to be recorded here instead of onPauseWithNative().
            if (!isColdStart()
                    && isMainIntentLaunchPostOnResume()
                    && mTimeToFirstDrawAfterStartMs != 0) {
                RecordHistogram.recordTimesHistogram(
                        HISTOGRAM_MAIN_INTENT_TIME_TO_FIRST_DRAW_WARM_MS,
                        mTimeToFirstDrawAfterStartMs);
            }
            super.onPause();
        }
    }

    @Override
    public void onResume() {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onResume")) {
            super.onResume();
        }
    }

    @Override
    public void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        try (TraceEvent e = TraceEvent.scoped("ChromeTabbedActivity.onActivityResult")) {
            super.onActivityResult(requestCode, resultCode, data);
        }
    }

    @Override
    public void performOnConfigurationChanged(Configuration newConfig) {
        try (TraceEvent e =
                TraceEvent.scoped("ChromeTabbedActivity.performOnConfigurationChanged")) {
            super.performOnConfigurationChanged(newConfig);
        }
    }

    /** Writes the tab state to disk. */
    @VisibleForTesting
    public void saveState() {
        mTabModelOrchestrator.saveState();
    }

    @Override
    public void onEnterVr() {
        super.onEnterVr();
        assumeNonNull(mControlContainer);
        mControlContainer.setVisibility(View.INVISIBLE);
        if (mVrBrowserControlsVisibilityDelegate == null) {
            mVrBrowserControlsVisibilityDelegate = new BrowserControlsVisibilityDelegate();
            getAppBrowserControlsVisibilityDelegate()
                    .addDelegate(mVrBrowserControlsVisibilityDelegate);
        }
        mVrBrowserControlsVisibilityDelegate.set(BrowserControlsState.HIDDEN);
    }

    @Override
    public void onExitVr() {
        super.onExitVr();
        assumeNonNull(mControlContainer);
        mControlContainer.setVisibility(View.VISIBLE);
        if (mVrBrowserControlsVisibilityDelegate != null) {
            mVrBrowserControlsVisibilityDelegate.set(BrowserControlsState.BOTH);
        }
    }

    /**
     * Reports that a new tab launcher shortcut was selected or an action equivalent to a shortcut
     * was performed.
     *
     * @param isIncognito Whether the shortcut or action created a new incognito tab.
     */
    private void reportNewTabShortcutUsed(boolean isIncognito) {
        ShortcutManager shortcutManager = getSystemService(ShortcutManager.class);
        shortcutManager.reportShortcutUsed(
                isIncognito ? "new-incognito-tab-shortcut" : "new-tab-shortcut");
    }

    public MultiInstanceManager getMultiInstanceMangerForTesting() {
        return mMultiInstanceManager;
    }

    public MismatchedIndicesHandler getMismatchedIndicesHandlerForTesting() {
        return mMismatchedIndicesHandler;
    }

    @VisibleForTesting
    public ChromeNextTabPolicySupplier getNextTabPolicySupplier() {
        return (ChromeNextTabPolicySupplier) mNextTabPolicySupplier;
    }

    /** Returns whether to show a NTP as the home surface at startup on tablet in regular mode. */
    private boolean shouldShowNtpHomeSurfaceOnStartup() {
        if (mTabModelSelector.isIncognitoSelected()) return false;

        assert mInactivityTrackerSupplier.get() != null;
        return ReturnToChromeUtil.shouldShowNtpAsHomeSurfaceAtStartup(
                getIntent(),
                getSavedInstanceState(),
                getPersistentInstanceState(),
                mInactivityTrackerSupplier.get());
    }

    /**
     * Creates an adapter between the hub's overview alpha observer that takes a float and the
     * format that the hub expects which is a double.
     */
    private OverviewModeAlphaObserver adaptOnOverviewColorAlphaChange() {
        return alpha -> {
            // If the manager is still null, it doesn't matter whatever is happening. Can safely
            // ignore any signal.
            HubManager hubManager = mHubManagerSupplier.get();
            if (hubManager == null) {
                return;
            }

            OverviewModeAlphaObserver overviewModeAlphaObserver =
                    hubManager.getHubController().getHubColorMixer().getOverviewModeAlphaObserver();
            overviewModeAlphaObserver.accept(alpha);
        };
    }

    private void maybeShowTabSwitcherAfterTabModelLoad(Intent intent) {
        if (!TabUiUtils.isDataSharingFunctionalityEnabled()) return;
        if (!IntentHandler.wasIntentSenderChrome(intent)) return;
        // TODO(crbug.com/369186228): Remove incognito early out.
        if (mTabModelSelector.isIncognitoSelected()) return;

        if (IntentUtils.safeHasExtra(intent, DataSharingIntentUtils.INVITATION_URL_EXTRA)) {
            String urlString =
                    IntentUtils.safeGetStringExtra(
                            intent, DataSharingIntentUtils.INVITATION_URL_EXTRA);
            GURL url = new GURL(urlString);

            DataSharingTabManager dataSharingTabManager =
                    assumeNonNull(mRootUiCoordinator.getDataSharingTabManager());
            dataSharingTabManager.initiateJoinFlow(
                    url, r -> doRunnableOnTabSwitcher(r, HubShowReason.DATA_SHARING));
        } else if (IntentUtils.safeHasExtra(
                intent, DataSharingIntentUtils.TAB_GROUP_SYNC_ID_EXTRA)) {
            String syncId =
                    IntentUtils.safeGetStringExtra(
                            intent, DataSharingIntentUtils.TAB_GROUP_SYNC_ID_EXTRA);
            Runnable openTabGroupDialogRunnable =
                    () -> {
                        DataSharingTabManager dataSharingTabManager =
                                assumeNonNull(mRootUiCoordinator.getDataSharingTabManager());
                        var profile = assertNonNull(mTabModelProfileSupplier.get());
                        TabGroupSyncService tabGroupSyncService =
                                assumeNonNull(TabGroupSyncServiceFactory.getForProfile(profile));
                        assert syncId != null;
                        SavedTabGroup syncGroup =
                                assumeNonNull(tabGroupSyncService.getGroup(syncId));
                        assert syncGroup.collaborationId != null;
                        dataSharingTabManager.displayTabGroupAnywhere(
                                syncGroup.collaborationId, /* isFromInviteFlow= */ false);
                    };
            doRunnableOnTabSwitcher(openTabGroupDialogRunnable, HubShowReason.DATA_SHARING);
        }
    }

    private void doRunnableOnTabSwitcher(Runnable runnable, @HubShowReason int reason) {
        OneshotSupplier<TabModelSelector> wrappedSelector =
                TabModelUtils.onInitializedTabModelSelector(getTabModelSelectorSupplier());
        SupplierUtils.waitForAll(
                () -> {
                    if (isActivityFinishingOrDestroyed()) return;
                    TabSwitcherUtils.navigateToTabSwitcher(
                            assumeNonNull(mLayoutManager), /* animate= */ false, reason, runnable);
                },
                wrappedSelector,
                mLayoutStateProviderSupplier);
    }

    public @Nullable UndoBarController getUndoBarControllerForTesting() {
        return mUndoBarPopupController;
    }

    private @Nullable ArchivedTabsAutoDeletePromoManager getArchivedTabsAutoDeletePromoManager() {
        initiateArchivedTabsAutoDeletePromoManager();
        return mArchivedTabsAutoDeletePromoManager;
    }

    private void initiateArchivedTabsAutoDeletePromoManager() {
        if (mArchivedTabsAutoDeletePromoManager != null) return;
        if (!ChromeSharedPreferences.getInstance()
                .readBoolean(
                        ChromePreferenceKeys.TAB_DECLUTTER_AUTO_DELETE_DECISION_MADE,
                        /* defaultValue= */ false)) {
            TabArchiveSettings settings = TabArchiveSettings.getInstance();
            mArchivedTabsAutoDeletePromoManager =
                    new ArchivedTabsAutoDeletePromoManager(
                            ChromeTabbedActivity.this,
                            assertNonNull(mRootUiCoordinator.getBottomSheetController()),
                            settings,
                            settings.getArchivedTabCountSupplier());
        }
    }

    private void onXrSpaceModeChanged(boolean fullSpaceMode) {
        if (mCompositorViewHolder != null) {
            mCompositorViewHolder.getCompositorView().setXrFullSpaceMode(fullSpaceMode);
        }
    }

    private void maybeInitializeXrSceneCoreSession() {
        if (DeviceInfo.isXr()) {
            assert XrModule.isInstalled() : "XR module must be installed on XR devices. ";
            var xrSceneCoreSessionManager = assertNonNull(mXrSceneCoreSessionManagerSupplier.get());
            mXrSceneCoreSessionInitializer =
                    XrModule.getImpl()
                            .getXrSceneCoreSessionInitializer(
                                    getLifecycleDispatcher(), xrSceneCoreSessionManager);
            mXrSceneCoreSessionInitializer.initialize(INITIAL_XR_FULL_SPACE_MODE);
        }
    }

    private @Nullable XrSceneCoreSessionManager createXrSceneCoreSessionManager() {
        assert !mXrSceneCoreSessionManagerSupplier.hasValue();

        XrSceneCoreSessionManager xrSceneCoreSessionManager = null;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            if (DeviceInfo.isXr()) {
                assert XrModule.isInstalled() : "XR module must be installed on XR devices. ";
                xrSceneCoreSessionManager = XrModule.getImpl().getXrSceneCoreSessionManager(this);
                xrSceneCoreSessionManager
                        .getXrSpaceModeObservableSupplier()
                        .addSyncObserver(mOnXrSpaceModeChanged);
            }
        }
        return xrSceneCoreSessionManager;
    }

    private NonNullObservableSupplier<Boolean> getXrSpaceModeObservableSupplier() {
        var xrSceneCoreSessionManager = mXrSceneCoreSessionManagerSupplier.get();
        return xrSceneCoreSessionManager != null
                ? xrSceneCoreSessionManager.getXrSpaceModeObservableSupplier()
                : ObservableSuppliers.alwaysFalse();
    }

    @Override
    public @SupportedProfileType int getSupportedProfileType() {
        return mSupportedProfileType;
    }

    @Override
    protected void applyThemeOverlays() {
        super.applyThemeOverlays();

        if (isIncognitoWindow()) {
            // This overlay is for incognito windowing. Any overlay that attempts to change color
            // roles should be placed before this call in order to not alter incognito coloring.
            applySingleThemeOverlay(R.style.ThemeOverlay_BrowserUI_TabbedMode_Incognito);
        }
    }

    // Applies dynamic colors based on incognito windowing status.
    @Override
    protected boolean shouldApplyDynamicColors() {
        return !isIncognitoWindow();
    }

    /** Returns whether current activity is an incognito window. */
    @Override
    public boolean isIncognitoWindow() {
        return mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD;
    }

    private void initializeSuggestionMetricsTracker() {
        ProfileProvider profileProvider = getProfileProviderSupplier().get();
        assert profileProvider != null;

        Profile profile = profileProvider.getOriginalProfile();
        SuggestionMetricsService metricsService =
                SuggestionMetricsServiceFactory.getForProfile(profile);
        if (metricsService == null) return;
        metricsService.initializeTracker(
                mWindowId, this, mTabModelSelector, getLifecycleDispatcher());
    }

    private void setHasIncognitoExtra(@Nullable Intent intent) {
        if (mHasIncognitoExtra || intent == null) return;

        mHasIncognitoExtra =
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false)
                        || intent.getBooleanExtra(
                                BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false);
    }

    private @Nullable BottomBarHostManager getBottomBarHostManager() {
        if (mBottomBarHostManager == null && BottomBarConfigUtils.isBottomBarEnabled(this)) {
            mBottomBarHostManager = new BottomBarHostManager();
        }
        return mBottomBarHostManager;
    }

    @Override
    protected void initializeNightModeStateProvider() {
        if (mIncognitoWindowNightModeStateProvider != null) {
            mIncognitoWindowNightModeStateProvider.initialize(getDelegate());
        } else {
            super.initializeNightModeStateProvider();
        }
    }

    @Override
    protected NightModeStateProvider createNightModeStateProvider() {
        if (mHasIncognitoExtra && IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            mIncognitoWindowNightModeStateProvider = new IncognitoWindowNightModeStateProvider();
            return mIncognitoWindowNightModeStateProvider;
        }
        return super.createNightModeStateProvider();
    }

    @Override
    public void onPreAttachIntentAvailable(Intent intent) {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            setHasIncognitoExtra(intent);
        }
    }

    @VisibleForTesting
    boolean shouldIgnoreIncognitoFiles(boolean hadCipherData) {
        return !hadCipherData || mSupportedProfileType == SupportedProfileType.REGULAR;
    }

    @VisibleForTesting
    boolean shouldIgnoreRegularFiles() {
        return isIncognitoModeForced()
                || mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD;
    }

    private boolean isIncognitoModeForced() {
        var profileProvider = getProfileProviderSupplier().get();
        if (profileProvider == null) {
            // If the profile is not yet loaded, we assume policy is not forced.
            // Once the profile becomes available, getProfileProviderSupplier().onAvailable()
            // will trigger and enforce the policy if necessary.
            return false;
        }
        return IncognitoUtils.isIncognitoModeForced(profileProvider.getOriginalProfile());
    }

    private boolean shouldRedirectToIncognitoWindow() {
        return IncognitoUtils.shouldOpenIncognitoAsWindow() && !mHasIncognitoExtra;
    }

    /**
     * Enforces the forced incognito policy by closing all normal tabs and redirecting the user to a
     * new incognito window if necessary.
     *
     * @param isStartup Whether this is called during activity startup.
     * @param startupIntent The startup {@link Intent} captured in {@link #initializeState()}, or
     *     {@code null} when unavailable (e.g., mid-session policy changes).
     * @param hasSavedOrPersistentInstanceState Whether saved or persistent instance state was
     *     present when {@link #initializeState()} ran.
     * @return True if the activity is finishing or destroyed (including when finished/redirected by
     *     this call), false otherwise.
     */
    @VisibleForTesting
    boolean enforceIncognitoForcedPolicy(
            boolean isStartup,
            @Nullable Intent startupIntent,
            boolean hasSavedOrPersistentInstanceState) {
        if (isActivityFinishingOrDestroyed()) return true;
        if (!isIncognitoModeForced()) return false;

        mTabModelSelector
                .getModel(false)
                .getTabRemover()
                .closeTabs(
                        TabClosureParams.closeAllTabs().allowUndo(false).build(),
                        /* allowDialog= */ false);

        if (shouldRedirectToIncognitoWindow()) {
            boolean hasFreshStartupIntent =
                    isStartup && !hasSavedOrPersistentInstanceState && startupIntent != null;
            Intent newIntent = null;
            if (hasFreshStartupIntent) {
                newIntent =
                        IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                                ChromeTabbedActivity.this, startupIntent);
            } else {
                // Avoid popping a new window over the user's active app or a turned-off screen when
                // redirecting without a fresh startup intent (mid-session policy change, activity
                // recreation/restoration, or null startup intent). finishAndRemoveTask() cleans up
                // this activity so Chrome opens fresh in Incognito when re-launched.
                @ActivityState int state = ApplicationStatus.getStateForActivity(this);
                boolean isForeground =
                        state == ActivityState.RESUMED
                                || state == ActivityState.STARTED
                                || state == ActivityState.CREATED;
                if (isForeground && IntentHandler.isScreenOn(ChromeTabbedActivity.this)) {
                    newIntent =
                            IntentHandler.createTrustedOpenNewWindowIntent(
                                    ChromeTabbedActivity.this, /* incognito= */ true);
                    if (startupIntent != null) {
                        ProfileTokenUtils.copyProfileToken(startupIntent, newIntent);
                    }
                }
            }
            if (newIntent != null) {
                startActivity(newIntent);
            }
            finishAndRemoveTask();
            return true;
        }

        mTabModelSelector.selectModel(true);
        if (mTabModelSelector.getCurrentModel().getCount() == 0) {
            getTabCreator(true).launchNtp(TabLaunchType.FROM_CHROME_UI);
        }
        return false;
    }

    @VisibleForTesting
    void onIncognitoModeAvailabilityChanged() {
        enforceIncognitoForcedPolicy(
                /* isStartup= */ false,
                /* startupIntent= */ null,
                /* hasSavedOrPersistentInstanceState= */ false);
    }

    static void setSessionStateCryptorForTesting(SessionStateCryptor cryptor) {
        sSessionStateCryptorForTesting = cryptor;
        ResettersForTesting.register(() -> sSessionStateCryptorForTesting = null);
    }

    @Override
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        super.onTopResumedActivityChanged(isTopResumedActivity);
        // When in multi-window mode, and activity lose focus. The user may change their default
        // browser status.
        // So we need to reset the cached default browser info to make sure it's up to date
        if (isInMultiWindowMode() && !isTopResumedActivity) {
            DefaultBrowserInfo.resetDefaultInfoTask();
        }
    }

    private void openCustomizeChrome() {
        if (NtpCustomizationSidePanel.isEnabled()) {
            Tab tab = getActivityTab();
            if (tab != null) {
                NtpCustomizationSidePanel.show(tab);
            }
        } else {
            var windowAndroid = assertNonNull(getWindowAndroid());
            var bottomSheetController =
                    assertNonNull(mRootUiCoordinator.getBottomSheetController());
            NtpCustomizationCoordinator coordinator =
                    NtpCustomizationCoordinatorFactory.getInstance()
                            .create(
                                    this,
                                    bottomSheetController,
                                    mTabModelProfileSupplier,
                                    NtpCustomizationCoordinator.BottomSheetType.MAIN,
                                    windowAndroid,
                                    mModuleRegistrySupplier.get(),
                                    getSnackbarManager());
            coordinator.showBottomSheet();
            NtpCustomizationMetricsUtils.recordOpenBottomSheetEntry(
                    NtpCustomizationCoordinator.EntryPointType.MAIN_MENU);
        }
        RecordUserAction.record("MobileMenuNtpCustomization");
    }

    private boolean shouldBlockDrawForTabLayout() {
        if (!ChromeFeatureList.sAndroidVerticalTabsBlockDrawOnColdStart.getValue()) {
            return false;
        }
        // Block draw when vertical tabs is active. Can be extended to horizontal tabs in the
        // future.
        return VerticalTabUtils.isVerticalTabsEnabled(this);
    }

    private static SessionStateCryptor getSessionStateCryptor() {
        return sSessionStateCryptorForTesting != null
                ? sSessionStateCryptorForTesting
                : SessionStateCryptorLazyHolder.sSessionStateCryptor;
    }

    /** Stateless {@link DownloadActivityTabHelper} delegating to {@link ChromeTabbedActivity}. */
    @ServiceImpl(DownloadActivityTabHelper.class)
    public static final class DownloadActivityTabHelperImpl implements DownloadActivityTabHelper {
        @Override
        public boolean isTabbedActivity(Activity activity) {
            return activity instanceof ChromeTabbedActivity;
        }

        @Override
        public @Nullable Tab getActivityTab(Activity activity) {
            if (activity instanceof ChromeTabbedActivity chromeActivity) {
                // TODO(crbug.com/356713476): Stop using the deprecated method.
                return chromeActivity.getActivityTab();
            }
            return null;
        }

        @Override
        public boolean isTablet(Activity activity) {
            if (activity instanceof ChromeTabbedActivity chromeActivity) {
                return chromeActivity.isTablet();
            }
            return false;
        }
    }
}
