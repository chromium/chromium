// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorSet;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.util.AttributeSet;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.accessibility.AccessibilityEvent;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.annotation.DimenRes;
import androidx.annotation.DrawableRes;
import androidx.core.view.ViewCompat;
import androidx.core.widget.ImageViewCompat;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.layouts.toolbar.ToolbarWidthConsumer;
import org.chromium.chrome.browser.omnibox.LocationBar;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.NewTabPageDelegate;
import org.chromium.chrome.browser.omnibox.UrlBarData;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider;
import org.chromium.chrome.browser.toolbar.ToolbarFeatures;
import org.chromium.chrome.browser.toolbar.ToolbarProgressBar;
import org.chromium.chrome.browser.toolbar.ToolbarTabController;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.back_button.BackButtonCoordinator;
import org.chromium.chrome.browser.toolbar.download_button.DownloadButtonCoordinator;
import org.chromium.chrome.browser.toolbar.extensions.ExtensionsToolbarCoordinator;
import org.chromium.chrome.browser.toolbar.forward_button.ForwardButtonCoordinator;
import org.chromium.chrome.browser.toolbar.home_button.HomeButtonCoordinator;
import org.chromium.chrome.browser.toolbar.incognito.IncognitoIndicatorCoordinator;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.toolbar.reload_button.ReloadButtonCoordinator;
import org.chromium.chrome.browser.toolbar.signin_button.SigninButtonCoordinator;
import org.chromium.chrome.browser.toolbar.top.CaptureReadinessResult.TopToolbarBlockCaptureReason;
import org.chromium.chrome.browser.toolbar.top.NavigationPopup.HistoryDelegate;
import org.chromium.chrome.browser.toolbar.top.ToolbarUtils.ToolbarComponentId;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.animation.CancelAwareAnimatorListener;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.accessibility.KeyboardFocusUtil;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.function.Supplier;

/** The Toolbar object for Tablet screens. */
@SuppressLint("Instantiatable")
@NullMarked
public class ToolbarTablet extends ToolbarLayout {
    private static final int MINIMUM_LOCATION_BAR_WIDTH_DP = 200;

    private ImageButton mHomeButton;
    private ImageButton mBackButton;
    private ImageButton mReloadButton;
    private ImageButton mBookmarkButton;
    private View mFixedHeightBackground;

    /**
     * The inner layout containing toolbar components, used to apply horizontal padding to. The
     * padding used to set to ToolbarTablet, but it caused a transparent gap on the left when
     * Fusebox gets enabled and turned the background transparent.
     */
    private View mToolbarTabletLayout;

    private boolean mIsInTabSwitcherMode;
    private boolean mToolbarButtonsVisible;
    private boolean mOptionalButtonForciblyHidden;
    private @Nullable ImageButton mOptionalButton;
    private boolean mOptionalButtonUsesTint;

    private @Nullable Boolean mIsIncognitoBranded;
    private LocationBarCoordinator mLocationBar;
    private ReloadButtonCoordinator mReloadButtonCoordinator;
    private BackButtonCoordinator mBackButtonCoordinator;
    private IncognitoIndicatorCoordinator mIncognitoIndicatorCoordinator;
    private ForwardButtonCoordinator mForwardButtonCoordinator;
    private final Callback<Integer> mFuseboxStateObserver = this::onFuseboxStateChanged;
    private final CallbackController mCallbackController = new CallbackController();

    private final int mStartPaddingWithButtons;
    private final int mStartPaddingWithoutButtons;
    private boolean mShouldAnimateButtonVisibilityChange;
    private @Nullable AnimatorSet mButtonVisibilityAnimators;
    private @Nullable MonotonicObservableSupplier<Integer> mTabCountSupplier;
    private @Nullable TabletCaptureStateToken mLastCaptureStateToken;
    private @DrawableRes int mBookmarkButtonImageRes;
    private @ColorRes int mBookmarkButtonTintRes;
    private @Nullable ExtensionsToolbarCoordinator mExtensionsToolbarCoordinator;
    private @Nullable View mGlicActionChip;
    private @Nullable ImageView mGlicIcon;
    private @Nullable TextView mGlicText;
    private @Nullable View mGlicDivider;
    private boolean mShouldShowGlicButton;
    private boolean mHasSpaceToShowGlicIcon = true;
    private boolean mHasSpaceToShowGlicText = true;
    private boolean mIsGlicUiVisible;
    private View.@Nullable OnClickListener mGlicClickListener;
    private View.@Nullable OnLongClickListener mGlicLongClickListener;

    private @Nullable AiOverlayMicrophoneButtonView mAiOverlayMicrophoneButton;

    private @Nullable ImageButton mTtcButton;
    private @Nullable Drawable mTtcButtonDefaultBackground;
    private boolean mTtcButtonWanted;

    private final @Nullable ToolbarWidthConsumer[] mToolbarWidthConsumers =
            new ToolbarWidthConsumer[ToolbarComponentId.COUNT];

    private boolean mIsDestroyed;
    private boolean mShowingFusebox;

    /**
     * Constructs a ToolbarTablet object.
     *
     * @param context The Context in which this View object is created.
     * @param attrs The AttributeSet that was specified with this View.
     */
    public ToolbarTablet(Context context, AttributeSet attrs) {
        super(context, attrs);
        mStartPaddingWithButtons =
                getResources().getDimensionPixelOffset(R.dimen.tablet_toolbar_start_padding);
        mStartPaddingWithoutButtons =
                getResources().getDimensionPixelOffset(R.dimen.toolbar_edge_padding);
    }

    @Override
    public void onFinishInflate() {
        super.onFinishInflate();
        mHomeButton = findViewById(R.id.home_button);
        mBackButton = findViewById(R.id.back_button);
        mReloadButton = findViewById(R.id.refresh_button);

        mBookmarkButton = findViewById(R.id.bookmark_button);
        mFixedHeightBackground = findViewById(R.id.toolbar_tablet_fixed_height_bg);
        mToolbarTabletLayout = findViewById(R.id.toolbar_tablet_layout);
        mAiOverlayMicrophoneButton = findViewById(R.id.ai_overlay_microphone_button);
        mTtcButton = findViewById(R.id.ttc_toolbar_button);

        // Initialize values needed for showing/hiding toolbar buttons when the activity size
        // changes.
        mShouldAnimateButtonVisibilityChange = false;
        mToolbarButtonsVisible = true;
    }

    @Override
    @Initializer
    public void setLocationBarCoordinator(LocationBarCoordinator locationBarCoordinator) {
        mLocationBar = locationBarCoordinator;
        mLocationBar
                .getFuseboxStateSupplier()
                .addSyncObserverAndPostIfNonNull(
                        mCallbackController.makeCancelable(mFuseboxStateObserver));
        mLocationBar.updateVisualsForState();

        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_BOOKMARK] =
                mLocationBar.getBookmarkButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_ZOOM] =
                mLocationBar.getZoomButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_INSTALL] =
                mLocationBar.getInstallButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_MIC] =
                mLocationBar.getMicButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_LENS] =
                mLocationBar.getLensButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_CHIP_COLLAPSED] =
                mLocationBar.getOmniboxChipCollapsedToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.OMNIBOX_CHIP_EXPANDED] =
                mLocationBar.getOmniboxChipExpandedToolbarWidthConsumer();
    }

    @Override
    public boolean showContextMenuForChild(View originalView) {
        if (mForwardButtonCoordinator != null
                && mForwardButtonCoordinator.getButton() == originalView) {
            // Display forwards navigation popup.
            mForwardButtonCoordinator.displayNavigationPopup();
            return true;
        }
        return super.showContextMenuForChild(originalView);
    }

    @Override
    public void onWindowFocusChanged(boolean hasWindowFocus) {
        mForwardButtonCoordinator.onWindowFocusChanged(hasWindowFocus);
        super.onWindowFocusChanged(hasWindowFocus);
    }

    @Override
    public void setTextureCaptureMode(boolean textureMode) {
        if (textureMode) {
            mLastCaptureStateToken = generateCaptureStateToken();
        }
    }

    @Override
    public CaptureReadinessResult isReadyForTextureCapture() {
        if (urlHasFocus() || mLocationBar.isUrlBarFocusedWithoutAnimation()) {
            return CaptureReadinessResult.notReady(TopToolbarBlockCaptureReason.URL_BAR_HAS_FOCUS);
        } else if (mIsInTabSwitcherMode) {
            return CaptureReadinessResult.notReady(TopToolbarBlockCaptureReason.TAB_SWITCHER_MODE);
        } else if (mButtonVisibilityAnimators != null) {
            return CaptureReadinessResult.notReady(
                    TopToolbarBlockCaptureReason.TABLET_BUTTON_ANIMATION_IN_PROGRESS);
        } else if (isLayoutRequested() || isInLayout()) {
            return CaptureReadinessResult.notReady(TopToolbarBlockCaptureReason.LAYOUT_REQUESTED);
        } else {
            return getReadinessStateWithSuppression();
        }
    }

    private CaptureReadinessResult getReadinessStateWithSuppression() {
        TabletCaptureStateToken currentToken = generateCaptureStateToken();
        final @ToolbarSnapshotDifference int difference =
                currentToken.getAnyDifference(mLastCaptureStateToken);
        if (difference == ToolbarSnapshotDifference.NONE) {
            return CaptureReadinessResult.notReady(TopToolbarBlockCaptureReason.SNAPSHOT_SAME);
        } else {
            return CaptureReadinessResult.readyWithSnapshotDifference(difference);
        }
    }

    private TabletCaptureStateToken generateCaptureStateToken() {
        UrlBarData urlBarData;
        final @DrawableRes int securityIconResource;

        urlBarData = mLocationBar.getUrlBarData();
        if (urlBarData == null) urlBarData = getToolbarDataProvider().getUrlBarData();
        StatusCoordinator statusCoordinator = mLocationBar.getStatusCoordinator();
        securityIconResource =
                statusCoordinator == null
                        ? getToolbarDataProvider().getSecurityIconResource(false)
                        : statusCoordinator.getSecurityIconResource();

        VisibleUrlText visibleUrlText =
                new VisibleUrlText(
                        urlBarData.displayText, mLocationBar.getOmniboxVisibleTextPrefixHint());
        int tabCount = SupplierUtils.getOr(mTabCountSupplier, 0);

        return new TabletCaptureStateToken(
                mHomeButton,
                mBackButton,
                mForwardButtonCoordinator != null ? mForwardButtonCoordinator.getButton() : null,
                mReloadButton,
                securityIconResource,
                visibleUrlText,
                mBookmarkButton,
                mBookmarkButtonImageRes,
                mOptionalButton,
                tabCount,
                getWidth());
    }

    @Override
    void onTabOrModelChanged() {
        super.onTabOrModelChanged();
        final boolean incognitoBranded = isIncognitoBranded();
        if (mIsIncognitoBranded == null || mIsIncognitoBranded != incognitoBranded) {
            // TODO (amaralp): Have progress bar observe theme color and incognito changes directly.
            getProgressBar()
                    .setThemeColor(
                            ChromeColors.getDefaultThemeColor(getContext(), incognitoBranded),
                            incognitoBranded);
            updateRippleBackground();
            mIsIncognitoBranded = incognitoBranded;
        }
        updateNtp();
    }

    @Override
    public void onTintChanged(
            @Nullable ColorStateList tint,
            @Nullable ColorStateList activityFocusTint,
            float unfocusedAlpha,
            @BrandedColorScheme int brandedColorScheme) {
        ImageViewCompat.setImageTintList(mHomeButton, activityFocusTint);
        if (mOptionalButton != null && mOptionalButtonUsesTint) {
            ImageViewCompat.setImageTintList(mOptionalButton, activityFocusTint);
        }
        if (mGlicIcon != null) {
            ImageViewCompat.setImageTintList(mGlicIcon, activityFocusTint);
        }
        if (mAiOverlayMicrophoneButton != null) {
            mAiOverlayMicrophoneButton.setIconTint(activityFocusTint);
        }
        if (mTtcButton != null) {
            ImageViewCompat.setImageTintList(mTtcButton, activityFocusTint);
        }
    }

    @Override
    public void onThemeColorChanged(@ColorInt int color, boolean shouldAnimate) {
        setBackgroundColor(color);
        mFixedHeightBackground.setBackgroundColor(color);
        mLocationBar.updateVisualsForState();
        setToolbarHairlineColor(color);

        // Notify the StatusBarColorController of the toolbar color change. This is to match the
        // status bar's color with the toolbar color when the tab strip is hidden on a tablet.
        notifyToolbarColorChanged(color);
    }

    /** Called when the currently visible New Tab Page changes. */
    private void updateNtp() {
        NewTabPageDelegate ntpDelegate = getToolbarDataProvider().getNewTabPageDelegate();
        ntpDelegate.setSearchBoxScrollListener(
                (scrollFraction) -> {
                    // Fade the search box out in the first 40% of the scrolling transition.
                    float alpha = Math.max(1f - scrollFraction * 2.5f, 0f);
                    ntpDelegate.setSearchBoxAlpha(alpha);
                    ntpDelegate.setSearchProviderLogoAlpha(alpha);
                });
    }

    /** Called when the tab model changes. */
    private void updateRippleBackground() {
        var toolbarIconRippleId = ToolbarUtils.getToolbarIconRippleId(isIncognitoBranded());
        var omniboxIconRippleId =
                isIncognitoBranded()
                        ? R.drawable.search_box_icon_background_baseline
                        : R.drawable.search_box_icon_background;

        mHomeButton.setBackgroundResource(toolbarIconRippleId);
        getMenuButtonCoordinator().updateButtonBackground(toolbarIconRippleId);

        mBookmarkButton.setBackgroundResource(omniboxIconRippleId);
        mLocationBar.updateButtonBackground(omniboxIconRippleId);

        if (mExtensionsToolbarCoordinator != null) {
            mExtensionsToolbarCoordinator.updateMenuButtonBackground(toolbarIconRippleId);
        }
    }

    @Override
    void onTabContentViewChanged() {
        super.onTabContentViewChanged();
        updateNtp();
    }

    @Override
    void updateButtonVisibility() {
        mLocationBar.updateButtonVisibility();
        mForwardButtonCoordinator.updateEnabled();
    }

    @Override
    void updateBookmarkButton(boolean isBookmarked, boolean editingAllowed) {
        final @DrawableRes int imageRes =
                isBookmarked ? R.drawable.ic_star_filled_24dp : R.drawable.ic_star_24dp;
        if (mBookmarkButtonImageRes != imageRes) {
            mBookmarkButtonImageRes = imageRes;
            mBookmarkButton.setImageResource(imageRes);
            mBookmarkButton.setContentDescription(
                    getContext()
                            .getString(
                                    isBookmarked
                                            ? R.string.edit_bookmark
                                            : R.string.accessibility_menu_bookmark));
        }

        if (isBookmarked) {
            final @ColorRes int tintRes =
                    isIncognitoBranded()
                            ? R.color.default_icon_color_blue_light
                            : R.color.default_icon_color_accent1_tint_list;
            if (mBookmarkButtonTintRes != tintRes) {
                mBookmarkButtonTintRes = tintRes;
                ImageViewCompat.setImageTintList(
                        mBookmarkButton, getContext().getColorStateList(tintRes));
            }
        } else {
            mBookmarkButtonTintRes = Resources.ID_NULL;
            final @Nullable ColorStateList buttonTint = getButtonTintList();
            if (ImageViewCompat.getImageTintList(mBookmarkButton) != buttonTint) {
                ImageViewCompat.setImageTintList(mBookmarkButton, buttonTint);
            }
        }

        if (mBookmarkButton.isEnabled() != editingAllowed) {
            mBookmarkButton.setEnabled(editingAllowed);
        }
    }

    @Override
    void setTabSwitcherMode(boolean inTabSwitcherMode) {
        mIsInTabSwitcherMode = inTabSwitcherMode;
        int importantForAccessibility =
                inTabSwitcherMode
                        ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO;

        mLocationBar.setUrlBarFocusable(!mIsInTabSwitcherMode);
        if (getImportantForAccessibility() != importantForAccessibility) {
            setImportantForAccessibility(importantForAccessibility);
            sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
        }
    }

    @Override
    @Initializer
    public void initialize(
            ToolbarDataProvider toolbarDataProvider,
            ToolbarTabController tabController,
            MenuButtonCoordinator menuButtonCoordinator,
            @Nullable ToggleTabStackButtonCoordinator tabSwitcherButtonCoordinator,
            HistoryDelegate historyDelegate,
            UserEducationHelper userEducationHelper,
            MonotonicObservableSupplier<Tracker> trackerSupplier,
            ToolbarProgressBar progressBar,
            @Nullable ReloadButtonCoordinator reloadButtonCoordinator,
            @Nullable BackButtonCoordinator backButtonCoordinator,
            @Nullable ForwardButtonCoordinator forwardButtonCoordinator,
            HomeButtonCoordinator homeButtonCoordinator,
            @Nullable SigninButtonCoordinator signinButtonCoordinator,
            @Nullable DownloadButtonCoordinator downloadButtonCoordinator,
            ThemeColorProvider themeColorProvider,
            IncognitoStateProvider incognitoStateProvider,
            @Nullable Supplier<Integer> incognitoWindowCountSupplier,
            WindowAndroid windowAndroid,
            OmniboxResourceProvider omniboxResourceProvider) {
        assert tabSwitcherButtonCoordinator != null;
        super.initialize(
                toolbarDataProvider,
                tabController,
                menuButtonCoordinator,
                tabSwitcherButtonCoordinator,
                historyDelegate,
                userEducationHelper,
                trackerSupplier,
                progressBar,
                reloadButtonCoordinator,
                backButtonCoordinator,
                forwardButtonCoordinator,
                homeButtonCoordinator,
                signinButtonCoordinator,
                downloadButtonCoordinator,
                themeColorProvider,
                incognitoStateProvider,
                incognitoWindowCountSupplier,
                windowAndroid,
                omniboxResourceProvider);
        mReloadButtonCoordinator = assertNonNull(reloadButtonCoordinator);
        mBackButtonCoordinator = assertNonNull(backButtonCoordinator);
        mForwardButtonCoordinator = assertNonNull(forwardButtonCoordinator);
        menuButtonCoordinator.setVisibility(true);

        assert incognitoWindowCountSupplier != null;
        mIncognitoIndicatorCoordinator =
                new IncognitoIndicatorCoordinator(
                        /* parentToolbar= */ this,
                        userEducationHelper,
                        trackerSupplier,
                        themeColorProvider,
                        incognitoStateProvider,
                        incognitoWindowCountSupplier,
                        mToolbarButtonsVisible);

        mToolbarWidthConsumers[ToolbarComponentId.HOME] = homeButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.BACK] = mBackButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.FORWARD] = mForwardButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.RELOAD] = mReloadButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.LOCATION_BAR_MINIMUM] =
                new LocationBarMinWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.INCOGNITO_INDICATOR] =
                mIncognitoIndicatorCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.ADAPTIVE_BUTTON] =
                new OptionalButtonToolbarWidthConsumer();
        mToolbarWidthConsumers[ToolbarComponentId.SIGNIN_BUTTON] = signinButtonCoordinator;
        if (signinButtonCoordinator != null) {
            signinButtonCoordinator.setShowOnAllPages(true);
            signinButtonCoordinator.setShowAccountMenuInPopup(true);
        }
        mToolbarWidthConsumers[ToolbarComponentId.DOWNLOAD_BUTTON] = downloadButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.TAB_SWITCHER] = tabSwitcherButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.MENU] = menuButtonCoordinator;
        mToolbarWidthConsumers[ToolbarComponentId.PADDING] =
                new ToolbarPaddingWidthConsumer(mToolbarTabletLayout, mStartPaddingWithButtons);
        if (ToolbarFeatures.isAiOverlayDialogEnabled()) {
            mToolbarWidthConsumers[ToolbarComponentId.AI_OVERLAY_MICROPHONE_BUTTON] =
                    new AiOverlayMicrophoneButtonWidthConsumer();
        }
        if (ToolbarFeatures.isTtcToolbarButtonSupported()) {
            mToolbarWidthConsumers[ToolbarComponentId.TTC_BUTTON] = new TtcButtonWidthConsumer();
        }
    }

    @Override
    public void setExtensionsToolbarCoordinator(
            @Nullable ExtensionsToolbarCoordinator extensionsToolbarCoordinator) {
        mExtensionsToolbarCoordinator = extensionsToolbarCoordinator;
        if (mExtensionsToolbarCoordinator != null) {
            mToolbarWidthConsumers[ToolbarComponentId.POPPED_EXTENSION_ACTION] =
                    mExtensionsToolbarCoordinator.getPoppedOutActionWidthConsumer();
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSIONS_MENU_BUTTON] =
                    mExtensionsToolbarCoordinator.getMenuButtonWidthConsumer();
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSIONS_REQUEST_ACCESS_BUTTON] =
                    mExtensionsToolbarCoordinator.getRequestAccessButtonWidthConsumer();
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSION_ACTION_LIST] =
                    mExtensionsToolbarCoordinator.getActionListWidthConsumer();
        } else {
            mToolbarWidthConsumers[ToolbarComponentId.POPPED_EXTENSION_ACTION] = null;
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSIONS_MENU_BUTTON] = null;
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSIONS_REQUEST_ACCESS_BUTTON] = null;
            mToolbarWidthConsumers[ToolbarComponentId.EXTENSION_ACTION_LIST] = null;
        }
    }

    @Override
    public void destroy() {
        mIsDestroyed = true;

        super.destroy();
        mCallbackController.destroy();
        if (mButtonVisibilityAnimators != null) {
            mButtonVisibilityAnimators.removeAllListeners();
            mButtonVisibilityAnimators.cancel();
            mButtonVisibilityAnimators = null;
        }
    }

    @Override
    void setTabCountSupplier(MonotonicObservableSupplier<Integer> tabCountSupplier) {
        mTabCountSupplier = tabCountSupplier;
    }

    @Override
    void setBookmarkClickHandler(@Nullable OnClickListener listener) {
        assert listener != null;
        mLocationBar.setBookmarkClickListener(listener);
    }

    @Override
    void onHomeButtonIsEnabledUpdate(boolean homeButtonEnabled) {
        mHomeButton.setVisibility(homeButtonEnabled ? VISIBLE : GONE);
    }

    @Override
    public LocationBar getLocationBar() {
        return mLocationBar;
    }

    @Override
    public View getContainerView() {
        return mToolbarTabletLayout;
    }

    public LocationBarCoordinator getLocationBarCoordinatorForTesting() {
        return mLocationBar;
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        // After the first layout, button visibility changes should be animated. On the first
        // layout, the button visibility shouldn't be animated because the visibility may be
        // changing solely because Chrome was launched into multi-window.
        mShouldAnimateButtonVisibilityChange = true;

        super.onLayout(changed, left, top, right, bottom);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        assert !mIsDestroyed;

        // The inner layout R.id.toolbar_tablet_layout is the actual container of the buttons.
        // It could have a side margin when the toolbar is overlapped with the system toolbar
        // (such as with Vertical Tabs enabled). Take it into account for the initial width.
        int width =
                Math.max(0, MeasureSpec.getSize(widthMeasureSpec) - getControlContainerMargin());
        allocateAvailableToolbarWidth(
                mToolbarWidthConsumers, width, widthMeasureSpec, heightMeasureSpec);

        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }

    private int getControlContainerMargin() {
        if (mToolbarTabletLayout == null) return 0;
        var lp = (MarginLayoutParams) mToolbarTabletLayout.getLayoutParams();
        return lp != null ? lp.leftMargin + lp.rightMargin : 0;
    }

    @Override
    public void onWidthConsumerVisibilityChanged() {
        assert !mIsDestroyed;

        // Re-allocate width to account for a change in a width consumer's visibility.
        int unspecifiedSpec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        int width = Math.max(0, getWidth() - getControlContainerMargin());
        allocateAvailableToolbarWidth(
                mToolbarWidthConsumers, width, unspecifiedSpec, unspecifiedSpec);
    }

    /**
     * Allocates available width to toolbar width consumers.
     *
     * @param toolbarWidthConsumer The array of all toolbar width consumers.
     * @param availableWidthDp The available width in dp.
     * @param widthMeasureSpec The width measure spec to be used for measurement.
     * @param heightMeasureSpec The height measure spec to be used for measurement.
     */
    static void allocateAvailableToolbarWidth(
            @Nullable ToolbarWidthConsumer[] toolbarWidthConsumer,
            int availableWidthDp,
            int widthMeasureSpec,
            int heightMeasureSpec) {
        // Iterate through the toolbar components, which will show if there is enough available
        // width.
        for (@ToolbarComponentId int toolbarComponentId : ToolbarUtils.RANKED_TOOLBAR_COMPONENTS) {
            @Nullable ToolbarWidthConsumer widthConsumer = toolbarWidthConsumer[toolbarComponentId];
            if (widthConsumer == null) continue;
            availableWidthDp -=
                    widthConsumer.updateVisibility(
                            availableWidthDp, widthMeasureSpec, heightMeasureSpec);
        }
    }

    @Override
    public void updateMenuButtonVisibility() {
        mMenuButtonCoordinator.setVisibility(true);
    }

    @Override
    protected void updateOptionalButton(ButtonData buttonData) {
        // TTC has a dedicated button on large screens, which shows when TTC is the toolbar
        // shortcut, so the TTC shortcut doesn't also take the optional button.
        if (buttonData.getButtonSpec().getButtonVariant() == AdaptiveToolbarButtonVariant.TTC) {
            hideOptionalButton();
            return;
        }
        if (mOptionalButton == null) {
            ViewStub viewStub = findViewById(R.id.optional_button_stub);
            mOptionalButton = (ImageButton) viewStub.inflate();
        }

        ButtonSpec buttonSpec = buttonData.getButtonSpec();

        mOptionalButton.setBackgroundResource(
                isIncognitoBranded()
                        ? R.drawable.default_icon_background_baseline
                        : R.drawable.default_icon_background);

        // Set hover tooltip text for voice search, share and new tab button on tablets.
        if (buttonSpec.getHoverTooltipTextId() != ButtonSpec.INVALID_TOOLTIP_TEXT_ID) {
            super.setTooltipText(
                    mOptionalButton, getContext().getString(buttonSpec.getHoverTooltipTextId()));
        } else if (buttonSpec.getContentDescription() != null) {
            // Fallback to the content description if a static tooltip string ID is not provided.
            super.setTooltipText(mOptionalButton, buttonSpec.getContentDescription());
        } else {
            super.setTooltipText(mOptionalButton, null);
        }

        mOptionalButtonUsesTint = buttonSpec.getSupportsTinting();
        if (mOptionalButtonUsesTint) {
            ImageViewCompat.setImageTintList(mOptionalButton, getButtonTintList());
        } else {
            ImageViewCompat.setImageTintList(mOptionalButton, null);
        }

        if (buttonSpec.getIphCommandBuilder() != null) {
            buttonSpec.getIphCommandBuilder().setAnchorView(mOptionalButton);
        }
        mOptionalButton.setOnClickListener(buttonSpec.getOnClickListener());
        if (buttonSpec.getOnLongClickListener() == null) {
            mOptionalButton.setLongClickable(false);
        } else {
            mOptionalButton.setLongClickable(true);
            mOptionalButton.setOnLongClickListener(buttonSpec.getOnLongClickListener());
        }
        mOptionalButton.setImageDrawable(buttonSpec.getDrawable());

        mOptionalButton.setPaddingRelative(
                getDimensionPixelSize(R.dimen.optional_toolbar_tablet_button_padding_start),
                getDimensionPixelSize(R.dimen.optional_toolbar_tablet_button_padding_top),
                mOptionalButton.getPaddingEnd(),
                mOptionalButton.getPaddingBottom());

        mOptionalButton.setContentDescription(buttonSpec.getContentDescription());
        mOptionalButtonForciblyHidden = false;
        setOptionalButtonVisibility(/* isVisible= */ true);
        mOptionalButton.setEnabled(buttonData.isEnabled());
    }

    @Override
    protected void hideOptionalButton() {
        mOptionalButtonForciblyHidden = true;
        setOptionalButtonVisibility(/* isVisible= */ false);
    }

    @Override
    protected boolean shouldDrawHairline() {
        return super.shouldDrawHairline() && !mShowingFusebox;
    }

    private void setOptionalButtonVisibility(boolean isVisible) {
        if (mOptionalButton == null) return;
        mOptionalButton.setVisibility(isVisible ? View.VISIBLE : View.GONE);
    }

    /**
     * Updates the Glic button tooltip and content description based on the Glic panel open/closed
     * state.
     */
    public void setGlicPanelIsOpen(boolean isOpen) {
        mIsGlicUiVisible = isOpen;
        if (mGlicActionChip == null) return;
        String tooltip =
                getContext()
                        .getString(
                                isOpen
                                        ? R.string.glic_tab_strip_button_tooltip_close
                                        : R.string.glic_tab_strip_button_tooltip);

        mGlicActionChip.setContentDescription(tooltip);
        super.setTooltipText(mGlicActionChip, tooltip);
    }

    /**
     * Ensure {@link ToolbarWidthConsumer}s for Glic button (icon and text) pinned on the tab strip
     * (moved to the toolbar when the tab strip becomes hidden) are installed.
     */
    public void ensureGlicToolbarWidthConsumer() {
        if (mToolbarWidthConsumers[ToolbarComponentId.GLIC_ICON] != null) return;

        mToolbarWidthConsumers[ToolbarComponentId.GLIC_ICON] =
                new ToolbarWidthConsumer() {
                    @Override
                    public boolean isVisible() {
                        return mGlicActionChip != null
                                && mGlicActionChip.getVisibility() == View.VISIBLE;
                    }

                    @Override
                    public boolean hasSpaceToShow() {
                        return mHasSpaceToShowGlicIcon;
                    }

                    @Override
                    public int updateVisibility(int availableWidth) {
                        if (!mShouldShowGlicButton) {
                            mHasSpaceToShowGlicIcon = false;
                            mHasSpaceToShowGlicText = false;
                            updateGlicActionChipVisibilityInternal();
                            return 0;
                        }

                        int width =
                                getResources().getDimensionPixelSize(R.dimen.min_touch_target_size);
                        mHasSpaceToShowGlicIcon = availableWidth >= width;
                        if (!mHasSpaceToShowGlicIcon) {
                            mHasSpaceToShowGlicText = false;
                        }
                        updateGlicActionChipVisibilityInternal();
                        return Math.min(width, availableWidth);
                    }

                    @Override
                    public int updateVisibilityWithAnimation(
                            int availableWidth, Collection<Animator> animators) {
                        return updateVisibility(availableWidth);
                    }
                };

        mToolbarWidthConsumers[ToolbarComponentId.GLIC_TEXT] =
                new ToolbarWidthConsumer() {
                    @Override
                    public boolean isVisible() {
                        return mGlicActionChip != null
                                && mGlicActionChip.getVisibility() == View.VISIBLE
                                && mGlicText != null
                                && mGlicText.getVisibility() == View.VISIBLE;
                    }

                    @Override
                    public boolean hasSpaceToShow() {
                        return mHasSpaceToShowGlicText;
                    }

                    @Override
                    public int updateVisibility(int availableWidth) {
                        if (!mShouldShowGlicButton || !mHasSpaceToShowGlicIcon) {
                            mHasSpaceToShowGlicText = false;
                            updateGlicActionChipVisibilityInternal();
                            return 0;
                        }

                        int width = getGlicTextWidth();
                        mHasSpaceToShowGlicText = availableWidth >= width;
                        updateGlicActionChipVisibilityInternal();
                        return Math.min(width, availableWidth);
                    }

                    @Override
                    public int updateVisibilityWithAnimation(
                            int availableWidth, Collection<Animator> animators) {
                        return updateVisibility(availableWidth);
                    }
                };
    }

    private int getGlicTextWidth() {
        if (mGlicText == null) {
            inflateGlicActionChip();
        }
        if (mGlicText == null) return 0;

        int unspecified = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        mGlicText.measure(unspecified, unspecified);
        return mGlicText.getMeasuredWidth();
    }

    private void inflateGlicActionChip() {
        if (mGlicActionChip != null) return;
        ViewStub glicActionChipStub = findViewById(R.id.glic_action_chip_stub);

        mGlicActionChip = assumeNonNull(glicActionChipStub).inflate();
        mGlicActionChip.setVisibility(GONE);
        mGlicIcon = mGlicActionChip.findViewById(R.id.glic_icon);
        mGlicText = mGlicActionChip.findViewById(R.id.glic_text);
        setGlicActionListeners();
        setGlicPanelIsOpen(mIsGlicUiVisible);
        if (mGlicIcon != null) {
            ImageViewCompat.setImageTintList(mGlicIcon, getButtonTintList());
        }
    }

    /**
     * Toggle Glic action button visibility on the toolbar.
     *
     * @param visible Whether the button should be visible or not.
     * @param clickListener Callback to invoke when the Glic action button is clicked.
     * @param longClickListener Callback to invoke when the Glic action button is long-pressed or
     *     right-clicked.
     */
    public void setGlicActionChipVisibility(
            boolean visible, OnClickListener clickListener, OnLongClickListener longClickListener) {
        mShouldShowGlicButton = visible;
        mGlicClickListener = clickListener;
        mGlicLongClickListener = longClickListener;
        if (mGlicActionChip != null) setGlicActionListeners();
        updateGlicActionChipVisibilityInternal();
        onWidthConsumerVisibilityChanged();
    }

    private void setGlicActionListeners() {
        assertNonNull(mGlicActionChip);
        mGlicActionChip.setOnClickListener(mGlicClickListener);
        mGlicActionChip.setOnLongClickListener(mGlicLongClickListener);
        mGlicActionChip.setOnContextClickListener(
                mGlicLongClickListener != null ? mGlicLongClickListener::onLongClick : null);
    }

    private void updateGlicActionChipVisibilityInternal() {
        boolean show = mShouldShowGlicButton && mHasSpaceToShowGlicIcon;
        if (mGlicDivider == null) {
            mGlicDivider = assumeNonNull(findViewById(R.id.glic_divider));
        }
        mGlicDivider.setVisibility(show ? VISIBLE : GONE);
        if (show) {
            inflateGlicActionChip();
            View actionChip = assumeNonNull(mGlicActionChip);
            actionChip.setVisibility(VISIBLE);
            if (mGlicText != null) {
                mGlicText.setVisibility(mHasSpaceToShowGlicText ? VISIBLE : GONE);
            }
        } else {
            if (mGlicActionChip != null) {
                mGlicActionChip.setVisibility(GONE);
            }
            if (mGlicText != null) {
                mGlicText.setVisibility(GONE);
            }
        }
    }

    /**
     * @return The {@link View} representing the Glic action chip.
     */
    public @Nullable View getGlicActionChipView() {
        return mGlicActionChip;
    }

    private static class ToolbarPaddingWidthConsumer implements ToolbarWidthConsumer {
        private final View mToolbarView;
        private final int mHorizontalPadding;
        private boolean mHasSpaceToShow;

        ToolbarPaddingWidthConsumer(View toolbarView, int horizontalPadding) {
            mToolbarView = toolbarView;
            mHorizontalPadding = horizontalPadding;
        }

        @Override
        public boolean isVisible() {
            return mToolbarView.getPaddingStart() == mHorizontalPadding
                    && mToolbarView.getPaddingEnd() == mHorizontalPadding;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            assert availableWidth >= 0;
            int paddingWidth = Math.min(availableWidth, 2 * mHorizontalPadding);
            mToolbarView.setPaddingRelative(
                    paddingWidth / 2,
                    mToolbarView.getPaddingTop(),
                    paddingWidth / 2,
                    mToolbarView.getPaddingBottom());
            mHasSpaceToShow = paddingWidth > 0;
            return paddingWidth;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class LocationBarMinWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return true;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            int width =
                    Math.min(
                            availableWidth,
                            (int)
                                    (MINIMUM_LOCATION_BAR_WIDTH_DP
                                            * getContext()
                                                    .getResources()
                                                    .getDisplayMetrics()
                                                    .density));
            mHasSpaceToShow = width > 0;
            return width;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class OptionalButtonToolbarWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mOptionalButton != null && mOptionalButton.getVisibility() == View.VISIBLE;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            if (mOptionalButtonForciblyHidden) {
                setOptionalButtonVisibility(false);
                mHasSpaceToShow = false;
                return 0;
            }

            int width = getResources().getDimensionPixelSize(R.dimen.toolbar_button_width);
            mHasSpaceToShow = availableWidth >= width;
            setOptionalButtonVisibility(mHasSpaceToShow);
            return Math.min(availableWidth, width);
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    /**
     * Shows or hides the TTC button, and highlights it while a TTC session is in progress. Whether
     * it actually shows also depends on the available width.
     *
     * @param wanted Whether the window's TTC entry point asks for the button.
     * @param active Whether a TTC session is in progress, which highlights the button.
     * @param onClickListener Invoked when the button is clicked.
     */
    void setTtcButtonState(
            boolean wanted, boolean active, View.@Nullable OnClickListener onClickListener) {
        if (mTtcButton == null) return;
        mTtcButton.setOnClickListener(onClickListener);
        if (mTtcButtonDefaultBackground == null) {
            mTtcButtonDefaultBackground = mTtcButton.getBackground();
        }
        mTtcButton.setActivated(active);
        mTtcButton.setBackground(
                active
                        ? getContext().getDrawable(R.drawable.ttc_toolbar_button_active_background)
                        : mTtcButtonDefaultBackground);
        if (mTtcButtonWanted == wanted) return;
        mTtcButtonWanted = wanted;
        if (!wanted) mTtcButton.setVisibility(View.GONE);
        onWidthConsumerVisibilityChanged();
    }

    private class TtcButtonWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mTtcButton != null && mTtcButton.getVisibility() == View.VISIBLE;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            if (mTtcButton == null || !mTtcButtonWanted) {
                if (mTtcButton != null) mTtcButton.setVisibility(View.GONE);
                return 0;
            }
            int width = getResources().getDimensionPixelSize(R.dimen.toolbar_button_width);
            mHasSpaceToShow = availableWidth >= width;
            mTtcButton.setVisibility(mHasSpaceToShow ? View.VISIBLE : View.GONE);
            return Math.min(availableWidth, width);
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class AiOverlayMicrophoneButtonWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mAiOverlayMicrophoneButton != null
                    && mAiOverlayMicrophoneButton.getVisibility() == View.VISIBLE;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            if (mAiOverlayMicrophoneButton == null || !ToolbarFeatures.isAiOverlayDialogEnabled()) {
                return 0;
            }
            int width = getResources().getDimensionPixelSize(R.dimen.toolbar_button_width);
            mHasSpaceToShow = availableWidth >= width;
            mAiOverlayMicrophoneButton.setVisibility(mHasSpaceToShow ? View.VISIBLE : View.GONE);
            return Math.min(availableWidth, width);
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    boolean isTtcButtonWantedForTesting() {
        return mTtcButtonWanted;
    }

    @Override
    public @Nullable View getOptionalButtonViewForTesting() {
        return mOptionalButton;
    }

    @Override
    public void requestKeyboardFocus() {
        KeyboardFocusUtil.setFocusOnFirstFocusableDescendant(this);
        // TODO(crbug.com/360423850): Replace this setFocus(mLocationBar) when omnibox keyboard
        // behavior is fixed.
    }

    @SuppressWarnings("UnusedMethod")
    // TODO(crbug.com/501137241): Clean up this method and related logic.
    private void setToolbarButtonsVisible(boolean visible) {
        if (mToolbarButtonsVisible == visible) return;

        mToolbarButtonsVisible = visible;

        if (mShouldAnimateButtonVisibilityChange) {
            runToolbarButtonsVisibilityAnimation(visible);
        } else {
            mForwardButtonCoordinator.setVisibility(visible);
            mReloadButtonCoordinator.setVisibility(visible);
            mBackButtonCoordinator.setVisibility(visible);
            mLocationBar.setShouldShowButtonsWhenUnfocusedForTablet(visible);
            setStartPaddingBasedOnButtonVisibility(visible);
            mIncognitoIndicatorCoordinator.setVisibility(visible);
        }
    }

    /**
     * Sets the toolbar start padding based on whether the buttons are visible.
     *
     * @param buttonsVisible Whether the toolbar buttons are visible.
     */
    private void setStartPaddingBasedOnButtonVisibility(boolean buttonsVisible) {
        buttonsVisible = buttonsVisible || mHomeButton.getVisibility() == View.VISIBLE;

        mToolbarTabletLayout.setPaddingRelative(
                buttonsVisible ? mStartPaddingWithButtons : mStartPaddingWithoutButtons,
                mToolbarTabletLayout.getPaddingTop(),
                ViewCompat.getPaddingEnd(mToolbarTabletLayout),
                mToolbarTabletLayout.getPaddingBottom());
    }

    /**
     * @return The difference in start padding when the buttons are visible and when they are not
     * visible.
     */
    public int getStartPaddingDifferenceForButtonVisibilityAnimation() {
        // If the home button is visible then the padding doesn't change.
        return mHomeButton.getVisibility() == View.VISIBLE
                ? 0
                : mStartPaddingWithButtons - mStartPaddingWithoutButtons;
    }

    /** Returns whether tab switcher mode is enabled. */
    public boolean isInTabSwitcherMode() {
        return mIsInTabSwitcherMode;
    }

    private void runToolbarButtonsVisibilityAnimation(boolean visible) {
        if (mButtonVisibilityAnimators != null) mButtonVisibilityAnimators.cancel();

        Collection<Animator> animators = new ArrayList<>();
        animators.add(mForwardButtonCoordinator.getFadeAnimator(visible));
        animators.add(mReloadButtonCoordinator.getFadeAnimator(visible));
        animators.add(mBackButtonCoordinator.getFadeAnimator(visible));
        animators.addAll(createLocationBarButtonsWhenUnfocusedAnimators(visible));

        mButtonVisibilityAnimators = new AnimatorSet();
        mButtonVisibilityAnimators.playTogether(animators);
        mButtonVisibilityAnimators.addListener(
                new CancelAwareAnimatorListener() {
                    @Override
                    public void onStart(Animator animator) {
                        keepControlsShownForAnimation();
                        if (visible) {
                            mForwardButtonCoordinator.setVisibility(true);
                            mReloadButtonCoordinator.setVisibility(true);
                            mBackButtonCoordinator.setVisibility(true);
                            mIncognitoIndicatorCoordinator.setVisibility(true);
                            // Set the padding at the start of the show animation so the toolbar
                            // buttons don't jump when the animation ends.
                            setStartPaddingBasedOnButtonVisibility(true);
                        }
                    }

                    @Override
                    public void onCancel(Animator animator) {
                        mButtonVisibilityAnimators = null;
                        allowBrowserControlsHide();
                    }

                    @Override
                    public void onEnd(Animator animator) {
                        if (!visible) {
                            mForwardButtonCoordinator.setVisibility(false);
                            mReloadButtonCoordinator.setVisibility(false);
                            mBackButtonCoordinator.setVisibility(false);
                            mIncognitoIndicatorCoordinator.setVisibility(false);
                            // Set the padding at the end of the hide animation so the toolbar
                            // buttons don't jump when the animation starts.
                            setStartPaddingBasedOnButtonVisibility(false);
                        }
                        mButtonVisibilityAnimators = null;
                        allowBrowserControlsHide();
                    }
                });
        mButtonVisibilityAnimators.start();
    }

    private List<Animator> createLocationBarButtonsWhenUnfocusedAnimators(boolean shouldShow) {
        int startPaddingDifference = getStartPaddingDifferenceForButtonVisibilityAnimation();
        return shouldShow
                ? mLocationBar.getShowButtonsWhenUnfocusedAnimatorsForTablet(startPaddingDifference)
                : mLocationBar.getHideButtonsWhenUnfocusedAnimatorsForTablet(
                        startPaddingDifference);
    }

    private int getDimensionPixelSize(@DimenRes int dimenId) {
        return getResources().getDimensionPixelSize(dimenId);
    }

    void enableButtonVisibilityChangeAnimationForTesting() {
        mShouldAnimateButtonVisibilityChange = true;
    }

    void setToolbarButtonsVisibleForTesting(boolean value) {
        mToolbarButtonsVisible = value;
    }

    void setReloadButtonCoordinatorForTesting(ReloadButtonCoordinator coordinator) {
        mReloadButtonCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.RELOAD] = mReloadButtonCoordinator;
    }

    void setBackButtonCoordinatorForTesting(BackButtonCoordinator coordinator) {
        mBackButtonCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.BACK] = mBackButtonCoordinator;
    }

    @Override
    void setSigninButtonCoordinatorForTesting(SigninButtonCoordinator coordinator) {
        mSigninButtonCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.SIGNIN_BUTTON] = coordinator;
    }

    void setDownloadButtonCoordinatorForTesting(
            @Nullable DownloadButtonCoordinator downloadButtonCoordinator) {
        mToolbarWidthConsumers[ToolbarComponentId.DOWNLOAD_BUTTON] = downloadButtonCoordinator;
    }

    void setHomeButtonWidthConsumerForTesting(ToolbarWidthConsumer consumer) {
        mToolbarWidthConsumers[ToolbarComponentId.HOME] = consumer;
    }

    void setIncognitoIndicatorCoordinatorForTesting(IncognitoIndicatorCoordinator coordinator) {
        mIncognitoIndicatorCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.INCOGNITO_INDICATOR] = coordinator;
    }

    void setForwardButtonCoordinatorForTesting(ForwardButtonCoordinator coordinator) {
        mForwardButtonCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.FORWARD] = mForwardButtonCoordinator;
    }

    void ensureOptionalButtonWidthConsumerForTesting() {
        mToolbarWidthConsumers[ToolbarComponentId.ADAPTIVE_BUTTON] =
                new OptionalButtonToolbarWidthConsumer();
    }

    ToolbarWidthConsumer getOptionalButtonWidthConsumerForTesting() {
        return assumeNonNull(mToolbarWidthConsumers[ToolbarComponentId.ADAPTIVE_BUTTON]);
    }

    @Nullable View getGlicActionChipForTesting() {
        return mGlicActionChip;
    }

    @Nullable ToolbarWidthConsumer getGlicIconWidthConsumerForTesting() {
        return mToolbarWidthConsumers[ToolbarComponentId.GLIC_ICON];
    }

    @Nullable ToolbarWidthConsumer getGlicTextWidthConsumerForTesting() {
        return mToolbarWidthConsumers[ToolbarComponentId.GLIC_TEXT];
    }

    @Nullable View getGlicIconViewForTesting() {
        return mGlicIcon;
    }

    @Nullable View getGlicTextViewForTesting() {
        return mGlicText;
    }

    void setTabStackButtonCoordinatorForTesting(ToggleTabStackButtonCoordinator coordinator) {
        mToolbarWidthConsumers[ToolbarComponentId.TAB_SWITCHER] = coordinator;
    }

    @Override
    void setMenuButtonCoordinatorForTesting(MenuButtonCoordinator coordinator) {
        mMenuButtonCoordinator = coordinator;
        mToolbarWidthConsumers[ToolbarComponentId.MENU] = coordinator;
    }

    void ensurePaddingWidthConsumer() {
        mToolbarWidthConsumers[ToolbarComponentId.PADDING] =
                new ToolbarPaddingWidthConsumer(mToolbarTabletLayout, mStartPaddingWithButtons);
    }

    void ensureLocationBarMidWidthConsumer() {
        mToolbarWidthConsumers[ToolbarComponentId.LOCATION_BAR_MINIMUM] =
                new LocationBarMinWidthConsumer();
    }

    public boolean areAnyToolbarComponentsMissingForWidth(
            @ToolbarComponentId int[] toolbarComponents) {
        for (@ToolbarComponentId int toolbarComponentId : toolbarComponents) {
            @Nullable ToolbarWidthConsumer widthConsumer =
                    mToolbarWidthConsumers[toolbarComponentId];
            if (widthConsumer == null || !widthConsumer.hasSpaceToShow()) return true;
        }
        return false;
    }

    private void onFuseboxStateChanged(@FuseboxState Integer state) {
        MarginLayoutParams layoutParams = (MarginLayoutParams) getLayoutParams();
        if (state == FuseboxState.COMPACT || state == FuseboxState.EXPANDED) {
            mFixedHeightBackground.setVisibility(VISIBLE);
            setBackgroundColor(Color.TRANSPARENT);
            mShowingFusebox = true;
            updateHairlineVisibility();
            layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT;
        } else {
            mFixedHeightBackground.setVisibility(GONE);
            setBackgroundColor(
                    mThemeColorProvider == null
                            ? SemanticColorUtils.getDefaultBgColor(getContext())
                            : mThemeColorProvider.getThemeColor());
            mShowingFusebox = false;
            updateHairlineVisibility();
            layoutParams.height =
                    getResources().getDimensionPixelSize(R.dimen.toolbar_height_no_shadow);
        }
        setLayoutParams(layoutParams);
    }
}
