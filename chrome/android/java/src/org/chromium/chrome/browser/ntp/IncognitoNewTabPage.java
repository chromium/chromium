// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.view.LayoutInflater;

import androidx.core.view.ViewCompat;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.native_page.ContextMenuManager;
import org.chromium.chrome.browser.native_page.NativePageNavigationDelegate;
import org.chromium.chrome.browser.native_page.NativePageNavigationDelegateImpl;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPageView.IncognitoNewTabPageManager;
import org.chromium.chrome.browser.preloading.AndroidPrerenderManager;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.InvalidationAwareThumbnailProvider;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.native_page.BasicNativePage;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.browser_ui.util.FirstDrawDetector;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;

/** Provides functionality when the user interacts with the Incognito NTP. */
@NullMarked
public class IncognitoNewTabPage extends BasicNativePage
        implements InvalidationAwareThumbnailProvider {

    private static final long INVALID_SHOWN_TIME_MS = -1L;

    private static @Nullable IncognitoNewTabPageManager sIncognitoNtpManagerForTesting;
    private final Activity mActivity;
    private final Profile mProfile;
    private final Tab mTab;
    private final TabObserver mTabObserver;
    private final int mIncognitoNtpBackgroundColor;
    private final ContextMenuManager mContextMenuManager;

    private final String mTitle;
    protected IncognitoNewTabPageView mIncognitoNewTabPageView;

    private boolean mIsLoaded;
    private boolean mHasFirstDrawCompleted;
    private boolean mIsDestroyed;
    private long mLastShownTimeMs = INVALID_SHOWN_TIME_MS;

    private EdgeToEdgePadAdjuster mEdgeToEdgePadAdjuster;

    private void showIncognitoLearnMore() {
        HelpAndFeedbackLauncherImpl.getForProfile(mProfile)
                .show(
                        mActivity,
                        mActivity.getString(R.string.help_context_incognito_learn_more),
                        null);
    }

    /**
     * Constructs an Incognito NewTabPage.
     *
     * @param activity The activity used to create the new tab page's View.
     * @param host The view that's hosting this incognito NTP.
     * @param profile The {@link Profile} associated with this incognito NTP.
     * @param tabModelSelector The {@link TabModelSelector} used to open tabs from context menus.
     * @param tab The {@link Tab} hosting this incognito NTP.
     * @param edgeToEdgeControllerSupplier The supplier for e2e status and the bottom inset.
     */
    public IncognitoNewTabPage(
            Activity activity,
            NativePageHost host,
            Profile profile,
            TabModelSelector tabModelSelector,
            Tab tab,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier) {
        super(host);

        mActivity = activity;
        mProfile = profile;
        mTab = tab;

        if (!mProfile.isOffTheRecord()) {
            throw new IllegalStateException(
                    "Attempting to create an incognito NTP with a normal profile.");
        }

        mTabObserver =
                new TabObserver() {
                    @Override
                    public void onShown(Tab tab, @TabSelectionType int type) {
                        if (mIsLoaded) {
                            recordIncognitoNtpShown();
                        }
                        maybeStartPrewarm();
                    }

                    @Override
                    public void onHidden(Tab tab, @TabHidingType int type) {
                        recordIncognitoNtpHidden();
                    }
                };
        mTab.addObserver(mTabObserver);

        Context context = host.getContext();
        mIncognitoNtpBackgroundColor = context.getColor(R.color.ntp_bg_incognito);

        NativePageNavigationDelegate navigationDelegate =
                new NativePageNavigationDelegateImpl(
                        activity, mProfile, host, tabModelSelector, tab);
        mContextMenuManager =
                new ContextMenuManager(
                        navigationDelegate,
                        /* touchEnabledDelegate= */ _ -> {},
                        mActivity::closeContextMenu,
                        /* userActionPrefix= */ "IncognitoNewTabPage");

        IncognitoNewTabPageManager incognitoNewTabPageManager = createIncognitoNewTabPageManager();

        mTitle = context.getString(R.string.new_incognito_tab_title);

        LayoutInflater inflater = LayoutInflater.from(context);
        mIncognitoNewTabPageView =
                (IncognitoNewTabPageView) inflater.inflate(R.layout.new_tab_page_incognito, null);
        mIncognitoNewTabPageView.initialize(
                incognitoNewTabPageManager, mContextMenuManager, navigationDelegate);

        // Work around https://crbug.com/41447943 and https://crbug.com/41458988 where default focus
        // highlight shows up after toggling dark mode.
        mIncognitoNewTabPageView.setDefaultFocusHighlightEnabled(false);

        initWithView(mIncognitoNewTabPageView);

        FirstDrawDetector.waitForFirstDraw(
                mIncognitoNewTabPageView,
                () -> {
                    mHasFirstDrawCompleted = true;
                    maybeStartPrewarm();
                });

        mEdgeToEdgePadAdjuster =
                EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                        mIncognitoNewTabPageView.getScrollView(), edgeToEdgeControllerSupplier);
    }

    private void maybeStartPrewarm() {
        if (mIsDestroyed || mTab.isHidden() || !mIsLoaded || !mHasFirstDrawCompleted) return;
        WebContents webContents = mTab.getWebContents();
        if (webContents == null) return;
        if (PreloadingFeatureMap.getInstance().shouldPrewarmOnPageLoadAndTabSwitchAfterPaint()) {
            AndroidPrerenderManager.startPrewarm(webContents);
        }
    }

    private void recordIncognitoNtpShown() {
        if (mLastShownTimeMs != INVALID_SHOWN_TIME_MS) return;
        mLastShownTimeMs = TimeUtils.elapsedRealtimeMillis();
        RecordUserAction.record("MobileIncognitoNTPShown");
    }

    private void recordIncognitoNtpHidden() {
        if (mLastShownTimeMs == INVALID_SHOWN_TIME_MS) return;
        long timeSpentMs = Math.max(0L, TimeUtils.elapsedRealtimeMillis() - mLastShownTimeMs);
        mLastShownTimeMs = INVALID_SHOWN_TIME_MS;
        RecordHistogram.recordMediumTimesHistogram("NewTabPage.Incognito.TimeSpent", timeSpentMs);
    }

    /**
     * @return Whether the NTP has finished loaded.
     */
    public boolean isLoadedForTests() {
        return mIsLoaded;
    }

    // NativePage overrides

    @Override
    @SuppressWarnings("NullAway")
    public void destroy() {
        assert !ViewCompat.isAttachedToWindow(getView())
                : "Destroy called before removed from window";

        recordIncognitoNtpHidden();
        mIsDestroyed = true;
        mTab.removeObserver(mTabObserver);

        mContextMenuManager.hideListContextMenu();

        if (mEdgeToEdgePadAdjuster != null) {
            mEdgeToEdgePadAdjuster.destroy();
            mEdgeToEdgePadAdjuster = null;
        }

        super.destroy();
    }

    @Override
    public String getUrl() {
        UrlConstantResolver urlConstantResolver =
                UrlConstantResolverFactory.getForProfile(mProfile);
        return urlConstantResolver.getNtpUrl();
    }

    @Override
    public int getBackgroundColor() {
        return mIncognitoNtpBackgroundColor;
    }

    @Override
    public String getTitle() {
        return mTitle;
    }

    @Override
    public boolean needsToolbarShadow() {
        return true;
    }

    @Override
    public String getHost() {
        return UrlConstants.NTP_HOST;
    }

    @Override
    public void updateForUrl(String url) {}

    @Override
    public boolean supportsEdgeToEdgeOnBottom() {
        return true;
    }

    // InvalidationAwareThumbnailProvider

    @Override
    public boolean shouldCaptureThumbnail() {
        return mIncognitoNewTabPageView.shouldCaptureThumbnail();
    }

    @Override
    public void captureThumbnail(Canvas canvas) {
        mIncognitoNewTabPageView.captureThumbnail(canvas);
    }

    private IncognitoNewTabPageManager createIncognitoNewTabPageManager() {
        if (sIncognitoNtpManagerForTesting != null) return sIncognitoNtpManagerForTesting;

        return new IncognitoNewTabPageManager() {
            @Override
            public void loadIncognitoLearnMore() {
                showIncognitoLearnMore();
            }

            @Override
            public void onLoadingComplete() {
                if (mIsDestroyed) return;
                mIsLoaded = true;
                if (!mTab.isHidden()) {
                    recordIncognitoNtpShown();
                }
                maybeStartPrewarm();
            }
        };
    }

    /** Set a stubbed {@link IncognitoNewTabPageManager} for testing. */
    public static void setIncognitoNtpManagerForTesting(
            @Nullable IncognitoNewTabPageManager manager) {
        sIncognitoNtpManagerForTesting = manager;
        ResettersForTesting.register(() -> sIncognitoNtpManagerForTesting = null);
    }
}
