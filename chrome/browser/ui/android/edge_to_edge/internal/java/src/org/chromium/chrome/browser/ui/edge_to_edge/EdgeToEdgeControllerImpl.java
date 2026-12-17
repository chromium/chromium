// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static androidx.core.view.WindowInsetsCompat.Type.systemBars;
import static androidx.core.view.WindowInsetsCompat.Type.tappableElement;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.os.Build.VERSION_CODES;
import android.view.View;

import androidx.annotation.CallSuper;
import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.blink.mojom.ViewportFit;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager.HomepageStateListener;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSupplierObserver;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils.TopScalpPageLoadState;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager.BackupNavbarInsetsCallSite;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer.InsetConsumerSource;
import org.chromium.ui.util.TokenHolder;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Controls use of the Android Edge To Edge feature that allows an App to draw beneath the Status
 * and Navigation Bars. For Chrome, we intend to sometimes draw under the Status Bar (e.g. for
 * customized NTPs) and/or the Navigation Bar.
 */
@NullMarked
@RequiresApi(VERSION_CODES.R)
public class EdgeToEdgeControllerImpl
        implements EdgeToEdgeController,
                TopInsetProvider,
                BrowserControlsStateProvider.Observer,
                LayoutStateProvider.LayoutStateObserver,
                FullscreenManager.Observer {
    private static final String TAG = "E2E_ControllerImpl";

    /** Bitmask flags indicating which window insets should be consumed. */
    @IntDef(
            flag = true,
            value = {
                ConsumeInset.NONE,
                ConsumeInset.TOP,
                ConsumeInset.BOTTOM,
                ConsumeInset.LEFT,
                ConsumeInset.RIGHT,
                ConsumeInset.DISPLAY_CUTOUT,
            })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    @interface ConsumeInset {
        int NONE = 0;
        int TOP = 1 << 0;
        int BOTTOM = 1 << 1;
        int LEFT = 1 << 2;
        int RIGHT = 1 << 3;
        int DISPLAY_CUTOUT = 1 << 4;
    }

    /** The outermost view in our view hierarchy that is identified with a resource ID. */
    private static final int ROOT_UI_VIEW_ID = android.R.id.content;

    private final Activity mActivity;
    private final WindowAndroid mWindowAndroid;
    private final TabSupplierObserver mTabSupplierObserver;
    private final ObserverList<EdgeToEdgePadAdjuster> mPadAdjusters = new ObserverList<>();
    private final ObserverList<ChangeObserver> mEdgeChangeObservers = new ObserverList<>();
    private final TabObserver mTabObserver;
    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final MonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier;
    private final Callback<LayoutManager> mOnLayoutManagerCallback =
            new ValueChangedCallback<>(this::updateLayoutStateProvider);
    private final FullscreenManager mFullscreenManager;
    private final EdgeToEdgeManager mEdgeToEdgeManager;
    private final EdgeToEdgeStateProvider mEdgeToEdgeStateProvider;
    private final int mEdgeToEdgeToken;

    // Cached rects used for adding under fullscreen.
    private final Rect mCachedWindowVisibleRect = new Rect();
    private final Rect mCachedContentVisibleRect = new Rect();

    /** Multiplier to convert from pixels to DPs. */
    private final float mPxToDp;

    private final boolean mDisablePaddingRootView;

    private final @Nullable EdgeToEdgeOSWrapper mEdgeToEdgeOsWrapper;
    private @Nullable LayoutManager mLayoutManager;

    private @Nullable Tab mCurrentTab;
    private @Nullable WebContentsObserver mWebContentsObserver;

    private boolean mIsBottomChinEnabled;

    /**
     * Whether the system is drawing "toEdge" (i.e. the edge-to-edge wrapper has no bottom padding).
     * This could be due to the current page being opted into bottom edge-to-edge, or a partial
     * edge-to-edge with the bottom chin present.
     */
    private boolean mIsDrawingToBottomEdge;

    /**
     * Whether the page is opted into bottom edge-to-edge. This could be from the web content being
     * opted in, or from the tab showing a native page that supports bottom edge-to-edge.
     */
    private boolean mIsPageOptedIntoBottomEdgeToEdge;

    /**
     * Whether the page should constrain the safe area, which requires the page to be retained
     * within the safe area region. This essentially opts the page out of edge-to-edge, regardless
     * of other flags and values (e.g. |mIsPageOptedIntoBottomEdgeToEdge|)
     */
    private boolean mHasSafeAreaConstraint;

    private InsetObserver mInsetObserver;
    private Insets mSystemInsets = Insets.NONE;
    private Insets mDisplayCutoutInsets = Insets.NONE;
    private Insets mAppliedContentViewPadding = Insets.NONE;
    private @Nullable Insets mKeyboardInsets;
    private final @Nullable WindowInsetsConsumer mWindowInsetsConsumer;
    private boolean mBottomControlsAreVisible;
    private boolean mContentViewScrolling;
    private boolean mPadAdjustersUpdatePending;
    private int mBottomControlsHeight;

    // TODO(crbug.com/498302496): Consolidate TopInsetProvider.Observer with
    // EdgeToEdgeSupplier.ChangeObserver once TopInsetCoordinator is fully deprecated.
    private final ObserverList<TopInsetProvider.Observer> mTopInsetObservers = new ObserverList<>();
    private final boolean mIsEdgeToEdgeRefactorEnabled;
    private boolean mIsPageOptedIntoTopEdgeToEdge;
    private boolean mConsumeTopInset;
    private boolean mIsDrawingFullTopEdgeToEdge;
    private boolean mIsConsumingSideDisplayCutout;
    // Tracks whether the Hub layout is showing or transitioning. Initialized on LayoutManager
    // attachment and updated on onStartedShowing/onFinishedShowing, then cleared in
    // onFinishedHiding(LayoutType.HUB) before LayoutManager#getActiveLayoutType() switches to
    // LayoutType.BROWSING so the synchronous retriggerOnApplyWindowInsets() sees the cleared state
    // (explaining why this cannot be replaced with mLayoutManager.getActiveLayoutType() == HUB).
    private boolean mIsTabSwitcherShowing;
    private boolean mStatusIndicatorVisible;
    private @Nullable HomepageStateListener mHomepageStateListener;

    private final SideUiObserver mSideUiObserver =
            new SideUiObserver() {
                @Override
                public void onSideUiSpecsChangeStarted(
                        SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
                    // Stop consuming the side display cutout before a SideUI slides in, so that it
                    // never draws over the cutout. When a SideUI closes, wait for the change to
                    // complete.
                    if (hasReservedWidth(sideUiSpecs)) {
                        setIsSideUiReservingWidth(true);
                    }
                }

                @Override
                public void onSideUiSpecsChangeCompleted(
                        SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
                    setIsSideUiReservingWidth(hasReservedWidth(sideUiSpecs));
                }
            };
    private @Nullable SideUiStateProvider mSideUiStateProvider;
    private @Nullable CallbackController mSideUiCallbackController;

    /** Whether any SideUI reserves width. If true, the side display cutout is not consumed. */
    private boolean mIsSideUiReservingWidth;

    /**
     * Creates an implementation of the EdgeToEdgeController that will use the Android APIs to allow
     * drawing under the System Gesture Navigation Bar.
     *
     * @param activity The activity to update to allow drawing under System Bars.
     * @param windowAndroid The current {@link WindowAndroid} to allow drawing under System Bars.
     * @param tabObservableSupplier A supplier for Tab changes so this implementation can adjust
     *     whether to draw under or not for each page.
     * @param edgeToEdgeOsWrapper An optional wrapper for OS calls for testing etc.
     * @param edgeToEdgeManager Provides the edge-to-edge state and allows for requests to draw
     *     edge-to-edge.
     * @param browserControlsStateProvider Provides the state of the BrowserControls for Totally
     *     Edge to Edge.
     * @param layoutManagerSupplier The supplier to {@link LayoutManager} for checking the active
     *     layout type.
     * @param fullscreenManager The {@link FullscreenManager} for checking the fullscreen state.
     * @param sideUiStateProviderSupplier Supplies the {@link SideUiStateProvider}, or null if no
     *     SideUI can show. The side display cutout is not consumed while a SideUI shows.
     */
    public EdgeToEdgeControllerImpl(
            Activity activity,
            WindowAndroid windowAndroid,
            NullableObservableSupplier<Tab> tabObservableSupplier,
            @Nullable EdgeToEdgeOSWrapper edgeToEdgeOsWrapper,
            EdgeToEdgeManager edgeToEdgeManager,
            BrowserControlsStateProvider browserControlsStateProvider,
            MonotonicObservableSupplier<LayoutManager> layoutManagerSupplier,
            FullscreenManager fullscreenManager,
            @Nullable OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier) {
        mActivity = activity;
        mWindowAndroid = windowAndroid;
        mEdgeToEdgeManager = edgeToEdgeManager;
        mPxToDp = 1.f / mActivity.getResources().getDisplayMetrics().density;
        mDisablePaddingRootView = EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled();

        mEdgeToEdgeOsWrapper =
                edgeToEdgeOsWrapper == null && !mDisablePaddingRootView
                        ? new EdgeToEdgeOSWrapperImpl()
                        : edgeToEdgeOsWrapper;
        mTabSupplierObserver =
                new TabSupplierObserver(tabObservableSupplier) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        onTabSwitched(tab);
                    }
                };
        mTabObserver =
                new TabObserver() {
                    @Override
                    public void onContentChanged(Tab tab) {
                        if (tab == null || tab != mCurrentTab) {
                            return;
                        }
                        drawToEdge();
                        EdgeToEdgeControllerImpl.this.onContentViewScrollingStateChanged(
                                /* scrolling= */ false);
                        if (tab.getWebContents() != null) {
                            updateWebContentsObserver(tab);
                        }
                    }

                    @Override
                    public void onCrash(Tab tab) {
                        EdgeToEdgeControllerImpl.this.onContentViewScrollingStateChanged(
                                /* scrolling= */ false);
                    }

                    @Override
                    public void onHidden(Tab tab, @TabHidingType int type) {
                        EdgeToEdgeControllerImpl.this.onContentViewScrollingStateChanged(
                                /* scrolling= */ false);
                    }

                    @Override
                    public void onContentViewScrollingStateChanged(boolean scrolling) {
                        EdgeToEdgeControllerImpl.this.onContentViewScrollingStateChanged(scrolling);
                    }

                    @Override
                    public void onPageLoadFinished(Tab tab, GURL url) {
                        assert tab == mCurrentTab;
                        recordTopScalpPageLoadState(tab);
                    }
                };
        mBrowserControlsStateProvider = browserControlsStateProvider;
        mBrowserControlsStateProvider.addObserver(this);

        mLayoutManagerSupplier = layoutManagerSupplier;
        mLayoutManagerSupplier.addSyncObserverAndPostIfNonNull(mOnLayoutManagerCallback);
        mLayoutManager = layoutManagerSupplier.get();
        if (mLayoutManager != null) {
            mLayoutManager.addObserver(this);
            mIsTabSwitcherShowing = mLayoutManager.getActiveLayoutType() == LayoutType.HUB;
        }

        mFullscreenManager = fullscreenManager;
        mFullscreenManager.addObserver(this);

        InsetObserver insetObserver = mWindowAndroid.getInsetObserver();
        assert insetObserver != null
                : "The EdgeToEdgeControllerImpl needs access to a valid InsetObserver to listen to"
                        + " the system insets!";
        mInsetObserver = insetObserver;
        mWindowInsetsConsumer = this::handleWindowInsets;
        mInsetObserver.addInsetsConsumer(
                mWindowInsetsConsumer, InsetConsumerSource.EDGE_TO_EDGE_CONTROLLER_IMPL);
        mIsBottomChinEnabled = isBottomChinSupportedByConfiguration(mActivity, mInsetObserver);
        mIsEdgeToEdgeRefactorEnabled = EdgeToEdgeUtils.isEdgeToEdgeRefactorEnabled();

        mEdgeToEdgeStateProvider = mEdgeToEdgeManager.getEdgeToEdgeStateProvider();
        assert mEdgeToEdgeStateProvider != null
                : "The EdgeToEdgeManager needs to provide a valid EdgeToEdgeStateProvider!";
        mEdgeToEdgeToken = mEdgeToEdgeStateProvider.acquireEdgeToEdgeToken();
        assert mEdgeToEdgeToken != TokenHolder.INVALID_TOKEN
                : "The edge-to-edge token should be valid after acquisition!";

        // Any padding to make the content fit the window insets has not yet been applied, so by
        // default, the content is not yet fitting the window insets. The signal should be set to
        // false for now, and updated later if padding gets applied.
        mEdgeToEdgeManager.setContentFitsWindowInsets(false);

        if (mIsEdgeToEdgeRefactorEnabled) {
            mHomepageStateListener =
                    new NtpCustomizationConfigManager.HomepageStateListener() {
                        @Override
                        public void onBackgroundImageChanged(
                                Bitmap originalBitmap,
                                BackgroundImageInfo backgroundImageInfo,
                                boolean fromInitialization,
                                @NtpBackgroundType int oldType,
                                @NtpBackgroundType int newType) {
                            onNtpBackgroundChanged(fromInitialization, oldType, newType);
                        }

                        @Override
                        public void onBackgroundColorChanged(
                                @Nullable NtpThemeColorInfo ntpThemeColorInfo,
                                @ColorInt int backgroundColor,
                                boolean fromInitialization,
                                @NtpBackgroundType int oldType,
                                @NtpBackgroundType int newType) {
                            onNtpBackgroundChanged(fromInitialization, oldType, newType);
                        }

                        @Override
                        public void onBackgroundReset(@NtpBackgroundType int oldType) {
                            onNtpBackgroundReset(oldType);
                        }
                    };
            NtpCustomizationConfigManager manager = NtpCustomizationConfigManager.getInstance();
            manager.addListener(mHomepageStateListener, activity, /* skipNotify= */ false);
        }

        if (sideUiStateProviderSupplier != null) {
            // The supplier posts the callback if the provider is already available, so read the
            // first state from the return value. The retrigger below applies it.
            CallbackController callbackController = new CallbackController();
            mSideUiCallbackController = callbackController;
            SideUiStateProvider sideUiStateProvider =
                    sideUiStateProviderSupplier.onAvailable(
                            callbackController.makeCancelable(
                                    this::onSideUiStateProviderAvailable));
            if (sideUiStateProvider != null) {
                observeSideUiStateProvider(sideUiStateProvider);
            }
        }

        updateTopEdgeState(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(mCurrentTab));
        // retriggerOnApplyWindowInsets to populate all the initial state.
        mIsPageOptedIntoBottomEdgeToEdge =
                EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(mCurrentTab);
        mInsetObserver.retriggerOnApplyWindowInsets();
    }

    @VisibleForTesting
    static boolean isBottomChinSupportedByConfiguration(
            Activity activity, InsetObserver insetObserver) {
        if (shouldMonitorConfigurationChanges()) {
            return EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(activity)
                    && EdgeToEdgeUtils.doAllInsetsIndicateGestureNavigation(
                            insetObserver.getLastRawWindowInsets());
        }
        return EdgeToEdgeUtils.isEdgeToEdgeBottomChinSupportedByDevice(activity);
    }

    @VisibleForTesting
    void onTabSwitched(@Nullable Tab tab) {
        if (mCurrentTab != null) mCurrentTab.removeObserver(mTabObserver);
        mCurrentTab = tab;
        if (tab != null) {
            tab.addObserver(mTabObserver);
            if (tab.getWebContents() != null) {
                updateWebContentsObserver(tab);
            }
        }

        drawToEdge();
        onContentViewScrollingStateChanged(/* scrolling= */ false);
    }

    @Override
    public void addObserver(TopInsetProvider.Observer observer) {
        mTopInsetObservers.addObserver(observer);
        @LayoutType
        int activeLayoutType =
                mLayoutManager != null ? mLayoutManager.getActiveLayoutType() : LayoutType.NONE;
        observer.onToEdgeChange(mSystemInsets.top, isDrawingToTopEdge(), activeLayoutType);
    }

    @Override
    public void removeObserver(TopInsetProvider.Observer observer) {
        mTopInsetObservers.removeObserver(observer);
    }

    @Override
    public boolean isDrawingToTopEdge() {
        assert !mConsumeTopInset || mIsEdgeToEdgeRefactorEnabled
                : "Top inset should not be consumed when edge-to-edge top inset is disabled";
        return mConsumeTopInset;
    }

    private boolean shouldDrawTopEdgeToEdge(@Nullable Tab tab) {
        if (!EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity) || mStatusIndicatorVisible) {
            return false;
        }
        // Suppress top edge-to-edge while Hub is showing (including Hub transitions) so
        // HubContainerView does not receive top-inset padding while root top padding is retained.
        // onFinishedHiding(LayoutType.HUB) clears this flag and retriggers insets atomically.
        if (mIsTabSwitcherShowing) {
            return false;
        }
        return isPageOptedIntoTopEdgeToEdge(tab);
    }

    private boolean isPageOptedIntoTopEdgeToEdge(@Nullable Tab tab) {
        if (mIsPageOptedIntoTopEdgeToEdge) {
            return true;
        }
        // Preserves TopInsetCoordinator parity: During initial tab creation with an NTP URL,
        // tab.isNativePage() is temporarily false before the NewTabPage object is instantiated.
        // Check if the tab is a regular NTP with a customized background so insets are consumed
        // immediately during tab creation without waiting for the NativePage to initialize.
        if (EdgeToEdgeUtils.isRegularNtp(tab)) {
            return NtpCustomizationConfigManager.getInstance().getBackgroundType()
                    != NtpBackgroundType.DEFAULT;
        }
        return false;
    }

    private void recordTopScalpPageLoadState(Tab tab) {
        if (!EdgeToEdgeUtils.isTopEdgeToEdgeEnabled() || tab.isCustomTab()) {
            return;
        }

        boolean supportedConfig = EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity);
        boolean fullTopEdgeToEdge = EdgeToEdgeUtils.tabShouldDrawFullTopEdgeToEdge(tab);
        boolean optedIn = fullTopEdgeToEdge || isPageOptedIntoTopEdgeToEdge(tab);
        if (!supportedConfig) {
            if (optedIn) {
                EdgeToEdgeUtils.recordTopScalpPageLoadState(
                        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_UNSUPPORTED_CONFIG);
            }
            return;
        }

        @TopScalpPageLoadState int state;
        if (mFullscreenManager != null && mFullscreenManager.getPersistentFullscreenMode()) {
            state = TopScalpPageLoadState.DISABLED_IN_FULLSCREEN;
        } else if (optedIn) {
            if (mStatusIndicatorVisible) {
                state = TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_STATUS_INDICATOR;
            } else if (fullTopEdgeToEdge) {
                state = TopScalpPageLoadState.FULL_TOP_EDGE_TO_EDGE_NO_SCALP;
            } else {
                state = TopScalpPageLoadState.OPTED_IN_SCROLLABLE_SCALP;
            }
        } else {
            state = TopScalpPageLoadState.DEFAULT_FIXED_SCALP;
        }
        EdgeToEdgeUtils.recordTopScalpPageLoadState(state);
    }

    /**
     * Updates whether the system is drawing edge-to-edge on the top based on {@code
     * pageOptedIntoTopEdgeToEdge} and the current tab.
     *
     * @param pageOptedIntoTopEdgeToEdge Whether the page is opted into top edge-to-edge.
     * @return Whether the top edge-to-edge state changed.
     */
    private boolean updateTopEdgeState(boolean pageOptedIntoTopEdgeToEdge) {
        mIsPageOptedIntoTopEdgeToEdge = pageOptedIntoTopEdgeToEdge;
        boolean wasDrawingToTopEdge = isDrawingToTopEdge();
        mConsumeTopInset = shouldDrawTopEdgeToEdge(mCurrentTab);
        boolean changedTopEdge = wasDrawingToTopEdge != isDrawingToTopEdge();

        boolean wasDrawingFullTopEdgeToEdge = mIsDrawingFullTopEdgeToEdge;
        mIsDrawingFullTopEdgeToEdge = tabShouldDrawFullTopEdgeToEdge();
        boolean changedFullTopEdge = wasDrawingFullTopEdgeToEdge != mIsDrawingFullTopEdgeToEdge;

        boolean changedSideCutout = updateSideDisplayCutoutState();

        return changedTopEdge || changedFullTopEdge || changedSideCutout;
    }

    private void drawToTopEdge() {
        drawToTopEdge(EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(mCurrentTab));
    }

    /**
     * Updates the top edge-to-edge state, applies root view padding and observer notifications if
     * changed, and retriggers window insets.
     *
     * @param pageOptedIntoTopEdgeToEdge Whether the page is opted into top edge-to-edge.
     */
    private void drawToTopEdge(boolean pageOptedIntoTopEdgeToEdge) {
        boolean topEdgeChanged = updateTopEdgeState(pageOptedIntoTopEdgeToEdge);
        applyEdgeStateChanges(topEdgeChanged);
        if (mInsetObserver != null) {
            mInsetObserver.retriggerOnApplyWindowInsets();
        }
    }

    private void notifyTopInsetObservers() {
        @LayoutType
        int activeLayoutType =
                mLayoutManager != null ? mLayoutManager.getActiveLayoutType() : LayoutType.NONE;
        // Notify top inset observers even in the Hub with a null tab so ToolbarPositionController
        // can clear stale NTP top padding when entering the Hub (preventing double top-inset
        // padding on the toolbar/profile icon during Hub transitions) while keeping pad adjusters
        // synchronized.
        for (var observer : mTopInsetObservers) {
            observer.onToEdgeChange(mSystemInsets.top, isDrawingToTopEdge(), activeLayoutType);
        }
        boolean shouldPadTop = shouldPadTopAdjusters();
        for (var adjuster : mPadAdjusters) {
            adjuster.overrideTopInset(shouldPadTop ? mSystemInsets.top : 0);
        }
    }

    /**
     * Notifies registered {@link ChangeObserver}s when either top or bottom edge-to-edge state (or
     * window state) changes.
     */
    private void notifyEdgeChangeObservers() {
        for (var observer : mEdgeChangeObservers) {
            observer.onToEdgeChange(
                    mSystemInsets.bottom, mIsDrawingToBottomEdge, mIsPageOptedIntoBottomEdgeToEdge);
        }
    }

    @Override
    public void setStatusIndicatorVisible(boolean visible) {
        if (mStatusIndicatorVisible == visible) return;
        mStatusIndicatorVisible = visible;
        drawToTopEdge(mIsPageOptedIntoTopEdgeToEdge);
    }

    @VisibleForTesting
    void onNtpBackgroundChanged(
            boolean fromInitialization,
            @NtpBackgroundType int oldType,
            @NtpBackgroundType int newType) {
        if (oldType == newType) return;

        boolean shouldRefreshWindowInsets = oldType == NtpBackgroundType.DEFAULT;
        if (fromInitialization || !shouldRefreshWindowInsets) return;

        drawToTopEdge();
    }

    @VisibleForTesting
    void onNtpBackgroundReset(@NtpBackgroundType int oldType) {
        if (oldType == NtpBackgroundType.DEFAULT) return;

        drawToTopEdge();
    }

    @Override
    public void registerAdjuster(EdgeToEdgePadAdjuster adjuster) {
        mPadAdjusters.addObserver(adjuster);
        boolean shouldPad = shouldPadAdjusters();
        adjuster.overrideBottomInset(shouldPad ? mSystemInsets.bottom : 0);
        adjuster.overrideTopInset(shouldPadTopAdjusters() ? mSystemInsets.top : 0);
    }

    @Override
    public void unregisterAdjuster(EdgeToEdgePadAdjuster adjuster) {
        mPadAdjusters.removeObserver(adjuster);
    }

    @Override
    public void registerObserver(ChangeObserver changeObserver) {
        mEdgeChangeObservers.addObserver(changeObserver);
    }

    @Override
    public void unregisterObserver(ChangeObserver changeObserver) {
        mEdgeChangeObservers.removeObserver(changeObserver);
    }

    @Override
    public int getBottomInset() {
        return mIsDrawingToBottomEdge ? (int) Math.ceil(mSystemInsets.bottom * mPxToDp) : 0;
    }

    @Override
    public int getBottomInsetPx() {
        return mIsDrawingToBottomEdge ? mSystemInsets.bottom : 0;
    }

    @Override
    public int getSystemBottomInsetPx() {
        return mSystemInsets.bottom;
    }

    @Override
    public int getSystemTopInsetPx() {
        return mSystemInsets.top;
    }

    @Override
    public boolean isDrawingToEdge() {
        return mIsDrawingToBottomEdge;
    }

    @Override
    public boolean isPageOptedIntoEdgeToEdge() {
        return mIsPageOptedIntoBottomEdgeToEdge;
    }

    @Override
    public boolean tabShouldDrawFullTopEdgeToEdge() {
        return isDrawingToTopEdge() && EdgeToEdgeUtils.tabShouldDrawFullTopEdgeToEdge(mCurrentTab);
    }

    // BrowserControlsStateProvider.Observer

    @Override
    public void onControlsOffsetChanged(
            int topOffset,
            int topControlsMinHeightOffset,
            boolean topControlsMinHeightChanged,
            int bottomOffset,
            int bottomControlsMinHeightOffset,
            boolean bottomControlsMinHeightChanged,
            boolean requestNewFrame,
            boolean isVisibilityForced) {
        updateBrowserControlsVisibility(
                mBottomControlsHeight > 0 && bottomOffset < mBottomControlsHeight);
    }

    @Override
    public void onBottomControlsHeightChanged(
            int bottomControlsHeight, int bottomControlsMinHeight) {
        // The bottom controls are shown / hidden from the user by changing the height, rather than
        // changing view visibility.
        mBottomControlsHeight = bottomControlsHeight;
        updateBrowserControlsVisibility(bottomControlsHeight > 0);
        adjustEdgePaddings();
        pushSafeAreaInsetUpdate();
    }

    @VisibleForTesting
    void onContentViewScrollingStateChanged(boolean scrolling) {
        if (mContentViewScrolling == scrolling) return;
        mContentViewScrolling = scrolling;
        if (!scrolling && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            if (mPadAdjustersUpdatePending) {
                updatePadAdjusters();
            }
        }
    }

    // LayoutStateProvider.LayoutStateObserver

    @Override
    public void onStartedShowing(int layoutType) {
        boolean wasTabSwitcherShowing = mIsTabSwitcherShowing;
        mIsTabSwitcherShowing = layoutType == LayoutType.HUB;
        if (wasTabSwitcherShowing != mIsTabSwitcherShowing) {
            drawToEdge(mIsPageOptedIntoTopEdgeToEdge, mIsPageOptedIntoBottomEdgeToEdge);
        } else {
            drawToBottomEdge(mIsPageOptedIntoBottomEdgeToEdge, false);
        }
    }

    @Override
    public void onFinishedShowing(int layoutType) {
        mIsTabSwitcherShowing = layoutType == LayoutType.HUB;
    }

    @Override
    public void onFinishedHiding(int layoutType) {
        if (layoutType == LayoutType.HUB) {
            mIsTabSwitcherShowing = false;
            // Retrigger window insets when exiting Hub to ensure insets are accurately applied.
            // If performance issues arise from retriggering on every Hub exit, consider tracking
            // whether the transition is specifically to a tab with top edge-to-edge support.
            if (mInsetObserver != null) {
                mInsetObserver.retriggerOnApplyWindowInsets();
            }
        }
    }

    // FullscreenManager.Observer
    @Override
    public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
        drawToBottomEdge(mIsPageOptedIntoBottomEdgeToEdge, /* changedWindowState= */ true);
    }

    @Override
    public void onExitFullscreen(Tab tab) {
        drawToBottomEdge(mIsPageOptedIntoBottomEdgeToEdge, /* changedWindowState= */ true);
    }

    private View getContentView() {
        return mActivity.findViewById(ROOT_UI_VIEW_ID);
    }

    private void updateBrowserControlsVisibility(boolean visible) {
        if (mBottomControlsAreVisible == visible) {
            return;
        }
        mBottomControlsAreVisible = visible;
        if (mContentViewScrolling && ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            mPadAdjustersUpdatePending = true;
            return;
        }
        updatePadAdjusters();
    }

    /**
     * Updates our private WebContentsObserver member to point to the given Tab's WebContents.
     * Destroys any previous member.
     *
     * @param tab The {@link Tab} whose {@link WebContents} we want to observe.
     */
    private void updateWebContentsObserver(Tab tab) {
        if (mWebContentsObserver != null) mWebContentsObserver.observe(null);
        mWebContentsObserver =
                new WebContentsObserver(tab.getWebContents()) {
                    @Override
                    public void viewportFitChanged(@ViewportFit.EnumType int value) {
                        drawToEdge(
                                EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(mCurrentTab, value),
                                EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(
                                        mCurrentTab, value));
                    }

                    @Override
                    public void safeAreaConstraintChanged(boolean hasConstraint) {
                        updateSafeAreaConstraint(hasConstraint);
                    }
                };
    }

    private void updateLayoutStateProvider(
            @Nullable LayoutManager newValue, @Nullable LayoutManager oldValue) {
        if (newValue == mLayoutManager) return;
        if (oldValue != null) {
            oldValue.removeObserver(this);
        }
        if (newValue != null) {
            newValue.addObserver(this);
        }
        boolean wasTabSwitcherShowing = mIsTabSwitcherShowing;
        mIsTabSwitcherShowing =
                newValue != null && newValue.getActiveLayoutType() == LayoutType.HUB;
        mLayoutManager = newValue;
        if (wasTabSwitcherShowing != mIsTabSwitcherShowing) {
            drawToEdge(
                    mIsPageOptedIntoTopEdgeToEdge,
                    EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(mCurrentTab));
        } else {
            drawToBottomEdge(
                    EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(mCurrentTab),
                    /* changedWindowState= */ false);
        }
    }

    private void drawToEdge() {
        drawToEdge(
                EdgeToEdgeUtils.tabSupportsTopEdgeToEdge(mCurrentTab),
                EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(mCurrentTab));
    }

    /**
     * Updates both top and bottom edge-to-edge states, applies root view padding, safe area inset,
     * and pad adjuster updates as needed, notifies {@link ChangeObserver}s at most once, and
     * retriggers window insets if the top edge-to-edge state changed.
     *
     * @param pageOptedIntoTopEdgeToEdge Whether the page is opted into top edge-to-edge.
     * @param pageOptedIntoBottomEdgeToEdge Whether the page is opted into bottom edge-to-edge.
     */
    private void drawToEdge(
            boolean pageOptedIntoTopEdgeToEdge, boolean pageOptedIntoBottomEdgeToEdge) {
        boolean topEdgeChanged = updateTopEdgeState(pageOptedIntoTopEdgeToEdge);
        boolean bottomEdgeChanged =
                updateBottomEdgeState(
                        pageOptedIntoBottomEdgeToEdge, /* changedWindowState= */ false);
        applyEdgeStateChanges(topEdgeChanged || bottomEdgeChanged);
        // Only retrigger when the top edge-to-edge state changes to avoid unnecessary retriggers.
        if (topEdgeChanged && mInsetObserver != null) {
            mInsetObserver.retriggerOnApplyWindowInsets();
        }
    }

    /**
     * Conditionally draws the given View ToEdge or ToNormal on the bottom based on the {@code
     * pageOptedIntoBottomEdgeToEdge} param.
     *
     * @param pageOptedIntoBottomEdgeToEdge Whether the page is opted into bottom edge-to-edge.
     * @param changedWindowState Whether this method is called due to window state changed (e.g.
     *     windowInsets updated, window goes into fullscreen mode).
     */
    @VisibleForTesting
    void drawToBottomEdge(boolean pageOptedIntoBottomEdgeToEdge, boolean changedWindowState) {
        boolean bottomEdgeChanged =
                updateBottomEdgeState(pageOptedIntoBottomEdgeToEdge, changedWindowState);
        boolean sideCutoutChanged = updateSideDisplayCutoutState();
        applyEdgeStateChanges(bottomEdgeChanged);
        // Side display cutout consumption is restricted to LayoutType.BROWSING. On in-app layout
        // transitions (!changedWindowState, e.g. BROWSING <-> HUB where onFinishedHiding(HUB) runs
        // before getActiveLayoutType() updates), Android does not dispatch new WindowInsets:
        if (sideCutoutChanged && !changedWindowState) {
            // applyEdgeStateChanges(true) already called pushSafeAreaInsetUpdate().
            if (!bottomEdgeChanged) {
                pushSafeAreaInsetUpdate();
            }
            // Retrigger the WindowInsetsConsumer chain (not done by applyEdgeStateChanges()) so
            // handleWindowInsets() updates left/right displayCutout consumption and
            // EdgeToEdgeLayoutCoordinator.onApplyWindowInsets updates root-view pillarboxing.
            if (mInsetObserver != null) {
                mInsetObserver.retriggerOnApplyWindowInsets();
            }
        }
    }

    /**
     * Updates whether the system is drawing edge-to-edge on the bottom based on {@code
     * pageOptedIntoBottomEdgeToEdge} and the current configuration.
     *
     * @param pageOptedIntoBottomEdgeToEdge Whether the page is opted into bottom edge-to-edge.
     * @param changedWindowState Whether this method is called due to window state changed (e.g.
     *     windowInsets updated, window goes into fullscreen mode).
     * @return Whether bottom edge-to-edge state or window state changed.
     */
    private boolean updateBottomEdgeState(
            boolean pageOptedIntoBottomEdgeToEdge, boolean changedWindowState) {
        final boolean isChinEnabled =
                isBottomChinSupportedByConfiguration(mActivity, mInsetObserver);

        if (!isChinEnabled && !mIsEdgeToEdgeRefactorEnabled) {
            EdgeToEdgeUtils.recordDrawToEdgeInUnsupportedConfig(changedWindowState);
        }

        // Exit early if there is a tappable navbar (3-button) as bottom edge to edge should not
        // function when 3-button nav is enabled, unless top edge to edge is enabled.
        if (!shouldMonitorConfigurationChanges()
                && EdgeToEdgeUtils.hasTappableNavigationBar(mActivity.getWindow())
                && !mIsEdgeToEdgeRefactorEnabled) {
            return false;
        }

        @LayoutType
        int currentLayoutType =
                mLayoutManager != null ? mLayoutManager.getActiveLayoutType() : LayoutType.NONE;
        boolean shouldDrawToBottomEdge =
                EdgeToEdgeUtils.shouldDrawToBottomEdge(
                        pageOptedIntoBottomEdgeToEdge, currentLayoutType, mSystemInsets.bottom);
        shouldDrawToBottomEdge &= isChinEnabled;
        pageOptedIntoBottomEdgeToEdge &= isChinEnabled;

        boolean changedPageOptedIn =
                pageOptedIntoBottomEdgeToEdge != mIsPageOptedIntoBottomEdgeToEdge;
        boolean changedDrawToBottomEdge = shouldDrawToBottomEdge != mIsDrawingToBottomEdge;
        mIsPageOptedIntoBottomEdgeToEdge = pageOptedIntoBottomEdgeToEdge;
        mIsDrawingToBottomEdge = shouldDrawToBottomEdge;

        if (changedPageOptedIn) {
            Log.v(
                    TAG,
                    "Switching %s",
                    (mIsPageOptedIntoBottomEdgeToEdge
                            ? "Opted into EdgeToEdge"
                            : "Not opted into EdgeToEdge"));
        }

        if (changedDrawToBottomEdge) {
            Log.v(TAG, "Switching %s", (mIsDrawingToBottomEdge ? "ToEdge" : "ToNormal"));
        }

        return changedPageOptedIn || changedDrawToBottomEdge || changedWindowState;
    }

    /**
     * Applies root view padding, safe area inset, pad adjuster, and observer side effects after top
     * and/or bottom edge-to-edge state updates.
     */
    private void applyEdgeStateChanges(boolean edgeChanged) {
        if (edgeChanged) {
            adjustEdgePaddings();
            pushSafeAreaInsetUpdate();
            updatePadAdjusters();
            notifyEdgeChangeObservers();
        }
        updateSafeAreaConstraint(EdgeToEdgeUtils.hasSafeAreaConstraintForTab(mCurrentTab));
    }

    private void updateSafeAreaConstraint(boolean hasConstraint) {
        if (mHasSafeAreaConstraint == hasConstraint) return;
        mHasSafeAreaConstraint = hasConstraint;
        for (var observer : mEdgeChangeObservers) {
            observer.onSafeAreaConstraintChanged(mHasSafeAreaConstraint);
        }
    }

    @VisibleForTesting
    WindowInsetsCompat handleWindowInsets(View rootView, WindowInsetsCompat windowInsets) {
        boolean changedWindowState = false;
        boolean switchedToUnsupportedConfig = false;
        if (mIsBottomChinEnabled
                != isBottomChinSupportedByConfiguration(mActivity, mInsetObserver)) {
            Log.v(
                    TAG,
                    "Switching supported configuration from %s",
                    (mIsBottomChinEnabled
                            ? "supported to unsupported"
                            : "unsupported to supported"));
            switchedToUnsupportedConfig = mIsBottomChinEnabled;
            mIsBottomChinEnabled = isBottomChinSupportedByConfiguration(mActivity, mInsetObserver);
            EdgeToEdgeUtils.recordSupportedConfigurationSwitch(mIsBottomChinEnabled);
            if (mCurrentTab != null) {
                mIsPageOptedIntoBottomEdgeToEdge =
                        EdgeToEdgeUtils.isPageOptedIntoBottomEdgeToEdge(mCurrentTab)
                                && mIsBottomChinEnabled;
            }
            changedWindowState = true;
        }
        if (mIsBottomChinEnabled) {
            EdgeToEdgeUtils.verifyInsetsInSupportedConfiguration(windowInsets);
        }

        // Exit early if there is a tappable navbar (3-button) as bottom edge to edge should not
        // function when 3-button nav is enabled, unless top edge to edge is enabled.
        if (!shouldMonitorConfigurationChanges()
                && !mIsEdgeToEdgeRefactorEnabled
                && EdgeToEdgeUtils.hasTappableNavigationBar(mActivity.getWindow())) {
            return windowInsets;
        }

        Insets originalSystemInsets = mSystemInsets;
        Insets newInsets =
                getSystemInsets(windowInsets, mInsetObserver.hasSeenNonZeroNavigationBarInsets());
        Insets newKeyboardInsets = windowInsets.getInsets(WindowInsetsCompat.Type.ime());
        Insets rawDisplayCutout = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout());
        Insets newDisplayCutoutInsets;
        if (EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()) {
            newDisplayCutoutInsets = rawDisplayCutout;
        } else if (mIsEdgeToEdgeRefactorEnabled) {
            // Under the refactor alone (without web top edge-to-edge), native pages such as
            // customized NTPs still draw to the top edge and consume displayCutout.top (clearing
            // InsetObserver's mDisplayCutoutRect.top), while side display cutouts are never
            // consumed. Track rawDisplayCutout.top so pushSafeAreaInsetUpdate() accounts for a top
            // cutout deeper than statusBars().top.
            newDisplayCutoutInsets = Insets.of(0, rawDisplayCutout.top, 0, 0);
        } else {
            newDisplayCutoutInsets = Insets.NONE;
        }

        if (updateVisibilityRects(rootView)
                || !newInsets.equals(originalSystemInsets)
                || !newKeyboardInsets.equals(mKeyboardInsets)
                || !newDisplayCutoutInsets.equals(mDisplayCutoutInsets)) {
            mSystemInsets = newInsets;
            mKeyboardInsets = newKeyboardInsets;
            mDisplayCutoutInsets = newDisplayCutoutInsets;

            // When a foldable goes to/from tablet mode we must reassess.
            // TODO(https://crbug.com/325356134) Find a cleaner check and remedy.
            mIsPageOptedIntoBottomEdgeToEdge =
                    mIsPageOptedIntoBottomEdgeToEdge
                            && isBottomChinSupportedByConfiguration(mActivity, mInsetObserver);

            changedWindowState = true;
        }

        boolean topEdgeChanged = false;
        if (mIsEdgeToEdgeRefactorEnabled) {
            topEdgeChanged = updateTopEdgeState(mIsPageOptedIntoTopEdgeToEdge);
            notifyTopInsetObservers();
        }

        // Note that we cannot update bottom edge state earlier since we need the system
        // insets.
        boolean bottomEdgeChanged =
                changedWindowState
                        && updateBottomEdgeState(
                                mIsPageOptedIntoBottomEdgeToEdge, /* changedWindowState= */ true);
        applyEdgeStateChanges(topEdgeChanged || bottomEdgeChanged);

        // Signal: When configuration is changed, did we pad the system correctly.
        if (switchedToUnsupportedConfig) {
            EdgeToEdgeUtils.recordConfigurationSwitchScenario(
                    originalSystemInsets, newInsets, mAppliedContentViewPadding);
        }

        @ConsumeInset int insetsToConsume = ConsumeInset.NONE;
        boolean consumeTopInsets =
                mIsEdgeToEdgeRefactorEnabled
                        ? shouldConsumeTopInsets()
                        : (mAppliedContentViewPadding.top == 0);
        if (consumeTopInsets) {
            insetsToConsume |= ConsumeInset.TOP;
        }
        if (mAppliedContentViewPadding.bottom == 0) {
            insetsToConsume |= ConsumeInset.BOTTOM;
        }
        if (shouldConsumeLeftInsets()) {
            insetsToConsume |= ConsumeInset.LEFT;
        }
        if (shouldConsumeRightInsets()) {
            insetsToConsume |= ConsumeInset.RIGHT;
        }
        if (shouldConsumeDisplayCutout()) {
            insetsToConsume |= ConsumeInset.DISPLAY_CUTOUT;
        }
        return consumeWindowInsets(windowInsets, insetsToConsume);
    }

    // Consume top insets when in persistent fullscreen, when top edge-to-edge is enabled
    // (so the top scalp always manages the top inset), or under the refactor when drawing to
    // the top edge.
    private boolean shouldConsumeTopInsets() {
        if (mFullscreenManager != null && mFullscreenManager.getPersistentFullscreenMode()) {
            return true;
        }
        if (EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)) {
            return true;
        }
        return isDrawingToTopEdge();
    }

    private boolean shouldConsumeDisplayCutout() {
        if (!mIsEdgeToEdgeRefactorEnabled) {
            return false;
        }
        if (mFullscreenManager != null && mFullscreenManager.getPersistentFullscreenMode()) {
            return false;
        }
        return shouldConsumeTopInsets();
    }

    private boolean shouldConsumeLeftInsets() {
        return mAppliedContentViewPadding.left == 0 && shouldConsumeSideDisplayCutout();
    }

    private boolean shouldConsumeRightInsets() {
        return mAppliedContentViewPadding.right == 0 && shouldConsumeSideDisplayCutout();
    }

    private boolean updateSideDisplayCutoutState() {
        boolean shouldConsume = shouldConsumeSideDisplayCutout();
        if (mIsConsumingSideDisplayCutout == shouldConsume) {
            return false;
        }
        mIsConsumingSideDisplayCutout = shouldConsume;
        return true;
    }

    private boolean shouldConsumeSideDisplayCutout() {
        if (!EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                || !EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity)) {
            return false;
        }
        if (mFullscreenManager.getPersistentFullscreenMode()) {
            return false;
        }
        @LayoutType
        int activeLayoutType =
                mLayoutManager != null ? mLayoutManager.getActiveLayoutType() : LayoutType.NONE;
        if (activeLayoutType != LayoutType.BROWSING) {
            return false;
        }
        // Keep the pillarbox while a SideUI reserves width, so that it never draws over the cutout.
        if (mIsSideUiReservingWidth) {
            return false;
        }
        // Only consume side cutouts on web pages opted into viewport-fit=cover (for non-native
        // tabs, mIsPageOptedIntoTopEdgeToEdge is true iff the page has viewport-fit=cover).
        return mCurrentTab != null && !mCurrentTab.isNativePage() && mIsPageOptedIntoTopEdgeToEdge;
    }

    /**
     * Updates the side display cutout state. If it changed, pushes the new safe area insets and
     * retriggers the window insets, so that the root view pillarbox is updated.
     */
    private void applySideDisplayCutoutChange() {
        if (!updateSideDisplayCutoutState()) return;
        pushSafeAreaInsetUpdate();
        if (mInsetObserver != null) {
            mInsetObserver.retriggerOnApplyWindowInsets();
        }
    }

    private void onSideUiStateProviderAvailable(SideUiStateProvider sideUiStateProvider) {
        // The constructor already observes a provider that was available at creation.
        if (mSideUiStateProvider != null) return;
        observeSideUiStateProvider(sideUiStateProvider);
        applySideDisplayCutoutChange();
    }

    private void observeSideUiStateProvider(SideUiStateProvider sideUiStateProvider) {
        mSideUiStateProvider = sideUiStateProvider;
        sideUiStateProvider.addObserver(mSideUiObserver);
        // If an animated open is in progress, the current specs are still the old ones, so the
        // guard turns on only at onSideUiSpecsChangeCompleted(). This case is rare.
        mIsSideUiReservingWidth = hasReservedWidth(sideUiStateProvider.getCurrentSideUiSpecs());
    }

    private void setIsSideUiReservingWidth(boolean isSideUiReservingWidth) {
        if (mIsSideUiReservingWidth == isSideUiReservingWidth) return;
        mIsSideUiReservingWidth = isSideUiReservingWidth;
        applySideDisplayCutoutChange();
    }

    private static boolean hasReservedWidth(SideUiSpecs sideUiSpecs) {
        for (@AnchorSide int side = 0; side < AnchorSide.NUM_ENTRIES; side++) {
            if (sideUiSpecs.getReservedWidth(side) > 0) return true;
        }
        return false;
    }

    private boolean updateVisibilityRects(View rootView) {
        Rect windowVisibleRect = new Rect();
        rootView.getWindowVisibleDisplayFrame(windowVisibleRect);

        Rect contentVisibleRect = new Rect();
        View contentView = getContentView();
        if (contentView != null) {
            contentView.getGlobalVisibleRect(contentVisibleRect);
            int[] locationOnScreen = new int[2];
            rootView.getLocationOnScreen(locationOnScreen);
            contentVisibleRect.offset(locationOnScreen[0], locationOnScreen[1]);
        }

        if (windowVisibleRect.equals(mCachedWindowVisibleRect)
                && contentVisibleRect.equals(mCachedContentVisibleRect)) {
            return false;
        }
        mCachedWindowVisibleRect.set(windowVisibleRect);
        mCachedContentVisibleRect.set(contentVisibleRect);
        return true;
    }

    /**
     * Returns whether the IME insets are taller than the navigation bar (e.g. a soft keyboard is
     * showing). IME sessions without a soft keyboard (such as stylus handwriting) report an IME
     * inset equal to the navigation bar.
     */
    private boolean isKeyboardInsetTallerThanNavBar() {
        return mKeyboardInsets != null
                && mKeyboardInsets.bottom > (mSystemInsets != null ? mSystemInsets.bottom : 0);
    }

    /**
     * The {@link EdgeToEdgePadAdjuster}s should only be padded with an extra bottom inset if the
     * activity is currently in edge-to-edge, and if the adjusters aren't already positioned above
     * the system insets due to the keyboard or the bottom controls being visible.
     */
    private boolean shouldPadAdjusters() {
        // Never pad the adjusters if the keyboard is visible above the navigation bar.
        if (isKeyboardInsetTallerThanNavBar()) return false;

        // Never pad the adjusters if the bottom controls are visible. Except in the tab switcher.
        @LayoutType
        int currentLayoutType =
                mLayoutManager != null ? mLayoutManager.getActiveLayoutType() : LayoutType.NONE;
        if (mBottomControlsAreVisible && currentLayoutType != LayoutType.HUB) return false;

        // Pad the adjusters if drawing to bottom edge.
        return mIsDrawingToBottomEdge;
    }

    /**
     * Returns whether {@link EdgeToEdgePadAdjuster}s should be padded with the system top inset.
     */
    private boolean shouldPadTopAdjusters() {
        return (EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                        && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity))
                || isDrawingToTopEdge();
    }

    private void updatePadAdjusters() {
        mPadAdjustersUpdatePending = false;
        boolean shouldPad = shouldPadAdjusters();
        boolean shouldPadTop = shouldPadTopAdjusters();
        for (var adjuster : mPadAdjusters) {
            adjuster.overrideBottomInset(shouldPad ? mSystemInsets.bottom : 0);
            adjuster.overrideTopInset(shouldPadTop ? mSystemInsets.top : 0);
        }
    }

    /**
     * Adjusts whether the given view draws ToEdge or ToNormal. The ability to draw under System
     * Bars should have already been set. This method only sets the padding of the view and
     * transparency of the Nav Bar, etc.
     */
    private void adjustEdgePaddings() {
        // TODO(crbug.com/377959835): Move padding logic to the EdgeToEdgeManager, to be triggered
        //  by calls to this #setContentFitsWindow() method.
        // Content should fit within the window insets if the activity is not drawing edge-to-edge.
        if (!EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()) {
            mEdgeToEdgeManager.setContentFitsWindowInsets(!mIsDrawingToBottomEdge);
        }

        View contentView = getContentView();
        assert contentView != null : "Root view for Edge To Edge not found!";

        // Adjust the top and bottom padding to reflect whether ToEdge or ToNormal for the Status
        // Bar and Gesture Nav Bar. All the other edges need to be padded to prevent drawing under
        // an edge that we don't want drawn ToEdge.
        int topPadding = shouldConsumeTopInsets() ? 0 : mSystemInsets.top;
        int bottomPadding = mIsDrawingToBottomEdge ? 0 : mSystemInsets.bottom;
        // If the keyboard is taller than the navigation bar, pad content to account for it.
        if (isKeyboardInsetTallerThanNavBar()) {
            assert mKeyboardInsets != null;
            bottomPadding = mKeyboardInsets.bottom;
        }

        // In fullscreen mode, there are cases the content isn't being drawn under the system
        // bar (e.g. during multi-window mode). In this case, adjust the padding based on the
        // visibility rects. See https://crbug.com/359659885
        if (mFullscreenManager.getPersistentFullscreenMode()) {
            topPadding = 0;
            bottomPadding = 0;
        }

        // Use Insets to store the paddings as it is immutable.
        Insets newPaddings =
                Insets.of(mSystemInsets.left, topPadding, mSystemInsets.right, bottomPadding);
        boolean paddingChanged = !newPaddings.equals(mAppliedContentViewPadding);
        mAppliedContentViewPadding = newPaddings;
        if (paddingChanged && !mDisablePaddingRootView && mEdgeToEdgeOsWrapper != null) {
            mEdgeToEdgeOsWrapper.setPadding(
                    contentView,
                    newPaddings.left,
                    newPaddings.top,
                    newPaddings.right,
                    newPaddings.bottom);
        }
    }

    private void pushSafeAreaInsetUpdate() {
        // In fullscreen mode, we should never needed to add additional area to the bottom insets
        // since nav bar will be hidden. This is another workaround that on some Android versions,
        // during split screen mode, bottom insets are counted as part of the Chrome window even
        // when Chrome does not draw into the system bar region. See https://crbug.com/359659885.
        boolean hasBottomSafeArea =
                (mIsDrawingToBottomEdge && !mFullscreenManager.getPersistentFullscreenMode());

        // When the content view is padded (e.g. when keyboard is showing), we should not count the
        // padding as part of the bottom safe area.
        int bottomSafeAreaInsets =
                Math.max(mSystemInsets.bottom - mAppliedContentViewPadding.bottom, 0);

        int bottomInsetOnSafeArea = hasBottomSafeArea ? bottomSafeAreaInsets : 0;

        boolean hasTopSafeArea =
                (isDrawingToTopEdge() && !mFullscreenManager.getPersistentFullscreenMode());
        int topSafeAreaInsets =
                Math.max(
                        Math.max(mSystemInsets.top, mDisplayCutoutInsets.top)
                                - mAppliedContentViewPadding.top,
                        0);
        int topInsetOnSafeArea = hasTopSafeArea ? topSafeAreaInsets : 0;

        int leftInsetOnSafeArea = shouldConsumeLeftInsets() ? mDisplayCutoutInsets.left : 0;
        int rightInsetOnSafeArea = shouldConsumeRightInsets() ? mDisplayCutoutInsets.right : 0;

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(
                        leftInsetOnSafeArea,
                        topInsetOnSafeArea,
                        rightInsetOnSafeArea,
                        bottomInsetOnSafeArea));
    }

    @SuppressWarnings("NullAway")
    @CallSuper
    @Override
    public void destroy() {
        if (mSideUiCallbackController != null) {
            mSideUiCallbackController.destroy();
            mSideUiCallbackController = null;
        }
        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.removeObserver(mSideUiObserver);
            mSideUiStateProvider = null;
        }
        if (mWebContentsObserver != null) {
            mWebContentsObserver.observe(null);
            mWebContentsObserver = null;
        }
        if (mCurrentTab != null) mCurrentTab.removeObserver(mTabObserver);
        mTabSupplierObserver.destroy();
        if (mInsetObserver != null) {
            assumeNonNull(mWindowInsetsConsumer);
            mInsetObserver.removeInsetsConsumer(mWindowInsetsConsumer);
            mInsetObserver = null;
        }
        if (mBrowserControlsStateProvider != null) {
            mBrowserControlsStateProvider.removeObserver(this);
        }
        if (mOnLayoutManagerCallback != null) {
            mLayoutManagerSupplier.removeObserver(mOnLayoutManagerCallback);
        }
        if (mLayoutManager != null) {
            mLayoutManager.removeObserver(this);
            mLayoutManager = null;
        }
        if (mFullscreenManager != null) {
            mFullscreenManager.removeObserver(this);
        }
        if (mHomepageStateListener != null) {
            NtpCustomizationConfigManager.getInstance().removeListener(mHomepageStateListener);
            mHomepageStateListener = null;
        }
        mTopInsetObservers.clear();
        mEdgeToEdgeStateProvider.releaseEdgeToEdgeToken(mEdgeToEdgeToken);
    }

    @VisibleForTesting
    @Nullable WebContentsObserver getWebContentsObserver() {
        return mWebContentsObserver;
    }

    private static boolean shouldMonitorConfigurationChanges() {
        return ChromeFeatureList.sEdgeToEdgeMonitorConfigurations.isEnabled();
    }

    TabObserver getTabObserverForTesting() {
        return mTabObserver;
    }

    public void setIsOptedIntoBottomEdgeToEdgeForTesting(boolean toEdge) {
        mIsPageOptedIntoBottomEdgeToEdge = toEdge;
    }

    public void setIsDrawingToBottomEdgeForTesting(boolean toEdge) {
        mIsDrawingToBottomEdge = toEdge;
    }

    public @Nullable ChangeObserver getAnyChangeObserverForTesting() {
        return mEdgeChangeObservers.isEmpty() ? null : mEdgeChangeObservers.iterator().next();
    }

    public void setConsumeTopInsetForTesting(boolean consumeTopInset) {
        mConsumeTopInset = consumeTopInset;
    }

    void setSystemInsetsForTesting(Insets systemInsetsForTesting) {
        mSystemInsets = systemInsetsForTesting;
    }

    void setDisplayCutoutInsetsForTesting(Insets displayCutoutInsetsForTesting) {
        mDisplayCutoutInsets = displayCutoutInsetsForTesting;
    }

    void setKeyboardInsetsForTesting(Insets keyboardInsetsForTesting) {
        mKeyboardInsets = keyboardInsetsForTesting;
    }

    public boolean getHasSafeAreaConstraintForTesting() {
        return mHasSafeAreaConstraint;
    }

    public Insets getAppliedContentViewPaddingForTesting() {
        return mAppliedContentViewPadding;
    }

    @VisibleForTesting
    static WindowInsetsCompat consumeWindowInsets(
            WindowInsetsCompat windowInsets, @ConsumeInset int insetsToConsume) {
        if (insetsToConsume == ConsumeInset.NONE) {
            return windowInsets;
        }
        boolean consumeTopInsets = (insetsToConsume & ConsumeInset.TOP) != 0;
        boolean consumeBottomInsets = (insetsToConsume & ConsumeInset.BOTTOM) != 0;
        boolean consumeLeftInsets = (insetsToConsume & ConsumeInset.LEFT) != 0;
        boolean consumeRightInsets = (insetsToConsume & ConsumeInset.RIGHT) != 0;
        boolean consumeDisplayCutout = (insetsToConsume & ConsumeInset.DISPLAY_CUTOUT) != 0;
        var builder = new WindowInsetsCompat.Builder(windowInsets);

        builder.setInsets(
                WindowInsetsCompat.Type.statusBars(),
                consumeTopInsets
                        ? Insets.NONE
                        : windowInsets.getInsets(WindowInsetsCompat.Type.statusBars()));
        builder.setInsets(
                WindowInsetsCompat.Type.captionBar(),
                consumeTopInsets
                        ? Insets.NONE
                        : windowInsets.getInsets(WindowInsetsCompat.Type.captionBar()));

        Insets displayCutout = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout());
        if (consumeDisplayCutout && !displayCutout.equals(Insets.NONE)) {
            // Do not consume displayCutout.bottom, as the bottom chin only covers
            // mSystemInsets.bottom and EdgeToEdgeLayoutCoordinator should still pad any bottom
            // display cutout.
            builder.setInsets(
                    WindowInsetsCompat.Type.displayCutout(),
                    Insets.of(
                            consumeLeftInsets ? 0 : displayCutout.left,
                            consumeTopInsets ? 0 : displayCutout.top,
                            consumeRightInsets ? 0 : displayCutout.right,
                            displayCutout.bottom));
        }

        Insets navigationBars = windowInsets.getInsets(WindowInsetsCompat.Type.navigationBars());
        builder.setInsets(
                WindowInsetsCompat.Type.navigationBars(),
                Insets.of(
                        consumeLeftInsets ? 0 : navigationBars.left,
                        consumeTopInsets ? 0 : navigationBars.top,
                        consumeRightInsets ? 0 : navigationBars.right,
                        consumeBottomInsets ? 0 : navigationBars.bottom));
        Insets tappableElement = windowInsets.getInsets(WindowInsetsCompat.Type.tappableElement());
        builder.setInsets(
                WindowInsetsCompat.Type.tappableElement(),
                Insets.of(
                        consumeLeftInsets ? 0 : tappableElement.left,
                        consumeTopInsets ? 0 : tappableElement.top,
                        consumeRightInsets ? 0 : tappableElement.right,
                        consumeBottomInsets ? 0 : tappableElement.bottom));
        builder.setInsets(
                WindowInsetsCompat.Type.ime(),
                consumeBottomInsets
                        ? Insets.NONE
                        : windowInsets.getInsets(WindowInsetsCompat.Type.ime()));

        Insets mandatorySystemGestures =
                windowInsets.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        builder.setInsets(
                WindowInsetsCompat.Type.mandatorySystemGestures(),
                Insets.of(
                        consumeLeftInsets ? 0 : mandatorySystemGestures.left,
                        mandatorySystemGestures.top,
                        consumeRightInsets ? 0 : mandatorySystemGestures.right,
                        consumeBottomInsets ? 0 : mandatorySystemGestures.bottom));

        return builder.build();
    }

    private static Insets getSystemInsets(
            WindowInsetsCompat windowInsets, boolean hasSeenNonZeroNavigationBarInsets) {
        Insets systemBarInsets = windowInsets.getInsets(systemBars() + tappableElement());

        if (!EdgeToEdgeUtils.isUseBackupNavbarInsetsEnabled()) return systemBarInsets;

        if (systemBarInsets.left == 0
                && systemBarInsets.right == 0
                && systemBarInsets.bottom == 0) {
            @Nullable Insets backupNavbarInsets =
                    EdgeToEdgeManager.getBackupNavbarInsets(
                            hasSeenNonZeroNavigationBarInsets,
                            windowInsets,
                            BackupNavbarInsetsCallSite.EDGE_TO_EDGE_CONTROLLER,
                            EdgeToEdgeFieldTrialImpl.getBackupNavbarInsetsOverrides(),
                            ChromeFeatureList.sEdgeToEdgeUseBackupNavbarInsetsUseGestures
                                    .getValue());
            // If applicable, apply backup navbar insets to the left, right, and bottom (not the
            // top, as that's always the status bar).
            if (backupNavbarInsets != null) {
                systemBarInsets =
                        Insets.of(
                                backupNavbarInsets.left,
                                systemBarInsets.top,
                                backupNavbarInsets.right,
                                backupNavbarInsets.bottom);
            }
        }
        return systemBarInsets;
    }
}
