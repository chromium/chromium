// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.native_page;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isBookmarksPageOverrideEnabled;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isHistoryPageOverrideEnabled;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isIncognitoBookmarksPageOverrideEnabled;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isIncognitoNtpOverrideEnabled;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isNtpOverrideEnabled;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isWebUiNtpOverrideEnabled;

import android.app.Activity;
import android.content.Context;
import android.text.TextUtils;
import android.util.Pair;
import android.view.View;

import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.FragmentActivity;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.download.home.DownloadPage;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkPage;
import org.chromium.chrome.browser.bricks.BricksPage;
import org.chromium.chrome.browser.browser_controls.BrowserControlsMarginAdapter;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.download.DownloadController;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.history.CriticalActionLinkoutLauncherImpl;
import org.chromium.chrome.browser.history.HistoryManagerUtils;
import org.chromium.chrome.browser.history.HistoryPage;
import org.chromium.chrome.browser.history.HistoryUrlOpenerImpl;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.management.ManagementPage;
import org.chromium.chrome.browser.metrics.StartupMetricsTracker;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPageCreationTracker;
import org.chromium.chrome.browser.pdf.PdfFragmentViewTrackerImpl;
import org.chromium.chrome.browser.pdf.PdfInfo;
import org.chromium.chrome.browser.pdf.PdfPage;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerFactory;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.RecentTabsManager;
import org.chromium.chrome.browser.recent_tabs.RecentTabsPage;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManager;
import org.chromium.chrome.browser.settings.SettingsPage;
import org.chromium.chrome.browser.settings.SettingsPageFragmentDelegateImpl;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.document.ChromeAsyncTabLauncher;
import org.chromium.chrome.browser.tasks.HomeSurfaceTracker;
import org.chromium.chrome.browser.toolbar.top.Toolbar;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.ui.native_page.NativePage.NativePageType;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/**
 * Creates NativePage objects to show chrome-native:// URLs using the native Android view system.
 */
@NullMarked
public class NativePageFactory {
    private final Activity mActivity;
    private final BottomSheetController mBottomSheetController;
    private final BrowserControlsManager mBrowserControlsManager;
    private final Supplier<@Nullable Tab> mCurrentTabSupplier;
    private final Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final Supplier<SnackbarManager> mSnackbarManagerSupplier;
    private final ActivityLifecycleDispatcher mLifecycleDispatcher;
    private final TabModelSelector mTabModelSelector;
    private final Supplier<@Nullable ShareDelegate> mShareDelegateSupplier;
    private final WindowAndroid mWindowAndroid;
    private final Supplier<Toolbar> mToolbarSupplier;
    private final @Nullable HomeSurfaceTracker mHomeSurfaceTracker;
    private final ActivityResultTracker mActivityResultTracker;
    private final NonNullObservableSupplier<Integer> mTabStripHeightSupplier;
    private final OneshotSupplier<ModuleRegistry> mModuleRegistrySupplier;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeControllerSupplier;
    private final TopInsetProvider mTopInsetProvider;
    private final OneshotSupplier<SideUiStateProvider> mSideUiStateProviderSupplier;
    private final StartupMetricsTracker mStartupMetricsTracker;
    private @Nullable NewTabPageCreationTracker mNewTabPageCreationTracker;

    private @Nullable NativePageBuilder mNativePageBuilder;
    private static @Nullable NativePage sTestPage;
    private final BackPressManager mBackPressManager;
    private final RecentlyClosedEntriesManager mRecentlyClosedEntriesManager;
    private @Nullable PdfFragmentViewTrackerImpl mPdfFragmentViewTracker;

    public NativePageFactory(
            Activity activity,
            BottomSheetController sheetController,
            BrowserControlsManager browserControlsManager,
            Supplier<@Nullable Tab> currentTabSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<SnackbarManager> snackbarManagerSupplier,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            TabModelSelector tabModelSelector,
            Supplier<@Nullable ShareDelegate> shareDelegateSupplier,
            WindowAndroid windowAndroid,
            Supplier<Toolbar> toolbarSupplier,
            @Nullable HomeSurfaceTracker homeSurfaceTracker,
            ActivityResultTracker activityResultTracker,
            NonNullObservableSupplier<Integer> tabStripHeightSupplier,
            OneshotSupplier<ModuleRegistry> moduleRegistrySupplier,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier,
            TopInsetProvider topInsetProvider,
            OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier,
            StartupMetricsTracker startupMetricsTracker,
            BackPressManager backPressManager,
            RecentlyClosedEntriesManager recentlyClosedEntriesManager) {
        mActivity = activity;
        mBottomSheetController = sheetController;
        mBrowserControlsManager = browserControlsManager;
        mCurrentTabSupplier = currentTabSupplier;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mLifecycleDispatcher = lifecycleDispatcher;
        mTabModelSelector = tabModelSelector;
        mShareDelegateSupplier = shareDelegateSupplier;
        mWindowAndroid = windowAndroid;
        mToolbarSupplier = toolbarSupplier;
        mHomeSurfaceTracker = homeSurfaceTracker;
        mActivityResultTracker = activityResultTracker;
        mTabStripHeightSupplier = tabStripHeightSupplier;
        mModuleRegistrySupplier = moduleRegistrySupplier;
        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
        mTopInsetProvider = topInsetProvider;
        mSideUiStateProviderSupplier = sideUiStateProviderSupplier;
        mStartupMetricsTracker = startupMetricsTracker;
        mBackPressManager = backPressManager;
        mRecentlyClosedEntriesManager = recentlyClosedEntriesManager;
    }

    private NativePageBuilder getBuilder() {
        if (mNativePageBuilder == null) {
            mNativePageBuilder =
                    new NativePageBuilder(
                            mActivity,
                            this::getNewTabPageCreationTracker,
                            mBottomSheetController,
                            mBrowserControlsManager,
                            mCurrentTabSupplier,
                            mModalDialogManagerSupplier,
                            mSnackbarManagerSupplier,
                            mLifecycleDispatcher,
                            mTabModelSelector,
                            mShareDelegateSupplier,
                            mWindowAndroid,
                            mToolbarSupplier,
                            mHomeSurfaceTracker,
                            mActivityResultTracker,
                            mTabStripHeightSupplier,
                            mModuleRegistrySupplier,
                            mEdgeToEdgeControllerSupplier,
                            mTopInsetProvider,
                            mSideUiStateProviderSupplier,
                            mStartupMetricsTracker,
                            mBackPressManager,
                            mRecentlyClosedEntriesManager);
        }
        return mNativePageBuilder;
    }

    private NewTabPageCreationTracker getNewTabPageCreationTracker() {
        if (mNewTabPageCreationTracker == null) {
            mNewTabPageCreationTracker = new NewTabPageCreationTracker(mTabModelSelector);
            mNewTabPageCreationTracker.monitorNtpCreation();
        }
        return mNewTabPageCreationTracker;
    }

    @VisibleForTesting
    static class NativePageBuilder {
        private final Activity mActivity;
        private final BottomSheetController mBottomSheetController;
        private final Supplier<NewTabPageCreationTracker> mNewTabPageCreationTracker;
        private final BrowserControlsManager mBrowserControlsManager;
        private final Supplier<@Nullable Tab> mCurrentTabSupplier;
        private final Supplier<ModalDialogManager> mModalDialogManagerSupplier;
        private final Supplier<SnackbarManager> mSnackbarManagerSupplier;
        private final ActivityLifecycleDispatcher mLifecycleDispatcher;
        private final TabModelSelector mTabModelSelector;
        private final Supplier<@Nullable ShareDelegate> mShareDelegateSupplier;
        private final WindowAndroid mWindowAndroid;
        private final Supplier<Toolbar> mToolbarSupplier;
        private final @Nullable HomeSurfaceTracker mHomeSurfaceTracker;
        private final ActivityResultTracker mActivityResultTracker;
        private final NonNullObservableSupplier<Integer> mTabStripHeightSupplier;
        private final OneshotSupplier<ModuleRegistry> mModuleRegistrySupplier;
        private final MonotonicObservableSupplier<EdgeToEdgeController>
                mEdgeToEdgeControllerSupplier;
        private final TopInsetProvider mTopInsetProvider;
        private final OneshotSupplier<SideUiStateProvider> mSideUiStateProviderSupplier;
        private final StartupMetricsTracker mStartupMetricsTracker;
        private final BackPressManager mBackPressManager;
        private final RecentlyClosedEntriesManager mRecentlyClosedEntriesManager;

        public NativePageBuilder(
                Activity activity,
                Supplier<NewTabPageCreationTracker> newTabPageCreationTracker,
                BottomSheetController sheetController,
                BrowserControlsManager browserControlsManager,
                Supplier<@Nullable Tab> currentTabSupplier,
                Supplier<ModalDialogManager> modalDialogManagerSupplier,
                Supplier<SnackbarManager> snackbarManagerSupplier,
                ActivityLifecycleDispatcher lifecycleDispatcher,
                TabModelSelector tabModelSelector,
                Supplier<@Nullable ShareDelegate> shareDelegateSupplier,
                WindowAndroid windowAndroid,
                Supplier<Toolbar> toolbarSupplier,
                @Nullable HomeSurfaceTracker homeSurfaceTracker,
                ActivityResultTracker activityResultTracker,
                NonNullObservableSupplier<Integer> tabStripHeightSupplier,
                OneshotSupplier<ModuleRegistry> moduleRegistrySupplier,
                MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier,
                TopInsetProvider topInsetProvider,
                OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier,
                StartupMetricsTracker startupMetricsTracker,
                BackPressManager backPressManager,
                RecentlyClosedEntriesManager recentlyClosedEntriesManager) {
            mActivity = activity;
            mNewTabPageCreationTracker = newTabPageCreationTracker;
            mBottomSheetController = sheetController;
            mBrowserControlsManager = browserControlsManager;
            mCurrentTabSupplier = currentTabSupplier;
            mModalDialogManagerSupplier = modalDialogManagerSupplier;
            mSnackbarManagerSupplier = snackbarManagerSupplier;
            mLifecycleDispatcher = lifecycleDispatcher;
            mTabModelSelector = tabModelSelector;
            mShareDelegateSupplier = shareDelegateSupplier;
            mWindowAndroid = windowAndroid;
            mToolbarSupplier = toolbarSupplier;
            mHomeSurfaceTracker = homeSurfaceTracker;
            mActivityResultTracker = activityResultTracker;
            mTabStripHeightSupplier = tabStripHeightSupplier;
            mModuleRegistrySupplier = moduleRegistrySupplier;
            mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
            mTopInsetProvider = topInsetProvider;
            mSideUiStateProviderSupplier = sideUiStateProviderSupplier;
            mStartupMetricsTracker = startupMetricsTracker;
            mBackPressManager = backPressManager;
            mRecentlyClosedEntriesManager = recentlyClosedEntriesManager;
        }

        protected NativePage buildNewTabPage(Tab tab, String url) {
            NativePageHost nativePageHost =
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier);
            if (tab.isIncognito()) {
                return new IncognitoNewTabPage(
                        mActivity,
                        nativePageHost,
                        tab.getProfile(),
                        mTabModelSelector,
                        tab,
                        mEdgeToEdgeControllerSupplier);
            }

            return new NewTabPage(
                    mActivity,
                    mBrowserControlsManager,
                    mCurrentTabSupplier,
                    mModalDialogManagerSupplier.get(),
                    mSnackbarManagerSupplier.get(),
                    mLifecycleDispatcher,
                    mTabModelSelector,
                    DeviceFormFactor.isWindowOnTablet(mWindowAndroid),
                    mNewTabPageCreationTracker.get(),
                    ColorUtils.inNightMode(mActivity),
                    nativePageHost,
                    tab,
                    url,
                    mBottomSheetController,
                    mShareDelegateSupplier,
                    mWindowAndroid,
                    mToolbarSupplier,
                    mHomeSurfaceTracker,
                    mActivityResultTracker,
                    mTabStripHeightSupplier,
                    mModuleRegistrySupplier,
                    mEdgeToEdgeControllerSupplier,
                    mTopInsetProvider,
                    mSideUiStateProviderSupplier,
                    mStartupMetricsTracker,
                    mBackPressManager);
        }

        protected NativePage buildBookmarksPage(Tab tab) {
            Profile profile = tab.getProfile();
            // Eagerly resolve the original profile in case an OTR profile is destroyed before open.
            Profile originalProfile = profile.getOriginalProfile();
            return new BookmarkPage(
                    mWindowAndroid,
                    mActivity,
                    mSnackbarManagerSupplier.get(),
                    () -> mBottomSheetController,
                    mActivityResultTracker,
                    profile,
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    new BookmarkOpenerImpl(
                            () -> originalProfile,
                            mActivity,
                            mActivity.getComponentName(),
                            /* multiInstanceManager= */ null,
                            /* currentTabSupplier= */ null),
                    new BookmarkManagerOpenerImpl(),
                    PriceDropNotificationManagerFactory.create(profile),
                    SigninAndHistorySyncActivityLauncherImpl.get(),
                    DeviceLockActivityLauncherImpl.get(),
                    mBackPressManager);
        }

        protected NativePage buildDownloadsPage(Tab tab) {
            Profile profile = tab.getProfile();
            return new DownloadPage(
                    mActivity,
                    mSnackbarManagerSupplier.get(),
                    mWindowAndroid.getModalDialogManager(),
                    profile,
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    mBackPressManager);
        }

        protected NativePage buildHistoryPage(Tab tab, String url) {
            return new HistoryPage(
                    tab.getProfile(),
                    mWindowAndroid,
                    mActivity,
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    mSnackbarManagerSupplier.get(),
                    mBottomSheetController,
                    mModalDialogManagerSupplier,
                    mActivityResultTracker,
                    mCurrentTabSupplier,
                    url,
                    mBackPressManager,
                    new ChromeAsyncTabLauncher(/* incognito= */ false, mActivity),
                    new ChromeAsyncTabLauncher(/* incognito= */ true, mActivity),
                    new HistoryUrlOpenerImpl(mActivity, /* launchedForApp= */ false),
                    CriticalActionLinkoutLauncherImpl::new,
                    SigninAndHistorySyncActivityLauncherImpl.get(),
                    DeviceLockActivityLauncherImpl.get());
        }

        protected NativePage buildRecentTabsPage(Tab tab, String url) {
            assert !tab.getProfile().shutdownStarted();
            RecentTabsManager recentTabsManager =
                    new RecentTabsManager(
                            tab,
                            mWindowAndroid,
                            mActivity,
                            tab.getProfile(),
                            mActivityResultTracker,
                            mBottomSheetController,
                            mModalDialogManagerSupplier,
                            mSnackbarManagerSupplier.get(),
                            () ->
                                    HistoryManagerUtils.showHistoryManager(
                                            mWindowAndroid, tab, tab.getProfile()),
                            mRecentlyClosedEntriesManager);

            NativePageHost host =
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier);
            NativePageNavigationDelegate navigationDelegate =
                    new NativePageNavigationDelegateImpl(
                            mActivity, tab.getProfile(), host, mTabModelSelector, tab);

            return new RecentTabsPage(
                    mActivity,
                    recentTabsManager,
                    navigationDelegate,
                    mBrowserControlsManager,
                    mTabStripHeightSupplier,
                    mEdgeToEdgeControllerSupplier,
                    url);
        }

        protected NativePage buildManagementPage(Tab tab) {
            return new ManagementPage(
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    tab.getProfile());
        }

        protected NativePage buildPdfPage(
                Tab tab,
                String url,
                PdfInfo pdfInfo,
                PdfFragmentViewTrackerImpl pdfFragmentViewTracker) {
            return NativePageFactory.buildPdfPage(
                    url,
                    tab,
                    pdfInfo,
                    mBrowserControlsManager,
                    mTabModelSelector,
                    mActivity,
                    pdfFragmentViewTracker);
        }

        protected NativePage buildBricksPage(Tab tab, String url) {
            return new BricksPage(
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    url);
        }

        protected NativePage buildSettingsPage(Tab tab, String url) {
            // The fragment delegate acts both as a delegate and as a back press handler.
            var fragmentDelegate =
                    new SettingsPageFragmentDelegateImpl(
                            mActivity,
                            tab.getProfile(),
                            mWindowAndroid,
                            mActivityResultTracker,
                            mSnackbarManagerSupplier.get(),
                            mBottomSheetController,
                            mModalDialogManagerSupplier.get(),
                            tab);
            return new SettingsPage(
                    mActivity,
                    tab.getProfile(),
                    new TabShim(
                            tab,
                            mBrowserControlsManager,
                            mTabModelSelector,
                            mEdgeToEdgeControllerSupplier),
                    /* fragmentDelegate= */ fragmentDelegate,
                    /* backPressHandler= */ fragmentDelegate,
                    mBackPressManager,
                    url);
        }
    }

    /**
     * Returns a NativePage for displaying the given URL if the URL is a valid chrome-native URL, or
     * represents a pdf file. Otherwise returns null. If candidatePage is non-null and corresponds
     * to the URL, it will be returned. Otherwise, a new NativePage will be constructed.
     *
     * @param url The URL to be handled.
     * @param candidatePage A NativePage to be reused if it matches the url, or null.
     * @param tab The Tab that will show the page.
     * @param pdfInfo Information of the pdf, or null if there is no associated pdf download.
     * @return A NativePage showing the specified url or null.
     */
    public @Nullable NativePage createNativePage(
            String url, @Nullable NativePage candidatePage, Tab tab, @Nullable PdfInfo pdfInfo) {
        return createNativePageForURL(url, candidatePage, tab, tab.isIncognito(), pdfInfo);
    }

    @VisibleForTesting
    @Nullable NativePage createNativePageForURL(
            @Nullable String url,
            @Nullable NativePage candidatePage,
            Tab tab,
            boolean isIncognito,
            @Nullable PdfInfo pdfInfo) {
        if (url == null) return null;

        GURL gurl = new GURL(url);
        if (isChromePageUrlOverridden(gurl, isIncognito)) {
            RecordUserAction.record("ChromeSchemePage.OverrideTriggered");
            return null;
        }

        NativePage page;
        boolean isPdf = pdfInfo != null;
        boolean preferReuse = isPdf && assumeNonNull(pdfInfo).preferReuse;
        switch (NativePage.nativePageType(gurl, candidatePage, isIncognito, preferReuse, isPdf)) {
            case NativePageType.NONE:
                return null;
            case NativePageType.CANDIDATE:
                page = candidatePage;
                if (isPdf && page != null) {
                    page.setInitiatorOrigin(assumeNonNull(pdfInfo).initiatorOrigin);
                }
                break;
            case NativePageType.NTP:
                page = getBuilder().buildNewTabPage(tab, url);
                break;
            case NativePageType.BOOKMARKS:
                page = getBuilder().buildBookmarksPage(tab);
                break;
            case NativePageType.DOWNLOADS:
                page = getBuilder().buildDownloadsPage(tab);
                break;
            case NativePageType.HISTORY:
                page = getBuilder().buildHistoryPage(tab, url);
                break;
            case NativePageType.RECENT_TABS:
                page = getBuilder().buildRecentTabsPage(tab, url);
                break;
            case NativePageType.MANAGEMENT:
                page = getBuilder().buildManagementPage(tab);
                break;
            case NativePageType.PDF:
                assumeNonNull(pdfInfo);
                if (mPdfFragmentViewTracker == null) {
                    mPdfFragmentViewTracker =
                            new PdfFragmentViewTrackerImpl(
                                    mTabModelSelector, (FragmentActivity) mActivity);
                }
                page = getBuilder().buildPdfPage(tab, url, pdfInfo, mPdfFragmentViewTracker);
                break;
            case NativePageType.BRICKS:
                page = getBuilder().buildBricksPage(tab, url);
                break;
            case NativePageType.SETTINGS:
                page = getBuilder().buildSettingsPage(tab, url);
                break;
            default:
                assert false;
                return null;
        }
        if (page != null) page.updateForUrl(url);
        return page;
    }

    /**
     * Returns whether the given url is for a chrome:// scheme page that is being overridden.
     *
     * <p>chrome-native:// scheme pages are not affected by this.
     *
     * @param url The url to be checked.
     * @param isIncognito Whether the page is to be displayed in incognito mode.
     */
    private static boolean isChromePageUrlOverridden(GURL url, boolean isIncognito) {
        if (!UrlConstants.CHROME_SCHEME.equals(url.getScheme())) {
            return false;
        }

        String host = url.getHost();
        return switch (host) {
            case UrlConstants.NTP_HOST ->
                    isIncognito
                            ? isIncognitoNtpOverrideEnabled()
                            : (isNtpOverrideEnabled() || isWebUiNtpOverrideEnabled());
            case UrlConstants.BOOKMARKS_HOST ->
                    isIncognito
                            ? isIncognitoBookmarksPageOverrideEnabled()
                            : isBookmarksPageOverrideEnabled();
            case UrlConstants.HISTORY_HOST -> !isIncognito && isHistoryPageOverrideEnabled();
            default -> false;
        };
    }

    void setNativePageBuilderForTesting(NativePageBuilder builder) {
        mNativePageBuilder = builder;
    }

    /**
     * Returns a NativePage for displaying the given URL if the URL represents a pdf file. Otherwise
     * returns null. If candidatePage is non-null and corresponds to the URL, it will be returned.
     * Otherwise, a new NativePage will be constructed.
     *
     * @param url The URL to be handled.
     * @param candidatePage A NativePage to be reused if it matches the url, or null.
     * @param tab The Tab that will show the page.
     * @param pdfInfo Information of the pdf, or null if not pdf.
     * @param browserControlsManager Manages the browser controls.
     * @param tabModelSelector The current {@link TabModelSelector}.
     * @param activity The current activity which owns the tab.
     * @return A NativePage showing the specified url or null.
     */
    public static @Nullable NativePage createNativePageForCustomTab(
            String url,
            @Nullable NativePage candidatePage,
            Tab tab,
            @Nullable PdfInfo pdfInfo,
            BrowserControlsManager browserControlsManager,
            @Nullable TabModelSelector tabModelSelector,
            Activity activity) {
        // Only pdf native page is supported on custom tab.
        if (url == null || pdfInfo == null) {
            return null;
        }
        NativePage page;
        // A frozen page has no view, so it must never be reused. See crbug.com/568278676.
        if (candidatePage != null
                && !candidatePage.isFrozen()
                && url.equals(candidatePage.getUrl())) {
            page = candidatePage;
            page.setInitiatorOrigin(pdfInfo.initiatorOrigin);
        } else {
            assert tabModelSelector != null;
            page =
                    buildPdfPage(
                            url,
                            tab,
                            assumeNonNull(pdfInfo),
                            browserControlsManager,
                            tabModelSelector,
                            activity,
                            new PdfFragmentViewTrackerImpl(null, null));
        }
        page.updateForUrl(url);
        return page;
    }

    private static NativePage buildPdfPage(
            String url,
            Tab tab,
            PdfInfo pdfInfo,
            BrowserControlsManager browserControlsManager,
            TabModelSelector tabModelSelector,
            Activity activity,
            PdfFragmentViewTrackerImpl pdfFragmentViewTracker) {
        if (sTestPage != null) {
            return sTestPage;
        }
        return new PdfPage(
                new TabShim(tab, browserControlsManager, tabModelSelector, null),
                tab,
                activity,
                url,
                pdfInfo,
                activity.getString(R.string.pdf_transient_tab_title),
                pdfFragmentViewTracker);
    }

    /** Simple implementation of NativePageHost backed by a {@link Tab} */
    @VisibleForTesting
    static class TabShim implements NativePageHost {
        private final Tab mTab;
        private final BrowserControlsStateProvider mBrowserControlsStateProvider;
        private final TabModelSelector mTabModelSelector;
        private final @Nullable MonotonicObservableSupplier<EdgeToEdgeController>
                mEdgeToEdgeControllerSupplier;

        public TabShim(
                Tab tab,
                BrowserControlsStateProvider browserControlsStateProvider,
                TabModelSelector tabModelSelector,
                @Nullable MonotonicObservableSupplier<EdgeToEdgeController>
                        edgeToEdgeControllerSupplier) {
            mTab = tab;
            mBrowserControlsStateProvider = browserControlsStateProvider;
            mTabModelSelector = tabModelSelector;
            mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;
        }

        @Override
        public Context getContext() {
            return mTab.getContext();
        }

        @Override
        public void loadUrl(LoadUrlParams urlParams, boolean incognito) {
            if (incognito && !mTab.isIncognito()) {
                mTabModelSelector.openNewTab(
                        urlParams,
                        TabLaunchType.FROM_LONGPRESS_FOREGROUND,
                        mTab,
                        /* incognito= */ true);
                return;
            }

            mTab.loadUrl(urlParams);
        }

        @Override
        public void openNewTab(LoadUrlParams urlParams) {
            mTabModelSelector.openNewTab(
                    urlParams, TabLaunchType.FROM_LINK, mTab, mTab.isIncognito());
        }

        @Override
        public int getParentId() {
            return mTab.getParentId();
        }

        @Override
        public boolean isVisible() {
            return mTab == mTabModelSelector.getCurrentTab();
        }

        @Override
        public Destroyable createDefaultMarginAdapter(
                SettableMonotonicObservableSupplier<Pair<Integer, Integer>> supplierImpl) {
            return BrowserControlsMarginAdapter.create(mBrowserControlsStateProvider, supplierImpl);
        }

        @Override
        public EdgeToEdgePadAdjuster createEdgeToEdgePadAdjuster(View view) {
            return EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                    view, mEdgeToEdgeControllerSupplier);
        }

        @Override
        public void print() {
            PrintingDelegate printingDelegate = PrintingDelegate.getInstance();
            if (printingDelegate != null) {
                printingDelegate.print(mTab);
            }
        }

        @Override
        public void downloadUrl(String url) {
            if (mTab.isDestroyed() || mTab.getWebContents() == null || TextUtils.isEmpty(url)) {
                return;
            }
            DownloadController.downloadUrl(url, mTab);
        }

        @Override
        public void downloadLocalFile(String uri, @Nullable String suggestedFileName) {
            if (mTab.isDestroyed() || mTab.getWebContents() == null || TextUtils.isEmpty(uri)) {
                return;
            }
            DownloadController.downloadLocalFile(uri, suggestedFileName, mTab);
        }

        @Override
        public void selectTab() {
            if (mTab.isDestroyed() || mTab.isClosing() || isVisible()) return;
            TabModel model = mTabModelSelector.getModelForTabId(mTab.getId());
            if (model != null) {
                int index = TabModelUtils.getTabIndexById(model, mTab.getId());
                if (index != TabModel.INVALID_TAB_INDEX) {
                    mTabModelSelector.selectModel(model.isIncognito());
                    TabModelUtils.setIndex(model, index);
                }
            }
        }
    }

    /** Destroy and unhook objects at destruction. */
    public void destroy() {
        if (mNewTabPageCreationTracker != null) mNewTabPageCreationTracker.destroy();
        if (mPdfFragmentViewTracker != null) {
            mPdfFragmentViewTracker.destroy();
        }
    }

    public static void setPdfPageForTesting(@Nullable NativePage pdfPage) {
        sTestPage = pdfPage;
        ResettersForTesting.register(() -> sTestPage = null);
    }
}
