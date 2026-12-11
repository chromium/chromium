// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.MailTo;
import android.net.Uri;
import android.provider.Browser;
import android.provider.ContactsContract;
import android.text.TextUtils;

import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManagerFactory;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.android.split_view.SplitViewFactory;
import org.chromium.chrome.browser.ui.android.split_view.SplitViewWebContentsContextMenuCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.embedder_support.contextmenu.ContextMenuItemDelegate;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.external_intents.ExternalNavigationHelper;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.Referrer;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/**
 * A default {@link ContextMenuItemDelegate} that supports the context menu functionality in Tab.
 */
@NullMarked
public class TabContextMenuItemDelegate implements ContextMenuItemDelegate {
    private final Activity mActivity;
    private final @ActivityType int mActivityType;
    private final TabImpl mTab;
    private final TabModelSelector mTabModelSelector;
    private final Supplier<@Nullable EphemeralTabCoordinator> mEphemeralTabCoordinatorSupplier;
    private final Runnable mContextMenuCopyLinkObserver;
    private final Supplier<SnackbarManager> mSnackbarManagerSupplier;
    private final Supplier<@Nullable BottomSheetController> mBottomSheetControllerSupplier;
    private final @Nullable PrintingDelegate mPrintingDelegate;
    private final @Nullable SplitViewWebContentsContextMenuCoordinator mSplitViewCoordinator;

    /** Builds a {@link TabContextMenuItemDelegate} instance. */
    public TabContextMenuItemDelegate(
            Activity activity,
            @ActivityType int activityType,
            Tab tab,
            TabModelSelector tabModelSelector,
            Supplier<@Nullable EphemeralTabCoordinator> ephemeralTabCoordinatorSupplier,
            Runnable contextMenuCopyLinkObserver,
            Supplier<SnackbarManager> snackbarManagerSupplier,
            Supplier<@Nullable BottomSheetController> bottomSheetControllerSupplier,
            @Nullable PrintingDelegate printingDelegate) {
        mActivity = activity;
        mActivityType = activityType;
        mTab = (TabImpl) tab;
        mTabModelSelector = tabModelSelector;
        mEphemeralTabCoordinatorSupplier = ephemeralTabCoordinatorSupplier;
        mContextMenuCopyLinkObserver = contextMenuCopyLinkObserver;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        mPrintingDelegate = printingDelegate;
        mSplitViewCoordinator =
                activityType == ActivityType.TABBED
                        ? SplitViewFactory.createWebContentsContextMenuCoordinator(activity)
                        : null;
    }

    @Override
    public void onDestroy() {}

    @Override
    public boolean supportsOpenImageInNewTab() {
        return mActivityType == ActivityType.TABBED;
    }

    @Override
    public boolean supportsOpenInEphemeralTab() {
        return mActivityType == ActivityType.TABBED || mActivityType == ActivityType.CUSTOM_TAB;
    }

    @Override
    public boolean supportsOpenInSplitView() {
        return mSplitViewCoordinator != null
                && mSplitViewCoordinator.shouldShowOpenInSplitView(mTab);
    }

    @Override
    public boolean supportsSaveImage() {
        return true;
    }

    @Override
    public boolean supportsSearchByImage() {
        return mActivityType == ActivityType.TABBED || mActivityType == ActivityType.CUSTOM_TAB;
    }

    @Override
    public boolean supportsInspectElement() {
        return true;
    }

    @Override
    public String getPageTitle() {
        return mTab.getTitle();
    }

    @Override
    public WebContents getWebContents() {
        return assumeNonNull(mTab.getWebContents());
    }

    public Tab getTab() {
        return mTab;
    }

    @Override
    public boolean isIncognito() {
        return mTab.isIncognito();
    }

    @Override
    public boolean isIncognitoSupported() {
        return IncognitoUtils.isIncognitoModeEnabled(mTab.getProfile());
    }

    @Override
    public boolean isPrintSupported() {
        if (mTab == null || mPrintingDelegate == null) return false;
        if (ContextualTasksUtils.isContextualTasksUrl(mTab.getUrl())) {
            return false;
        }
        return mPrintingDelegate.isPrintingEnabled(UserPrefs.get(mTab.getProfile()));
    }

    @Override
    public boolean isOpenInOtherWindowSupported() {
        return mActivity != null
                && MultiWindowUtils.getInstance().isLinkNavigationToOtherWindowSupported(mActivity);
    }

    @Override
    public boolean startDownload(GURL url, boolean isLink) {
        return true;
    }

    @Override
    public void startDownloadPage(Context context) {
        OfflinePageUtils.downloadOfflinePage(context, mTab, /* fromAppMenu= */ false);
    }

    @Override
    public void startPrint() {
        if (mActivity.isFinishing() || mActivity.isDestroyed()) return;
        if (mPrintingDelegate != null) {
            mPrintingDelegate.print(mTab);
        }
    }

    @Override
    public void onSaveToClipboard(String text, int clipboardType) {
        Clipboard.getInstance().setText(text);
        if (clipboardType == ClipboardType.LINK_URL) {
            // TODO(crbug.com/40732234): Find a better way of passing event for IPH.
            mContextMenuCopyLinkObserver.run();
        }
    }

    @Override
    public void onSaveImageToClipboard(Uri uri) {
        Clipboard.getInstance().setImageUri(uri);
    }

    @Override
    public boolean supportsCall() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("tel:"));
        return mTab.getWindowAndroidChecked().canResolveActivity(intent);
    }

    @Override
    public void onCall(GURL url) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setData(Uri.parse(url.getSpec()));
        startExternalActivity(intent);
    }

    @Override
    public boolean supportsSendEmailMessage() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("mailto:test@example.com"));
        return mTab.getWindowAndroidChecked().canResolveActivity(intent);
    }

    @Override
    public void onSendEmailMessage(GURL url) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setData(Uri.parse(url.getSpec()));
        startExternalActivity(intent);
    }

    @Override
    public boolean supportsSendTextMessage() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("sms:"));
        return mTab.getWindowAndroidChecked().canResolveActivity(intent);
    }

    @Override
    public void onSendTextMessage(GURL url) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setData(Uri.parse("sms:" + UrlUtilities.getTelNumber(url)));
        startExternalActivity(intent);
    }

    @Override
    public boolean supportsAddToContacts() {
        Intent intent = new Intent(Intent.ACTION_INSERT);
        intent.setType(ContactsContract.Contacts.CONTENT_TYPE);
        return mTab.getWindowAndroidChecked().canResolveActivity(intent);
    }

    @Override
    public void onAddToContacts(GURL url) {
        Intent intent = new Intent(Intent.ACTION_INSERT);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setType(ContactsContract.Contacts.CONTENT_TYPE);
        if (MailTo.isMailTo(url.getSpec())) {
            intent.putExtra(
                    ContactsContract.Intents.Insert.EMAIL,
                    MailTo.parse(url.getSpec()).getTo().split(",")[0]);
        } else if (UrlUtilities.isTelScheme(url)) {
            intent.putExtra(ContactsContract.Intents.Insert.PHONE, UrlUtilities.getTelNumber(url));
        }
        startExternalActivity(intent);
    }

    private void startExternalActivity(Intent intent) {
        if (isIncognito()) {
            InterceptNavigationDelegateTabHelper tabHelper =
                    InterceptNavigationDelegateTabHelper.getFromTab(mTab);
            if (tabHelper != null) {
                ExternalNavigationHelper helper =
                        tabHelper.getInterceptNavigationDelegate().getExternalNavigationHelper();
                if (helper != null) {
                    helper.launchExternalAppWithIncognitoConfirmation(
                            intent,
                            /* navigationId= */ -1,
                            mTab.getContext(),
                            CallbackUtils.emptyRunnable());
                }
            }
            return;
        }
        IntentUtils.safeStartActivity(mTab.getContext(), intent);
    }

    public boolean canCurrentTabGoBack() {
        Tab tab = mTabModelSelector.getCurrentTab();
        assert tab != null;
        return tab.canGoBack();
    }

    public boolean canCurrentTabGoForward() {
        Tab tab = mTabModelSelector.getCurrentTab();
        assert tab != null;
        return tab.canGoForward();
    }

    public void onCurrentTabGoBack() {
        Tab tab = mTabModelSelector.getCurrentTab();
        if (tab != null && tab.canGoBack()) {
            tab.goBack();
        }
    }

    public void onCurrentTabGoForward() {
        Tab tab = mTabModelSelector.getCurrentTab();
        if (tab != null && tab.canGoForward()) {
            tab.goForward();
        }
    }

    @Override
    public void onReloadCurrentTab() {
        Tab tab = mTabModelSelector.getCurrentTab();
        if (tab != null) {
            tab.reload();
        }
    }

    /**
     * Opens a URL in a new or existing window.
     *
     * @param url The URL to open.
     * @param referrer The referrer to use when opening the URL.
     * @param isIncognito Whether the other window should be incognito.
     * @param preferNew Whether the URL should be opened in a new window.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void openInOtherWindow(
            GURL url,
            @Nullable Referrer referrer,
            boolean isIncognito,
            boolean preferNew,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        // Only attach referrer and initiator navigation parameters if the target window is not
        // incognito, to prevent leaking state across the regular-to-incognito privacy boundary.
        // When opening in incognito, omitting AdditionalNavigationParams causes the native layer to
        // treat this as a direct browser-initiated navigation without an initiator frame token,
        // avoiding stale token lookups while preserving privacy.
        if (!isIncognito) {
            loadUrlParams.setReferrer(referrer);
            loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        } else if (additionalNavigationParams != null) {
            additionalNavigationParams.destroy();
        }
        MultiInstanceOrchestratorFactory.getInstance()
                .openUrlInOtherWindow(
                        mActivity,
                        loadUrlParams,
                        mTab.getParentId(),
                        preferNew,
                        mTab.isIncognitoBranded());
    }

    /**
     * Opens a URL in an incognito window.
     *
     * @param url The URL to open.
     */
    @Override
    public void openInIncognitoWindow(GURL url) {
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        MultiInstanceOrchestratorFactory.getInstance()
                .openUrlInOtherWindow(
                        mActivity,
                        loadUrlParams,
                        mTab.getParentId(),
                        /* preferNew= */ false,
                        /* isIncognito= */ true);
    }

    /**
     * Called when the {@code url} should be opened in a new page with the same incognito state as
     * the current page.
     *
     * @param url The URL to open.
     * @param referrer The referrer to use when opening the URL.
     * @param navigateToTab Whether or not to navigate to the new page.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void onOpenInNewTab(
            GURL url,
            @Nullable Referrer referrer,
            boolean navigateToTab,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        RecordUserAction.record("MobileNewTabOpened");
        RecordUserAction.record("LinkOpenedInNewTab");
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        loadUrlParams.setReferrer(referrer);
        loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        mTabModelSelector.openNewTab(
                loadUrlParams,
                navigateToTab
                        ? TabLaunchType.FROM_LONGPRESS_FOREGROUND
                        : TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                mTab,
                isIncognito());
    }

    /**
     * Called when {@code url} should be opened in a new page in the same group as the current page.
     *
     * @param url The URL to open.
     * @param referrer The referrer to use when opening the URL.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void onOpenInNewTabInGroup(
            GURL url,
            @Nullable Referrer referrer,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        RecordUserAction.record("MobileNewTabOpened");
        RecordUserAction.record("LinkOpenedInNewTab");
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        loadUrlParams.setReferrer(referrer);
        loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        mTabModelSelector.openNewTab(
                loadUrlParams,
                TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP,
                mTab,
                isIncognito());
    }

    /**
     * Called when the {@code url} should be opened in a new incognito page.
     *
     * @param url The URL to open.
     */
    @Override
    public void onOpenInNewIncognitoTab(GURL url) {
        RecordUserAction.record("MobileNewTabOpened");
        mTabModelSelector.openNewTab(
                new LoadUrlParams(url.getSpec()),
                TabLaunchType.FROM_LONGPRESS_FOREGROUND,
                mTab,
                true);
    }

    @Override
    public void onOpenInSplitView(
            GURL url,
            @Nullable Referrer referrer,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        if (mSplitViewCoordinator == null) {
            if (additionalNavigationParams != null) {
                additionalNavigationParams.destroy();
            }
            return;
        }
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        loadUrlParams.setReferrer(referrer);
        loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        mSplitViewCoordinator.openInSplitView(
                mTab, mTabModelSelector.getModel(isIncognito()), loadUrlParams);
    }

    @Override
    public GURL getPageUrl() {
        return mTab.getUrl();
    }

    /**
     * Called when the {@code url} is of an image and should be opened in the same page.
     *
     * @param url The image URL to open.
     * @param referrer The referrer to use when opening the URL.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void onOpenImageUrl(
            GURL url,
            @Nullable Referrer referrer,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        loadUrlParams.setTransitionType(PageTransition.LINK);
        loadUrlParams.setReferrer(referrer);
        loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        mTab.loadUrl(loadUrlParams);
    }

    /**
     * Called when the {@code url} is of an image and should be opened in a new page.
     *
     * @param url The image URL to open.
     * @param referrer The referrer to use when opening the URL.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void onOpenImageInNewTab(
            GURL url,
            @Nullable Referrer referrer,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        LoadUrlParams loadUrlParams = new LoadUrlParams(url.getSpec());
        loadUrlParams.setReferrer(referrer);
        loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
        mTabModelSelector.openNewTab(
                loadUrlParams, TabLaunchType.FROM_LONGPRESS_BACKGROUND, mTab, isIncognito());
    }

    /**
     * Called when the {@code url} should be opened in an ephemeral page.
     *
     * @param url The URL to open.
     * @param title The title text to show on top control.
     * @param additionalNavigationParams Additional information that needs to be passed to the
     *     navigation request.
     */
    @Override
    public void onOpenInEphemeralTab(
            GURL url,
            String title,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        EphemeralTabCoordinator ephemeralTabCoordinator = mEphemeralTabCoordinatorSupplier.get();
        if (ephemeralTabCoordinator == null) {
            if (additionalNavigationParams != null) {
                additionalNavigationParams.destroy();
            }
            return;
        }
        var initiatorOrigin = getWebContents().getMainFrame().getLastCommittedOrigin();
        ephemeralTabCoordinator.requestOpenSheet(
                url,
                /* fullPageUrl= */ null,
                title,
                mTab.getProfile(),
                /* canPromoteToNewTab= */ mActivityType == ActivityType.TABBED
                        || mActivityType == ActivityType.CUSTOM_TAB,
                /* shouldHaveContextMenu= */ true,
                initiatorOrigin,
                additionalNavigationParams,
                CallbackUtils.emptyRunnable());
    }

    /**
     * Called when Read Later was selected from the context menu.
     *
     * @param url The URL to be saved to the reading list.
     * @param title The title text to be shown for this item in the reading list.
     */
    @Override
    public void onReadLater(GURL url, String title) {
        if (url == null || url.isEmpty()) return;
        assert url.isValid();

        Profile profile = mTab.getProfile().getOriginalProfile();
        BookmarkModel bookmarkModel = BookmarkModel.getForProfile(profile);
        bookmarkModel.finishLoadingBookmarkModel(
                () -> {
                    // Add to reading list.
                    BookmarkUtils.addToReadingList(
                            mActivity,
                            bookmarkModel,
                            title,
                            url,
                            mSnackbarManagerSupplier.get(),
                            mTab.getProfile(),
                            assertNonNull(mBottomSheetControllerSupplier.get()),
                            new BookmarkManagerOpenerImpl(),
                            PriceDropNotificationManagerFactory.create(mTab.getProfile()));
                });
    }

    /**
     * Called when a link should be opened in the main Chrome browser.
     *
     * @param linkUrl URL that should be opened.
     * @param pageUrl URL of the current page.
     */
    @Override
    public void onOpenInChrome(GURL linkUrl, GURL pageUrl) {
        Context applicationContext = ContextUtils.getApplicationContext();
        Intent chromeIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(linkUrl.getSpec()));
        chromeIntent.setPackage(applicationContext.getPackageName());
        chromeIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        if (!PackageManagerUtils.canResolveActivity(chromeIntent)) {
            // If Chrome can't handle intent fallback to using any other VIEW handlers.
            chromeIntent.setPackage(null);

            // Query again without the package name set and if there are still no handlers for the
            // URI fail gracefully, and do nothing, since this will still cause a crash if launched.
            if (!PackageManagerUtils.canResolveActivity(chromeIntent)) return;
        }

        boolean activityStarted = false;
        if (pageUrl != null) {
            if (UrlUtilities.isInternalScheme(pageUrl)) {
                IntentHandler.startChromeLauncherActivityForTrustedIntent(chromeIntent);
                activityStarted = true;
            }
        }

        if (!activityStarted) {
            mTab.getContext().startActivity(chromeIntent);
            activityStarted = true;
        }
    }

    /**
     * Called when the {@code url} should be opened in a new Chrome page from CCT.
     *
     * @param linkUrl The URL to open.
     * @param isIncognito true if the {@code url} should be opened in a new incognito page.
     */
    @Override
    public void onOpenInNewChromeTabFromCct(GURL linkUrl, boolean isIncognito) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(linkUrl.getSpec()));
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setClass(ContextUtils.getApplicationContext(), ChromeLauncherActivity.class);
        if (isIncognito) {
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
            intent.putExtra(
                    Browser.EXTRA_APPLICATION_ID,
                    ContextUtils.getApplicationContext().getPackageName());
            IntentUtils.addTrustedIntentExtras(intent);
            IntentHandler.setTabLaunchType(intent, TabLaunchType.FROM_EXTERNAL_APP);
        }
        IntentUtils.safeStartActivity(mTab.getContext(), intent);
    }

    @Override
    public void onOpenInDefaultBrowser(GURL url) {
        // Most browsers (including Chrome) do not advertise support for data scheme URIs
        // and so cannot handle data scheme view Intents. Use the browser backing the currently
        // running CCT.
        if (TextUtils.equals("data", url.getScheme())) {
            onOpenInNewChromeTabFromCct(url, false);
            return;
        }

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url.getSpec()));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        CustomTabsIntent.setAlwaysUseBrowserUI(intent);
        IntentUtils.safeStartActivity(mTab.getContext(), intent);
    }

    public void onOpenInReadingMode() {
        ReaderModeManager readerModeManager =
                mTab.getUserDataHost().getUserData(ReaderModeManager.class);
        if (readerModeManager != null) {
            readerModeManager.activateReaderMode(ReaderModeManager.EntryPoint.CONTEXT_MENU);
        }
    }
}
