// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_DARK;
import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_LIGHT;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant.PRICE_INSIGHTS;
import static org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant.PRICE_TRACKING;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Browser;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.LaunchIntentDispatcher;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchController;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchControllerFactory;
import org.chromium.chrome.browser.auxiliary_search.AuxiliarySearchMetrics;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.apptabs.ui.CustomTabAppTabsActivity;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.features.desktop_popup_header.PopupBoundsAdjuster;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabHistoryIphController;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbar;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.HistoryFeatures;
import org.chromium.chrome.browser.history.HistoryManagerUtils;
import org.chromium.chrome.browser.history.HistoryTabHelper;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.merchant_viewer.PageInfoStoreInfoController.StoreInfoActionHandler;
import org.chromium.chrome.browser.night_mode.NightModeStateProvider;
import org.chromium.chrome.browser.page_info.ChromePageInfo;
import org.chromium.chrome.browser.page_info.ChromePageInfoHighlight;
import org.chromium.chrome.browser.page_load_metrics.PageLoadMetrics;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TrustedCdn;
import org.chromium.chrome.browser.toolbar.extensions.ExtensionsToolbarCoordinator;
import org.chromium.chrome.browser.ui.google_bottom_bar.GoogleBottomBarCoordinator;
import org.chromium.chrome.browser.ui.web_app_header.WebAppHeaderUtils;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.page_info.PageInfoController.OpenedFromSource;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.util.ColorUtils;

/** The activity for custom tabs. It will be launched on top of a client's task. */
@NullMarked
public class CustomTabActivity extends BaseCustomTabActivity {
    private static final String TAG = "CustomTab";
    private @Nullable SessionHolder mSession;
    private boolean mIsTabSwitcherOpen;

    private final CustomTabsConnection mConnection = CustomTabsConnection.getInstance();

    private CustomTabsOpenTimeRecorder mOpenTimeRecorder;

    private static final boolean sBlockTouchesDuringEnterAnimation =
            ChromeFeatureList.sCctBlockTouchesDuringEnterAnimation.isEnabled();
    private boolean mIsEnterAnimationCompleted;
    private @Nullable AuxiliarySearchController mAuxiliarySearchController;
    private @Nullable PopupBoundsAdjuster mPopupBoundsAdjuster;
    private CustomTabActivityTimeoutHandler mTimeoutHandler;
    private static @Nullable Runnable sOnFinishCallbackForTesting;
    private final CustomTabActivityTabProvider.Observer mTabChangeObserver =
            new CustomTabActivityTabProvider.Observer() {
                @Override
                public void onInitialTabCreated(Tab tab, int mode) {
                    onTabInitOrSwapped(tab);
                }

                @Override
                public void onTabSwapped(Tab tab) {
                    onTabInitOrSwapped(tab);
                }

                @Override
                public void onAllTabsClosed() {
                    resetPostMessageHandlersForCurrentSession();
                }
            };

    private void onTabInitOrSwapped(@Nullable Tab tab) {
        resetPostMessageHandlersForCurrentSession();
        if (tab != null) maybeCreateHistoryTabHelper(tab);
    }

    private void maybeCreateHistoryTabHelper(Tab tab) {
        var intentDataProvider = assumeNonNull(getIntentDataProvider());
        if (!HistoryFeatures.isAppSpecificHistoryEnabled() || intentDataProvider.isAuthTab()) {
            return;
        }
        String appId = intentDataProvider.getClientPackageNameIdentitySharing();
        if (appId != null) {
            var webContents = assertNonNull(tab.getWebContents());
            HistoryTabHelper.from(tab).setAppId(appId, webContents);
        }
    }

    @Override
    protected @Nullable Drawable getBackgroundDrawable() {
        var intentDataProvider = assumeNonNull(getIntentDataProvider());
        int initialBackgroundColor =
                intentDataProvider.getColorProvider().getInitialBackgroundColor();
        if (intentDataProvider.isTrustedIntent() && initialBackgroundColor != Color.TRANSPARENT) {
            return new ColorDrawable(initialBackgroundColor);
        } else {
            return super.getBackgroundDrawable();
        }
    }

    @Override
    protected void changeBackgroundColorForResizing() {
        if (!getBaseCustomTabRootUiCoordinator().changeBackgroundColorForResizing()) {
            super.changeBackgroundColorForResizing();
        }
    }

    /**
     * Opts a network-bound Custom Tab out of the Android 15+ Activity Security Model check for
     * activity starts from below, so that the app that opened it (e.g. CaptivePortalLogin) can show
     * its own activities above the tab.
     *
     * <p>The opt-out is not limited to the opener: any activity below this one in the same task can
     * start activities above it. This relies on the callers that can set a target network (holders
     * of MAINLINE_NETWORK_STACK or NETWORK_SETTINGS, see {@link
     * CustomTabsConnection#extractTargetNetwork}) only opening network-bound Custom Tabs in trusted
     * tasks.
     */
    @VisibleForTesting
    static void maybeAllowCrossUidActivitySwitchFromBelow(
            Activity activity, BrowserServicesIntentDataProvider provider) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.VANILLA_ICE_CREAM) return;
        if (!provider.hasTargetNetwork()) return;
        activity.setAllowCrossUidActivitySwitchFromBelow(true);
    }

    @Override
    public void performPreInflationStartup() {
        super.performPreInflationStartup();
        var savedInstanceState = getSavedInstanceState();
        var intentDataProvider = assertNonNull(getIntentDataProvider());
        maybeAllowCrossUidActivitySwitchFromBelow(this, intentDataProvider);
        mTimeoutHandler =
                new CustomTabActivityTimeoutHandler(this, this::finish, intentDataProvider);

        // If the activity is being recreated, #onEnterAnimationComplete() doesn't get called.
        // So, we need to manually set mIsEnterAnimationCompleted to true. See crbug.com/399194973.
        if (sBlockTouchesDuringEnterAnimation) {
            if (savedInstanceState != null) {
                mIsEnterAnimationCompleted = true;
            }
        }
        mOpenTimeRecorder =
                new CustomTabsOpenTimeRecorder(
                        getLifecycleDispatcher(),
                        getCustomTabActivityNavigationController(),
                        this::isFinishing,
                        intentDataProvider);
        getCustomTabActivityTabProvider().addObserver(mTabChangeObserver);
        // We might have missed an onInitialTabCreated event.
        onTabInitOrSwapped(getCustomTabActivityTabProvider().getTab());

        mSession = intentDataProvider.getSession();

        updateNavigationBarColor();

        mTimeoutHandler.restoreInstanceState(savedInstanceState);
    }

    @Override
    public void performPostInflationStartup() {
        super.performPostInflationStartup();

        mRootUiCoordinator.getStatusBarColorController().updateStatusBarColor();

        var intentDataProvider = assumeNonNull(getIntentDataProvider());
        int initialBackgroundColor =
                intentDataProvider.getColorProvider().getInitialBackgroundColor();
        if (intentDataProvider.isTrustedIntent()
                && initialBackgroundColor != Color.TRANSPARENT
                && !intentDataProvider.hasTranslucentBackgroundColor()) {
            CompositorViewHolder compositorViewHolder = getCompositorViewHolderSupplier().get();
            if (compositorViewHolder != null) {
                compositorViewHolder
                        .getCompositorView()
                        .updateTempBackgroundColor(initialBackgroundColor);
            }
        }
        int toolbarColor = intentDataProvider.getColorProvider().getToolbarColor();
        // Not setting the task title and icon or setting them to null (pre-Android T) will preserve
        // the client app's title and icon.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            var taskDescription =
                    new ActivityManager.TaskDescription.Builder()
                            .setPrimaryColor(toolbarColor)
                            .setStatusBarColor(toolbarColor)
                            .build();
            setTaskDescription(taskDescription);
        } else {
            setTaskDescription(new ActivityManager.TaskDescription(null, null, toolbarColor));
        }

        GoogleBottomBarCoordinator googleBottomBarCoordinator =
                getBaseCustomTabRootUiCoordinator().getGoogleBottomBarCoordinator();

        if (googleBottomBarCoordinator != null) {
            View googleBottomBarView = googleBottomBarCoordinator.createGoogleBottomBarView();
            CustomTabBottomBarDelegate delegate = getCustomTabBottomBarDelegate();
            delegate.setBottomBarHeight(googleBottomBarCoordinator.getBottomBarHeightInPx());
            delegate.setKeepContentView(true);
            delegate.setBottomBarContentView(googleBottomBarView);
            delegate.setCustomButtonsUpdater(googleBottomBarCoordinator::updateBottomBarButton);
        }

        getCustomTabBottomBarDelegate().showBottomBarIfNecessary();
        // Only enter the transparency-while-loading path when the intent actually carries
        // EXTRA_TRANSLUCENT_BACKGROUND. Subclasses of BrowserServicesIntentDataProvider that
        // do not override getTranslucentBackgroundColor() inherit the base implementation
        // that always returns 0, which would otherwise spuriously trigger the !=defBg
        // branch and leave the compositor view hidden indefinitely for navigations that
        // never emit FCP.
        int bg = intentDataProvider.getTranslucentBackgroundColor(this);
        if (intentDataProvider.hasTranslucentBackgroundColor()
                && bg != SemanticColorUtils.getDefaultBgColor(this)) {
            getWindow().setBackgroundDrawable(new ColorDrawable(bg));
            if (getSavedInstanceState() == null) {
                setContentVisibility(false);
                PageLoadMetrics.addObserver(
                        new PageLoadMetrics.Observer() {
                            @Override
                            public void onFirstContentfulPaint(
                                    WebContents webContents,
                                    long navigationId,
                                    long navigationStartMicros,
                                    long firstContentfulPaintMs) {
                                setContentVisibility(true);
                                PageLoadMetrics.removeObserver(this);
                            }
                        },
                        true);
            }
        }
    }

    private void setContentVisibility(boolean visible) {
        findViewById(R.id.compositor_view_holder)
                .setVisibility(visible ? View.VISIBLE : View.INVISIBLE);
    }

    @Override
    public void finishNativeInitialization() {
        if (getSavedInstanceState() == null) {
            mConnection.showSignInToastIfNecessary(
                    assumeNonNull(getIntentDataProvider()),
                    SupplierUtils.asNonNull(getProfileProviderSupplier()));
        }

        var windowAndroid = assertNonNull(getWindowAndroid());
        new CustomTabTrustedCdnPublisherUrlVisibility(
                windowAndroid,
                getLifecycleDispatcher(),
                () -> {
                    if (ChromeFeatureList.isEnabled(
                            ChromeFeatureList.CCT_EXTEND_TRUSTED_CDN_PUBLISHER)) {
                        return mConnection.isTrustedCdnPublisherUrlPackage(
                                assumeNonNull(getIntentDataProvider()).getClientPackageName());
                    }
                    String urlPackage = mConnection.getTrustedCdnPublisherUrlPackage();
                    return urlPackage != null
                            && urlPackage.equals(
                                    mConnection.getClientPackageNameForSession(mSession));
                });
        super.finishNativeInitialization();

        adjustWindowBounds(windowAndroid);
    }

    private void adjustWindowBounds(WindowAndroid windowAndroid) {
        // Window bounds adjustments are called here because we probe WebContents' width and height
        // from the native object.
        // The condition including {@link #getSavedInstanceState} should be false iff the Activity
        // has been recreated. If the Activity has been recreated, we should ignore the window
        // features requested in the Intent as they should apply only for the initial launch of the
        // Activity.
        var intentDataProvider = assumeNonNull(getIntentDataProvider());
        if (intentDataProvider.getUiType() != CustomTabsUiType.POPUP
                || getSavedInstanceState() != null) {
            return;
        }
        WindowFeatures requestedWindowFeatures = intentDataProvider.getRequestedWindowFeatures();
        Tab popupTab = getActivityTabProvider().get();
        DesktopWindowStateManager desktopWindowStateManager =
                mRootUiCoordinator.getDesktopWindowStateManager();
        View popupRootView = findViewById(R.id.desktop_popup_root_view);
        if (requestedWindowFeatures == null
                || popupTab == null
                || desktopWindowStateManager == null
                || popupRootView == null) {
            return;
        }
        mPopupBoundsAdjuster =
                new PopupBoundsAdjuster(
                        windowAndroid,
                        TabWindowManagerSingleton.getInstance(),
                        desktopWindowStateManager);
        mPopupBoundsAdjuster.adjust(popupRootView, requestedWindowFeatures, popupTab);
    }

    @Override
    protected void handleFinishAndClose(@FinishReason int reason, boolean warmupOnFinish) {
        if (mOpenTimeRecorder != null) mOpenTimeRecorder.updateCloseCause();
        super.handleFinishAndClose(reason, warmupOnFinish);
    }

    @Override
    protected void onDeferredStartup() {
        super.onDeferredStartup();

        if (isActivityFinishingOrDestroyed()) return;

        if (ChromeFeatureList.sAndroidAppIntegrationMultiDataSource.isEnabled()) {
            // TODO(https://crbug.com/397457989): Removes this log once the feature is launched.
            Log.i(TAG, "To create AuxiliarySearchController on deferred startup.");
            var windowAndroid = assertNonNull(getWindowAndroid());
            var profile = assertNonNull(mTabModelProfileSupplier.get());
            AuxiliarySearchControllerFactory.getInstance()
                    .setIsTablet(DeviceFormFactor.isWindowOnTablet(windowAndroid));
            mAuxiliarySearchController =
                    AuxiliarySearchControllerFactory.getInstance()
                            .createAuxiliarySearchController(
                                    CustomTabActivity.this,
                                    profile,
                                    null,
                                    AuxiliarySearchController.AuxiliarySearchHostType.CUSTOM_TAB);
            if (mAuxiliarySearchController != null) {
                AuxiliarySearchMetrics.recordTimeToCreateControllerInCustomTab(
                        TimeUtils.elapsedRealtimeMillis() - getOnCreateTimestampMs());
            }
        }
    }

    @Override
    public void onStart() {
        super.onStart();
        if (mTimeoutHandler != null) mTimeoutHandler.onStart();
    }

    @Override
    public void onResume() {
        if (mTimeoutHandler != null) mTimeoutHandler.onResume(this);
        super.onResume();
    }

    @Override
    public void onPause() {
        super.onPause();

        if (mAuxiliarySearchController != null) {
            Tab tab = getCustomTabActivityTabProvider().getTab();
            if (tab != null) {
                mAuxiliarySearchController.donateCustomTabs(tab.getUrl(), tab.getTimestampMillis());
            }
        }
    }

    @Override
    public void onSaveInstanceState(Bundle outState) {
        if (mTimeoutHandler != null) mTimeoutHandler.onSaveInstanceState(outState);
        super.onSaveInstanceState(outState);
    }

    @Override
    public void onStop() {
        super.onStop();
        if (mTimeoutHandler != null) mTimeoutHandler.onStop(this);
    }

    @Override
    protected void onDestroyInternal() {
        mAuxiliarySearchController = null;
        if (mPopupBoundsAdjuster != null) {
            mPopupBoundsAdjuster.destroy();
            mPopupBoundsAdjuster = null;
        }
        if (mTimeoutHandler != null) mTimeoutHandler.onDestroy(this);
        super.onDestroyInternal();
    }

    @Override
    protected void onUserLeaveHint() {
        if (mOpenTimeRecorder != null) mOpenTimeRecorder.onUserLeaveHint();
        super.onUserLeaveHint();
    }

    private void resetPostMessageHandlersForCurrentSession() {
        Tab tab = getCustomTabActivityTabProvider().getTab();
        WebContents webContents = tab == null ? null : tab.getWebContents();
        mConnection.resetPostMessageHandlerForSession(
                assumeNonNull(getIntentDataProvider()).getSession(), webContents);
    }

    @Override
    public String getPackageName() {
        if (mShouldOverridePackage
                && getIntentDataProvider()
                        instanceof CustomTabIntentDataProvider intentDataProvider) {
            return assertNonNull(
                    intentDataProvider.getInsecureClientPackageNameForOnFinishAnimation());
        }
        return super.getPackageName();
    }

    @Override
    public boolean onOptionsItemSelected(
            int itemId, @Nullable Bundle menuItemData, @Nullable MotionEventInfo triggeringMotion) {
        int menuIndex =
                CustomTabAppMenuPropertiesDelegate.getIndexOfMenuItemFromBundle(menuItemData);
        if (menuIndex >= 0) {
            var tab = assumeNonNull(getActivityTab());
            ((CustomTabIntentDataProvider) assumeNonNull(getIntentDataProvider()))
                    .clickMenuItemWithUrlAndTitle(
                            this, menuIndex, tab.getUrl().getSpec(), tab.getTitle());
            RecordUserAction.record("CustomTabsMenuCustomMenuItem");
            return true;
        }

        return super.onOptionsItemSelected(itemId, menuItemData, triggeringMotion);
    }

    @Override
    public boolean onMenuOrKeyboardAction(
            int id,
            boolean fromMenu,
            @Nullable Bundle menuItemData,
            @Nullable MotionEventInfo triggeringMotion) {
        if (id == R.id.bookmark_this_page_id) {
            var bookmarker = assumeNonNull(mTabBookmarkerSupplier.get());
            var tab = assertNonNull(getActivityTab());
            bookmarker.addOrEditBookmark(tab, /* anchorView= */ null);
            RecordUserAction.record("MobileMenuAddToBookmarks");
            return true;
        } else if (id == R.id.open_in_browser_id) {
            // Need to get tab before calling openCurrentUrlInBrowser or else it will be null.
            Tab tab = getCustomTabActivityTabProvider().getTab();
            if (tab != null) {
                RecordUserAction.record("CustomTabsMenuOpenInChrome");
                // Need to notify *before* opening in browser, to ensure engagement signal will be
                // fired correctly.
                mConnection.notifyOpenInBrowser(mSession, tab);
                getCustomTabActivityNavigationController().openCurrentUrlInBrowser();
            }
            return true;
        } else if (id == R.id.info_menu_id) {
            Tab tab = getTabModelSelector().getCurrentTab();
            if (tab == null) return false;
            String publisher = TrustedCdn.getContentPublisher(tab);
            ChromePageInfo pageInfo =
                    new ChromePageInfo(
                            getModalDialogManagerSupplier(),
                            publisher,
                            OpenedFromSource.MENU,
                            SupplierUtils.upcast(
                                    mRootUiCoordinator.getMerchantTrustSignalsCoordinatorSupplier(),
                                    StoreInfoActionHandler.class),
                            mRootUiCoordinator.getEphemeralTabCoordinatorSupplier(),
                            getTabCreator(getCurrentTabModel().isIncognito()));
            var intentDataProvider = assumeNonNull(getIntentDataProvider());
            boolean isTWA = intentDataProvider.isTrustedWebActivity();
            if (isTWA) {
                String packageName = intentDataProvider.getClientPackageName();
                pageInfo.show(tab, ChromePageInfoHighlight.noHighlight(), packageName);
                return true;
            }
            pageInfo.show(tab, ChromePageInfoHighlight.noHighlight());
            return true;
        } else if (id == R.id.extensions_menu_menu_id) {
            var intentDataProvider = assertNonNull(getIntentDataProvider());
            if (WebAppHeaderUtils.isWebAppHeaderEnabled(intentDataProvider)) {
                ExtensionsToolbarCoordinator coordinator =
                        assumeNonNull(
                                assumeNonNull(
                                                getBaseCustomTabRootUiCoordinator()
                                                        .getWebAppHeaderLayoutCoordinator())
                                        .getExtensionsToolbarCoordinator());
                coordinator.showExtensionsMenu();
                RecordUserAction.record("MobileMenuExtensionsMenu");
                return true;
            }
        } else if (id == R.id.extensions_webstore_menu_id) {
            Intent intent =
                    new Intent(Intent.ACTION_VIEW, Uri.parse(UrlConstants.CHROME_WEBSTORE_URL));
            intent.setClass(this, ChromeLauncherActivity.class);
            intent.putExtra(Browser.EXTRA_APPLICATION_ID, getPackageName());
            intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
            IntentUtils.addTrustedIntentExtras(intent);
            startActivity(intent);
            RecordUserAction.record("MobileMenuChromeWebstore");
            return true;
        } else if (id == R.id.manage_extensions_menu_id) {
            Intent intent =
                    new Intent(Intent.ACTION_VIEW, Uri.parse(UrlConstants.CHROME_EXTENSIONS_URL));
            intent.setClass(this, ChromeLauncherActivity.class);
            intent.putExtra(Browser.EXTRA_APPLICATION_ID, getPackageName());
            intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
            IntentUtils.addTrustedIntentExtras(intent);
            startActivity(intent);
            RecordUserAction.record("MobileMenuManageExtensions");
            var profile = assertNonNull(getTabModelSelector().getCurrentModel().getProfile());
            TrackerFactory.getTrackerForProfile(profile)
                    .notifyEvent(EventConstants.EXTENSIONS_ROW_IN_APP_MENU_CLICKED);
            return true;
        } else if (id == R.id.price_insights_menu_id) {
            getBaseCustomTabRootUiCoordinator().runPriceInsightsAction();
            RecordUserAction.record("CustomTabsMenuPriceInsights");
            CustomTabToolbar toolbar = findViewById(R.id.toolbar);
            toolbar.maybeRecordHistogramForAdaptiveToolbarButtonFallbackUi(PRICE_INSIGHTS);
            return true;
        } else if (id == R.id.enable_price_tracking_menu_id) {
            CustomTabToolbar toolbar = findViewById(R.id.toolbar);
            toolbar.maybeRecordHistogramForAdaptiveToolbarButtonFallbackUi(PRICE_TRACKING);
            // Let the flow proceed to superclass for processing the action.
        } else if (id == R.id.open_history_menu_id) {
            // The menu is visible only when the app-specific history is enabled. Assert that.
            assert HistoryFeatures.isAppSpecificHistoryEnabled();
            var profile = assertNonNull(getTabModelSelector().getCurrentModel().getProfile());
            var clientPackageName =
                    assertNonNull(
                            assumeNonNull(getIntentDataProvider())
                                    .getClientPackageNameIdentitySharing());
            HistoryManagerUtils.showAppSpecificHistoryManager(this, profile, clientPackageName);

            CustomTabHistoryIphController historyIph =
                    getBaseCustomTabRootUiCoordinator().getHistoryIphController();
            if (historyIph != null) {
                historyIph.notifyUserEngaged();
            }
            return true;
        } else if (id == R.id.custom_tabs_tab_switcher_menu_id) {
            Tab tab = getCustomTabActivityTabProvider().getTab();
            if (tab != null) {
                RecordUserAction.record("CustomTabsMenuTabSwitcher");
                openTabSwitcher();
            }
            return true;
        }
        return super.onMenuOrKeyboardAction(id, fromMenu, menuItemData, triggeringMotion);
    }

    @Override
    protected void openTabSwitcher() {
        // The orchestrator only exists when Tabbed Custom Tabs is enabled.
        CustomTabAppTabModelOrchestrator orchestrator = getAppTabModelOrchestrator();
        WindowAndroid windowAndroid = getWindowAndroid();
        if (mIsTabSwitcherOpen
                || isFinishing()
                || isDestroyed()
                || windowAndroid == null
                || orchestrator == null
                || !areTabModelsInitialized()
                || !getTabModelSelector().isTabStateInitialized()) {
            return;
        }
        Tab currentTab = getActivityTab();
        @TabId int currentTabId = Tab.INVALID_TAB_ID;
        if (currentTab != null
                && !currentTab.isClosing()
                && !currentTab.isDestroyed()
                && !AppTabsPlaceholder.is(currentTab)) {
            currentTabId = currentTab.getId();
            // Refresh the current tab's thumbnail so its card in the switcher is up to date.
            // TODO(crbug.com/590128796): The switcher's own TabContentManager doesn't wait for
            // this capture, so the card can be blank or stale on the first open.
            getTabContentManager().cacheTabThumbnail(currentTab, /* deferUntilNextFrame= */ false);
        }
        Intent intent =
                CustomTabAppTabsActivity.createIntent(
                        this,
                        assertNonNull(getTabModelSelector().getModel(false).getProfile()),
                        orchestrator.getClientPackageName(),
                        orchestrator.getAccountId(),
                        currentTabId,
                        // TODO(crbug.com/586467407): Use the client app's theme once it passes one.
                        getNightModeStateProvider().isInNightMode());
        // TODO(crbug.com/586467407): The result callback is kept in memory only, so a pick is
        // dropped if this activity is recreated while the switcher is open.
        mIsTabSwitcherOpen =
                windowAndroid.showIntent(intent, this::onTabSwitcherResult, /* errorId= */ null);
    }

    private void onTabSwitcherResult(int resultCode, @Nullable Intent data) {
        mIsTabSwitcherOpen = false;
        CustomTabAppTabModelOrchestrator orchestrator = getAppTabModelOrchestrator();
        if (orchestrator == null) return;
        @TabId int tabId = CustomTabAppTabsActivity.getSelectedTabId(resultCode, data);
        if (!orchestrator.switchToTab(this, tabId)) {
            // Free the closed-tab state loaded for the switcher.
            orchestrator.clearPersistedTabsCache();
        }
    }

    public boolean canDeliverTouchInput() {
        // We should block touches while the enter animation is still running. An enter animation
        // that makes the Activity "appear" transparent for a long time may lead users to touch
        // elements on the webpage that's loaded within a currently invisible CCT.
        if (sBlockTouchesDuringEnterAnimation && !mIsEnterAnimationCompleted) {
            return false;
        }
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        if (!canDeliverTouchInput()) {
            return true;
        }
        // The overlay/tapjacking guard lives in BaseCustomTabActivity so the whole family
        // (including PWA/WebAPK windows) shares it. See crbug.com/40063907.
        return super.dispatchTouchEvent(ev);
    }

    @Override
    public void finish() {
        if (sOnFinishCallbackForTesting != null) sOnFinishCallbackForTesting.run();

        super.finish();
    }

    /**
     * Show the web page with CustomTabActivity, without any navigation control. Used in showing the
     * terms of services page or help pages for Chrome.
     *
     * @param context The current activity context.
     * @param url The url of the web page.
     */
    public static void showInfoPage(Context context, String url) {
        context.startActivity(createInfoPageIntent(context, url));
    }

    /**
     * Like {@link #showInfoPage(Context, String)}, but loads the page with {@code pageTransition}
     * instead of the transition Custom Tabs use by default, which marks the load {@link
     * PageTransition#FROM_API}, as if another app chose the URL.
     *
     * @param context The current activity context.
     * @param url The url of the web page.
     * @param pageTransition The transition to load the page with.
     */
    public static void showInfoPage(
            Context context, String url, @PageTransition int pageTransition) {
        Intent intent = createInfoPageIntent(context, url);
        intent.putExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, pageTransition);
        context.startActivity(intent);
    }

    /** Creates the Intent that {@link #showInfoPage(Context, String)} starts. */
    private static Intent createInfoPageIntent(Context context, String url) {
        // TODO(xingliu): The title text will be the html document title, figure out if we want to
        // use Chrome strings here as EmbedContentViewActivity does.
        CustomTabsIntent customTabIntent =
                new CustomTabsIntent.Builder()
                        .setShowTitle(true)
                        .setColorScheme(
                                ColorUtils.inNightMode(context)
                                        ? COLOR_SCHEME_DARK
                                        : COLOR_SCHEME_LIGHT)
                        .build();
        customTabIntent.intent.setData(Uri.parse(url));

        Intent intent =
                LaunchIntentDispatcher.createCustomTabActivityIntent(
                        context, customTabIntent.intent);
        intent.setPackage(context.getPackageName());
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.INFO_PAGE);
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        if (!(context instanceof Activity)) intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.addTrustedIntentExtras(intent);

        return intent;
    }

    @Override
    protected boolean requiresFirstRunToBeCompleted(Intent intent) {
        // Custom Tabs can be used to open Chrome help pages before the ToS has been accepted.
        // Checked in #onCreateInternal (before IntentDataProvider exists; recreated launches have
        // a stripped |intent| and must read saved state) and #onStart (after IntentDataProvider is
        // built and savedInstanceState may have been cleared).
        boolean isTrustedInfoPage;
        var dataProvider = getIntentDataProvider();
        var savedHolder = dataProvider == null ? getSavedDataHolder() : null;
        if (dataProvider != null) {
            isTrustedInfoPage = dataProvider.isTrustedIntent() && dataProvider.isInfoPage();
        } else if (savedHolder != null) {
            isTrustedInfoPage =
                    savedHolder.mIsTrustedIntent
                            && savedHolder.mUiType == CustomTabsUiType.INFO_PAGE;
        } else {
            isTrustedInfoPage =
                    CustomTabIntentDataProvider.isTrustedCustomTab(intent, mSession)
                            && IntentUtils.safeGetIntExtra(
                                            intent,
                                            CustomTabIntentDataProvider.EXTRA_UI_TYPE,
                                            CustomTabsUiType.DEFAULT)
                                    == CustomTabsUiType.INFO_PAGE;
        }
        return isTrustedInfoPage ? false : super.requiresFirstRunToBeCompleted(intent);
    }

    @Override
    protected LaunchCauseMetrics createLaunchCauseMetrics() {
        return new CustomTabLaunchCauseMetrics(this);
    }

    public NightModeStateProvider getNightModeStateProviderForTesting() {
        return super.getNightModeStateProvider();
    }

    @Override
    protected void setDefaultTaskDescription() {
        // getIntentDataProvider() is not ready when the super calls this method. So, we skip
        // setting the task description here, and do it in #performPostInflationStartup();
    }

    @Override
    public void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        super.onActivityResult(requestCode, resultCode, data);

        if (resultCode != Activity.RESULT_OK) return;

        if (HistoryFeatures.isAppSpecificHistoryEnabled()
                && requestCode == HistoryManagerUtils.HISTORY_REQUEST_CODE) {
            assert data != null;
            LoadUrlParams params =
                    new LoadUrlParams(
                            assumeNonNull(data.getData()).toString(),
                            IntentHandler.getTransitionTypeFromIntent(data, PageTransition.LINK));
            assumeNonNull(getCustomTabActivityTabProvider().getTab()).loadUrl(params);
        }
    }

    @Override
    public void onEnterAnimationComplete() {
        super.onEnterAnimationComplete();

        mIsEnterAnimationCompleted = true;
    }

    public static void setOnFinishCallbackForTesting(Runnable callback) {
        sOnFinishCallbackForTesting = callback;
        ResettersForTesting.register(() -> sOnFinishCallbackForTesting = null);
    }

    /**
     * Called by InterceptNavigationDelegateImpl when a navigation is intercepted to launch an
     * external intent.
     */
    public void setIntentLaunchedByNavigation() {
        if (mTimeoutHandler != null) mTimeoutHandler.setLaunchingExternalActivity(true);
    }
}
