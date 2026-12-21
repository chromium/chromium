// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.handoff.HandoffUtils.HANDOFF_SDK_VERSION;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.Fragment;
import android.app.HandoffActivityData;
import android.app.HandoffActivityDataRequestInfo;
import android.app.PictureInPictureUiState;
import android.app.assist.AssistContent;
import android.content.Intent;
import android.content.res.AssetManager;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.content.res.Resources.Theme;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.text.format.DateUtils;
import android.util.Pair;
import android.util.Size;
import android.util.TypedValue;
import android.view.Display;
import android.view.Display.Mode;
import android.view.KeyEvent;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.WindowManager;
import android.view.inspector.WindowInspector;
import android.widget.FrameLayout;
import android.window.OnBackInvokedDispatcher;

import androidx.annotation.CallSuper;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.InputHintChecker;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.PowerMonitor;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.memory.MemoryPurgeManager;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityUtils;
import org.chromium.chrome.browser.ChromeActivitySessionTracker;
import org.chromium.chrome.browser.ChromeApplicationImpl;
import org.chromium.chrome.browser.ChromeKeyboardVisibilityDelegate;
import org.chromium.chrome.browser.ChromeWindow;
import org.chromium.chrome.browser.ConfirmQuitHelper;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.GracefulShutdownServiceImpl;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.KeyboardShortcuts;
import org.chromium.chrome.browser.PlayServicesVersionInfo;
import org.chromium.chrome.browser.TabStateThemeResourceProvider;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.ZoomController;
import org.chromium.chrome.browser.about_settings.AboutChromeSettings;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorUtils;
import org.chromium.chrome.browser.actor.pip.ActorPictureInPictureController;
import org.chromium.chrome.browser.app.appmenu.AppMenuPropertiesDelegateImpl;
import org.chromium.chrome.browser.app.download.DownloadMessageUiDelegate;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.app.tab_activity_glue.TabReparentingController;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.back_press.CloseListenerManager;
import org.chromium.chrome.browser.base.ColdStartTracker;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkOpenerImpl;
import org.chromium.chrome.browser.bookmarks.PowerBookmarkUtils;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManagerSupplier;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.CompositorViewHolderSupplier;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.compositor.layouts.content.TabContentManagerHandler;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.desktop_site.DesktopSiteUtils;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.devtools.DevToolsWindowAndroid;
import org.chromium.chrome.browser.download.DownloadManagerService;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorNotificationBridgeUiFactory;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinatorSupplier;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.feedback.ScreenshotMode;
import org.chromium.chrome.browser.firstrun.ForcedSigninProcessor;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.ChromeSessionState;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManagerSupplier;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.history.HistoryManagerUtils;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.hub.HubUtils;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.init.ProcessInitializationHandler;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponentFactory;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponentSupplier;
import org.chromium.chrome.browser.layouts.LayoutManagerAppUtils;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.media.FullscreenVideoPictureInPictureController;
import org.chromium.chrome.browser.merchant_viewer.PageInfoStoreInfoController.StoreInfoActionHandler;
import org.chromium.chrome.browser.metrics.LaunchMetrics;
import org.chromium.chrome.browser.metrics.SimpleStartupForegroundSessionDetector;
import org.chromium.chrome.browser.metrics.StartupMetricsTracker;
import org.chromium.chrome.browser.metrics.UmaActivityObserver;
import org.chromium.chrome.browser.modaldialog.TabModalLifetimeHandler;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManagerFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.night_mode.SystemNightModeMonitor;
import org.chromium.chrome.browser.night_mode.WebContentsDarkModeController;
import org.chromium.chrome.browser.night_mode.WebContentsDarkModeMessageController;
import org.chromium.chrome.browser.ntp.NewTabPageUma;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.open_in_app.OpenInAppDelegate;
import org.chromium.chrome.browser.page_info.ChromePageInfo;
import org.chromium.chrome.browser.page_info.ChromePageInfoHighlight;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.pdf.PdfPage;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerFactory;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileManagerUtils;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.provider.PageContentProviderImpl;
import org.chromium.chrome.browser.provider.PageContentProviderMetrics;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.screenshot_protection.ScreenshotProtectionController;
import org.chromium.chrome.browser.selection.SelectionPopupBackPressHandler;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.SettingsTabUtil;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegateImpl;
import org.chromium.chrome.browser.share.ShareDelegateSupplier;
import org.chromium.chrome.browser.shortcuts.BrowserCommandDelegate;
import org.chromium.chrome.browser.shortcuts.BrowserShortcutManager;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.stylus_handwriting.StylusWritingCoordinator;
import org.chromium.chrome.browser.tab.RequestDesktopUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.PinnedTabClosureManagerFactory;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelInitializer;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorProfileSupplier;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.task_manager.TaskManager;
import org.chromium.chrome.browser.task_manager.TaskManagerFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUiUtils;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.browser.ui.BottomContainer;
import org.chromium.chrome.browser.ui.ChromeActivitySnackbarHelper;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBlocker;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.chrome.browser.ui.browser_window.BrowserWindowType;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeatureKey;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskTracker;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskTrackerFactory;
import org.chromium.chrome.browser.ui.device_lock.MissingDeviceLockLauncher;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.extensions.browser_window_helper.ExtensionBrowserWindowHelperBridge;
import org.chromium.chrome.browser.ui.extensions.browser_window_helper.ExtensionBrowserWindowHelperBridgeFactory;
import org.chromium.chrome.browser.ui.extensions.windowing.ExtensionWindowControllerBridge;
import org.chromium.chrome.browser.ui.extensions.windowing.ExtensionWindowControllerBridgeFactory;
import org.chromium.chrome.browser.ui.interaction.ElementTrackerProxy;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarManageable;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManagerProvider;
import org.chromium.chrome.browser.ui.signin.StartupSigninStateCheckController;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.browser.webapps.AppInstallMenuHandler;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.Type;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener.SwipeHandler;
import org.chromium.components.browser_ui.widget.textbubble.TextBubbleBackPressHandler;
import org.chromium.components.cached_flags.CachedFlagsSafeMode;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.page_info.PageInfoController.OpenedFromSource;
import org.chromium.components.policy.CombinedPolicyProvider;
import org.chromium.components.policy.CombinedPolicyProvider.PolicyChangeListener;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.webxr.XrDelegateProvider;
import org.chromium.content_public.browser.ChildProcessLauncherHelper;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.DeviceUtils;
import org.chromium.content_public.browser.HostZoomMap;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.AcceleratorManager;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.ApplicationViewportInsetTracker;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.KeyEventPreHandleResult;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.WindowAndroid.KeyboardShortcutsDelegate;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroid.DisplayAndroidObserver;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.theme.ThemeResourceWrapper;
import org.chromium.ui.theme.ThemeResourceWrapperProvider;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/**
 * A {@link AsyncInitializationActivity} that builds and manages a {@link CompositorViewHolder} and
 * associated classes.
 */
@NullMarked
public abstract class ChromeActivity extends AsyncInitializationActivity
        implements TabCreatorManager,
                PolicyChangeListener,
                SnackbarManageable,
                StatusBarColorController.StatusBarColorProvider,
                AppMenuDelegate,
                AppMenuBlocker,
                MenuOrKeyboardActionController,
                CompositorViewHolder.Initializer,
                KeyboardShortcutsDelegate,
                TabModelInitializer,
                ThemeResourceWrapperProvider,
                UmaActivityObserver.UmaSessionAwareActivity {
    public static final String UNFOLD_LATENCY_BEGIN_TIMESTAMP = "unfold_latency_begin_timestamp";
    public static final String IS_FROM_RECREATING = "is_from_recreating";

    /** Saved-state key carrying {@link #mRecreationToken} to the recreated activity. */
    private static final String RECREATION_TOKEN = "recreation_token";

    private static final String TAG = "ChromeActivity";
    private static final int CONTENT_VIS_DELAY_MS = 5;

    /** Used to generate a unique ID for each ChromeActivity. */
    private static long sNextActivityId;

    private final long mActivityId;

    @SuppressWarnings("HidingField")
    protected final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier = ObservableSuppliers.createMonotonic();

    protected final SettableMonotonicObservableSupplier<ScreenshotProtectionController>
            mScreenshotProtectionControllerSupplier = ObservableSuppliers.createMonotonic();

    protected final SettableMonotonicObservableSupplier<ManualFillingComponent>
            mManualFillingComponentSupplier = ObservableSuppliers.createMonotonic();

    /** Used to access the {@link ShareDelegate} from {@link WindowAndroid}. */
    private final SettableMonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier =
            ObservableSuppliers.createMonotonic();

    private SettableMonotonicObservableSupplier<TabModelOrchestrator>
            mTabModelOrchestratorSupplier = ObservableSuppliers.createMonotonic();

    /** Used to access the {@link TabModelSelector} from {@link WindowAndroid}. */
    private final SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier =
            ObservableSuppliers.createMonotonic();

    /** Used to access the {@link EphemeralTabCoordinator} from {@link WindowAndroid}. */
    private final SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
            mEphemeralTabCoordinatorSupplier = ObservableSuppliers.createMonotonic();

    /** Used to hold a mutable reference to a {@link TabCreatorManager}. */
    private final SettableMonotonicObservableSupplier<TabCreatorManager>
            mTabCreatorManagerSupplier = ObservableSuppliers.createMonotonic();

    // TODO(crbug.com/40182241): Move ownership to RootUiCoordinator.
    private final SettableMonotonicObservableSupplier<BrowserControlsManager>
            mBrowserControlsManagerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<FullscreenManager>
            mFullscreenManagerSupplier = ObservableSuppliers.createMonotonic();

    protected final TabModelSelectorProfileSupplier mTabModelProfileSupplier =
            new TabModelSelectorProfileSupplier(mTabModelSelectorSupplier);
    protected final SettableNullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier =
            ObservableSuppliers.createNullable();
    protected final SettableMonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier =
            ObservableSuppliers.createMonotonic();
    protected final SettableMonotonicObservableSupplier<BookmarkManagerOpener>
            mBookmarkManagerOpenerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<CompositorViewHolder>
            mCompositorViewHolderSupplier = ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<LayoutManagerImpl> mLayoutManagerSupplier =
            ObservableSuppliers.createMonotonic();

    /** A means of providing the foreground tab of the activity to different features. */
    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();

    /** Supplier of the instance to control the tab-reparenting tasks. */
    private final OneshotSupplierImpl<TabReparentingController> mTabReparentingControllerSupplier =
            new OneshotSupplierImpl<>();

    // TODO(crbug.com/40631552): Pull MenuOrKeyboardActionController out of ChromeActivity.
    private final List<MenuOrKeyboardActionController.MenuOrKeyboardActionHandler>
            mMenuActionHandlers = new ArrayList<>();

    /**
     * The RootUiCoordinator associated with the activity. This variable is held to facilitate
     * testing. TODO(pnoland, https://crbug.com/40585866): make this private again.
     *
     * <p>Declared non-null because it is assigned in {@link #performPreInflationStartup()}, which
     * is an {@link Initializer}. It is nonetheless still null for a short window earlier in
     * startup: {@code super.onCreate()} re-attaches saved fragments before {@code
     * performPreInflationStartup()} runs, and the activity can also be destroyed before it runs at
     * all. {@link #onAttachFragment(Fragment)} and {@link #getTabObscuringHandler()} null-check it
     * for exactly that reason; prefer those entry points over adding new reads on early-startup
     * paths.
     */
    protected RootUiCoordinator mRootUiCoordinator;

    protected BackPressManager mBackPressManager = new BackPressManager();
    protected boolean mIsRecreating;

    private TabModelOrchestrator mTabModelOrchestrator;
    private @Nullable TabModelSelectorTabObserver mTabModelSelectorTabObserver;
    private SettableMonotonicObservableSupplier<TabContentManager> mTabContentManagerSupplier =
            ObservableSuppliers.createMonotonic();
    private @Nullable TabContentManager mTabContentManager;
    private @Nullable TabContentManagerHandler mTabContentManagerHandler;

    private UmaActivityObserver mUmaActivityObserver;

    private boolean mPartnerBrowserRefreshNeeded;

    /** Set if {@link #postDeferredStartupIfNeeded()} is called before native has loaded. */
    private boolean mDeferredStartupQueued;

    /** Whether or not {@link #postDeferredStartupIfNeeded()} has already successfully run. */
    private final SettableNonNullObservableSupplier<Boolean> mDeferredStartupPostedSupplier =
            ObservableSuppliers.createNonNull(false);

    private boolean mNativeInitialized;
    private boolean mRemoveWindowBackgroundDone;

    // The FullscreenVideoPictureInPictureController is initialized lazily
    // https://crbug.com/41323316.
    private @Nullable FullscreenVideoPictureInPictureController
            mFullscreenVideoPictureInPictureController;

    private @Nullable StartupSigninStateCheckController mStartupSigninStateCheckController;

    private @Nullable ActorPictureInPictureController mActorPipController;

    private final SettableMonotonicObservableSupplier<SnackbarManager> mSnackbarManagerSupplier =
            ObservableSuppliers.createMonotonic();
    private @Nullable ChromeActivitySnackbarHelper mChromeActivitySnackbarHelper;

    /** Whether or not a PolicyChangeListener was added. */
    private boolean mDidAddPolicyChangeListener;

    private StartupMetricsTracker mStartupMetricsTracker;
    private @Nullable AcceleratorManager mAcceleratorManager;
    private @Nullable BrowserShortcutManager mBrowserShortcutManager;

    /** Whether or not the activity is in started state. */
    private boolean mStarted;

    /** The current configuration, used to for diffing when the configuration is changed. */
    private Configuration mConfig;

    /** The last known display ID, used to detect display changes during configuration updates. */
    private int mLastDisplayId = Display.INVALID_DISPLAY;

    /** Track whether {@link #mTabReparentingController} has prepared tab reparenting. */
    private boolean mIsTabReparentingPrepared;

    /**
     * Token of the activity recreation this activity takes part in, either as the activity that
     * parked its tabs or as the activity recreated from it. Tabs parked under it that are still
     * parked when this activity is destroyed while finishing are destroyed with it.
     */
    private long mRecreationToken = AsyncTabParams.NO_RECREATION_TOKEN;

    // Whether a configuration change that requires a recreation arrived before native
    // initialization. See maybeRecreateForDeferredConfigChange().
    private boolean mHasDeferredConfigChange;

    /** Listen to display change and start tab-reparenting if necessary. */
    private @Nullable DisplayAndroidObserver mDisplayAndroidObserver;

    private @Nullable BottomContainer mBottomContainer;

    private @Nullable LaunchCauseMetrics mLaunchCauseMetrics;

    private @LaunchCauseMetrics.LaunchCause int mLaunchCause;

    // Whether this Activity is in Picture in Picture mode, based on the most recent call to
    // {@link onPictureInPictureModeChanged} from the platform.  This might disagree with the value
    // returned by {@link isInPictureInPictureMode}.
    private boolean mLastPictureInPictureModeForTesting;

    /**
     * Whether this Activity is currently in Picture-in-Picture mode, updated via {@link
     * #onPictureInPictureModeChanged} and synced with {@link #isInPictureInPictureMode()} on
     * startup.
     */
    private final SettableNonNullObservableSupplier<Boolean> mInPictureInPictureModeSupplier =
            ObservableSuppliers.createNonNull(false);

    private @Nullable TextBubbleBackPressHandler mTextBubbleBackPressHandler;
    private @Nullable SelectionPopupBackPressHandler mSelectionPopupBackPressHandler;
    private @Nullable Callback<TabModelSelector> mSelectionPopupBackPressInitCallback;
    private @Nullable CloseListenerManager mCloseListenerManager;
    private @Nullable StylusWritingCoordinator mStylusWritingCoordinator;
    private boolean mBlockingDrawForAppRestart;

    private @MonotonicNonNull Runnable mShowContentRunnable;

    private boolean mIsRecreatingForTabletModeChange;
    // This is only used on automotive.
    private @Nullable MissingDeviceLockLauncher mMissingDeviceLockLauncher;
    // Handling the dismissal of tab modal dialog.
    private @Nullable TabModalLifetimeHandler mTabModalLifetimeHandler;
    private @Nullable ViewGroup mBaseChromeLayout;
    private boolean mIsTopResumedActivity;

    private @Nullable TabStateThemeResourceProvider mThemeResourceProvider;

    private final OneshotSupplierImpl<ChromeAndroidTask> mChromeAndroidTaskSupplier =
            new OneshotSupplierImpl<>();

    protected ChromeActivity() {
        mManualFillingComponentSupplier.set(ManualFillingComponentFactory.createComponent());
        sNextActivityId++;
        mActivityId = sNextActivityId;
    }

    private void incrementCounter(String key) {
        // Increment a counter for sessions where Java code runs up to this
        // point, with the counter to be reset in the native C++ code. Thus
        // this serves as a diagnostic tool in the cases where the native C++
        // code is not reached.
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        int count = prefs.readInt(key, 0);
        // Note that this is written asynchronously, so there is a chance that
        // this will not succeed.
        prefs.writeInt(key, count + 1);
    }

    @Initializer
    @Override
    protected void onPreCreate() {
        // The startup metrics tracker should be created as early as possible in the Activity
        // lifetime.
        mStartupMetricsTracker =
                new StartupMetricsTracker(
                        mTabModelSelectorSupplier, this::wasPersistentStateRestored);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA) {
            mStartupMetricsTracker.registerApplicationStartInfoListener();
        }
        CachedFlagsSafeMode.getInstance().onStartOrResumeCheckpoint();
        super.onPreCreate();
        initializeBackPressHandling();
        initializeThemeResourceWrapper();
        MultiInstanceManagerFactory.initializeMultiInstanceOrchestrator();
    }

    @Override
    protected void onAbortCreate(@Nullable Bundle savedInstanceState) {
        super.onAbortCreate(savedInstanceState);
        CachedFlagsSafeMode.getInstance().onPauseCheckpoint();
        // An aborted launch discards the saved instance state, so this is the only chance to
        // inherit the token.
        maybeReadRecreationToken(savedInstanceState);
    }

    @Override
    protected void onPostCreate() {
        incrementCounter(ChromePreferenceKeys.UMA_ON_POSTCREATE_COUNTER);
        super.onPostCreate();
    }

    @Override
    protected ActivityWindowAndroid createWindowAndroid() {
        ActivityWindowAndroid window =
                new ChromeWindow(
                        /* activity= */ this,
                        mCompositorViewHolderSupplier,
                        getModalDialogManagerSupplier(),
                        mManualFillingComponentSupplier,
                        getIntentRequestTracker(),
                        getInsetObserver());
        window.setKeyboardShortcutsDelegate(this);
        return window;
    }

    @Override
    public boolean onIntentCallbackNotFoundError(String error) {
        createWindowErrorSnackbar(error, mSnackbarManagerSupplier.get());
        return true;
    }

    @VisibleForTesting
    public static void createWindowErrorSnackbar(
            String error, @Nullable SnackbarManager snackbarManager) {
        if (snackbarManager != null) {
            Snackbar snackbar =
                    Snackbar.make(
                            error, null, Snackbar.TYPE_NOTIFICATION, Snackbar.UMA_WINDOW_ERROR);
            snackbar.setDefaultLines(false);
            snackbar.setDuration(SnackbarManager.DEFAULT_SNACKBAR_DURATION_LONG_MS);
            snackbarManager.showSnackbar(snackbar);
        }
    }

    @Initializer
    @Override
    public void performPreInflationStartup() {
        // Read before subclasses reset the saved instance state.
        maybeReadRecreationToken(getSavedInstanceState());
        mUmaActivityObserver =
                new UmaActivityObserver(this, getLifecycleDispatcher(), getActivityType());
        setupUnownedUserDataSuppliers();

        View rootView = getWindow().getDecorView().getRootView();
        // Setting fitsSystemWindows to false ensures that the root view doesn't consume the
        // insets.
        rootView.setFitsSystemWindows(false);

        if (DeviceInfo.isAutomotive() || EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()) {
            mBaseChromeLayout = new FrameLayout(this);
        }

        // Ensure that mConfig is initialized before tablet mode changes. Copy it: Resources may
        // update its own instance in place, which would hide the next change from
        // shouldRecreateForConfigChange().
        mConfig =
                ChromeFeatureList.sDensityChangeRecreationRaceFix.isEnabled()
                        ? new Configuration(getResources().getConfiguration())
                        : getResources().getConfiguration();
        mLastDisplayId = getCurrentDisplayId();

        // WindowAndroid is created in #onCreateInternal, happened before
        // performPreInflationStartup.
        // Note: This needs to be called before creating the RootUiCoordinator, which checks whether
        // edge-to-edge is enabled by calling
        // NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(WindowAndroid, boolean).
        if (getWindowAndroid() != null) {
            // EdgeToEdgeStateProvider is created in #onCreate.
            assert getEdgeToEdgeStateProvider() != null;
            getEdgeToEdgeStateProvider().attach(getWindowAndroid());
        }

        // Make sure the root coordinator is created prior to calling super to ensure all
        // the activity lifecycle events are called.
        mRootUiCoordinator = createRootUiCoordinator();

        mStylusWritingCoordinator =
                new StylusWritingCoordinator(
                        this, getLifecycleDispatcher(), mActivityTabProvider.asObservable());

        // Create the orchestrator that manages Tab models and persistence
        mTabModelOrchestrator = createTabModelOrchestrator();
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);

        // There's no corresponding call to removeObserver() for this addObserver() because
        // mTabModelProfileSupplier has the same lifecycle as this activity.
        mTabModelProfileSupplier.addSyncObserverAndPostIfNonNull(
                (profile) -> {
                    BookmarkModel bookmarkModel =
                            profile == null ? null : BookmarkModel.getForProfile(profile);
                    mBookmarkModelSupplier.set(bookmarkModel);
                    mBookmarkManagerOpenerSupplier.set(new BookmarkManagerOpenerImpl());
                });

        super.performPreInflationStartup();
        var windowAndroid = assertNonNull(getWindowAndroid());
        mAcceleratorManager = AcceleratorManager.getOrCreate(windowAndroid);
        ChromeWindowColorProviderDelegate.attach(
                getLifecycleDispatcher(),
                windowAndroid,
                getProfileProviderSupplier(),
                getNightModeStateProvider(),
                shouldApplyBrowserThemeToWindow(),
                isIncognitoWindow());

        // Force a partner customizations refresh if it has yet to be initialized.  This can happen
        // if Chrome is killed and you refocus a previous activity from Android recents, which does
        // not go through ChromeLauncherActivity that would have normally triggered this.
        mPartnerBrowserRefreshNeeded = !PartnerBrowserCustomizations.getInstance().isInitialized();

        CommandLine commandLine = CommandLine.getInstance();
        if (!commandLine.hasSwitch(ChromeSwitches.DISABLE_FULLSCREEN)) {
            TypedValue threshold = new TypedValue();
            getResources().getValue(R.dimen.top_controls_show_threshold, threshold, true);
            commandLine.appendSwitchWithValue(
                    ContentSwitches.TOP_CONTROLS_SHOW_THRESHOLD,
                    threshold.coerceToString().toString());
            getResources().getValue(R.dimen.top_controls_hide_threshold, threshold, true);
            commandLine.appendSwitchWithValue(
                    ContentSwitches.TOP_CONTROLS_HIDE_THRESHOLD,
                    threshold.coerceToString().toString());
        }

        getWindow().setBackgroundDrawable(getBackgroundDrawable());

        // TODO(crbug.com/40160784): Transition this::method refs to dedicated suppliers.
        if (supportsTabModalDialogs()) {
            var modalDialogManager = getModalDialogManager();
            assert modalDialogManager != null;
            mTabModalLifetimeHandler =
                    new TabModalLifetimeHandler(
                            this,
                            getLifecycleDispatcher(),
                            modalDialogManager,
                            () -> mRootUiCoordinator.getAppBrowserControlsVisibilityDelegate(),
                            () -> mRootUiCoordinator.getTabObscuringHandler(),
                            mRootUiCoordinator.getToolbarManagerSupplier(),
                            mRootUiCoordinator::hideContextualSearch,
                            getTabModelSelectorSupplier(),
                            this::getBrowserControlsManager,
                            this::getFullscreenManager,
                            mBackPressManager,
                            mRootUiCoordinator.getScrimManagerSupplier(),
                            getEdgeToEdgeSupplier());
        }
    }

    private void setupUnownedUserDataSuppliers() {
        var windowAndroid = getWindowAndroid();
        assumeNonNull(windowAndroid);
        UnownedUserDataHost host = windowAndroid.getUnownedUserDataHost();
        ShareDelegateSupplier.attach(host, mShareDelegateSupplier);
        TabModelSelectorSupplier.attach(host, mTabModelSelectorSupplier);
        EphemeralTabCoordinatorSupplier.attach(host, mEphemeralTabCoordinatorSupplier);
        CompositorViewHolderSupplier.attach(host, mCompositorViewHolderSupplier);
        ManualFillingComponentSupplier.attach(host, mManualFillingComponentSupplier);
        BrowserControlsManagerSupplier.attach(host, mBrowserControlsManagerSupplier);
        BrowserControlsStateProviderSupplier.attach(host, mBrowserControlsManagerSupplier);
        BrowserControlsVisibilityManagerSupplier.attach(host, mBrowserControlsManagerSupplier);
        FullscreenManagerSupplier.attach(host, mFullscreenManagerSupplier);
        // BrowserControlsManager is ready immediately.
        BrowserControlsManager browserControlsManager =
                new BrowserControlsManager(
                        this,
                        BrowserControlsStateProvider.ControlsPosition.TOP,
                        getMultiWindowModeStateDispatcher());
        mBrowserControlsManagerSupplier.set(browserControlsManager);
        mFullscreenManagerSupplier.set(browserControlsManager.getFullscreenManager());
    }

    /** Subclasses must create a {@link RootUiCoordinator}. */
    protected abstract RootUiCoordinator createRootUiCoordinator();

    @SuppressLint("NewApi")
    @Override
    public void performPostInflationStartup() {
        try (TraceEvent _ = TraceEvent.scoped("ChromeActivity.performPostInflationStartup")) {
            super.performPostInflationStartup();

            Intent intent = getIntent();
            if (0 != (intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY)) {
                getLaunchCauseMetrics().onLaunchFromRecents();
            } else if (isFromRecreating()) {
                getLaunchCauseMetrics().onRecreated();
            } else {
                getLaunchCauseMetrics().onReceivedIntent();
            }

            long intentTimestamp = BrowserIntentUtils.getLaunchedRealtimeMillis(getIntent());
            if (intentTimestamp != -1) {
                recordIntentToCreationTime(getOnCreateTimestampMs() - intentTimestamp);
            }

            mBottomContainer = findViewById(R.id.bottom_container);

            mChromeActivitySnackbarHelper =
                    new ChromeActivitySnackbarHelper(
                            this,
                            getEdgeToEdgeSupplier(),
                            assertNonNull(mRootUiCoordinator.getBottomSheetController()),
                            mRootUiCoordinator::getBottomSheetControlsLayer);
            var windowAndroid = getWindowAndroid();
            assert windowAndroid != null;
            var modalDialogManager = getModalDialogManager();
            assert modalDialogManager != null;
            mInPictureInPictureModeSupplier.set(isInPictureInPictureMode());
            SnackbarManager snackbarManager =
                    new SnackbarManager(
                            this,
                            mBottomContainer,
                            windowAndroid,
                            mChromeActivitySnackbarHelper.getBottomMarginSupplier(),
                            modalDialogManager,
                            getFullscreenManager().getPersistentFullscreenModeSupplier(),
                            mInPictureInPictureModeSupplier);

            mSnackbarManagerSupplier.set(snackbarManager);
            mChromeActivitySnackbarHelper.setSnackbarManager(snackbarManager);
            getInsetObserver().addObserver(snackbarManager);
            SnackbarManagerProvider.attach(windowAndroid, snackbarManager);
            // TODO (crbug.com/365110749): Remove wiring the InsetObserver when the dialog window
            // returns expected system insets.
            modalDialogManager.setInsetObserver(getInsetObserver());

            // Make the activity listen to policy change events
            CombinedPolicyProvider.get().addPolicyChangeListener(this);
            mDidAddPolicyChangeListener = true;

            // Set up the animation placeholder to be the SurfaceView. This disables the
            // SurfaceView's 'hole' clipping during animations that are notified to the window.
            CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.get();
            assumeNonNull(compositorViewHolder);
            windowAndroid.setAnimationPlaceholderView(compositorViewHolder.getCompositorView());

            initializeTabModels();
            if (isFinishing()) return;

            TabModelSelector tabModelSelector = mTabModelOrchestrator.getTabModelSelector();
            setTabContentManager(
                    new TabContentManager(
                            this,
                            getBrowserControlsManager(),
                            /* snapshotsEnabled= */ true,
                            tabModelSelector != null ? tabModelSelector::getTabById : null,
                            TabWindowManagerSingleton.getInstance()));

            getBrowserControlsManager()
                    .initialize(
                            findViewById(R.id.control_container),
                            mActivityTabProvider,
                            getTabModelSelector(),
                            mRootUiCoordinator.getControlContainerHeightResource());

            assumeNonNull(mBottomContainer);
            mBottomContainer.initialize(
                    getBrowserControlsManager(),
                    windowAndroid.getApplicationBottomInsetTracker().getSupplier(),
                    getEdgeToEdgeSupplier());

            ShareDelegate shareDelegate =
                    new ShareDelegateImpl(
                            this,
                            mRootUiCoordinator.getBottomSheetController(),
                            getLifecycleDispatcher(),
                            mActivityTabProvider,
                            getTabModelSelectorSupplier(),
                            mTabModelProfileSupplier,
                            new ShareDelegateImpl.ShareSheetDelegate(),
                            isCustomTab(),
                            mRootUiCoordinator.getDataSharingTabManager(),
                            SigninAndHistorySyncActivityLauncherImpl.get(),
                            getActivityResultTracker(),
                            getModalDialogManagerSupplier(),
                            getSnackbarManager());
            mShareDelegateSupplier.set(shareDelegate);
            TabBookmarker tabBookmarker =
                    new TabBookmarker(
                            this,
                            mBookmarkModelSupplier,
                            mRootUiCoordinator.getBottomSheetControllerSupplier().asNonNull(),
                            this::getSnackbarManager,
                            new BookmarkManagerOpenerImpl(),
                            () -> {
                                Profile profile = mTabModelProfileSupplier.get();
                                assert profile != null;
                                return PriceDropNotificationManagerFactory.create(profile);
                            },
                            mRootUiCoordinator::getBookmarkBarVisibility,
                            OfflinePageUtils::saveBookmarkOffline);
            mTabBookmarkerSupplier.set(tabBookmarker);
            if (!isCustomTab()) {
                mStartupSigninStateCheckController =
                        new StartupSigninStateCheckController(
                                /* context= */ this,
                                /* dialogManager= */ modalDialogManager,
                                /* bottomSheetController= */ assertNonNull(
                                        mRootUiCoordinator.getBottomSheetController()),
                                /* lifecycleDispatcher= */ getLifecycleDispatcher(),
                                /* profileSupplier= */ mTabModelProfileSupplier,
                                /* showInfoPageCallback= */ url ->
                                        CustomTabActivity.showInfoPage(this, url));
            }

            mShowContentRunnable =
                    () -> {
                        findViewById(android.R.id.content).setVisibility(View.VISIBLE);
                        mBlockingDrawForAppRestart = false;
                    };

            // If onStart() ran before layout inflation finished on a background thread, trigger a
            // redraw of the composited view now that CompositorViewHolder is ready.
            if (mStarted) {
                compositorViewHolder.requestRender();
            }
        }
    }

    @Override
    protected void initializeStartupMetrics() {
        // Initialize the activity session tracker as early as possible so that
        // it can start background tasks.
        ChromeActivitySessionTracker.getInstance();
    }

    public StartupMetricsTracker getStartupMetricsTracker() {
        return mStartupMetricsTracker;
    }

    @Override
    protected View getViewToBeDrawnBeforeInitializingNative() {
        View controlContainer = findViewById(R.id.control_container);
        return controlContainer != null
                ? controlContainer
                : super.getViewToBeDrawnBeforeInitializingNative();
    }

    /**
     * This function triggers the layout inflation. If subclasses override {@link
     * #doLayoutInflation}, no calls to {@link #getCompositorViewHolderSupplier().get()} can be done
     * until inflation is complete and {@link #onInitialLayoutInflationComplete()} is called. If the
     * subclass does not override {@link #doLayoutInflation}, then {@link
     * #getCompositorViewHolderSupplier().get()} is safe to be called after calling super.
     */
    @Override
    protected final void triggerLayoutInflation() {
        try (TraceEvent _ = TraceEvent.scoped("ChromeActivity.triggerLayoutInflation")) {
            SelectionPopupController.setShouldGetReadbackViewFromWindowAndroid();
            SelectionPopupController.setAllowSurfaceControlMagnifier();

            enableHardwareAcceleration();
            setLowEndTheme();

            WarmupManager warmupManager = WarmupManager.getInstance();
            if (warmupManager.hasViewHierarchyWithToolbar(getControlContainerLayoutId(), this)) {
                View placeHolderView = new View(this);
                setContentView(placeHolderView);
                ViewGroup contentParent = (ViewGroup) placeHolderView.getParent();
                warmupManager.transferViewHierarchyTo(contentParent);
                contentParent.removeView(placeHolderView);
                onInitialLayoutInflationComplete();
            } else {
                warmupManager.clearViewHierarchy();
                doLayoutInflation();
            }
        }
    }

    /**
     * This function implements the actual layout inflation, Subclassing Activities that override
     * this method without calling super need to call {@link #onInitialLayoutInflationComplete()}.
     */
    // TODO(crbug.com/40229021): Remove the @SuppressLint.
    @SuppressLint("MissingInflatedId")
    protected void doLayoutInflation() {
        try (TraceEvent _ = TraceEvent.scoped("ChromeActivity.doLayoutInflation")) {
            // Allow disk access for the content view and toolbar container setup.
            // On certain android devices this setup sequence results in disk writes outside
            // of our control, so we have to disable StrictMode to work. See
            // https://crbug.com/40481348.
            TraceEvent.begin("setContentView(R.layout.main)");
            if (mBaseChromeLayout != null) {
                setContentViewToBaseLayout();
            } else {
                setContentView(MainLayoutSwitcher.getMainLayoutRes(this));
            }
            TraceEvent.end("setContentView(R.layout.main)");
            if (getControlContainerLayoutId() != ActivityUtils.NO_RESOURCE_ID) {
                ViewStub toolbarContainerStub = findViewById(R.id.control_container_stub);

                toolbarContainerStub.setLayoutResource(getControlContainerLayoutId());
                TraceEvent.begin("toolbarContainerStub.inflate");
                toolbarContainerStub.inflate();
                TraceEvent.end("toolbarContainerStub.inflate");
            }

            // It cannot be assumed that the result of toolbarContainerStub.inflate() will
            // be the control container since it may be wrapped in another view.
            ControlContainer controlContainer = findViewById(R.id.control_container);

            // Inflate the correct toolbar layout for the device.
            int toolbarLayoutId = getToolbarLayoutId();
            if (toolbarLayoutId != ActivityUtils.NO_RESOURCE_ID && controlContainer != null) {
                controlContainer.initWithToolbar(toolbarLayoutId, getToolbarLayoutHeightResId());
            }
            onInitialLayoutInflationComplete();
        }
    }

    /**
     * In some situations, Chrome must use a base layout to show certain ui components entirely
     * outside of the main content view. This happens on automotive, to show the automotive back
     * button toolbar along the side or top edge. This also happens if edge-to-edge-everywhere is
     * enabled, as Chrome must potentially draw in status and navigation bars to pad content.
     *
     * <p>Wrapping the main layout in ChromeBaseAppCompatActivity#setContentView to add a base
     * wrapper layout doesn't work if the main layout uses <merge> tags, so R.layout.main must be
     * wrapped in a ViewGroup first.
     */
    @RequiresNonNull("mBaseChromeLayout")
    private void setContentViewToBaseLayout() {
        getLayoutInflater()
                .inflate(
                        MainLayoutSwitcher.getMainLayoutRes(this),
                        mBaseChromeLayout,
                        /* attachToRoot= */ true);
        setContentView(mBaseChromeLayout);
    }

    @Override
    protected void onInitialLayoutInflationComplete() {
        mRootUiCoordinator.getStatusBarColorController().updateStatusBarColor();

        ViewGroup rootView = (ViewGroup) getWindow().getDecorView().getRootView();
        CompositorViewHolder viewHolder = findViewById(R.id.compositor_view_holder);
        assert viewHolder != null;
        mCompositorViewHolderSupplier.set(viewHolder);

        // If the UI was inflated on a background thread, then the CompositorView may not have been
        // fully initialized yet as that may require the creation of a handler which is not allowed
        // outside the UI thread. This call should fully initialize the CompositorView if it hasn't
        // been yet.
        viewHolder.setRootView(rootView);

        super.onInitialLayoutInflationComplete();
    }

    @Override
    public boolean shouldStartGpuProcess() {
        return true;
    }

    @Override
    public final void initializeTabModels() {
        if (areTabModelsInitialized()) return;

        createTabModels();
        TabModelSelector tabModelSelector = mTabModelOrchestrator.getTabModelSelector();

        if (tabModelSelector == null) {
            assert isFinishing();
            return;
        }

        mTabModelSelectorSupplier.set(tabModelSelector);
        mActivityTabProvider.setTabModelSelector(tabModelSelector);
        mRootUiCoordinator.getStatusBarColorController().setTabModelSelector(tabModelSelector);

        Pair<? extends TabCreator, ? extends TabCreator> tabCreators = createTabCreators();
        mTabCreatorManagerSupplier.set(
                incognito -> incognito ? tabCreators.second : tabCreators.first);

        OfflinePageUtils.observeTabModelSelector(this, tabModelSelector);

        mTabModelSelectorTabObserver =
                new TabModelSelectorTabObserver(tabModelSelector) {
                    @Override
                    public void onLoadStopped(Tab tab, boolean toDifferentDocument) {
                        postDeferredStartupIfNeeded();
                    }

                    @Override
                    public void onPageLoadFinished(Tab tab, GURL url) {
                        postDeferredStartupIfNeeded();
                        OfflinePageUtils.showOfflineSnackbarIfNecessary(tab);
                    }

                    @Override
                    public void onCrash(Tab tab) {
                        postDeferredStartupIfNeeded();
                    }
                };
    }

    /**
     * @return The {@link TabModelOrchestrator} owned by this {@link ChromeActivity}.
     */
    protected abstract TabModelOrchestrator createTabModelOrchestrator();

    /** Call the {@link TabModelOrchestrator} to initialize its members. */
    protected abstract void createTabModels();

    /**
     * Call the {@link TabModelOrchestrator} to destroy its members.
     *
     * @return The {@link TabDestroyStatus} indicating how tabs were shut down (e.g. SLOW_SHUTDOWN
     *     if any tab requires deferred destruction for graceful shutdown).
     */
    protected abstract @TabDestroyStatus int destroyTabModels();

    /**
     * @return The {@link TabCreator}s owned by this {@link ChromeActivity}. The first item in the
     *     Pair is the normal model tab creator, and the second is the tab creator for incognito
     *     tabs.
     */
    protected abstract Pair<? extends TabCreator, ? extends TabCreator> createTabCreators();

    /**
     * @return {@link ToolbarManager} that belongs to this activity or null if the current activity
     *     does not support a toolbar.
     */
    public @Nullable ToolbarManager getToolbarManager() {
        return mRootUiCoordinator.getToolbarManagerSupplier().get();
    }

    /**
     * @return The {@link ManualFillingComponent} that belongs to this activity.
     */
    public ManualFillingComponent getManualFillingComponent() {
        return assertNonNull(mManualFillingComponentSupplier.get());
    }

    /**
     * @return The {@link LaunchCauseMetrics} to be owned by this {@link ChromeActivity}.
     */
    protected abstract LaunchCauseMetrics createLaunchCauseMetrics();

    private LaunchCauseMetrics getLaunchCauseMetrics() {
        if (mLaunchCauseMetrics == null) {
            mLaunchCauseMetrics = createLaunchCauseMetrics();
        }
        return mLaunchCauseMetrics;
    }

    @Override
    public abstract AppMenuPropertiesDelegate createAppMenuPropertiesDelegate();

    /**
     * @return The resource id for the layout to use for {@link ControlContainer}. 0 by default.
     */
    protected int getControlContainerLayoutId() {
        return ActivityUtils.NO_RESOURCE_ID;
    }

    /**
     * @return The layout ID for the toolbar to use.
     */
    protected int getToolbarLayoutId() {
        return ActivityUtils.NO_RESOURCE_ID;
    }

    /**
     * @return The height resource that's used for the toolbar layout height.
     */
    protected int getToolbarLayoutHeightResId() {
        return ActivityUtils.NO_RESOURCE_ID;
    }

    /**
     * @return The reason Chrome was launched utilizing {@link LaunchCauseMetrics}. Launch cause is
     *     recorded onResumeWithNative. This is only valid while app in foreground.
     */
    protected @LaunchCauseMetrics.LaunchCause int getLaunchCause() {
        return mLaunchCause;
    }

    @Override
    public void initializeState() {
        super.initializeState();

        IntentHandler.setTestIntentsEnabled(
                CommandLine.getInstance().hasSwitch(ContentSwitches.ENABLE_TEST_INTENTS));
    }

    @Override
    public void initializeCompositor() {
        TraceEvent.begin("ChromeActivity:CompositorInitialization");
        super.initializeCompositor();

        getTabContentManager().initWithNative();
        Profile originalProfile = getOriginalProfile();
        PrefService prefs = UserPrefs.get(originalProfile);
        var windowAndroid = getWindowAndroid();
        assert windowAndroid != null;
        assumeNonNull(mCompositorViewHolderSupplier.get())
                .onNativeLibraryReady(windowAndroid, getTabContentManager(), prefs);
        mRootUiCoordinator.createContextualSearchManager(originalProfile);
        TraceEvent.end("ChromeActivity:CompositorInitialization");
    }

    /**
     * Initializes {@link ChromeAndroidTask} and adds {@link ChromeAndroidTaskFeature}s.
     *
     * <p>This method is for a subclass of {@link ChromeActivity} that needs windowing support on
     * Java and/or native side(s).
     *
     * <p>If a subclass of {@link ChromeActivity} needs {@link ChromeAndroidTask}, it should call
     * this method as early as possible (after the native library is loaded). For example, this
     * method should be called before any tab is added so that {@link
     * TabModel#associateWithBrowserWindow} can be called in time for each tab to have the same
     * native SessionID as the native {@code AndroidBrowserWindow}.
     *
     * @param browserWindowType Type of the browser window (normal, popup, etc.)
     * @param tabModelSelector The {@link TabModelSelector} for this {@code Activity}.
     * @param supportedProfileType The supported profile type for this {@code Activity}.
     * @param multiInstanceManager The {@link MultiInstanceManager} for this {@code Activity}.
     */
    protected final void initializeChromeAndroidTask(
            @BrowserWindowType int browserWindowType,
            TabModelSelector tabModelSelector,
            @SupportedProfileType int supportedProfileType,
            @Nullable MultiInstanceManager multiInstanceManager) {
        try (TraceEvent _ = TraceEvent.scoped("ChromeActivity.initializeChromeAndroidTask")) {
            var chromeAndroidTaskTracker = ChromeAndroidTaskTrackerFactory.getInstance();

            // 1. Obtain ChromeAndroidTask dependencies.
            var activityWindowAndroid = getWindowAndroid();
            assert activityWindowAndroid != null
                    : "ChromeAndroidTask must be initialized after Java WindowAndroid is created.";

            assert mRootUiCoordinator != null
                    : "ChromeAndroidTask must be initialized after RootUiCoordinator";
            var desktopWindowStateManager = mRootUiCoordinator.getDesktopWindowStateManager();

            int pendingIdExtraValue =
                    IntentUtils.safeGetIntExtra(
                            getIntent(),
                            ChromeAndroidTaskTracker.EXTRA_PENDING_BROWSER_WINDOW_TASK_ID,
                            /* defaultValue= */ -1);
            Integer pendingId = pendingIdExtraValue == -1 ? null : pendingIdExtraValue;

            // 2. Obtain a ChromeAndroidTask that represents the Task (window) for this Activity.
            var chromeAndroidTask =
                    chromeAndroidTaskTracker.obtainTask(
                            browserWindowType,
                            new ChromeAndroidTask.ActivityScopedObjects(
                                    activityWindowAndroid,
                                    tabModelSelector,
                                    browserWindowType,
                                    supportedProfileType,
                                    desktopWindowStateManager),
                            pendingId);

            // 3. Add windowing features.
            // TODO(crbug.com/491791326): Handle multiple profiles for mobile.
            Profile profile = tabModelSelector.getCurrentModel().getProfile();
            assert profile != null;
            addWindowingFeatures(chromeAndroidTask, profile, activityWindowAndroid);

            // 4. Make the ChromeAndroidTask available via OneshotSupplier.
            mChromeAndroidTaskSupplier.set(chromeAndroidTask);
        }
    }

    /** Returns an {@link OneshotSupplier} for {@link ChromeAndroidTask}. */
    protected final OneshotSupplier<ChromeAndroidTask> getChromeAndroidTaskSupplier() {
        return mChromeAndroidTaskSupplier;
    }

    /**
     * Adds windowing {@link ChromeAndroidTaskFeature}s to this activity's {@link
     * ChromeAndroidTask}.
     */
    protected void addWindowingFeatures(
            ChromeAndroidTask chromeAndroidTask,
            Profile profile,
            ActivityWindowAndroid activityWindowAndroid) {
        chromeAndroidTask.addFeature(
                new ChromeAndroidTaskFeatureKey(
                        ExtensionBrowserWindowHelperBridge.class, profile, activityWindowAndroid),
                ExtensionBrowserWindowHelperBridgeFactory::create);
        chromeAndroidTask.addFeature(
                new ChromeAndroidTaskFeatureKey(
                        ExtensionWindowControllerBridge.class, profile, activityWindowAndroid),
                ExtensionWindowControllerBridgeFactory::create);
    }

    @Override
    public void onStartWithNative() {
        assert mNativeInitialized : "onStartWithNative was called before native was initialized.";

        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            startUmaSession();
        }

        super.onStartWithNative();

        ChromeActivitySessionTracker.getInstance().onStartWithNative(getProfileProviderSupplier());

        // postDeferredStartupIfNeeded() is called in TabModelSelectorTabObsever#onLoadStopped(),
        // #onPageLoadFinished() and #onCrash(). If we are not actively loading a tab (e.g.
        // in Android N multi-instance, which is created by re-parenting an existing tab),
        // ensure onDeferredStartup() gets called by calling postDeferredStartupIfNeeded() here.
        if (mDeferredStartupQueued || shouldPostDeferredStartupForReparentedTab()) {
            postDeferredStartupIfNeeded();
        }

        mRootUiCoordinator.restoreUiState(getSavedInstanceState());
        mRootUiCoordinator.restorePersistentUiState(getPersistentInstanceState());

        if (mFullscreenVideoPictureInPictureController != null) {
            mFullscreenVideoPictureInPictureController.onStart();
        }
    }

    /**
     * Returns whether deferred startup should be run if we are not actively loading a tab (e.g. in
     * Android N multi-instance, which is created by re-parenting an existing tab).
     */
    public boolean shouldPostDeferredStartupForReparentedTab() {
        return getActivityTab() == null || !getActivityTab().isLoading();
    }

    /** Allows derived activities to avoid showing the tab when the Activity is shown. */
    protected boolean shouldShowTabOnActivityShown() {
        return true;
    }

    private boolean isIncognitoReauthPending(Tab tab) {
        if (tab.isIncognitoBranded() && mRootUiCoordinator != null) {
            var incognitoReauthController =
                    mRootUiCoordinator.getIncognitoReauthControllerSupplier().get();
            return incognitoReauthController != null
                    && incognitoReauthController.isIncognitoReauthPending();
        }
        return false;
    }

    private void onActivityShown() {
        maybeRemoveWindowBackground();

        Tab currentTab = getActivityTab();
        if (currentTab != null && !isIncognitoReauthPending(currentTab)) {
            var tabModelSelector = getTabModelSelectorSupplier().get();
            if (currentTab.isHidden()) {
                if (shouldShowTabOnActivityShown()) {
                    TabModelUtils.showTabWithForegroundPartners(
                            currentTab, tabModelSelector, TabSelectionType.FROM_USER);
                }
            } else {
                // The visible Tab's renderer process may have died after the activity was
                // paused. Ensure that it's restored appropriately.
                for (Tab tab :
                        TabModelUtils.getTabWithForegroundPartners(currentTab, tabModelSelector)) {
                    tab.loadIfNeeded(/* forceBackingSize= */ false);
                }
            }
        }
        MultiWindowUtils.getInstance().recordMultiWindowStateUkm(this, currentTab);
    }

    private void onActivityHidden() {
        Tab tab = getActivityTab();
        if (tab == null) return;

        var tabModelSelector = getTabModelSelectorSupplier().get();

        // If tab reparenting is in progress and the activity Tab isn't being reparented, e.g.
        // because it's an NTP, skip hiding the Tab since it will be destroyed when the Activity is
        // destroyed prior to recreation.
        if ((tabModelSelector != null && !tabModelSelector.isReparentingInProgress())
                || AsyncTabParamsManagerSingleton.getInstance().hasParamsForTabId(tab.getId())) {
            TabModelUtils.hideTabWithForegroundPartners(
                    tab, tabModelSelector, TabHidingType.ACTIVITY_HIDDEN);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);

        // If we've lost window focus but we're still top Resumed, then we've probably either
        // entered the app switcher, or opened a dialog. When an app is swiped away from the app
        // switcher, Android attempts to run onPause, but gives apps are very short deadline in
        // which to save state and on slower devices we can fail to save tab state/flush UMA
        // records to disk/etc. In order to give ourselves more time to save state in case the
        // user swipes our task away, save state immediately upon entering the app switcher.
        //
        // In Android U this behaviour was fixed to give applications 1 second to run
        // onPause/onStop/onDestroy before killing the process and so this mitigation is no longer
        // needed.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE
                && mNativeInitialized
                && ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)
                && !hasFocus
                && mIsTopResumedActivity) {
            boolean isShowingDialogWindow = false;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                for (View view : WindowInspector.getGlobalWindowViews()) {
                    ViewGroup.LayoutParams params = view.getLayoutParams();
                    // Activities will be of type BASE_APPLICATION, so check if we have any
                    // non-Activity windows.
                    if (params instanceof WindowManager.LayoutParams
                            && ((WindowManager.LayoutParams) params).type
                                    != WindowManager.LayoutParams.TYPE_BASE_APPLICATION) {
                        isShowingDialogWindow = true;
                        break;
                    }
                }
            }
            // The ModalDialogManager doesn't capture all windows (like AlertDialogs), but will help
            // mitigate unnecessary flushing on pre-Q devices.
            var modalDialogManager = getModalDialogManagerSupplier().get();
            assumeNonNull(modalDialogManager);
            if (!modalDialogManager.isShowing() && !isShowingDialogWindow) {
                flushPersistentState();
            }
        }
    }

    @Override
    protected void applyThemeOverlays() {

        if (!HubUtils.isGtsUpdateEnabled()) {
            applySingleThemeOverlay(R.style.HubToolbarActionButtonStyleOverlay_Baseline);
        }

        super.applyThemeOverlays();
    }

    /**
     * Returns theme color which should be used when: - Web page does not provide a custom theme
     * color. AND - Browser is in a state where it can be themed (no intersitial showing etc.)
     * {@link TabState#UNSPECIFIED_THEME_COLOR} should be returned if the activity should use the
     * default color in this scenario.
     */
    public int getActivityThemeColor() {
        return TabState.UNSPECIFIED_THEME_COLOR;
    }

    @Override
    public int getBaseStatusBarColor(@Nullable Tab tab) {
        return StatusBarColorController.UNDEFINED_STATUS_BAR_COLOR;
    }

    @Override
    public void onResumeWithNative() {
        startUmaSession();

        // Inform the activity lifecycle observers. Among other things, the observers record metrics
        // pertaining to the "resumed" activity. This needs to happen after startUmaSession has
        // closed the old UMA record, pertaining to the previous (backgrounded) activity, and opened
        // a new one pertaining to the "resumed" activity.
        super.onResumeWithNative();

        // Resume the ChromeActivity...

        RecordUserAction.record("MobileComeToForeground");
        getLaunchCauseMetrics().setActivityId(mActivityId);
        mLaunchCause = getLaunchCauseMetrics().recordLaunchCause();

        boolean isMainIntentLaunch =
                (mLaunchCause == LaunchCauseMetrics.LaunchCause.MAIN_LAUNCHER_ICON
                        || mLaunchCause
                                == LaunchCauseMetrics.LaunchCause.MAIN_LAUNCHER_ICON_SHORTCUT);
        if (isMainIntentLaunch) {
            RecordHistogram.recordBooleanHistogram(
                    "Startup.Android.MainIntentIsColdStart",
                    ColdStartTracker.wasColdOnFirstActivityCreationOrNow()
                            && SimpleStartupForegroundSessionDetector
                                    .runningCleanForegroundSession());
        }

        Tab tab = getActivityTab();
        if (tab != null) {
            WebContents webContents = tab.getWebContents();
            LaunchMetrics.commitLaunchMetrics(webContents);

            if (webContents != null) {
                // For picture-in-picture mode / auto-darken web contents.
                webContents.notifyRendererPreferenceUpdate();
                // Update input state to bind a new input connection if necessary.
                var renderWidgetHostView = webContents.getRenderWidgetHostView();
                if (renderWidgetHostView != null) {
                    renderWidgetHostView.onResume();
                }
            }
        }

        boolean inMultiWindowMode = MultiWindowUtils.getInstance().isInMultiWindowMode(this);
        ChromeSessionState.setIsInMultiWindowMode(inMultiWindowMode);

        boolean appIsInNightMode = getNightModeStateProvider().isInNightMode();
        boolean systemIsInNightMode = SystemNightModeMonitor.getInstance().isSystemNightModeOn();
        ChromeSessionState.setDarkModeState(appIsInNightMode, systemIsInNightMode);

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            ensureFullscreenVideoPictureInPictureController();
        }
        if (mFullscreenVideoPictureInPictureController != null) {
            Log.i(TAG, "onResumeWithNative: exiting picture in picture if needed");
            mFullscreenVideoPictureInPictureController.onResume();
        }

        getManualFillingComponent().onResume();
        checkForDeviceLockOnAutomotive();

        updateActorPipState();

        // Log task state if the activity was launched or brought to front via an actor notification
        // click.
        ActorMetrics.maybeRecordMetricsFromIntent(getIntent(), mTabModelProfileSupplier.get());
    }

    @Override
    public void onTopResumedActivityChangedWithNative(boolean isTopResumedActivity) {
        mIsTopResumedActivity = isTopResumedActivity;
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            if (isTopResumedActivity) {
                startUmaSession();
            }
        } else {
            if (isTopResumedActivity
                    && getActivityType() != UmaActivityObserver.getCurrentActivityType()) {
                endUmaSession();
                startUmaSession();
            }
        }

        super.onTopResumedActivityChangedWithNative(isTopResumedActivity);

        if (isTopResumedActivity) {
            // Intentionally retain the DecorView across top-resumed focus loss so
            // pending input can still yield the UI thread while this window remains
            // visible (e.g. behind a translucent dialog or in multi-window mode).
            // InputHintChecker holds the View via a weak reference and overwrites it
            // when another ChromeActivity becomes top-resumed.
            InputHintChecker.setView(getWindow().getDecorView());
            ProfileManager.onProfileActivated(getOriginalProfile());
            updateActorPipState();
        }
    }

    private void checkForDeviceLockOnAutomotive() {
        if (DeviceInfo.isAutomotive()) {
            if (mMissingDeviceLockLauncher == null) {
                var modalDialogManager = getModalDialogManagerSupplier().get();
                assert modalDialogManager != null;
                mMissingDeviceLockLauncher =
                        new MissingDeviceLockLauncher(
                                this, getOriginalProfile(), modalDialogManager);
            }
            mMissingDeviceLockLauncher.checkPrivateDataIsProtectedByDeviceLock();
        }
    }

    protected @Nullable FullscreenVideoPictureInPictureController
            ensureFullscreenVideoPictureInPictureController() {
        if (!ChromeFeatureList.sFullscreenVideoPictureInPicture.isEnabled()) {
            return null;
        }
        if (mFullscreenVideoPictureInPictureController == null) {
            mFullscreenVideoPictureInPictureController =
                    new FullscreenVideoPictureInPictureController(
                            this, mActivityTabProvider, getFullscreenManager());
        }

        return mFullscreenVideoPictureInPictureController;
    }

    @VisibleForTesting
    public void exitOverviewModeOnActorPiPExpand() {
        if (isInOverviewMode() && mLayoutManagerSupplier.get() != null) {
            mLayoutManagerSupplier.get().showLayout(LayoutType.BROWSING, /* animate= */ false);
        }
    }

    /**
     * Toggles the Glic UI.
     *
     * @param preventClose whether to prevent closing the Glic UI if it's already open.
     */
    public void toggleGlic(boolean preventClose) {
        if (!GlicEnabling.isEnabledByFlags()) return;
        if (mRootUiCoordinator != null) {
            mRootUiCoordinator.toggleGlic(preventClose);
        }
    }

    @VisibleForTesting
    public void maybeCreateActorPipController() {
        if (getProfileProviderSupplier().get() == null
                || !GlicEnabling.isProfileEligible(
                        getProfileProviderSupplier().get().getOriginalProfile())
                || !ActorUtils.isActorPipSupported()
                || ActorUtils.isBackgroundActuationEnabled()) {
            updateActorPipState();
            return;
        }

        if (mActorPipController != null) {
            return;
        }

        try {
            mActorPipController =
                    new ActorPictureInPictureController(
                            this,
                            mTabModelProfileSupplier,
                            () -> findViewById(android.R.id.content),
                            getTabModelSelectorSupplier(),
                            this::exitOverviewModeOnActorPiPExpand,
                            this::toggleGlic,
                            getLastNormalSizeBeforeEnteringActorPiP(),
                            this::onActorPictureInPictureChanged);
        } catch (RuntimeException e) {
            Log.w(TAG, "Activity does not support Picture-in-Picture", e);
        }
    }

    private void updateActorPipState() {
        if (mActorPipController != null) {
            mActorPipController.updatePipState();
        }
    }

    // Gets the last normal size of the activity before entering Actor Picture-in-Picture mode. This
    // is used to restore the activity to the correct size when exiting Actor Picture-in-Picture
    // mode.
    private Size getLastNormalSizeBeforeEnteringActorPiP() {
        var compositorViewHolder = mCompositorViewHolderSupplier.get();
        assumeNonNull(compositorViewHolder);
        return compositorViewHolder.getLastNormalSize();
    }

    // When the Actor Picture-in-Picture mode changes, update the CompositorViewHolder's tab
    // accordingly to make sure the CompositorViewHolder doesn't know about actuating tab when in
    // PiP mode, and can update to the correct tab when exiting PiP mode.
    private void onActorPictureInPictureChanged(boolean inPiP) {
        Tab tab = getActivityTab();
        CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.get();
        if (tab == null || compositorViewHolder == null) return;
        if (inPiP) {
            compositorViewHolder.overrideTab(null);
        } else {
            assert !tab.getIsOffscreenRenderingSupplier().get();
            compositorViewHolder.overrideTab(tab);
        }
    }

    @Override
    protected void onUserLeaveHint() {
        super.onUserLeaveHint();

        getLaunchCauseMetrics().onUserLeaveHint();

        // Can be in finishing state. No need to attempt PIP.
        if (isActivityFinishingOrDestroyed()) {
            Log.i(TAG, "onUserLeaveHint: skipping PiP during shutdown");
            return;
        }

        maybeCreateActorPipController();
        if (mActorPipController != null && mActorPipController.shouldEnterPip()) {
            mActorPipController.attemptPictureInPicture();
            return;
        }

        FullscreenVideoPictureInPictureController controller =
                ensureFullscreenVideoPictureInPictureController();
        if (controller != null) {
            controller.attemptPictureInPicture();
        }
        // The attempt might not be successful.  If it is, then `onPictureInPictureModeChanged` will
        // let us know later.  Note that the activity might report that it is in PictureInPicture
        // mode at any point after this, which might be before we finish setup after receiving
        // notification from mOnPictureInPictureModeChanged.
    }

    @Override
    public void onPictureInPictureUiStateChanged(PictureInPictureUiState pipState) {
        super.onPictureInPictureUiStateChanged(pipState);
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return;
        if (isActivityFinishingOrDestroyed()) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM
                && pipState.isTransitioningToPip()) {
            // Hide the notice before the transition starts, so that it is not visible while the
            // window animates into picture-in-picture.
            hideExclusiveAccessBubble();
        }
        FullscreenVideoPictureInPictureController controller =
                ensureFullscreenVideoPictureInPictureController();
        if (controller != null) {
            controller.onStashReported(pipState.isStashed());
        }
    }

    /**
     * When we're notified that Picture-in-Picture mode has changed, make sure that the controller
     * is kept up-to-date.
     */
    @Override
    public void onPictureInPictureModeChanged(boolean inPicture, Configuration newConfig) {
        super.onPictureInPictureModeChanged(inPicture, newConfig);
        mInPictureInPictureModeSupplier.set(inPicture);
        Log.i(
                TAG,
                "Picture in picture mode changed, inPicture: %b custom tabs: %b",
                inPicture,
                wasInPictureInPictureForMinimizedCustomTabs());
        if (wasInPictureInPictureForMinimizedCustomTabs()) return;
        if (inPicture) {
            hideExclusiveAccessBubble();
            mLastPictureInPictureModeForTesting = true;
            maybeCreateActorPipController();
            if (mActorPipController != null && mActorPipController.shouldEnterPip()) return;

            FullscreenVideoPictureInPictureController controller =
                    ensureFullscreenVideoPictureInPictureController();
            if (controller != null) {
                controller.onEnteredPictureInPictureMode();
            }
        } else {
            if (mActorPipController != null) {
                mActorPipController.onFrameworkExitedPictureInPicture();
            }
            if (mFullscreenVideoPictureInPictureController != null) {
                mFullscreenVideoPictureInPictureController.onFrameworkExitedPictureInPicture();
            }
            mLastPictureInPictureModeForTesting = false;
        }
    }

    /**
     * Hides the exclusive access notice (e.g. the fullscreen exit instructions), which must not
     * cover the content of a picture-in-picture window.
     */
    private void hideExclusiveAccessBubble() {
        if (mRootUiCoordinator == null) return;
        ExclusiveAccessManager exclusiveAccessManager =
                mRootUiCoordinator.getExclusiveAccessManager();
        if (exclusiveAccessManager != null) exclusiveAccessManager.hideExclusiveAccessBubble();
    }

    /**
     * Returns whether the {@link #onPictureInPictureModeChanged} call with `inPicture=true` was
     * received because the Activity was put in picture-in-picture by the Minimized Custom Tabs
     * feature. The other reason the Activity may be in PiP is because a fullscreen video was
     * playing. The return value of this method is used to separate the handling of these cases.
     * TODO(crbug.com/40948691): We should refactor how we handle PiP across different features.
     */
    protected boolean wasInPictureInPictureForMinimizedCustomTabs() {
        return false;
    }

    /**
     * Return the status of a Picture-in-Picture transition.  This is separate from
     * {@link isInPictureInPictureMode}, because this will trigger only after we have received and
     * processed an Activity.onPictureInPictureModeChanged call.
     */
    public boolean getLastPictureInPictureModeForTesting() {
        return mLastPictureInPictureModeForTesting;
    }

    /** Returns a supplier indicating whether this activity is in Picture-in-Picture mode. */
    public NonNullObservableSupplier<Boolean> getInPictureInPictureModeSupplier() {
        return mInPictureInPictureModeSupplier;
    }

    @Override
    public void onPauseWithNative() {
        // Cancel any pending hold-to-quit timer and reset state when moving to the background.
        ConfirmQuitHelper.getInstance().cancel(/* dismissToast= */ true);
        RecordUserAction.record("MobileGoToBackground");
        mLaunchCause = LaunchCauseMetrics.LaunchCause.UNINITIALIZED;
        Tab tab = getActivityTab();
        if (tab != null) {
            getTabContentManager().cacheTabThumbnail(tab, /* deferUntilNextFrame= */ false);
        }
        getManualFillingComponent().onPause();
        super.onPauseWithNative();
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            endUmaSession();
        } else {
            flushPersistentState();
        }
    }

    @CallSuper
    public void flushPersistentState() {
        ProfileManagerUtils.flushPersistentDataForAllProfiles();
    }

    @Override
    public void onStopWithNative() {
        super.onStopWithNative();
        if (mFullscreenVideoPictureInPictureController != null) {
            mFullscreenVideoPictureInPictureController.onStop();
        }
        endUmaSession();
    }

    @CallSuper
    @Override
    public void recreate() {
        super.recreate();
        mIsRecreating = true;
    }

    @Override
    public void onNewIntentWithNative(Intent intent) {
        startUmaSession();

        if (mFullscreenVideoPictureInPictureController != null) {
            Log.i(TAG, "onNewIntentWithNative: exiting picture in picture if needed");
            mFullscreenVideoPictureInPictureController.onFrameworkExitedPictureInPicture();
        }

        if (mActorPipController != null) {
            mActorPipController.onNewIntent(intent);
        }

        super.onNewIntentWithNative(intent);
        getLaunchCauseMetrics().onReceivedIntent();

        // Log task state if a new intent from an actor notification click is received.
        ActorMetrics.maybeRecordMetricsFromIntent(intent, mTabModelProfileSupplier.get());
    }

    /**
     * @return The type for this activity.
     */
    public abstract @ActivityType int getActivityType();

    /**
     * @return Whether the given activity contains a CustomTab.
     */
    public boolean isCustomTab() {
        return getActivityType() == ActivityType.CUSTOM_TAB
                || getActivityType() == ActivityType.AUTH_TAB
                || getActivityType() == ActivityType.TRUSTED_WEB_ACTIVITY;
    }

    /**
     * Actions that may be run at some point after startup. Place tasks that are not critical to the
     * startup path here. This method will be called automatically.
     */
    private void onDeferredStartup() {
        assert getProfileProviderSupplier().get() != null
                : "Profile should be loaded and available by the time deferred startup is started.";
        getProfileProviderSupplier()
                .runSyncOrOnAvailable(
                        (profileProvider) -> {
                            initDeferredStartupForActivity();

                            Profile profile = mTabModelProfileSupplier.get();
                            assert profile != null;

                            ProcessInitializationHandler.getInstance()
                                    .initializeDeferredStartupTasks(profile);
                            ProcessInitializationHandler.getInstance()
                                    .initializeProfileDependentDeferredStartupTasks(
                                            profileProvider.getOriginalProfile());
                            DeferredStartupHandler.getInstance().queueDeferredTasksOnIdleHandler();
                        });
    }

    /**
     * All deferred startup tasks that require the activity rather than the app should go here.
     *
     * <p>Overriding methods should queue tasks on the DeferredStartupHandler before or after
     * calling super depending on whether the tasks should run before or after these ones.
     */
    @CallSuper
    protected void initDeferredStartupForActivity() {
        final String simpleName = getClass().getSimpleName();
        DeferredStartupHandler.getInstance()
                .addDeferredTask(
                        () -> {
                            if (isActivityFinishingOrDestroyed()) return;
                            if (getToolbarManager() != null) {
                                getToolbarManager()
                                        .onDeferredStartup(getOnCreateTimestampMs(), simpleName);
                            }

                            if (MultiWindowUtils.getInstance()
                                    .isInMultiWindowMode(ChromeActivity.this)) {
                                onDeferredStartupForMultiWindowMode();
                            }

                            recordDisplayDimensions();
                            int playServicesVersion = PlayServicesVersionInfo.getApkVersionNumber();
                            RecordHistogram.recordSparseHistogram(
                                    "Android.PlayServices.Version", playServicesVersion);
                        });

        DeferredStartupHandler.getInstance()
                .addDeferredTask(
                        () -> {
                            if (isActivityFinishingOrDestroyed()) return;
                            ForcedSigninProcessor.checkCanSignIn(ChromeActivity.this);
                        });

        DeferredStartupHandler.getInstance()
                .addDeferredTask(() -> MemoryPurgeManager.getInstance().start());
    }

    /**
     * Actions that may be run at some point after startup for Android N multi-window mode. Should
     * be called from #onDeferredStartup() if the activity is in multi-window mode.
     */
    private void onDeferredStartupForMultiWindowMode() {
        // If the Activity was launched in multi-window mode, record a user action.
        recordMultiWindowModeChanged(
                /* isInMultiWindowMode= */ true, /* isDeferredStartup= */ true);
    }

    /**
     * Records the time it takes from creating an intent for {@link ChromeActivity} to activity
     * creation, including time spent in the framework.
     *
     * @param timeMs The time from creating an intent to activity creation.
     */
    @CallSuper
    protected void recordIntentToCreationTime(long timeMs) {
        RecordHistogram.recordCustomTimesHistogram(
                "MobileStartup.IntentToCreationTime2", timeMs, 1, DateUtils.MINUTE_IN_MILLIS, 50);
    }

    @Override
    public void onStart() {
        // Sometimes mCompositorViewHolder is null, see crbug.com/40677515.
        if (AsyncTabParamsManagerSingleton.getInstance().hasParamsWithTabToReparent()) {
            // TODO(crbug.com/40793204): Remove logging once root cause of bug is identified
            //  & fixed.
            Log.i(
                    TAG,
                    "#onStart, num async tabs: %d",
                    AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams().size());

            CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.get();
            if (compositorViewHolder != null) {
                compositorViewHolder.prepareForTabReparenting();
            }
        }
        super.onStart();

        onActivityShown();

        if (mPartnerBrowserRefreshNeeded) {
            mPartnerBrowserRefreshNeeded = false;
            PartnerBrowserCustomizations.getInstance().initializeAsync(getApplicationContext());
            PartnerBrowserCustomizations.getInstance()
                    .setOnInitializeAsyncFinished(
                            () -> {
                                if (PartnerBrowserCustomizations.isIncognitoDisabled()) {
                                    terminateIncognitoSession();
                                }
                            });
        }
        CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.get();
        if (compositorViewHolder != null) compositorViewHolder.requestRender();

        mStarted = true;
    }

    @Override
    public void onResume() {
        incrementCounter(ChromePreferenceKeys.UMA_ON_RESUME_COUNTER);
        super.onResume();
    }

    @Override
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        // Update WindowAndroid state first so code triggered by super.onTopResumedActivityChanged()
        // can get the correct states from WindowAndroid.
        WindowAndroid windowAndroid = getWindowAndroid();
        if (windowAndroid != null) {
            windowAndroid.onActivityTopResumedChanged(isTopResumedActivity);
        }
        super.onTopResumedActivityChanged(isTopResumedActivity);
    }

    /**
     * WARNING: DO NOT USE THIS METHOD. PASS TabObscuringHandler TO THE OBJECT CONSTRUCTOR INSTEAD.
     *
     * @return {@link TabObscuringHandler} object.
     */
    public @Nullable TabObscuringHandler getTabObscuringHandler() {
        if (mRootUiCoordinator == null) return null;
        return mRootUiCoordinator.getTabObscuringHandler();
    }

    @Override
    public void onStop() {
        super.onStop();

        onActivityHidden();

        // We want to refresh partner browser provider every onStart().
        mPartnerBrowserRefreshNeeded = true;

        // If postInflationStartup hasn't been called yet (because inflation was done asynchronously
        // and has not yet completed), it no longer needs to do the belated onStart code since we
        // were stopped in the mean time.
        mStarted = false;
    }

    @Override
    public void onProvideAssistContent(AssistContent outContent) {
        if (!ThreadUtils.runningOnUiThread()) {
            // It is suspected that with some vendor modification, this can be called on the input
            // connection thread, which in chrome is not the UI thread. If it is the case, then it
            // should be safe to simply block on the UI thread. See crbug.com/577164526 for details.
            ThreadUtils.runOnUiThreadBlocking(() -> onProvideAssistContent(outContent));
            return;
        }
        super.onProvideAssistContent(outContent);
        Tab tab = getActivityTab();
        // No information is provided in incognito mode and overview mode.
        if (tab != null && !tab.isOffTheRecord() && !isInOverviewMode()) {
            outContent.setWebUri(Uri.parse(tab.getUrl().getSpec()));
            PageContentProviderMetrics.recordUrlAttachedToAssistContent(true);
            EnterpriseInfo.OwnedState enterpriseInfoState =
                    EnterpriseInfo.getInstance().getDeviceEnterpriseInfoSync();

            if (tab.getNativePage() instanceof PdfPage pdfPage) {

                RecordHistogram.recordBooleanHistogram(
                        "Android.Pdf.AssistContent.IsEnterpriseInfoCached",
                        enterpriseInfoState != null);
                if (enterpriseInfoState == null) return;
                String structuredData =
                        pdfPage.requestAssistContent(enterpriseInfoState.mProfileOwned);
                PageContentProviderMetrics.recordPdfStructuredDataAttachedToAssistContent(
                        structuredData != null);
                if (structuredData != null) {
                    outContent.setStructuredData(structuredData);
                }
            } else if (ChromeFeatureList.isEnabled(ChromeFeatureList.PAGE_CONTENT_PROVIDER)
                    && UrlUtilities.isHttpOrHttps(tab.getUrl())) {
                PageContentProviderMetrics.recordEnterpriseInfoCacheStateForWebAssistContent(
                        enterpriseInfoState != null);
                if (enterpriseInfoState == null) return;

                String pageContentStructuredData =
                        PageContentProviderImpl.getAssistContentStructuredDataForUrl(
                                tab.getUrl().getSpec(),
                                mActivityTabProvider,
                                enterpriseInfoState.mProfileOwned);
                PageContentProviderMetrics.recordWebStructuredDataAttachedToAssistContent(
                        tab, pageContentStructuredData != null);
                if (pageContentStructuredData != null) {
                    outContent.setStructuredData(pageContentStructuredData);
                }
            }
        } else {
            Intent intent = outContent.getIntent();
            if (intent != null) {
                intent.setDataAndType(null, null);
            }
            outContent.setWebUri(null);
            PageContentProviderMetrics.recordUrlAttachedToAssistContent(false);
        }
    }

    @Override
    public @Nullable HandoffActivityData onHandoffActivityDataRequested(
            HandoffActivityDataRequestInfo requestInfo) {
        if (Build.VERSION.SDK_INT < HANDOFF_SDK_VERSION) return null;

        var controller = mRootUiCoordinator.getHandoffController();
        assumeNonNull(controller);
        return controller.onHandoffActivityDataRequested(requestInfo);
    }

    @Override
    public long getOnCreateTimestampMs() {
        return super.getOnCreateTimestampMs();
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        if (mIsRecreatingForTabletModeChange) {
            outState.putLong(
                    UNFOLD_LATENCY_BEGIN_TIMESTAMP, getOnPauseBeforeFoldRecreateTimestampMs());
        }
        outState.putBoolean(IS_FROM_RECREATING, mIsRecreating);
        if (mRecreationToken != AsyncTabParams.NO_RECREATION_TOKEN) {
            outState.putLong(RECREATION_TOKEN, mRecreationToken);
        }
        mRootUiCoordinator.onSaveInstanceState(outState);
    }

    @Override
    public void onSaveInstanceState(Bundle outState, PersistableBundle outPersistentState) {
        super.onSaveInstanceState(outState, outPersistentState);

        if (shouldPersistAcrossReboots()) {
            mRootUiCoordinator.onSavePersistentState(outPersistentState);
        }
    }

    /**
     * This cannot be overridden in order to preserve destruction order. Override {@link
     * #onDestroyInternal()} instead to perform clean up tasks.
     */
    @SuppressLint("NewApi")
    @SuppressWarnings("NullAway")
    @Override
    protected final void onDestroy() {
        // Destroy all ChromeAndroidTaskFeatures and browser windows scoped to this ChromeActivity
        // first. Their native code may hold pointers to native objects destroyed later in this
        // method, such as the TabListInterface, and native code must never see a
        // BrowserWindowInterface whose TabListInterface has already been destroyed.
        //
        // The ActivityWindowAndroid is null if the launch was aborted in onCreate() (see
        // AsyncInitializationActivity#onCreateInternal), in which case there is nothing to remove.
        ActivityWindowAndroid activityWindowAndroid = getWindowAndroid();
        if (activityWindowAndroid != null) {
            ChromeAndroidTaskTrackerFactory.getInstance()
                    .onActivityDestroyStarted(activityWindowAndroid);
        }

        SnackbarManager snackbarManager = mSnackbarManagerSupplier.get();
        if (snackbarManager != null) {
            SnackbarManagerProvider.detach(snackbarManager);
            snackbarManager.destroy();
            assumeNonNull(mChromeActivitySnackbarHelper);
            mChromeActivitySnackbarHelper.destroy();
        }

        if (mBackPressManager != null) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                    && mBackPressManager.getOnSystemNavigationCallback() != null) {
                getOnBackInvokedDispatcher()
                        .unregisterOnBackInvokedCallback(
                                mBackPressManager.getOnSystemNavigationCallback());
            }
            mBackPressManager.destroy();
        }

        if (mTabModelSelectorTabObserver != null) {
            mTabModelSelectorTabObserver.destroy();
            mTabModelSelectorTabObserver = null;
        }

        // TODO(crbug.com/40743190): Remove this once LayoutManager destruction is moved to
        // RootUiCoordinator so TopControlsStacker can be destroyed before it there.
        // Destroy TopControlsStacker before shutting down CompositorViewHolder and LayoutManager so
        // late browser controls visibility updates during teardown cannot dispatch to layers whose
        // scene layer holders (e.g. StripLayoutHelperManager) have already been destroyed.
        var topControlsStacker =
                mRootUiCoordinator != null ? mRootUiCoordinator.getTopControlsStacker() : null;
        if (topControlsStacker != null) {
            topControlsStacker.destroy();
        }

        // TODO(crbug.com/40743190): Destruction and detaching of the LayoutManager should be moved
        // to the
        //                RootUiCoordinator.
        if (mLayoutManagerSupplier.get() != null) {
            LayoutManagerAppUtils.detach(mLayoutManagerSupplier.get());
        }

        CompositorViewHolder compositorViewHolder = mCompositorViewHolderSupplier.get();
        if (compositorViewHolder != null) {
            compositorViewHolder.shutDown();
        }
        CompositorViewHolderSupplier.destroy(mCompositorViewHolderSupplier);
        mCompositorViewHolderSupplier.destroy();

        // crbug.com/352365937: Let the pip controller clear up to prevent a leak.
        if (mFullscreenVideoPictureInPictureController != null) {
            mFullscreenVideoPictureInPictureController.onDestroy();
            mFullscreenVideoPictureInPictureController = null;
        }

        if (mActorPipController != null) {
            mActorPipController.destroy();
            mActorPipController = null;
        }

        if (mStartupSigninStateCheckController != null) {
            mStartupSigninStateCheckController = null;
        }

        onDestroyInternal();

        if (mDidAddPolicyChangeListener) {
            CombinedPolicyProvider.get().removePolicyChangeListener(this);
            mDidAddPolicyChangeListener = false;
        }

        if (mTabContentManagerHandler != null) {
            mTabContentManagerHandler.destroy();
            mTabContentManagerHandler = null;
        }

        if (mTabContentManager != null) {
            mTabContentManager.destroy();
            mTabContentManager = null;
        }

        if (mTabContentManagerSupplier != null) {
            mTabContentManagerSupplier = null;
        }

        var manualFillingComponent = mManualFillingComponentSupplier.get();
        if (manualFillingComponent != null) {
            manualFillingComponent.destroy();
        }
        ManualFillingComponentSupplier.destroy(mManualFillingComponentSupplier);

        var browserControlsManager = mBrowserControlsManagerSupplier.get();
        if (browserControlsManager != null) {
            browserControlsManager.destroy();
        }
        BrowserControlsManagerSupplier.destroy(mBrowserControlsManagerSupplier);
        BrowserControlsStateProviderSupplier.destroy(mBrowserControlsManagerSupplier);
        BrowserControlsVisibilityManagerSupplier.destroy(mBrowserControlsManagerSupplier);
        FullscreenManagerSupplier.destroy(mFullscreenManagerSupplier);
        mFullscreenManagerSupplier.destroy();

        if (mStartupMetricsTracker != null) {
            mStartupMetricsTracker.destroy();
            mStartupMetricsTracker = null;
        }

        @TabDestroyStatus int status = destroyTabModels();
        // After destroyTabModels(): the models skip tabs that are still parked, avoiding
        // unnecessary per-tab detachment from models that are already being destroyed.
        status = mergeTabDestroyStatus(status, destroyOrphanedReparentingTabs());
        if (status == TabDestroyStatus.SLOW_SHUTDOWN) {
            GracefulShutdownServiceImpl.maybeStartGracefulShutdown(
                    ContextUtils.getApplicationContext());
        }

        // set(null) rather than destroy() so that listeners can unlisten to BookmarkModel.
        mBookmarkModelSupplier.set(null);
        mShareDelegateSupplier.destroy();
        mTabModelSelectorSupplier.destroy();
        EphemeralTabCoordinatorSupplier.destroy(mEphemeralTabCoordinatorSupplier);

        if (mBottomContainer != null) {
            mBottomContainer.destroy();
            mBottomContainer = null;
        }

        if (getEdgeToEdgeStateProvider() != null) {
            getEdgeToEdgeStateProvider().detach();
        }

        WindowAndroid windowAndroid = getWindowAndroid();
        if (windowAndroid != null) {
            if (mDisplayAndroidObserver != null) {
                windowAndroid.getDisplay().removeObserver(mDisplayAndroidObserver);
                mDisplayAndroidObserver = null;
            }

            InsetObserver insetObserver = getInsetObserver();
            if (insetObserver != null) {
                insetObserver.removeObserver(mSnackbarManagerSupplier.get());
            }
        }

        if (mTextBubbleBackPressHandler != null) {
            mTextBubbleBackPressHandler.destroy();
            mTextBubbleBackPressHandler = null;
        }

        if (mSelectionPopupBackPressHandler != null) {
            mSelectionPopupBackPressHandler.destroy();
            mSelectionPopupBackPressHandler = null;
        }

        if (mCloseListenerManager != null) {
            mCloseListenerManager.destroy();
            mCloseListenerManager = null;
        }

        if (mStylusWritingCoordinator != null) {
            mStylusWritingCoordinator.destroy();
            mStylusWritingCoordinator = null;
        }

        // Ensure WarmupManager does not hold on to views created with old context, tied to old
        // Theme.
        // TODO(b/357901623): remove the line below once we have a reliable solution to the theming
        // problem, or after we stop supporting API levels < 29.
        WarmupManager.getInstance().clearViewHierarchy();

        mActivityTabProvider.destroy();

        super.onDestroy();
        onPostDestroy();
    }

    /**
     * Inherits the recreation token from the given saved instance state, if this activity was
     * recreated by an activity that parked its tabs and has no token yet.
     */
    private void maybeReadRecreationToken(@Nullable Bundle savedInstanceState) {
        if (mRecreationToken != AsyncTabParams.NO_RECREATION_TOKEN) return;
        if (savedInstanceState == null) return;
        mRecreationToken =
                savedInstanceState.getLong(RECREATION_TOKEN, AsyncTabParams.NO_RECREATION_TOKEN);
    }

    /**
     * Destroys the tabs parked for this activity's recreation that no activity adopted. Only runs
     * when this activity is finishing: on a relaunch, the next activity inherits the token and
     * adopts the tabs.
     *
     * @return How the destroyed tabs were shut down, so that a slow shutdown still starts the
     *     graceful shutdown service.
     */
    private @TabDestroyStatus int destroyOrphanedReparentingTabs() {
        if (!isFinishing()) return TabDestroyStatus.NO_SHUTDOWN;
        // An activity finished during onCreate() never runs performPreInflationStartup().
        maybeReadRecreationToken(getSavedInstanceState());
        if (mRecreationToken == AsyncTabParams.NO_RECREATION_TOKEN) {
            return TabDestroyStatus.NO_SHUTDOWN;
        }
        if (!ChromeFeatureList.sDestroyOrphanedReparentingTabs.isEnabled()) {
            return TabDestroyStatus.NO_SHUTDOWN;
        }
        List<AsyncTabParams> orphaned =
                AsyncTabParamsManagerSingleton.getInstance()
                        .removeParamsForRecreation(mRecreationToken);
        // Record zero too, so that the share of recreations that orphan tabs can be computed.
        RecordHistogram.recordCount1000Histogram(
                "Tab.Android.OrphanedReparentingTabCount", orphaned.size());
        // Destroy only after all are removed, so that a destroy that reaches back into the manager
        // cannot affect the removal.
        @TabDestroyStatus int status = TabDestroyStatus.NO_SHUTDOWN;
        for (AsyncTabParams params : orphaned) {
            status = mergeTabDestroyStatus(status, params.destroy());
        }
        if (!orphaned.isEmpty()) {
            Log.i(
                    TAG,
                    "#onDestroy, destroyed %d tabs parked for an abandoned recreation",
                    orphaned.size());
        }
        return status;
    }

    /** Returns the stronger of two statuses: slow shutdown, then fast shutdown, then none. */
    private static @TabDestroyStatus int mergeTabDestroyStatus(
            @TabDestroyStatus int a, @TabDestroyStatus int b) {
        if (a == TabDestroyStatus.SLOW_SHUTDOWN || b == TabDestroyStatus.SLOW_SHUTDOWN) {
            return TabDestroyStatus.SLOW_SHUTDOWN;
        }
        if (a == TabDestroyStatus.FAST_SHUTDOWN || b == TabDestroyStatus.FAST_SHUTDOWN) {
            return TabDestroyStatus.FAST_SHUTDOWN;
        }
        return TabDestroyStatus.NO_SHUTDOWN;
    }

    /**
     * Override this to perform destruction tasks. Note that by the time this is called, the {@link
     * CompositorViewHolder} will be destroyed, but the {@link WindowAndroid} and {@link
     * TabModelSelector} will not.
     *
     * <p>After returning from this, the {@link TabModelSelector} will be destroyed followed by the
     * {@link WindowAndroid}.
     */
    protected void onDestroyInternal() {
        // Must be destroyed before mAcceleratorManager so native ~BrowserShortcutManagerAndroid()
        // can unregister its accelerators from ui::AcceleratorManagerAndroid before it is freed.
        if (mBrowserShortcutManager != null) {
            mBrowserShortcutManager.destroy();
            mBrowserShortcutManager = null;
        }
        if (mAcceleratorManager != null) {
            mAcceleratorManager.destroy();
            mAcceleratorManager = null;
        }
    }

    /**
     * Override this to perform destruction tasks after {@link #onDestroy()} has completed,
     * including {@link ActivityLifecycleDispatcher} destruction observers and {@link WindowAndroid}
     * destruction.
     */
    protected void onPostDestroy() {}

    /**
     * @return Whether the activity is being launched as a recreation from a previous instance.
     */
    protected boolean isFromRecreating() {
        return getSavedInstanceState() != null
                && getSavedInstanceState().getBoolean(IS_FROM_RECREATING, false);
    }

    /** Returns whether the active tab is visible for keyboard shortcut handling. */
    protected boolean isCurrentTabVisible() {
        return true;
    }

    /** Returns whether multi-tab and full browser window commands are supported. */
    protected boolean supportsTabbedBrowserCommands() {
        return false;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        boolean unifiedShortcutsEnabled =
                UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled();
        if (unifiedShortcutsEnabled && BrowserShortcutManager.shouldIgnoreKeyEvent(event)) {
            return false;
        }
        // When ContentView is not focused (e.g. on NTP or native pages), key events bypass
        // WebContents's PreHandleKeyboardEvent pipeline. Forward Escape to ExclusiveAccessManager
        // before browser shortcuts so pressing or long-pressing Esc still exits exclusive access
        // modes (matching preHandleKeyboardEvent priority).
        if (event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE
                && (ChromeFeatureList.sAndroidZoomImmersive.isEnabled() || unifiedShortcutsEnabled)
                && !(getCurrentFocus() instanceof ContentView)
                && preHandleEscapeKeyEvent(event)) {
            return true;
        }
        if (unifiedShortcutsEnabled) {
            int keyCode = event.getKeyCode();
            boolean isSystemKey =
                    keyCode == KeyEvent.KEYCODE_SEARCH || keyCode == KeyEvent.KEYCODE_MENU;
            if (mBrowserShortcutManager == null) {
                if (isSystemKey) return true;
            } else if ((isSystemKey || !(getCurrentFocus() instanceof ContentView))
                    && mBrowserShortcutManager.preHandleKeyEvent(event)
                            == KeyEventPreHandleResult.HANDLED) {
                return true;
            }
        } else if (mAcceleratorManager != null && mAcceleratorManager.processKeyEvent(event)) {
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        // Execute non-reserved browser shortcuts after focused Android Views and web content
        // decline the event.
        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()
                && mBrowserShortcutManager != null
                && mBrowserShortcutManager.handleKeyEvent(event)) {
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override
    public @KeyEventPreHandleResult int preHandleKeyboardEvent(KeyEvent event) {
        if (!didFinishNativeInitialization()) {
            return KeyEventPreHandleResult.NOT_HANDLED;
        }

        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()
                && preHandleEscapeKeyEvent(event)) {
            return KeyEventPreHandleResult.HANDLED;
        }

        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING)) {
            return KeyEventPreHandleResult.NOT_HANDLED;
        }

        // First evaluate hardware accelerators (e.g. Alt+G, user-customizable shortcuts,
        // or extensions shortcuts) that may have bypassed dispatchKeyEvent because the soft
        // keyboard (IME) is active and intercepting hardware keys.
        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
            return mBrowserShortcutManager != null
                    ? mBrowserShortcutManager.preHandleKeyEvent(event)
                    : KeyEventPreHandleResult.NOT_HANDLED;
        }
        if (assumeNonNull(mAcceleratorManager).processKeyEvent(event)) {
            return KeyEventPreHandleResult.HANDLED;
        }

        // If the soft keyboard (IME) is active, Android may bypass Activity.dispatchKeyEvent()
        // and send hardware key events directly to the InputConnection. In that case, those
        // events will eventually enter Chrome's PreHandleKeyboardEvent pipeline. We must
        // explicitly call this method here in order to allow the browser to handle the
        // shortcut before the page in some cases (e.g. Ctrl+Tab).
        Boolean dispatchResult =
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        didFinishNativeInitialization(),
                        getFullscreenManager(),
                        /* menuOrKeyboardActionController= */ this,
                        /* context= */ this);
        return Boolean.TRUE.equals(dispatchResult)
                ? KeyEventPreHandleResult.HANDLED
                : KeyEventPreHandleResult.NOT_HANDLED;
    }

    private boolean preHandleEscapeKeyEvent(KeyEvent event) {
        if (event.getKeyCode() != KeyEvent.KEYCODE_ESCAPE || mRootUiCoordinator == null) {
            return false;
        }
        ExclusiveAccessManager exclusiveAccessManager =
                mRootUiCoordinator.getExclusiveAccessManager();
        return exclusiveAccessManager != null
                && exclusiveAccessManager.preHandleEscapeKeyEvent(event);
    }

    @Override
    public boolean handleKeyboardEvent(KeyEvent event) {
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.UNIVERSAL_KEYBOARD_HANDLING)) {
            return false;
        }

        // As a fallback, give dispatch-level shortcuts another chance.
        if (!UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
            Boolean dispatchResult =
                    KeyboardShortcuts.dispatchKeyEvent(
                            event,
                            didFinishNativeInitialization(),
                            getFullscreenManager(),
                            /* menuOrKeyboardActionController= */ this,
                            /* context= */ this);
            // Return early for both handled (true) and explicitly ignored (false) events so
            // ignored keys (e.g. non-alphabetic F1/F11) do not fall through to onKeyDown().
            if (dispatchResult != null) {
                return dispatchResult;
            }
        }

        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            return onKeyDown(event.getKeyCode(), event);
        } else if (event.getAction() == KeyEvent.ACTION_UP) {
            return onKeyUp(event.getKeyCode(), event);
        }
        return false;
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        // Cancel the hold-to-quit timer if the user releases either key of the Ctrl+Q shortcut
        // (releasing Q or releasing Ctrl). Releasing unrelated keys while Ctrl is still held
        // does not abort the quit or consume the key event.
        if (ConfirmQuitHelper.getInstance().isQuitInProgress()
                && (keyCode == KeyEvent.KEYCODE_Q || !event.isCtrlPressed())) {
            ConfirmQuitHelper.getInstance().cancel(/* dismissToast= */ false);
            return true;
        }
        return super.onKeyUp(keyCode, event);
    }

    /** Returns snackbar manager for all snackbar related operations. */
    @Override
    public SnackbarManager getSnackbarManager() {
        return assertNonNull(mSnackbarManagerSupplier.get());
    }

    @Override
    protected ModalDialogManager createModalDialogManager() {
        var edgeToEdgeStateProvider = getEdgeToEdgeStateProvider();
        assumeNonNull(edgeToEdgeStateProvider);
        return new ModalDialogManager(
                new AppModalPresenter(this),
                ModalDialogManager.ModalDialogType.APP,
                edgeToEdgeStateProvider.getSupplier(),
                EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled());
    }

    /**
     * Whether tab modal dialog is supported. If not, a dialog will be shown as a App modal dialog.
     *
     * @return True if tab modal dialog is supported.
     */
    protected boolean supportsTabModalDialogs() {
        return switch (getActivityType()) {
            case ActivityType.TABBED -> true;
            case ActivityType.CUSTOM_TAB, ActivityType.AUTH_TAB ->
                    ChromeFeatures.CCTTabModalDialog.isEnabled();
            default -> false;
        };
    }

    protected @Nullable TabModalLifetimeHandler getTabModalLifetimeHandler() {
        return mTabModalLifetimeHandler;
    }

    protected @Nullable Drawable getBackgroundDrawable() {
        // Set the window background to black on R cars to better blend in with the keyboard
        // background and minimize flickering - More context on b/302039878.
        if (DeviceInfo.isAutomotive() && Build.VERSION.SDK_INT == Build.VERSION_CODES.R) {
            return new ColorDrawable(getColor(R.color.baseline_neutral_0));
        }
        return new ColorDrawable(getColor(R.color.window_background_color));
    }

    /**
     * Change the Window background color that will be used as the resizing background color on
     * Android N+ multi-window mode. Note that subclasses can override this behavior accordingly in
     * case there is already a Window background Drawable and don't want it to be replaced with the
     * ColorDrawable.
     */
    protected void changeBackgroundColorForResizing() {
        getWindow()
                .setBackgroundDrawable(
                        new ColorDrawable(getColor(R.color.window_background_color)));
    }

    private void maybeRemoveWindowBackground() {
        // Only need to do this logic once.
        if (mRemoveWindowBackgroundDone) return;

        // Remove the window background only after native init and window getting focus. It's done
        // after native init because before native init, a fake background gets shown. The window
        // focus dependency is because doing it earlier can cause drawing bugs, e.g.
        // crbug.com/40497910.
        if (!mNativeInitialized || !hasWindowFocus()) return;

        // The window background color is used as the resizing background color in Android N+
        // multi-window mode. See crbug.com/40464535.
        changeBackgroundColorForResizing();
        mRemoveWindowBackgroundDone = true;
    }

    @Override
    public void finishNativeInitialization() {
        mNativeInitialized = true;

        ElementTrackerProxy.maybeInitialize();

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES)) {
            startUmaSession();
        }

        OfflineContentAggregatorNotificationBridgeUiFactory.instance();
        maybeRemoveWindowBackground();
        DownloadManagerService.getDownloadManagerService()
                .onActivityLaunched(new DownloadMessageUiDelegate());

        PowerMonitor.create();

        super.finishNativeInitialization();

        ChildProcessLauncherHelper.setIgnoreMainFrameVisibilityForImportance();

        getProfileProviderSupplier().runSyncOrOnAvailable(this::initializeManualFillingComponent);

        mScreenshotProtectionControllerSupplier.set(
                new ScreenshotProtectionController(
                        this,
                        mActivityTabProvider.asObservable(),
                        getTabModelSelector(),
                        isCustomTab(),
                        SupplierUtils.upcast(mLayoutManagerSupplier, LayoutStateProvider.class)));
        mTabReparentingControllerSupplier.set(
                new TabReparentingController(
                        this::getTabModelSelector,
                        AsyncTabParamsManagerSingleton.getInstance(),
                        () -> mTabModelOrchestrator.destroyTabPersistentStore()));

        var windowAndroid = getWindowAndroid();
        assumeNonNull(windowAndroid);

        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
            mBrowserShortcutManager =
                    new BrowserShortcutManager(
                            windowAndroid,
                            new BrowserCommandDelegate(
                                    this::isCurrentTabVisible,
                                    () -> getFullscreenManager().getPersistentFullscreenMode(),
                                    supportsTabbedBrowserCommands(),
                                    this::getTabModelSelector,
                                    getModalDialogManagerSupplier(),
                                    /* menuOrKeyboardActionController= */ this));
        }

        // This must be initialized after initialization of tab reparenting controller.
        DisplayAndroid display = windowAndroid.getDisplay();
        mDisplayAndroidObserver =
                new DisplayAndroidObserver() {
                    @Override
                    public void onDisplayModesChanged(@Nullable List<Mode> supportedModes) {
                        maybeOnTabletModeChange();
                    }

                    @Override
                    public void onCurrentModeChanged(@Nullable Mode currentMode) {
                        if (!mBlockingDrawForAppRestart && getTabletMode().changed) {
                            mBlockingDrawForAppRestart = true;
                            findViewById(android.R.id.content).setVisibility(View.INVISIBLE);
                            showContent();
                        }
                        maybeOnTabletModeChange();
                    }
                };
        display.addObserver(mDisplayAndroidObserver);

        // Set a scaling factor in HostZoomMap to account for pixel density of display.
        // TODO(crbug.com/450281745): Move feature flag and params to //chrome layer.
        if (ContentFeatureList.sAndroidDesktopZoomScaling.isEnabled()) {
            // When an external monitor is attached, use a specific scaling, regardless of
            // platform/device (e.g. Desktop, tablet, mobile, etc). On Desktop, we adjust
            // regardless of whether or not there is an external monitor. We use an int for
            // the scaling factor FeatureParam, e.g. 109 = 109% scaling, but the underlying
            // code expects a float of 1.09f in that case.
            if (!DisplayUtil.isContextInDefaultDisplay(this)
                    && DeviceFormFactor.isNonMultiDisplayContextOnTablet(this)) {
                HostZoomMap.setTransparentZoomAdjustment(
                        (float) ContentFeatureList.sAndroidMonitorZoomScalingFactor.getValue()
                                / 100.0f);
            } else if (DeviceInfo.isDesktop()) {
                HostZoomMap.setTransparentZoomAdjustment(
                        (float) ContentFeatureList.sAndroidDesktopZoomScalingFactor.getValue()
                                / 100.0f);
            }
        }

        maybeRecreateForDeferredConfigChange();
    }

    private void initializeManualFillingComponent(ProfileProvider profileProvider) {
        if (isDestroyed()) return;
        var windowAndroid = getWindowAndroid();
        assert windowAndroid != null;
        var bottomSheetController = mRootUiCoordinator.getBottomSheetController();
        assert bottomSheetController != null;
        getManualFillingComponent()
                .initialize(
                        windowAndroid,
                        profileProvider.getOriginalProfile(),
                        bottomSheetController,
                        mRootUiCoordinator::isContextualSearchOpened,
                        (ChromeKeyboardVisibilityDelegate) windowAndroid.getKeyboardDelegate(),
                        mBackPressManager,
                        mEdgeToEdgeControllerSupplier,
                        getInsetObserver(),
                        findViewById(R.id.keyboard_accessory_sheet_stub),
                        findViewById(R.id.keyboard_accessory_stub));
    }

    private boolean maybeOnTabletModeChange() {
        TabletMode tabletMode = getTabletMode();
        if (tabletMode.changed) {
            DeviceUtils.updateDeviceSpecificUserAgentSwitch(this);
            return doRecreateActivity();
        }
        return false;
    }

    /**
     * @return Whether native initialization has been completed for this activity.
     */
    public boolean didFinishNativeInitialization() {
        return mNativeInitialized;
    }

    @Override
    public boolean onOptionsItemSelected(
            int itemId, @Nullable Bundle menuItemData, @Nullable MotionEventInfo triggeringMotion) {
        var manualFillingComponent = mManualFillingComponentSupplier.get();
        if (manualFillingComponent != null) {
            manualFillingComponent.dismiss();
        }
        return onMenuOrKeyboardAction(itemId, /* fromMenu= */ true, menuItemData, triggeringMotion);
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item != null) {
            if (onOptionsItemSelected(item.getItemId(), null)) return true;
        }
        return super.onOptionsItemSelected(item);
    }

    /**
     * @return Whether the activity is in overview mode.
     */
    public boolean isInOverviewMode() {
        return false;
    }

    @CallSuper
    @Override
    public boolean canShowAppMenu() {
        if (isActivityFinishingOrDestroyed()) return false;

        @ActivityState int state = ApplicationStatus.getStateForActivity(this);
        boolean inMultiWindow = MultiWindowUtils.getInstance().isInMultiWindowMode(this);
        return state == ActivityState.RESUMED || (inMultiWindow && state == ActivityState.PAUSED);
    }

    /**
     * @return Whether the tab models have been fully initialized.
     */
    public boolean areTabModelsInitialized() {
        return mTabModelOrchestrator != null && mTabModelOrchestrator.areTabModelsInitialized();
    }

    /**
     * @return The {@link TabModelSelector}, if initialized
     * @throws IllegalStateException if not initialized. Use getTabModelSelectorSupplier() if it
     *     might not be initialized.
     */
    public TabModelSelector getTabModelSelector() {
        if (!areTabModelsInitialized()) {
            throw new IllegalStateException(
                    "Attempting to access TabModelSelector before initialization");
        }
        return assertNonNull(mTabModelOrchestrator.getTabModelSelector());
    }

    /** Returns an {@link MonotonicObservableSupplier} for {@link TabModelOrchestrator}. */
    public final MonotonicObservableSupplier<TabModelOrchestrator>
            getTabModelOrchestratorSupplier() {
        return mTabModelOrchestratorSupplier;
    }

    /** Sets the {@link TabModelOrchestrator} for testing purposes. */
    public void setTabModelOrchestratorForTesting(TabModelOrchestrator tabModelOrchestrator) {
        if (mTabModelOrchestratorSupplier == null) {
            mTabModelOrchestratorSupplier = ObservableSuppliers.createMonotonic();
        }
        mTabModelOrchestrator = tabModelOrchestrator;
        mTabModelOrchestratorSupplier.set(tabModelOrchestrator);
    }

    /** Returns an {@link MonotonicObservableSupplier} for {@link TabModelSelector}. */
    public final MonotonicObservableSupplier<TabModelSelector> getTabModelSelectorSupplier() {
        return mTabModelSelectorSupplier;
    }

    /**
     * Returns an {@link SettableMonotonicObservableSupplier} for {@link EphemeralTabCoordinator}.
     */
    public final SettableMonotonicObservableSupplier<EphemeralTabCoordinator>
            getEphemeralTabCoordinatorSupplier() {
        return mEphemeralTabCoordinatorSupplier;
    }

    /**
     * @return The provider of the visible tab in the current activity.
     */
    public ActivityTabProvider getActivityTabProvider() {
        return mActivityTabProvider;
    }

    /** Gets the supplier of the {@link TabCreatorManager} instance. */
    public MonotonicObservableSupplier<TabCreatorManager> getTabCreatorManagerSupplier() {
        return mTabCreatorManagerSupplier;
    }

    /**
     * Returns a supplier for the {@link EdgeToEdgeController} that supports drawing to the edge of
     * the screen.
     */
    @Override
    public MonotonicObservableSupplier<EdgeToEdgeController> getEdgeToEdgeSupplier() {
        return mEdgeToEdgeControllerSupplier;
    }

    /** Returns a supplier of the {@link ScreenshotProtectionController} instance. */
    public MonotonicObservableSupplier<ScreenshotProtectionController>
            getScreenshotProtectionController() {
        return mScreenshotProtectionControllerSupplier;
    }

    @Override
    public TabCreator getTabCreator(boolean incognito) {
        if (!areTabModelsInitialized()) {
            throw new IllegalStateException(
                    "Attempting to access TabCreator before initialization");
        }
        return assumeNonNull(mTabCreatorManagerSupplier.get()).getTabCreator(incognito);
    }

    /**
     * Convenience method that returns a tab creator for the currently selected {@link TabModel}.
     * @return A tab creator for the currently selected {@link TabModel}.
     */
    public TabCreator getCurrentTabCreator() {
        return getTabCreator(getTabModelSelector().isIncognitoSelected());
    }

    /**
     * Gets the {@link TabContentManager} instance which holds snapshots of the tabs in this model.
     *
     * @return The thumbnail cache.
     * @deprecated in favor of getTabContentManagerSupplier().
     */
    @Deprecated
    public TabContentManager getTabContentManager() {
        return assertNonNull(mTabContentManager);
    }

    /**
     * Sets the {@link TabContentManager} owned by this {@link ChromeActivity}.
     *
     * @param tabContentManager A {@link TabContentManager} instance.
     */
    private void setTabContentManager(TabContentManager tabContentManager) {
        assert mTabContentManagerHandler == null;
        mTabContentManager = tabContentManager;
        mTabContentManagerHandler =
                TabContentManagerHandler.create(
                        tabContentManager, getFullscreenManager(), getTabModelSelector());
        mTabContentManagerSupplier.set(tabContentManager);
    }

    /** Gets the supplier of the {@link TabContentManager} instance. */
    public MonotonicObservableSupplier<TabContentManager> getTabContentManagerSupplier() {
        return mTabContentManagerSupplier;
    }

    /**
     * Gets the current (inner) TabModel. This is a convenience function for
     * getModelSelector().getCurrentModel(). It is *not* equivalent to the former getModel()
     *
     * @return Never null, if modelSelector or its field is uninstantiated returns a {@link
     *     EmptyTabModel} singleton
     */
    public TabModel getCurrentTabModel() {
        TabModelSelector modelSelector = getTabModelSelector();
        if (modelSelector == null) return TabModelUtils.getEmptyTabModel();
        return modelSelector.getCurrentModel();
    }

    /**
     * Returns the active (focused) tab displayed by this ChromeActivity instance. This allows
     * differentiation between ChromeActivity subclasses that swap between multiple tabs (e.g.
     * ChromeTabbedActivity) and subclasses that only display one Tab (e.g. DocumentActivity).
     *
     * <p>Note: This returns only the single active tab, not all foreground tabs. When Split View is
     * active, multiple tabs can be visible in the foreground simultaneously; callers that need all
     * foreground tabs should observe {@link TabModelSelector#getForegroundTabsSupplier()} instead.
     *
     * <p>The default implementation grabs the tab currently selected by the TabModel, which may be
     * null if the Tab does not exist or the system is not initialized.
     *
     * @deprecated Instead, use/hold a reference to {@link #mActivityTabProvider}. See
     *     https://crbug.com/40588169 for more details. Note that there are important functional
     *     differences between {@link ActivityTabProvider} and this function when transitioning
     *     to/from the tab switcher. For a drop-in replacement, use {@link
     *     TabModelSelector#getCurrentTab} instead.
     */
    @Deprecated
    public @Nullable Tab getActivityTab() {
        if (!areTabModelsInitialized()) {
            return null;
        }
        return TabModelUtils.getCurrentTab(getCurrentTabModel());
    }

    /**
     * @return The current WebContents, or null if the tab does not exist or is not showing a
     *     WebContents.
     */
    public @Nullable WebContents getCurrentWebContents() {
        if (!areTabModelsInitialized()) {
            return null;
        }
        return TabModelUtils.getCurrentWebContents(getCurrentTabModel());
    }

    /**
     * Gets the browser controls manager, creates it unless already created.
     *
     * @deprecated Instead, inject this directly to your constructor. If that's not possible, then
     *     use {@link BrowserControlsManagerSupplier}.
     */
    @Deprecated
    public BrowserControlsManager getBrowserControlsManager() {
        var browserControlsManager = mBrowserControlsManagerSupplier.get();
        if (browserControlsManager == null && isActivityFinishingOrDestroyed()) {
            // BrowserControlsManagerSupplier should always have a value unless it's in the process
            // of destruction (and in that case, nothing should be called this method).
            throw new IllegalStateException();
        }
        assert browserControlsManager != null;
        return browserControlsManager;
    }

    /**
     * @return Fullscreen manager object.
     */
    public FullscreenManager getFullscreenManager() {
        return getBrowserControlsManager().getFullscreenManager();
    }

    /**
     * Exits the fullscreen mode, if any. Does nothing if no fullscreen is present.
     *
     * @return Whether the fullscreen mode is currently showing.
     */
    public boolean exitFullscreenIfShowing() {
        FullscreenManager fullscreenManager = getFullscreenManager();
        if (fullscreenManager.getPersistentFullscreenMode()) {
            fullscreenManager.exitPersistentFullscreenMode();
            return true;
        }
        return false;
    }

    @Override
    public void initializeCompositorContent(
            LayoutManagerImpl layoutManager, View urlBar, ControlContainer controlContainer) {
        // TODO(crbug.com/40743190): The responsibility of managing the availability of the
        // LayoutManager
        //                should be moved to the RootUiCoordinator.
        var windowAndroid = getWindowAndroid();
        assert windowAndroid != null;
        LayoutManagerAppUtils.attach(windowAndroid, layoutManager);
        mLayoutManagerSupplier.set(layoutManager);

        CompositorViewHolder compositorViewHolder =
                assumeNonNull(mCompositorViewHolderSupplier.get());
        compositorViewHolder.setLayoutManager(layoutManager);
        compositorViewHolder.setFocusable(false);
        compositorViewHolder.setControlContainer(controlContainer);
        compositorViewHolder.setBrowserControlsManager(getBrowserControlsManager());
        compositorViewHolder.setUrlBar(urlBar);

        ApplicationViewportInsetTracker insetSupplier =
                windowAndroid.getApplicationBottomInsetTracker();
        insetSupplier.setKeyboardInsetSupplier(getInsetObserver().getSupplierForKeyboardInset());
        insetSupplier.setKeyboardAccessoryInsetSupplier(
                getManualFillingComponent().getBottomInsetSupplier());
        compositorViewHolder.setApplicationViewportInsetSupplier(insetSupplier);
        compositorViewHolder.setInsetObserver(getInsetObserver());

        compositorViewHolder.setToolbarThemeColorProvider(
                mRootUiCoordinator.getToolbarThemeColorProvider());
        ToolbarManager toolbarManager = getToolbarManager();
        assumeNonNull(toolbarManager);
        compositorViewHolder.onFinishNativeInitialization(
                getTabModelSelector(), this, toolbarManager.getBottomToolbarOffsetSupplier());

        SwipeHandler swipeHandler = layoutManager.getToolbarSwipeHandler();
        if (controlContainer != null
                && DeviceClassManager.enableToolbarSwipe()
                && swipeHandler != null) {
            controlContainer.setSwipeHandler(swipeHandler);
        }

        mActivityTabProvider.setLayoutStateProvider(layoutManager);
        mRootUiCoordinator.initContextualSearchManager();
    }

    /**
     * Returns the {@link MonotonicObservableSupplier} that will supply the {@link
     * LayoutManagerImpl} when it is ready.
     */
    public MonotonicObservableSupplier<LayoutManagerImpl> getLayoutManagerSupplier() {
        return mLayoutManagerSupplier;
    }

    /**
     * Returns an {@link MonotonicObservableSupplier} that will supply the {@link ShareDelegate}
     * when it is ready.
     */
    public MonotonicObservableSupplier<ShareDelegate> getShareDelegateSupplier() {
        return mShareDelegateSupplier;
    }

    /**
     * @return An {@link MonotonicObservableSupplier} that will supply the {@link
     *     CompositorViewHolder} when it is ready.
     */
    public MonotonicObservableSupplier<CompositorViewHolder> getCompositorViewHolderSupplier() {
        return mCompositorViewHolderSupplier;
    }

    /** Returns the supplier of the {@link SnackbarManager}. */
    public MonotonicObservableSupplier<SnackbarManager> getSnackbarManagerSupplier() {
        return mSnackbarManagerSupplier;
    }

    /**
     * @return If no higher priority back actions occur, whether pressing the back button would
     *     result in closing the tab. A true return value does not guarantee that a subsequent call
     *     to {@link #handleBackPressed()} will close the tab.
     */
    public boolean backShouldCloseTab(Tab tab) {
        return false;
    }

    @Override
    public void performOnConfigurationChanged(Configuration newConfig) {
        super.performOnConfigurationChanged(newConfig);
        int displayId = getCurrentDisplayId();
        boolean displayChanged =
                displayId != Display.INVALID_DISPLAY
                        && mLastDisplayId != Display.INVALID_DISPLAY
                        && displayId != mLastDisplayId;
        if (mConfig != null
                && UiAndroidFeatureList.sConnectedDisplayDensityDebugLogs.isEnabled()
                && (displayChanged
                        || newConfig.densityDpi != mConfig.densityDpi
                        || getTabletMode().changed)) {
            Log.i(
                    TAG,
                    "performOnConfigurationChanged: displayId=%d->%d, densityDpi=%d->%d,"
                            + " swDp=%d->%d",
                    mLastDisplayId,
                    displayId,
                    mConfig.densityDpi,
                    newConfig.densityDpi,
                    mConfig.smallestScreenWidthDp,
                    newConfig.smallestScreenWidthDp);
        }
        mLastDisplayId = displayId;
        if (mConfig != null) {
            if (ChromeFeatureList.sDensityChangeRecreationRaceFix.isEnabled()) {
                boolean tabletModeChanged = getTabletMode().changed;
                boolean shouldRecreate =
                        tabletModeChanged || shouldRecreateForConfigChange(mConfig, newConfig);
                if (shouldRecreate
                        && (mTabReparentingControllerSupplier.get() == null
                                || mHasDeferredConfigChange)) {
                    // Before native initialization (or while a deferred check is already pending
                    // for tab state initialization), keep mConfig untouched and let
                    // maybeRecreateForDeferredConfigChange() re-check once ready.
                    mHasDeferredConfigChange = true;
                    return;
                }
                if (newConfig.orientation != mConfig.orientation) {
                    RequestDesktopUtils.recordScreenOrientationChangedUkm(
                            newConfig.orientation == Configuration.ORIENTATION_LANDSCAPE,
                            getActivityTab());
                }
                if (shouldRecreate) {
                    recreateForConfigChange(tabletModeChanged);
                    return;
                }
                mHasDeferredConfigChange = false;
            } else {
                if (mTabReparentingControllerSupplier.get() != null && maybeOnTabletModeChange()) {
                    return;
                }
                if (newConfig.orientation != mConfig.orientation) {
                    RequestDesktopUtils.recordScreenOrientationChangedUkm(
                            newConfig.orientation == Configuration.ORIENTATION_LANDSCAPE,
                            getActivityTab());
                }
                if (shouldRecreateForConfigChange(mConfig, newConfig)) {
                    doRecreateActivity();
                    return;
                }
            }
        }
        // Only reached when no recreation was triggered or deferred; mConfig remains at the older
        // configuration until deferred recreation is handled (see
        // maybeRecreateForDeferredConfigChange()).
        mConfig =
                ChromeFeatureList.sDensityChangeRecreationRaceFix.isEnabled()
                        ? new Configuration(newConfig)
                        : newConfig;
    }

    private static boolean shouldRecreateForConfigChange(
            Configuration oldConfig, Configuration newConfig) {
        // For UI mode type, we only need to recreate for TELEVISION to update refresh rate.
        // Note that if UI mode night changes, with or without other changes, we will
        // still recreate() when we get a callback from the
        // ChromeBaseAppCompatActivity#onNightModeStateChanged or the overridden method in
        // sub-classes if necessary.
        if (didChangeUiModeType(
                oldConfig.uiMode, newConfig.uiMode, Configuration.UI_MODE_TYPE_TELEVISION)) {
            return true;
        }
        // On automotive, ignore density and fontScale changes to prevent Chrome from restarting
        // when window size changes. See https://crbug.com/537023087.
        if ((newConfig.densityDpi != oldConfig.densityDpi
                        || !MathUtils.areFloatsEqual(newConfig.fontScale, oldConfig.fontScale))
                && !DeviceInfo.isAutomotive()) {
            return true;
        }
        // Recreate (rather than letting the OS do so) to apply the "Bold text" accessibility
        // setting so that tabs and tab-scoped UI (e.g. the side panel) are retained. Unlike
        // density / fontScale, this is not affected by window resizing, so also applies on
        // automotive.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                && newConfig.fontWeightAdjustment != oldConfig.fontWeightAdjustment) {
            return true;
        }
        // Maintain tab state by re-parenting tabs when a Chrome window is moved between
        // displays.
        return (newConfig.touchscreen != oldConfig.touchscreen
                        || newConfig.colorMode != oldConfig.colorMode)
                && !ChromeFeatureList.sAvoidRecreateOnTouchscreenOrColorModeChange.isEnabled();
    }

    private void recreateForConfigChange(boolean isTabletModeChange) {
        if (isTabletModeChange) {
            maybeOnTabletModeChange();
        } else {
            doRecreateActivity();
        }
    }

    private int getCurrentDisplayId() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                Display display = getDisplay();
                if (display != null) {
                    return display.getDisplayId();
                }
            } catch (UnsupportedOperationException e) {
                // Ignore if Activity is not associated with a display or in early lifecycle state.
            }
        }
        return Display.INVALID_DISPLAY;
    }

    // Triggers runnable that makes content visible.
    private void showContent() {
        if (!mBlockingDrawForAppRestart || mShowContentRunnable == null) return;
        mHandler.postDelayed(mShowContentRunnable, CONTENT_VIS_DELAY_MS);
    }

    // Checks whether the given uiModeTypes were present on oldUiMode or newUiMode but not the
    // other.
    private static boolean didChangeUiModeType(int oldUiMode, int newUiMode, int uiModeType) {
        return isInUiModeType(oldUiMode, uiModeType) != isInUiModeType(newUiMode, uiModeType);
    }

    private static boolean isInUiModeType(int uiMode, int uiModeType) {
        return (uiMode & Configuration.UI_MODE_TYPE_MASK) == uiModeType;
    }

    /**
     * Called by the system when the activity changes from fullscreen mode to multi-window mode and
     * visa-versa.
     *
     * @param isInMultiWindowMode True if the activity is in multi-window mode.
     */
    @Override
    public void handleMultiWindowModeChanged(boolean isInMultiWindowMode) {
        // If native is not initialized, the multi-window user action will be recorded in
        // #onDeferredStartupForMultiWindowMode() and CachedFeatureFlags#setIsInMultiWindowMode()
        // will be called in #onResumeWithNative(). Both of these methods require native to be
        // initialized, so do not call here to avoid crashing. See https://crbug.com/40556221.
        if (mNativeInitialized) {
            recordMultiWindowModeChanged(isInMultiWindowMode, /* isDeferredStartup= */ false);

            // With UMA_SESSION_CORRECTNESS_FIXES, onPause no longer ends the session, so we should
            // restart the session every time multi-window changes.
            if ((!isInMultiWindowMode
                            || ChromeFeatureList.isEnabled(
                                    ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES))
                    && ApplicationStatus.getStateForActivity(this) == ActivityState.RESUMED) {
                // Start a new UMA session when exiting multi-window mode if the activity is
                // currently resumed. When entering multi-window Android recents gains focus, so
                // ChromeActivity will get a call to onPauseWithNative(), ending the current UMA
                // session. When exiting multi-window, however, if ChromeActivity is resumed it
                // stays in that state.
                endUmaSession();
                startUmaSession();
                ChromeSessionState.setIsInMultiWindowMode(
                        MultiWindowUtils.getInstance().isInMultiWindowMode(this));
            }
        }
        super.handleMultiWindowModeChanged(isInMultiWindowMode);
    }

    /**
     * Records user actions and ukms associated with entering and exiting Android N multi-window
     * mode.
     *
     * @param isInMultiWindowMode True if the activity is in multi-window mode.
     * @param isDeferredStartup True if the activity is deferred startup.
     */
    private void recordMultiWindowModeChanged(
            boolean isInMultiWindowMode, boolean isDeferredStartup) {
        MultiWindowUtils.recordMultiWindowModeChanged(
                isInMultiWindowMode, isDeferredStartup, isFirstActivity(), getActivityTab());
    }

    /**
     * This method serves to distinguish windows in multi-window mode.
     * @return True if this activity is the first created activity.
     */
    protected boolean isFirstActivity() {
        return true;
    }

    private void initializeBackPressHandling() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && mBackPressManager.getOnSystemNavigationCallback() != null) {
            getOnBackInvokedDispatcher()
                    .registerOnBackInvokedCallback(
                            OnBackInvokedDispatcher.PRIORITY_SYSTEM_NAVIGATION_OBSERVER,
                            mBackPressManager.getOnSystemNavigationCallback());
        }
        mBackPressManager.setIsGestureNavEnabledSupplier(
                () -> UiUtils.isGestureNavigationMode(getWindow()));
        mBackPressManager.setProfileSupplier(mTabModelProfileSupplier);

        getOnBackPressedDispatcher().addCallback(this, mBackPressManager.getCallback());
        // TODO(crbug.com/40208738): consider move to RootUiCoordinator.
        mTextBubbleBackPressHandler = new TextBubbleBackPressHandler();
        mBackPressManager.addHandler(mTextBubbleBackPressHandler, Type.TEXT_BUBBLE);

        if (XrDelegateProvider.getDelegate() != null) {
            mBackPressManager.addHandler(XrDelegateProvider.getDelegate(), Type.XR_DELEGATE);
        }

        mLayoutManagerSupplier.addSyncObserverAndPostIfNonNull(
                (layoutManager) -> {
                    assert !mBackPressManager.has(Type.SCENE_OVERLAY)
                            : "LayoutManager should be only set at most once";
                    mBackPressManager.addHandler(layoutManager, Type.SCENE_OVERLAY);
                });

        mSelectionPopupBackPressInitCallback =
                (tabModelSelector) -> {
                    assert !mBackPressManager.has(Type.SELECTION_POPUP)
                            : "Tab Model Selector should be set at most once";
                    mSelectionPopupBackPressHandler =
                            new SelectionPopupBackPressHandler(tabModelSelector);
                    mBackPressManager.addHandler(
                            mSelectionPopupBackPressHandler, Type.SELECTION_POPUP);
                    assert mSelectionPopupBackPressInitCallback != null;
                    getTabModelSelectorSupplier()
                            .removeObserver(mSelectionPopupBackPressInitCallback);
                };
        getTabModelSelectorSupplier()
                .addSyncObserverAndPostIfNonNull(mSelectionPopupBackPressInitCallback);

        mCloseListenerManager = new CloseListenerManager(mActivityTabProvider.asObservable());
        mBackPressManager.addHandler(mCloseListenerManager, BackPressHandler.Type.CLOSE_WATCHER);
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        if (ChromeApplicationImpl.isSevereMemorySignal(level)) {
            clearToolbarResourceCache();
        }
    }

    /** Opens the chrome://management page on a new tab. */
    private void openChromeManagementPage() {
        Tab currentTab = getActivityTab();
        TabCreator tabCreator = getTabCreator(currentTab != null && currentTab.isIncognito());
        if (tabCreator == null) return;

        tabCreator.createNewTab(
                new LoadUrlParams(UrlConstants.MANAGEMENT_URL, PageTransition.AUTO_TOPLEVEL),
                TabLaunchType.FROM_CHROME_UI,
                getActivityTab());
    }

    private void onReaderModeMenuItemClick(Tab currentTab) {
        ReaderModeManager readerModeManager =
                currentTab.getUserDataHost().getUserData(ReaderModeManager.class);
        if (readerModeManager == null) return;
        if (WebDistillerUrlUtils.isDistilledPage(currentTab.getUrl())) {
            // Hide Reading Mode menu option is visible.
            readerModeManager.hideReaderMode();
            RecordUserAction.record("MobileMenuHideReaderMode");
        } else {
            // Show Reading Mode menu option is visible.
            readerModeManager.activateReaderMode(ReaderModeManager.EntryPoint.APP_MENU);
            RecordUserAction.record("MobileMenuShowReaderMode");
        }
    }

    /** Returns true if settings should be opened in a tab instead of an independent activity. */
    private boolean shouldOpenSettingsInTab() {
        return SettingsInTab.shouldOpenSettingsInTab();
    }

    /**
     * @return The {@link MenuOrKeyboardActionController} for registering menu or keyboard action
     *     handler for this activity.
     */
    public MenuOrKeyboardActionController getMenuOrKeyboardActionController() {
        return this;
    }

    @Override
    public void registerMenuOrKeyboardActionHandler(MenuOrKeyboardActionHandler handler) {
        mMenuActionHandlers.add(handler);
    }

    @Override
    public void unregisterMenuOrKeyboardActionHandler(MenuOrKeyboardActionHandler handler) {
        mMenuActionHandlers.remove(handler);
    }

    @Override
    public boolean onMenuOrKeyboardAction(
            int id,
            boolean fromMenu,
            @Nullable Bundle menuItemData,
            @Nullable MotionEventInfo triggeringMotion) {
        for (MenuOrKeyboardActionController.MenuOrKeyboardActionHandler handler :
                mMenuActionHandlers) {
            if (handler.handleMenuOrKeyboardAction(id, fromMenu)) return true;
        }

        Profile currentProfile = getCurrentTabModel().getProfile();
        assert currentProfile != null;

        if (id == R.id.preferences_id) {
            if (shouldOpenSettingsInTab()) {
                Tab settingsTab =
                        areTabModelsInitialized()
                                ? SettingsTabUtil.findSettingsTab(getTabModelSelector())
                                : null;
                if (settingsTab != null) {
                    // Activate an existing settings tab if one exists.
                    SettingsTabUtil.activateSettingsTab(getTabModelSelector(), settingsTab);
                } else {
                    // Otherwise create a new settings tab.
                    LoadUrlParams params =
                            new LoadUrlParams(UrlConstants.SETTINGS_URL, PageTransition.LINK);
                    // Settings are associated with the on-the-record profile, never incognito.
                    getTabCreator(/* incognito= */ false)
                            .createNewTab(params, TabLaunchType.FROM_CHROME_UI, getActivityTab());
                }
            } else {
                SettingsNavigationFactory.createSettingsNavigation().startSettings(this);
            }
            RecordUserAction.record("MobileMenuSettings");
            return true;
        }

        if (id == R.id.quit_chrome && !fromMenu) {
            return ConfirmQuitHelper.getInstance().handleQuitRequest(this);
        }

        final Tab currentTab = getActivityTab();

        if (id == R.id.help_id) {
            if (fromMenu) {
                String url = currentTab != null ? currentTab.getUrl().getSpec() : "";
                startHelpAndFeedback(url, "MobileMenuFeedback", currentProfile);
            } else {
                getTabCreator(getTabModelSelector().isIncognitoSelected())
                        .launchUrl(
                                "https://support.google.com/chrome?p=help&ctx=keyboard",
                                TabLaunchType.FROM_CHROME_UI);
            }
            return true;
        }

        if (id == R.id.feedback_form || id == R.id.report_issue_menu_id) {
            if (!FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()) {
                return true;
            }
            String url = currentTab != null ? currentTab.getUrl().getSpec() : "";
            String helpContextId =
                    HelpAndFeedbackLauncherImpl.getHelpContextIdFromUrl(
                            this, url, getCurrentTabModel().isIncognitoBranded());
            HelpAndFeedbackLauncherImpl.getForProfile(currentProfile)
                    .showFeedback(
                            this,
                            url,
                            /* categoryTag= */ null,
                            ScreenshotMode.DEFAULT,
                            helpContextId);
            if (fromMenu) {
                RecordUserAction.record("MobileMenuReportAnIssue");
            }
            return true;
        }

        if (id == R.id.about_chrome_menu_id) {
            SettingsNavigationFactory.createSettingsNavigation()
                    .startSettings(this, AboutChromeSettings.class);
            RecordUserAction.record("MobileMenuAboutChrome");
            return true;
        }

        if (id == R.id.open_history_menu_id) {
            if (currentTab != null && UrlUtilities.isNtpUrl(currentTab.getUrl())) {
                NewTabPageUma.recordAction(NewTabPageUma.ACTION_OPENED_HISTORY_MANAGER);
            }
            RecordUserAction.record("MobileMenuHistory");
            HistoryManagerUtils.showHistoryManager(getWindowAndroid(), currentTab, currentProfile);
            return true;
        }

        // All the code below assumes currentTab is not null, so return early if it is null.
        if (currentTab == null) {
            return false;
        }

        if (id == R.id.close_tab) {
            if (fromMenu) {
                // TODO(crbug.com/375468032): use triggeringMotion to decide
                // TabClosureParams.allowUndo.
                getCurrentTabModel()
                        .getTabRemover()
                        .closeTabs(
                                TabClosureParams.closeTab(currentTab)
                                        .tabClosingSource(TabClosingSource.GRID_TAB_SWITCHER)
                                        .build(),
                                /* allowDialog= */ true);
                RecordUserAction.record("MobileTabClosed");
            } else {
                TabModel currentTabModel = getCurrentTabModel();
                List<Tab> tabsToClose = currentTabModel.getOrderedMultiSelectedTabs();
                Tab tab = TabModelUtils.getCurrentTab(currentTabModel);
                if (tab != null) {
                    // Pinned tabs require a second Ctrl+W to confirm closure unless part of a
                    // bulk selection or already confirmed by the manager.
                    boolean canClose =
                            PinnedTabClosureManagerFactory.getInstance()
                                    .shouldCloseTab(getTabModelSelector(), tab, tabsToClose);
                    if (canClose) {
                        currentTabModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTabs(tabsToClose)
                                                .allowUndo(false)
                                                .tabClosingSource(
                                                        TabClosingSource.KEYBOARD_SHORTCUT)
                                                .build(),
                                        /* allowDialog= */ true);
                    }
                }
            }
            return true;
        }

        if (id == R.id.toggle_bookmarks_bar_menu_id) {
            if (BookmarkBarUtils.isActivityStateBookmarkBarCompatible(this)) {
                BookmarkBarUtils.toggleShowBookmarksBar(
                        currentTab.getProfile(), /* fromKeyboardShortcut= */ false);
                RecordUserAction.record("MobileMenuToggleBookmarksBar");
                return true;
            }
            return false;
        }

        if (id == R.id.back_menu_id) {
            if (currentTab.canGoBack()) {
                currentTab.goBack();
                if (fromMenu) {
                    RecordUserAction.record("MobileMenuBack");
                    TrackerFactory.getTrackerForProfile(currentTab.getProfile())
                            .notifyEvent(EventConstants.THREE_DOT_MENU_BACK_BUTTON_CLICKED);
                }
                return true;
            }
            return false;
        }

        if (id == R.id.forward_menu_id) {
            if (currentTab.canGoForward()) {
                currentTab.goForward();
                if (fromMenu) {
                    RecordUserAction.record("MobileMenuForward");
                }
                return true;
            }
            return false;
        }

        if (id == R.id.open_home_page) {
            String homePageUrl =
                    HomepageManager.getForProfile(currentTab.getProfile())
                            .getHomepageGurl(currentTab.isIncognito())
                            .getSpec();
            currentTab.loadUrl(new LoadUrlParams(homePageUrl, PageTransition.HOME_PAGE));
            return true;
        }

        if (id == R.id.zoom_in) {
            ZoomController.zoomInPage(currentTab);
            return true;
        }

        if (id == R.id.zoom_out) {
            ZoomController.zoomOutPage(currentTab);
            return true;
        }

        if (id == R.id.zoom_reset) {
            ZoomController.zoomResetPage(currentTab, currentTab.getProfile().getOriginalProfile());
            return true;
        }

        if (id == R.id.add_to_reading_list_menu_id) {
            var bookmarker = assumeNonNull(mTabBookmarkerSupplier.get());
            bookmarker.addToReadingList(currentTab);
            RecordUserAction.record("MobileMenuAddToReadingList");
            return true;
        }

        if (id == R.id.bookmark_this_page_id || id == R.id.bookmark_this_page_menu_id) {
            var bookmarker = assumeNonNull(mTabBookmarkerSupplier.get());
            bookmarker.addOrEditBookmark(currentTab, /* anchorView= */ null);
            TrackerFactory.getTrackerForProfile(currentTab.getProfile())
                    .notifyEvent(EventConstants.APP_MENU_BOOKMARK_STAR_ICON_PRESSED);
            if (id == R.id.bookmark_this_page_id) {
                RecordUserAction.record("MobileMenuAddToBookmarks");
            } else {
                RecordUserAction.record("MobileMenuBookmarkThisPage");
            }
            return true;
        }

        if (id == R.id.bookmark_menu_id) {
            assert menuItemData != null
                    && menuItemData.containsKey(
                            AppMenuPropertiesDelegateImpl.BOOKMARK_ID_BUNDLE_KEY);
            BookmarkId bookmarkId =
                    BookmarkId.getBookmarkIdFromString(
                            menuItemData.getString(
                                    AppMenuPropertiesDelegateImpl.BOOKMARK_ID_BUNDLE_KEY));
            BookmarkOpener opener =
                    new BookmarkOpenerImpl(
                            mTabModelProfileSupplier,
                            this,
                            getComponentName(),
                            /* multiInstanceManager= */ null,
                            mActivityTabProvider);
            opener.openBookmarkInCurrentTab(bookmarkId, currentTab.isIncognito());
            RecordUserAction.record("MobileMenuOpenBookmark");
            return true;
        }

        if (id == R.id.tab_group_tab_menu_item) {
            assert menuItemData != null;
            if (TabGroupUiUtils.isCrossWindowTabGroupOperationsEnabled()) {
                @TabId
                int tabId =
                        menuItemData.getInt(
                                AppMenuPropertiesDelegateImpl.TAB_ID_BUNDLE_KEY,
                                Tab.INVALID_TAB_ID);
                if (tabId != Tab.INVALID_TAB_ID) {
                    TabGroupUiUtils.commitClosingTabsForTab(getCurrentTabModel(), tabId);
                }
                String urlString =
                        menuItemData.getString(AppMenuPropertiesDelegateImpl.TAB_URL_BUNDLE_KEY);
                if (urlString != null) {
                    GURL url = new GURL(urlString);
                    assert url.isValid();
                    getTabCreator(getCurrentTabModel().isIncognito())
                            .createNewTab(
                                    new LoadUrlParams(url),
                                    TabLaunchType.FROM_LINK,
                                    /* parent= */ null);
                }
            } else {
                @TabId
                int tabId = menuItemData.getInt(AppMenuPropertiesDelegateImpl.TAB_ID_BUNDLE_KEY);
                TabModelUtils.selectTabById(
                        getTabModelSelector(), tabId, TabSelectionType.FROM_USER);
            }
            RecordUserAction.record("MobileMenuSelectTabFromGroup");
            return true;
        }

        if (id == R.id.enable_price_tracking_menu_id) {
            var bookmarker = assumeNonNull(mTabBookmarkerSupplier.get());
            bookmarker.startOrModifyPriceTracking(currentTab, /* anchorView= */ null);
            RecordUserAction.record("MobileMenuEnablePriceTracking");
            TrackerFactory.getTrackerForProfile(currentTab.getProfile())
                    .notifyEvent(EventConstants.SHOPPING_LIST_PRICE_TRACK_FROM_MENU);
            return true;
        }

        if (id == R.id.disable_price_tracking_menu_id) {
            var bookmarkModel = assumeNonNull(mBookmarkModelSupplier.get());
            PowerBookmarkUtils.setPriceTrackingEnabledWithSnackbars(
                    bookmarkModel.getUserBookmarkIdForTab(currentTab),
                    /* enabled= */ false,
                    getSnackbarManager(),
                    getResources(),
                    currentTab.getProfile(),
                    CallbackUtils.emptyCallback(),
                    PriceDropNotificationManagerFactory.create(currentTab.getProfile()));
            RecordUserAction.record("MobileMenuDisablePriceTracking");
            return true;
        }

        if (id == R.id.offline_page_id) {
            RecordUserAction.record("MobileMenuDownloadPage");
            if (OfflinePageUtils.isAllowedToDownloadPage(currentTab)) {
                OfflinePageUtils.downloadOfflinePage(this, currentTab, /* fromAppMenu= */ true);
                return true;
            }
            return false;
        }

        if (id == R.id.download_page_id) {
            RecordUserAction.record("MobileMenuItemDownloadPage");
            if (OfflinePageUtils.isAllowedToDownloadPage(currentTab)) {
                OfflinePageUtils.downloadOfflinePage(this, currentTab, /* fromAppMenu= */ true);
                return true;
            }
            return false;
        }

        if (id == R.id.reload_menu_id) {
            if (fromMenu) {
                if (currentTab.isLoading()) {
                    currentTab.stopLoading();
                    RecordUserAction.record("MobileMenuStop");
                } else {
                    currentTab.reload();
                    RecordUserAction.record("MobileMenuReload");
                }
            } else {
                currentTab.reload();
                updateToolbarAfterReloading(currentTab);
            }
            return true;
        }

        if (id == R.id.reload_ignoring_cache) {
            currentTab.reloadIgnoringCache();
            updateToolbarAfterReloading(currentTab);
            return true;
        }

        if (id == R.id.info_menu_id) {
            ChromePageInfo pageInfo =
                    new ChromePageInfo(
                            getModalDialogManagerSupplier(),
                            null,
                            OpenedFromSource.MENU,
                            SupplierUtils.upcast(
                                    mRootUiCoordinator.getMerchantTrustSignalsCoordinatorSupplier(),
                                    StoreInfoActionHandler.class),
                            getEphemeralTabCoordinatorSupplier(),
                            getTabCreator(currentTab.isIncognito()));
            pageInfo.show(currentTab, ChromePageInfoHighlight.noHighlight());
            TrackerFactory.getTrackerForProfile(currentTab.getProfile())
                    .notifyEvent(EventConstants.SITE_CONTROLS_MENU_ITEM_CLICKED);
            return true;
        }

        if (id == R.id.translate_id) {
            RecordUserAction.record("MobileMenuTranslate");
            Tracker tracker = TrackerFactory.getTrackerForProfile(currentTab.getProfile());
            tracker.notifyEvent(EventConstants.TRANSLATE_MENU_BUTTON_CLICKED);
            TranslateBridge.translateTabWhenReady(currentTab);
            return true;
        }

        if (id == R.id.readaloud_menu_id) {
            RecordUserAction.record("MobileMenuReadAloud");
            doReadCurrentTabAloud(currentTab);
            return true;
        }

        if (id == R.id.print_id) {
            RecordUserAction.record("MobileMenuPrint");
            PrintingDelegate printingDelegate = PrintingDelegate.getInstance();
            return printingDelegate != null && printingDelegate.print(mActivityTabProvider.get());
        }

        if (id == R.id.universal_install) {
            RecordUserAction.record("UniversalInstallFromMenu");
            var windowAndroid = getWindowAndroid();
            assert windowAndroid != null;
            var modalDialogManager = getModalDialogManager();
            assert modalDialogManager != null;
            return AppInstallMenuHandler.doUniversalInstall(
                    this, windowAndroid, modalDialogManager, currentTab);
        }

        if (id == R.id.managed_by_menu_id) {
            openChromeManagementPage();
            if (fromMenu) {
                RecordUserAction.record("MobileMenuManagedBy");
            }
            return true;
        }

        if (id == R.id.task_manager && TaskManager.isEnabled()) {
            TaskManager taskManager = TaskManagerFactory.createTaskManager();
            taskManager.launch(ContextUtils.getApplicationContext());
            if (fromMenu) {
                RecordUserAction.record("MobileMenuTaskManager");
            }
            return true;
        }

        if (id == R.id.reader_mode_menu_id) {
            onReaderModeMenuItemClick(currentTab);
            return true;
        }

        if (id == R.id.open_in_app_menu_id) {
            doOpenInApp(currentTab);
            return true;
        }

        // All the code below requires a WebContents.
        WebContents webContents = currentTab.getWebContents();
        if (webContents == null) {
            return false;
        }

        if (id == R.id.request_desktop_site_id || id == R.id.request_desktop_site_check_id) {
            boolean usingDesktopUserAgent =
                    webContents.getNavigationController().getUseDesktopUserAgent();
            usingDesktopUserAgent = !usingDesktopUserAgent;
            DesktopSiteUtils.setRequestDesktopSiteContentSettingsForUrl(
                    currentProfile, currentTab.getUrl(), usingDesktopUserAgent);
            // Use TabUtils.switchUserAgent() instead of Tab.reload(). Because we need to reload
            // with LoadOriginalRequestURL. See http://crbug.com/40894824 for details.
            TabUtils.switchUserAgent(currentTab, usingDesktopUserAgent);
            TrackerFactory.getTrackerForProfile(currentProfile)
                    .notifyEvent(EventConstants.APP_MENU_DESKTOP_SITE_EXCEPTION_ADDED);
            RequestDesktopUtils.recordUserChangeUserAgent(usingDesktopUserAgent, getActivityTab());
            return true;
        }

        if (id == R.id.auto_dark_web_contents_id || id == R.id.auto_dark_web_contents_check_id) {
            // Get values needed to check/enable auto dark for the current site.
            GURL url = currentTab.getUrl();

            // Flip auto dark state.
            boolean isEnabled = WebContentsDarkModeController.isEnabledForUrl(currentProfile, url);
            WebContentsDarkModeController.setEnabledForUrl(currentProfile, url, !isEnabled);
            webContents.notifyRendererPreferenceUpdate();

            WebContentsDarkModeController.recordAutoDarkUkm(webContents, !isEnabled);

            // Show dialog informing user how to disable the feature globally and give feedback if
            // disabling through the app menu for the nth time (determined by feature engagement).
            if (isEnabled) {
                var modalDialogManager = getModalDialogManager();
                assert modalDialogManager != null;
                WebContentsDarkModeMessageController.attemptToShowDialog(
                        this, currentProfile, url.getSpec(), modalDialogManager);
            }

            if (fromMenu) {
                RecordUserAction.record("MobileMenuAutoDark");
            }
            return true;
        }

        if (id == R.id.view_source
                && !currentTab.isNativePage()
                && DevToolsWindowAndroid.canViewSource(
                        this, currentTab.getProfile(), webContents)) {
            webContents.getMainFrame().viewSource();
            return true;
        }

        if (id == R.id.dev_tools
                && DevToolsWindowAndroid.isDevToolsAllowedFor(
                        this, currentTab.getProfile(), webContents)) {
            DevToolsWindowAndroid.openDevTools(webContents);
            if (fromMenu) {
                RecordUserAction.record("MobileMenuDevTools");
            }
            return true;
        }

        if (id == R.id.dev_tools_console
                && DevToolsWindowAndroid.isDevToolsAllowedFor(
                        this, currentTab.getProfile(), webContents)) {
            DevToolsWindowAndroid.openDevToolsConsole(webContents);
            return true;
        }

        if (id == R.id.dev_tools_inspect
                && DevToolsWindowAndroid.isDevToolsAllowedFor(
                        this, currentTab.getProfile(), webContents)) {
            DevToolsWindowAndroid.openDevToolsInspect(webContents);
            return true;
        }

        return false;
    }

    private void updateToolbarAfterReloading(Tab currentTab) {
        ToolbarManager toolbarManager = getToolbarManager();
        WebContents currentWebContents = currentTab.getWebContents();
        if (toolbarManager != null
                && currentWebContents != null
                && currentWebContents.focusLocationBarByDefault()) {
            toolbarManager.revertLocationBarChanges();
        } else if (currentTab.getView() != null) {
            currentTab.getView().requestFocus();
        }
    }

    /**
     * Shows Help and Feedback and records the user action as well.
     *
     * @param url The URL of the tab the user is currently on.
     * @param recordAction The user action to record.
     * @param profile The current {@link Profile}.
     */
    public void startHelpAndFeedback(String url, String recordAction, Profile profile) {
        HelpAndFeedbackLauncherImpl.getForProfile(profile)
                .showHelpAndFeedbackForUrl(this, url, recordAction);
    }

    protected void startUmaSession() {
        mUmaActivityObserver.startUmaSession(getTabModelSelector(), getWindowAndroid());
    }

    /** Mark that the UMA session has ended. */
    protected void endUmaSession() {
        mUmaActivityObserver.endUmaSession();
    }

    public final void postDeferredStartupIfNeeded() {
        if (!mNativeInitialized) {
            // Native hasn't loaded yet.  Queue it up for later.
            mDeferredStartupQueued = true;
            return;
        }
        mDeferredStartupQueued = false;

        if (!mDeferredStartupPostedSupplier.get()) {
            mDeferredStartupPostedSupplier.set(true);
            onDeferredStartup();
        }
    }

    /** Returns a {@link NonNullObservableSupplier} for whether deferred startup has been posted. */
    protected NonNullObservableSupplier<Boolean> getDeferredStartupPostedSupplier() {
        return mDeferredStartupPostedSupplier;
    }

    @Override
    public void terminateIncognitoSession() {}

    @Override
    public void onAttachFragment(Fragment fragment) {
        if (mRootUiCoordinator == null) return;
        mRootUiCoordinator.onAttachFragment(fragment);
    }

    /**
     * Looks up the Chrome activity of the given web contents. This can be null. Should never be
     * cached, because web contents can change activities, e.g., when user selects "Open in Chrome"
     * menu item.
     *
     * @param webContents The web contents for which to lookup the Chrome activity.
     * @return Possibly null Chrome activity that should never be cached.
     * @deprecated Use {@link ActivityUtils#getActivityFromWebContents(WebContents)} instead.
     */
    @Deprecated
    public static @Nullable ChromeActivity fromWebContents(@Nullable WebContents webContents) {
        Activity activity = ActivityUtils.getActivityFromWebContents(webContents);
        if (!(activity instanceof ChromeActivity)) return null;

        return (ChromeActivity) activity;
    }

    private void setLowEndTheme() {
        if (ActivityUtils.getThemeId() == R.style.Theme_Chromium_WithWindowAnimation_LowEnd) {
            setTheme(R.style.Theme_Chromium_WithWindowAnimation_LowEnd);
        }
    }

    /** Records histograms related to display dimensions. */
    private void recordDisplayDimensions() {
        double screenSizeInches = mRootUiCoordinator.getPrimaryDisplaySizeInInches();
        // A sample value 10 times the screen size in inches will be used to support a granularity
        // of 0.2" (or 2 units of the recorded value) for devices ranging from 4" to 15" (inclusive)
        // in screen size. Two additional buckets will account for underflow and overflow screen
        // sizes.
        int sample = (int) (screenSizeInches * 10.0);
        RecordHistogram.recordLinearCountHistogram(
                "Android.DeviceSize.ScreenSizeInTensOfInches", sample, 40, 152, 58);
    }

    /**
     * Called when VR mode is entered using this activity. 2D UI components that steal focus or draw
     * over VR contents should be hidden in this call.
     */
    public void onEnterVr() {}

    /**
     * Called when VR mode using this activity is exited. Any state set for VR should be restored
     * in this call, including showing 2D UI that was hidden.
     */
    public void onExitVr() {}

    private void clearToolbarResourceCache() {
        View v = findViewById(R.id.control_container);
        try {
            ControlContainer controlContainer = (ControlContainer) v;
            if (controlContainer != null) {
                controlContainer.getToolbarResourceAdapter().dropCachedBitmap();
            }
        } catch (ClassCastException e) {
            // This is a workaround for crbug.com/40783191. Doing nothing here is better than
            // crashing. We assert, which will be stripped in builds that get shipped to users.
            Log.e(TAG, "crbug.com/40783191", e);
            assert false
                    : "View "
                            + v
                            + " inflated from layout ID #"
                            + v.getSourceLayoutResId()
                            + " was not a ControlContainer. "
                            + " If you can reproduce, post in crbug.com/40783191";
        }
    }

    /**
     * TODO(crbug.com/40613711): Revisit this as part of the broader discussion around
     * activity-specific UI customizations.
     *
     * @return Whether this Activity supports the App Menu.
     */
    public boolean supportsAppMenu() {
        // Derived classes that disable the toolbar should also have the Menu disabled without
        // having to explicitly disable the Menu as well.
        return getToolbarLayoutId() != ActivityUtils.NO_RESOURCE_ID;
    }

    public RootUiCoordinator getRootUiCoordinatorForTesting() {
        return mRootUiCoordinator;
    }

    public @Nullable ContextualSearchManager getContextualSearchManagerForTesting() {
        return mRootUiCoordinator.getContextualSearchManagerSupplier().get();
    }

    public ReadAloudController getReadAloudControllerForTesting() {
        return mRootUiCoordinator.getReadAloudControllerSupplier().asNonNull().get();
    }

    /**
     * Returns whether this activity window should apply the profile's Chrome browser theme to its
     * {@link WindowAndroid}'s {@code ColorProvider}.
     */
    protected boolean shouldApplyBrowserThemeToWindow() {
        return true;
    }

    /** Returns whether this activity is dedicated to an Incognito-branded window. */
    public boolean isIncognitoWindow() {
        return false;
    }

    @Override
    protected void recreateActivity() {
        if (isFinishing()) return;

        // Note: it's possible for this method to be called before TabReparentingController
        // is constructed.
        if (mTabReparentingControllerSupplier.get() != null) {
            doRecreateActivity();
            return;
        }

        super.recreateActivity();
    }

    @VisibleForTesting
    public TabletMode getTabletMode() {
        assert mConfig != null
                : "Can not determine the tablet mode when mConfig is not initialized";
        int smallestWidth = DisplayUtil.getCurrentSmallestScreenWidth(this);
        boolean isTablet = smallestWidth >= DeviceFormFactor.MINIMUM_TABLET_WIDTH_DP;
        boolean wasTablet =
                mConfig.smallestScreenWidthDp >= DeviceFormFactor.MINIMUM_TABLET_WIDTH_DP;
        boolean didChangeTabletMode = wasTablet != isTablet;
        if (didChangeTabletMode && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Log.i(TAG, "Current smallest screen width is: %d", smallestWidth);
        }
        return new TabletMode(isTablet, didChangeTabletMode);
    }

    /**
     * Recreates the activity, re-parenting tabs so they survive the recreation. Subclasses should
     * prefer this over {@link #recreate()} whenever a setting that is only applied at activity
     * creation changes (e.g. theme, bottom bar) and the tab reparenting controller is available.
     *
     * @return whether the activity is recreated.
     */
    protected boolean doRecreateActivity() {
        TabletMode tabletMode = getTabletMode();
        if (UiAndroidFeatureList.sConnectedDisplayDensityDebugLogs.isEnabled()) {
            Log.i(
                    TAG,
                    "doRecreateActivity: isFinishing=%b, state=%d, hasReparentingController=%b,"
                            + " tabReparentingPrepared=%b, tabletModeChanged=%b, configDensity=%d,"
                            + " resDensity=%d",
                    isFinishing(),
                    ApplicationStatus.getStateForActivity(this),
                    mTabReparentingControllerSupplier.get() != null,
                    mIsTabReparentingPrepared,
                    tabletMode.changed,
                    mConfig != null ? mConfig.densityDpi : -1,
                    getResources().getConfiguration().densityDpi);
        }
        if (!isFinishing()
                && mTabReparentingControllerSupplier.get() != null
                && !mIsTabReparentingPrepared) {
            // Must happen before tabs are detached, since detaching destroys tab-scoped views
            // (e.g. the side panel's ThinWebView), losing their focus.
            mRootUiCoordinator.prepareUiState();
            // Reuse an inherited token, so that tabs parked for an earlier recreation that this
            // activity has not adopted yet stay owned by this lineage.
            if (mRecreationToken == AsyncTabParams.NO_RECREATION_TOKEN) {
                mRecreationToken = TabReparentingController.newRecreationToken();
            }
            mTabReparentingControllerSupplier.get().prepareTabsForReparenting(mRecreationToken);
            mIsTabReparentingPrepared = true;
            mIsRecreatingForTabletModeChange = tabletMode.changed;
            // Store the OnPause timestamp before recreation to capture unfold latency metric
            // only if the activity is currently not in stopped state, to not capture the time
            // when system was suspended. Hence, unfolding instances where Chrome wasn't in
            // foreground are not captured in this metric.
            if (tabletMode.isTablet
                    && tabletMode.changed
                    && ApplicationStatus.getStateForActivity(this) != ActivityState.STOPPED) {
                super.setOnPauseBeforeFoldRecreateTimestampMs();
            }
            recreate();
            assert mShowContentRunnable != null;
            mHandler.removeCallbacks(mShowContentRunnable);
            return true;
        }
        return false;
    }

    /**
     * Recreates the activity if a configuration change requiring one (e.g. a density change while
     * the window moved between displays) arrived before native initialization, when tabs could not
     * be re-parented yet and {@link #mConfig} therefore still holds the inflation-time
     * configuration. Called at the end of {@link #finishNativeInitialization()}; waits for tab
     * state initialization and runs from a posted task so that tabs are never detached while
     * subclass native initialization or tab state observers are still on the stack.
     */
    private void maybeRecreateForDeferredConfigChange() {
        if (!ChromeFeatureList.sDensityChangeRecreationRaceFix.isEnabled()
                || !mHasDeferredConfigChange) {
            return;
        }
        TabModelUtils.runOnTabStateInitialized(
                getTabModelSelector(),
                unusedSelector ->
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> {
                                    if (!mHasDeferredConfigChange) return;
                                    mHasDeferredConfigChange = false;
                                    // An intermediate synchronous caller (e.g.
                                    // onNightModeStateChanged()) may have already prepared tab
                                    // reparenting while recreate() is still pending on the Looper
                                    // with isFinishing() == false.
                                    if (mConfig == null
                                            || mIsTabReparentingPrepared
                                            || isActivityFinishingOrDestroyed()) {
                                        return;
                                    }
                                    Configuration currentConfig = getResources().getConfiguration();
                                    boolean tabletModeChanged = getTabletMode().changed;
                                    if (tabletModeChanged
                                            || shouldRecreateForConfigChange(
                                                    mConfig, currentConfig)) {
                                        recreateForConfigChange(tabletModeChanged);
                                    } else {
                                        mConfig = new Configuration(currentConfig);
                                    }
                                }));
    }

    public void setTabReparentingControllerForTesting(TabReparentingController controller) {
        mTabReparentingControllerSupplier.set(controller);
    }

    /** Runs {@link #maybeRecreateForDeferredConfigChange()} for testing. */
    public void maybeRecreateForDeferredConfigChangeForTesting() {
        maybeRecreateForDeferredConfigChange();
    }

    /** Sets {@link #mShowContentRunnable} for testing. */
    public void setShowContentRunnableForTesting(Runnable runnable) {
        mShowContentRunnable = runnable;
    }

    /** Sets {@link #mBrowserShortcutManager} for testing. */
    public void setBrowserShortcutManagerForTesting(
            @Nullable BrowserShortcutManager browserShortcutManager) {
        mBrowserShortcutManager = browserShortcutManager;
    }

    public @Nullable BookmarkModel getBookmarkModelForTesting() {
        return mBookmarkModelSupplier.get();
    }

    public Configuration getSavedConfigurationForTesting() {
        return mConfig;
    }

    public boolean deferredStartupPostedForTesting() {
        return mDeferredStartupPostedSupplier.get();
    }

    public @Nullable DisplayAndroidObserver getDisplayAndroidObserverForTesting() {
        return mDisplayAndroidObserver;
    }

    public BackPressManager getBackPressManagerForTesting() {
        return mBackPressManager;
    }

    public boolean recreatingForTabletModeChangeForTesting() {
        return mIsRecreatingForTabletModeChange;
    }

    public SettableMonotonicObservableSupplier<EdgeToEdgeController>
            getEdgeToEdgeControllerSupplierForTesting() {
        return mEdgeToEdgeControllerSupplier;
    }

    /** Returns a {@link CompositorViewHolder} instance for testing. */
    public @Nullable CompositorViewHolder getCompositorViewHolderForTesting() {
        return mCompositorViewHolderSupplier.get();
    }

    private void doReadCurrentTabAloud(Tab currentTab) {
        ReadAloudController readAloudController =
                mRootUiCoordinator.getReadAloudControllerSupplier().get();
        if (readAloudController != null) {
            readAloudController.playTab(currentTab, ReadAloudController.Entrypoint.OVERFLOW_MENU);
        }
    }

    private void doOpenInApp(Tab currentTab) {
        var info = OpenInAppDelegate.from(currentTab).getCurrentOpenInAppInfo();
        if (info != null) {
            info.action.run();
        }

        RecordHistogram.recordBooleanHistogram(
                "Android.OpenInApp.Clicked.AppMenuItem", info != null);

        var chipManager = mRootUiCoordinator.getOmniboxChipManager();
        boolean chipVisible = chipManager != null && chipManager.isChipVisible();
        RecordHistogram.recordBooleanHistogram(
                "Android.OpenInApp.Clicked.AppMenuItem.ChipVisible", chipVisible);
    }

    /**
     * Preserve whether the current screen is tablet size; and whether the tablet mode has changed.
     */
    @VisibleForTesting
    public static class TabletMode {
        public boolean isTablet;
        public boolean changed;

        TabletMode(boolean isTablet, boolean changed) {
            this.isTablet = isTablet;
            this.changed = changed;
        }
    }

    @Override
    protected int getAutomotiveToolbarImplementation() {
        return AutomotiveToolbarImplementation.WITH_TOOLBAR_VIEW;
    }

    @Override
    public boolean shouldAllocateChildConnection() {
        if (getProfileProviderSupplier().get() == null) return true;

        // If a spare Tab exists, a child connection has already been allocated that will be
        // used by the next created tab.
        Profile profile = getOriginalProfile();
        return !WarmupManager.getInstance().hasSpareTab(profile, /* targetsNetwork= */ false);
    }

    // === START of ThemeResourceProvider functionality ===

    private void initializeThemeResourceWrapper() {
        if (!ChromeFeatures.AndroidThemeResourceProvider.isEnabled()) {
            return;
        }

        // TODO(crbug.com/450746738): Remove this try/catch once the bug is fixed.
        try {
            if (getActivityType() != ActivityType.TABBED) {
                return;
            }
        } catch (NullPointerException e) {
            Log.e(TAG, "initializeThemeResourceWrapper throws NPE.", e);
            return;
        }

        int resourceId =
                ChromeFeatures.AndroidThemeResourceProviderForceLight.getValue()
                        ? R.style.ThemeOverlay_BrowserUI_ForcedLightForTesting
                        : R.style.ThemeOverlay_BrowserUI_TabbedMode_Incognito;
        mThemeResourceProvider =
                new TabStateThemeResourceProvider(
                        this, resourceId, mActivityTabProvider, mLayoutManagerSupplier);
    }

    @Override
    public Resources getResources() {
        if (mThemeResourceProvider != null && !mThemeResourceProvider.isBusy()) {
            return mThemeResourceProvider.getResources();
        }
        return super.getResources();
    }

    @Override
    public Theme getTheme() {
        if (mThemeResourceProvider != null && !mThemeResourceProvider.isBusy()) {
            return mThemeResourceProvider.getTheme();
        }
        return super.getTheme();
    }

    @Override
    public AssetManager getAssets() {
        if (mThemeResourceProvider != null && !mThemeResourceProvider.isBusy()) {
            return mThemeResourceProvider.getAssets();
        }
        return super.getAssets();
    }

    @Override
    public Object getSystemService(String name) {
        if (mThemeResourceProvider != null && !mThemeResourceProvider.isBusy()) {
            return mThemeResourceProvider.getSystemService(name);
        }
        return super.getSystemService(name);
    }

    @Override
    public boolean hasThemeResourceWrapper() {
        return mThemeResourceProvider != null;
    }

    @Override
    public void attachThemeObserver(ThemeResourceWrapper.ThemeObserver observer) {
        if (mThemeResourceProvider != null) {
            mThemeResourceProvider.addObserver(observer);
        }
    }

    @Override
    public void detachThemeObserver(ThemeResourceWrapper.ThemeObserver observer) {
        if (mThemeResourceProvider != null) {
            mThemeResourceProvider.removeObserver(observer);
        }
    }

    public @Nullable TabStateThemeResourceProvider getThemeResourceProviderForTesting() {
        return mThemeResourceProvider;
    }

    public void setThemeResourceProviderForTesting(TabStateThemeResourceProvider instance) {
        mThemeResourceProvider = instance;
    }

    // === END of ThemeResourceProvider functionality ===
}
