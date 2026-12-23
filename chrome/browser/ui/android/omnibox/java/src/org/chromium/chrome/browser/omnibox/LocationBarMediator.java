// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static android.view.View.VISIBLE;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.annotation.SuppressLint;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.util.FloatProperty;
import android.view.KeyEvent;
import android.view.View;
import android.view.View.OnKeyListener;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.constraintlayout.widget.ConstraintSet;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.CallbackUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.browser.banners.AppMenuVerbiage;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.layouts.toolbar.ToolbarWidthConsumer;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensIntentParams;
import org.chromium.chrome.browser.lens.LensMetrics;
import org.chromium.chrome.browser.lens.LensQueryParams;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.AppInstallState;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.Observer;
import org.chromium.chrome.browser.omnibox.LocationBarSelectionController.SelectableView;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownResult;
import org.chromium.chrome.browser.omnibox.UrlBar.ScrollType;
import org.chromium.chrome.browser.omnibox.UrlBar.UrlBarDelegate;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.PopupState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList.FuseboxAttachmentChangeListener;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.geo.GeolocationHeader;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.NavigationTarget;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxAnimator;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsContainer;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdownScrollListener;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SiteSearchActivationSource;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionHandler;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesSettingsBridge;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesState;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.toolbar.ToolbarVariationUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.chrome.browser.util.ChromeAccessibilityUtil;
import org.chromium.components.browser_ui.accessibility.PageZoomIndicatorCoordinator;
import org.chromium.components.browser_ui.share.ShareHelper;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.widget.animation.CancelAwareAnimatorListener;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.PageClassificationUtils;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.search_engines.TemplateUrlService.TemplateUrlServiceObserver;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.webapps.AddToHomescreenCoordinator;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.interpolators.Interpolators;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Objects;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * Mediator for the LocationBar component. Intended location for LocationBar business logic;
 * currently, migration of this logic out of LocationBarLayout is in progress.
 */
@NullMarked
public class LocationBarMediator
        implements Observer,
                OmniboxStub,
                VoiceRecognitionHandler.Observer,
                UrlBarDelegate,
                OnKeyListener,
                FuseboxAttachmentChangeListener,
                ComponentCallbacks,
                TemplateUrlServiceObserver,
                BackPressHandler,
                PauseResumeWithNativeObserver,
                AppBannerManager.Observer,
                OmniboxSuggestionsDropdownScrollListener {

    private static final int ICON_FADE_ANIMATION_DURATION_MS = 150;
    private static final int ICON_FADE_ANIMATION_DELAY_MS = 75;
    private static final long NTP_KEYBOARD_FOCUS_DURATION_MS = 200;
    private static final int WIDTH_CHANGE_ANIMATION_DURATION_MS = 225;
    private static final int WIDTH_CHANGE_ANIMATION_DELAY_MS = 75;

    /** Uma methods for omnibox. */
    public interface OmniboxUma {
        /**
         * Record the NTP navigation events on omnibox.
         *
         * @param url The URL to which the user navigated.
         * @param transition The transition type of the navigation.
         * @param isNtp Whether the current page is a NewTabPage.
         */
        void recordNavigationOnNtp(String url, int transition, boolean isNtp);
    }

    private final FloatProperty<LocationBarMediator> mUrlFocusChangeFractionProperty =
            new FloatProperty<>("") {
                @Override
                public Float get(LocationBarMediator object) {
                    return mUrlFocusChangeFraction;
                }

                @Override
                public void setValue(LocationBarMediator object, float value) {
                    setUrlFocusChangeFraction(value, value);
                }
            };

    private final FloatProperty<LocationBarMediator> mWidthChangeFractionPropertyTablet =
            new FloatProperty<>("") {
                @Override
                public Float get(LocationBarMediator object) {
                    return ((LocationBarTablet) mLocationBarLayout).getWidthChangeFraction();
                }

                @Override
                public void setValue(LocationBarMediator object, float value) {
                    ((LocationBarTablet) mLocationBarLayout).setWidthChangeAnimationFraction(value);
                    if (mUrlHasFocus) {
                        mEmbedderImpl.recalculateOmniboxAlignment();
                    }
                }
            };

    private final View.OnLayoutChangeListener mOnLocationBarLayoutChange =
            (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                if ((right - left) != (oldRight - oldLeft)) {
                    updateActivationChipCompact();
                }
            };

    private final LocationBarLayout mLocationBarLayout;
    private final LocationBarDataProvider mLocationBarDataProvider;
    private final OmniboxResourceProvider mResourceProvider;
    private final @Nullable BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final LocationBarEmbedderUiOverrides mEmbedderUiOverrides;
    private final LocationBarEmbedder mLocationBarEmbedder;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final CallbackController mCallbackController = new CallbackController();
    private final LocationBarNavigator mNavigator;
    private final OneshotSupplier<TemplateUrlService> mTemplateUrlServiceSupplier;
    private final Context mContext;
    private final BackKeyBehaviorDelegate mBackKeyBehavior;
    private final WindowAndroid mWindowAndroid;
    private final ObserverList<UrlFocusChangeListener> mUrlFocusChangeListeners =
            new ObserverList<>();
    private final ObserverList<Callback<String>> mUrlTextChangeListeners = new ObserverList<>();
    private final Rect mRootViewBounds = new Rect();
    private final OmniboxSuggestionsDropdownEmbedderImpl mEmbedderImpl;
    private final @Nullable PageZoomIndicatorCoordinator mPageZoomIndicatorCoordinator;
    private final @Nullable LocationBarFocusScrimHandler mScrimHandler;
    private @Nullable Callback<Boolean> mScrimVisibilityObserver;

    private final boolean mIsTablet;
    private final BooleanSupplier mIsToolbarMicEnabledSupplier;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final Supplier<@Nullable ModalDialogManager> mModalDialogManagerSupplier;
    private final FuseboxCoordinator mFuseboxCoordinator;
    private final FuseboxGuidedTourController mFuseboxGuidedTourController;
    private final Callback<@AutocompleteRequestType Integer> mAutocompleteRequestTypeObserver =
            _ -> onAutocompleteRequestTypeChanged();
    private final Callback<@FulfillmentMode Integer> mFulfillmentModeObserver =
            this::onFulfillmentModeChanged;
    private final Callback<@DisplayState Integer> mDisplayStateObserver =
            this::onDisplayStateChanged;
    private final SettableMonotonicObservableSupplier<SearchEngineService>
            mSearchEngineServiceSupplier = ObservableSuppliers.createMonotonic();
    private final ButtonToolbarWidthConsumer mBookmarkButtonToolbarWidthConsumer;
    private final ButtonToolbarWidthConsumer mInstallButtonToolbarWidthConsumer;
    private final ButtonToolbarWidthConsumer mMicButtonToolbarWidthConsumer;
    private final ButtonToolbarWidthConsumer mLensButtonToolbarWidthConsumer;
    private final ButtonToolbarWidthConsumer mZoomButtonToolbarWidthConsumer;
    private final @Nullable OmniboxChipManager mOmniboxChipManager;
    private final HintTextUpdater mHintTextUpdater;
    private final SettableNonNullObservableSupplier<Boolean> mActivationChipVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mActivationChipSelectedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final Callback<Boolean> mActivationChipSelectedObserver =
            this::onActivationChipSelectionChanged;
    private final Callback<@Nullable AiModeButtonUiConfig> mAiModeButtonUiConfigObserver =
            this::onAiModeButtonUiConfigChanged;
    private final Callback<StatusIconResource> mAiModeButtonIconObserver =
            this::onAiModeButtonIconChanged;
    private final Callback<@Nullable SiteSearchData> mSiteSearchDataObserver =
            _ -> {
                updateActivationChip();
            };
    private final Callback<@Nullable GURL> mPreviewMatchUrlObserver =
            _ -> {
                updateActivationChip();
            };
    private final Callback<String> mUserTextObserver =
            _ -> {
                updateActivationChip();
            };

    private SelectableView mUrlBarSelectableView;
    private SelectableView mFuseboxAttachmentsSelectableView;
    private SelectableView mActivationChipSelectableView;
    private boolean mWaitingForInitialUrl;
    private @Nullable Boolean mIsLensOnOmniboxEnabled;
    private @Nullable ViewGroup mToolbarParent;
    private int mIndexInToolbar;
    private @Nullable View mDropdown;
    private boolean mIsReparenting;
    // Whether a navigation started from the current input session is under way and that session
    // has not been ended yet.
    private boolean mIsLoadingUrlFromCurrentInput;
    private boolean mDeferredFocusCurrentTab;
    private VoiceRecognitionHandler mVoiceRecognitionHandler;
    private StatusCoordinator mStatusCoordinator;
    private @Nullable AutocompleteCoordinator mAutocompleteCoordinator;
    private @Nullable OmniboxPrerender mOmniboxPrerender;
    private UrlBarCoordinator mUrlCoordinator;
    private GURL mOriginalUrl = GURL.emptyGURL();
    private @Nullable Animator mUrlFocusChangeAnimator;
    private boolean mNativeInitialized;
    private boolean mUrlFocusedWithoutAnimations;
    private boolean mIsUrlFocusChangeInProgress;
    private boolean mShouldShowMicButtonWhenUnfocused;
    // Whether the microphone and bookmark buttons should be shown in the tablet location bar. These
    // buttons are hidden if the window size is < 600dp.
    private boolean mShouldShowButtonsWhenUnfocused;
    private float mUrlFocusChangeFraction;
    private @Deprecated boolean mUrlHasFocus; // Please check mCurrentInput instead.
    private final NonNullObservableSupplier<Boolean> mWindowHasFocusSupplier;
    private final Callback<Boolean> mOnWindowFocusChanged = this::onWindowFocusChanged;
    private final Callback<Boolean> mTextWrappingObserver = this::onTextWrappingChanged;
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;

    private @Nullable Boolean mPreviousDeleteButtonVisible;
    private @Nullable Boolean mPreviousInstallButtonVisible;
    private @Nullable Boolean mPreviousMicButtonVisible;
    private @Nullable Boolean mPreviousLensButtonVisible;
    private @Nullable Boolean mPreviousBookmarkButtonVisible;
    private @Nullable Boolean mPreviousZoomButtonVisible;
    private LensController mLensController;
    // Tracks if the location bar is laid out in a focused state due to an ntp scroll.
    private boolean mIsLocationBarFocusedFromNtpScroll;
    private boolean mAccessibilityFocusWorkaroundInProgress;
    // Configuration of the AI Mode entry point offered by the current default search engine, or
    // null when no entry point may be shown. Native applies every eligibility check before handing
    // over a config, so a non-null value alone means the entry point is permitted; callers must not
    // re-derive eligibility (e.g. by special-casing Google) on top of it. See
    // SearchEngineService#getAiModeButtonUiConfigSupplier.
    private @Nullable AiModeButtonUiConfig mAiModeButtonUiConfig;
    // Whether the client is eligible for the fusebox; a set of UI tools for creating multimodal,
    // AI-assisted queries that are fulfilled by AI Mode. Every client that is eligible for fusebox
    // is aim-eligible, but not every AIM-eligible client is Fusebox-eligible. AIM-but-not-Fusebox
    // clients get AIM UI affordances, e.g. the activation chip, but not Fusebox ones.
    private boolean mIsFuseboxEligible;
    private @Nullable Drawable mAiModeButtonIcon;
    private boolean mTintAiModeButtonIcon;
    private @BrandedColorScheme int mBrandedColorScheme = BrandedColorScheme.APP_DEFAULT;
    // TODO(https://crbug.com/481357849): Remove this.
    private boolean mHasEverUpdatedBrandedColorScheme;
    private @Nullable SearchEngineService mSearchEngineService;
    private @Nullable AddToHomescreenCoordinator mAddToHomescreenCoordinatorForTesting;
    private @Nullable AutocompleteInput mCurrentInput;
    private @Nullable FuseboxSessionState mCurrentSession;
    private @Nullable FuseboxAttachmentModelList mFuseboxAttachmentModelList;
    private @Nullable Callback<@FulfillmentMode Integer> mOnFulfillmentModeChangedCallback;
    private boolean mMiniOriginMode;
    private LocationBarSelectionController mSelectionController;
    private boolean mIsTextWrapping;
    private boolean mIsKeyboardDismissedByScroll;
    private @Nullable NonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier;

    /*package */ LocationBarMediator(
            Context context,
            LocationBarLayout locationBarLayout,
            LocationBarDataProvider locationBarDataProvider,
            OmniboxResourceProvider resourceProvider,
            LocationBarEmbedderUiOverrides embedderUiOverrides,
            MonotonicObservableSupplier<Profile> profileSupplier,
            LocationBarNavigator locationBarNavigator,
            OneshotSupplier<TemplateUrlService> templateUrlServiceSupplier,
            BackKeyBehaviorDelegate backKeyBehavior,
            WindowAndroid windowAndroid,
            boolean isTablet,
            LensController lensController,
            BooleanSupplier isToolbarMicEnabledSupplier,
            OmniboxSuggestionsDropdownEmbedderImpl dropdownEmbedder,
            @Nullable BrowserControlsStateProvider browserControlsStateProvider,
            Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
            @Nullable PageZoomIndicatorCoordinator pageZoomIndicatorCoordinator,
            FuseboxCoordinator fuseboxCoordinator,
            FuseboxGuidedTourController fuseboxGuidedTourController,
            LocationBarEmbedder locationBarEmbedder,
            @Nullable OmniboxChipManager omniboxChipManager,
            @Nullable LocationBarFocusScrimHandler scrimHandler,
            NonNullObservableSupplier<Boolean> windowHasFocusSupplier) {
        mContext = context;
        mLocationBarLayout = locationBarLayout;
        mLocationBarLayout.addOnLayoutChangeListener(mOnLocationBarLayoutChange);
        mLocationBarDataProvider = locationBarDataProvider;
        mResourceProvider = resourceProvider;
        mLocationBarEmbedder = locationBarEmbedder;
        mFuseboxCoordinator = fuseboxCoordinator;
        mFuseboxGuidedTourController = fuseboxGuidedTourController;
        mLocationBarDataProvider.addObserver(this);
        mEmbedderUiOverrides = embedderUiOverrides;
        mProfileSupplier = profileSupplier;
        mProfileSupplier.addSyncObserverAndPostIfNonNull(
                mCallbackController.makeCancelable(this::setProfile));
        mTemplateUrlServiceSupplier = templateUrlServiceSupplier;
        mBackKeyBehavior = backKeyBehavior;
        mWindowAndroid = windowAndroid;
        mIsTablet = isTablet;
        mShouldShowButtonsWhenUnfocused = isTablet;
        mLensController = lensController;
        mIsToolbarMicEnabledSupplier = isToolbarMicEnabledSupplier;
        mEmbedderImpl = dropdownEmbedder;
        mBrowserControlsStateProvider = browserControlsStateProvider;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mPageZoomIndicatorCoordinator = pageZoomIndicatorCoordinator;
        mWindowHasFocusSupplier = windowHasFocusSupplier;
        mWindowHasFocusSupplier.addSyncObserver(mOnWindowFocusChanged);
        mNavigator = locationBarNavigator;
        if (mPageZoomIndicatorCoordinator != null) {
            mPageZoomIndicatorCoordinator.setOnDismissCallbacks(
                    () -> updateZoomButtonVisibility(/* notifyEmbedder= */ true));
        }
        AppBannerManager.addObserver(this);
        mScrimHandler = scrimHandler;
        if (mScrimHandler != null) {
            mScrimVisibilityObserver =
                    mCallbackController.makeCancelable(this::onScrimVisibilityChanged);
            mScrimHandler.getScrimVisibilitySupplier().addSyncObserver(mScrimVisibilityObserver);
        }

        mBookmarkButtonToolbarWidthConsumer =
                new ButtonToolbarWidthConsumer(
                        mContext,
                        mIsTablet,
                        this::shouldShowBookmarkButton,
                        this::setBookmarkButtonVisibility);
        mInstallButtonToolbarWidthConsumer =
                new ButtonToolbarWidthConsumer(
                        mContext,
                        mIsTablet,
                        this::shouldShowInstallButton,
                        this::setInstallButtonVisibility);
        mMicButtonToolbarWidthConsumer =
                new ButtonToolbarWidthConsumer(
                        mContext,
                        mIsTablet,
                        this::shouldShowMicButton,
                        this::setMicButtonVisibility) {

                    @Override
                    public boolean hasSpaceToShow() {
                        if (mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                                == FuseboxLayoutMode.SUGGESTIONS_POPOVER) {
                            return true;
                        }
                        return super.hasSpaceToShow();
                    }

                    @Override
                    public int updateVisibility(int availableWidth) {
                        if (mShouldShowButton.get()
                                && mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                                        == FuseboxLayoutMode.SUGGESTIONS_POPOVER) {
                            mUpdateButtonVisibility.onResult(true);
                            return mButtonWidth;
                        }
                        return super.updateVisibility(availableWidth);
                    }
                };
        mLensButtonToolbarWidthConsumer =
                new ButtonToolbarWidthConsumer(
                        mContext,
                        mIsTablet,
                        this::shouldShowLensButton,
                        this::setLensButtonVisibility);
        mZoomButtonToolbarWidthConsumer =
                new ButtonToolbarWidthConsumer(
                        mContext,
                        mIsTablet,
                        this::shouldShowZoomButton,
                        this::setZoomButtonVisibility);

        mFuseboxCoordinator
                .getFuseboxStateSupplier()
                .addSyncObserverAndPostIfNonNull(
                        mCallbackController.makeCancelable(this::onFuseboxStateChanged));
        mFuseboxCoordinator
                .getFuseboxLayoutModeSupplier()
                .addSyncObserverAndPostIfNonNull(
                        mCallbackController.makeCancelable(
                                mLocationBarLayout::setFuseboxLayoutMode));
        mFuseboxCoordinator
                .getHasAttachmentsSupplier()
                .addSyncObserver(mCallbackController.makeCancelable(this::onHasAttachmentsChanged));
        mFuseboxCoordinator.setOnInteractionCompletedCallback(this::onFuseboxInteractionCompleted);
        mLocationBarLayout
                .getActivationChip()
                .setOnClickListener(v -> onActivationChipClicked(/* viaKeyboard= */ false));
        mOmniboxChipManager = omniboxChipManager;
        mHintTextUpdater =
                new HintTextUpdater(
                        mResourceProvider,
                        mLocationBarDataProvider,
                        mEmbedderUiOverrides,
                        mSearchEngineServiceSupplier,
                        mFuseboxCoordinator,
                        mActivationChipVisibilitySupplier,
                        mActivationChipSelectedSupplier,
                        mProfileSupplier,
                        (hint) -> mUrlCoordinator.setUrlBarHintText(hint),
                        (a11yHint) -> mUrlCoordinator.setAccessibilityHintText(a11yHint));
        mActivationChipSelectedSupplier.addSyncObserver(mActivationChipSelectedObserver);

        @PageClassification
        int pageClass = mLocationBarDataProvider.getPageClassification(/* prefetch= */ false);
        if (ToolbarVariationUtils.isToolbarUiRefactorEnabled(mContext)
                && OmniboxViewUtil.isRegularTabContext(pageClass)) {
            GURL currentUrl = mLocationBarDataProvider.getCurrentGurl();
            if (OmniboxUrlUtils.isNtpUrl(currentUrl)
                    || (!GURL.isEmptyOrInvalid(currentUrl) && mLocationBarDataProvider.hasTab())) {
                mWaitingForInitialUrl = false;
                mLocationBarLayout.setUrlAndStatusGroupVisibility(true);
            } else {
                mWaitingForInitialUrl = true;
            }
        } else {
            mWaitingForInitialUrl = false;
        }

        onConfigurationChanged(mContext.getResources().getConfiguration());
    }

    /**
     * Sets coordinators post-construction; they can't be set at construction time since
     * LocationBarMediator is a delegate for them, so is constructed beforehand.
     *
     * @param urlCoordinator Coordinator for the url bar.
     * @param autocompleteCoordinator Coordinator for the autocomplete component.
     * @param statusCoordinator Coordinator for the status icon.
     */
    @Initializer
    /*package */ void setCoordinators(
            UrlBarCoordinator urlCoordinator,
            AutocompleteCoordinator autocompleteCoordinator,
            StatusCoordinator statusCoordinator) {
        mUrlCoordinator = urlCoordinator;
        mAutocompleteCoordinator = autocompleteCoordinator;
        mStatusCoordinator = statusCoordinator;
        mUrlTextWrappingSupplier = urlCoordinator.getUrlTextWrappingSupplier();
        mUrlTextWrappingSupplier.addSyncObserverAndCallIfNonNull(mTextWrappingObserver);

        // Set up VoiceRecognitionHandler once mAutocompleteCoordinator is set.
        if (mVoiceRecognitionHandler == null) {
            mVoiceRecognitionHandler =
                    new VoiceRecognitionHandler(
                            this,
                            mLocationBarDataProvider,
                            mAutocompleteCoordinator,
                            mWindowAndroid,
                            mProfileSupplier);
            mVoiceRecognitionHandler.addObserver(this);
        }

        mAutocompleteCoordinator.addOmniboxSuggestionsDropdownScrollListener(this);
        SelectableView autocompleteSelectableView =
                new SelectableView() {
                    @Override
                    public boolean isAutocompleteList() {
                        return true;
                    }

                    @Override
                    public boolean isVisible() {
                        return mAutocompleteCoordinator != null
                                && mAutocompleteCoordinator.isServingSuggestions();
                    }

                    @Override
                    public void setSelected(boolean isSelected) {}

                    @Override
                    public void handleActivationEvent(KeyEvent event) {}
                };

        mUrlBarSelectableView =
                new SelectableView() {
                    @Override
                    public boolean isVisible() {
                        return true;
                    }

                    @Override
                    public void setSelected(boolean isSelected) {}

                    @Override
                    public void handleActivationEvent(KeyEvent event) {
                        if (mAutocompleteCoordinator == null) return;
                        @NavigationTarget int target = NavigationTarget.CURRENT_TAB;
                        if (event.isAltPressed() && event.isShiftPressed()) {
                            target = NavigationTarget.NEW_BACKGROUND_TAB;
                        } else if (event.isAltPressed()) {
                            target = NavigationTarget.NEW_TAB;
                        } else if (event.isShiftPressed()) {
                            target = NavigationTarget.NEW_WINDOW;
                        }
                        mAutocompleteCoordinator.loadTypedOmniboxText(event.getEventTime(), target);
                    }
                };

        mActivationChipSelectableView =
                wrapSelectableView(
                        mLocationBarLayout.getActivationChip(),
                        mActivationChipSelectedSupplier::set,
                        () -> onActivationChipClicked(/* viaKeyboard= */ true));

        mFuseboxAttachmentsSelectableView =
                new SelectableView() {
                    @Override
                    public boolean isVisible() {
                        return mFuseboxCoordinator.getHasAttachmentsSupplier().get();
                    }

                    @Override
                    public void setSelected(boolean isSelected) {}

                    @Override
                    public void handleActivationEvent(KeyEvent event) {}
                };

        List<SelectableView> selectableViews =
                List.of(
                        mUrlBarSelectableView,
                        mActivationChipSelectableView,
                        wrapSelectableView(mLocationBarLayout.getDeleteButton()),
                        mFuseboxAttachmentsSelectableView,
                        autocompleteSelectableView,
                        wrapSelectableView(
                                mLocationBarLayout.findViewById(R.id.fusebox_plus_button)),
                        wrapSelectableView(mLocationBarLayout.getMicButton()),
                        wrapSelectableView(mLocationBarLayout.getNavigateButton()));
        mSelectionController = new LocationBarSelectionController(selectableViews);
        mSelectionController.setSelectionChangedCallback(this::onLocationBarSelectionChanged);

        updateShouldAnimateIconChanges();
        updateButtonVisibility();
        updateSearchEngineStatusIconShownState();
        updateUrlBarAccessibilityWarning();

        LocationBarDragDropHandler dragDropHandler =
                new LocationBarDragDropHandler(this, mLocationBarDataProvider);
        mLocationBarLayout.setOnDragListener(dragDropHandler);
        mLocationBarLayout.getUrlBar().setOnDragListener(dragDropHandler);
    }

    private SelectableView wrapSelectableView(
            View view, @Nullable Callback<Boolean> onSelectionChanged, Runnable onActivated) {
        return new SelectableView() {
            @Override
            public boolean isVisible() {
                return view.getVisibility() == View.VISIBLE;
            }

            @Override
            public void setSelected(boolean isSelected) {
                view.setSelected(isSelected);
                if (onSelectionChanged != null) {
                    onSelectionChanged.onResult(isSelected);
                }
            }

            @Override
            public void handleActivationEvent(KeyEvent event) {
                onActivated.run();
            }
        };
    }

    private SelectableView wrapSelectableView(View view) {
        return wrapSelectableView(view, /* onSelectionChanged= */ null, view::performClick);
    }

    @SuppressWarnings("NullAway")
    /* package */ void destroy() {
        mCallbackController.destroy();
        endInput();

        TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
        if (templateUrlService != null) {
            templateUrlService.removeObserver(this);
        }
        mLocationBarLayout.getActivationChip().setOnClickListener(null);
        mActivationChipSelectedSupplier.removeObserver(mActivationChipSelectedObserver);
        if (mSearchEngineService != null) {
            mSearchEngineService
                    .getAiModeButtonUiConfigSupplier()
                    .removeObserver(mAiModeButtonUiConfigObserver);
            mSearchEngineService
                    .getAiModeButtonIconSupplier()
                    .removeObserver(mAiModeButtonIconObserver);
        }
        mHintTextUpdater.destroy();
        mStatusCoordinator = null;
        mAutocompleteCoordinator.removeOmniboxSuggestionsDropdownScrollListener(this);
        mAutocompleteCoordinator = null;
        mUrlCoordinator = null;
        mVoiceRecognitionHandler.removeObserver(this);
        mVoiceRecognitionHandler.destroy();
        mVoiceRecognitionHandler = null;
        mLocationBarDataProvider.removeObserver(this);
        mWindowHasFocusSupplier.removeObserver(mOnWindowFocusChanged);
        mUrlFocusChangeListeners.clear();
        mUrlTextChangeListeners.clear();
        if (mPageZoomIndicatorCoordinator != null) {
            mPageZoomIndicatorCoordinator.setOnDismissCallbacks(null);
        }
        AppBannerManager.removeObserver(this);
        if (mScrimHandler != null && mScrimVisibilityObserver != null) {
            mScrimHandler.getScrimVisibilitySupplier().removeObserver(mScrimVisibilityObserver);
            mScrimVisibilityObserver = null;
        }
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
        if (mOmniboxPrerender != null) {
            mOmniboxPrerender.destroy();
            mOmniboxPrerender = null;
        }
        mLocationBarLayout.removeOnLayoutChangeListener(mOnLocationBarLayoutChange);
        mDeferredFocusCurrentTab = false;
        if (mUrlTextWrappingSupplier != null) {
            mUrlTextWrappingSupplier.removeObserver(mTextWrappingObserver);
        }
        if (mCurrentSession != null) {
            disconnectObservers(mCurrentSession);
            mCurrentSession = null;
            mCurrentInput = null;
        }
    }

    /*package */ void onUrlFocusChange(UrlBarFocusChangeInfo info) {
        boolean hasFocus = info.hasFocus;
        if (mAccessibilityFocusWorkaroundInProgress) {
            return;
        }
        if (!hasFocus) {
            mPreviousLensButtonVisible = null;
        }
        setUrlFocusChangeInProgress(true);
        mUrlHasFocus = hasFocus;
        // Intercept back press if it has focus.
        mBackPressStateSupplier.set(mUrlHasFocus);
        updateButtonVisibility();
        updateShouldAnimateIconChanges();
        onPrimaryColorChanged();
        updateUrlBarAccessibilityWarning();

        if (hasFocus) {
            mDeferredFocusCurrentTab = false;
            if (mNativeInitialized) RecordUserAction.record("FocusLocation");
            if (shouldEnterStandbyForKeyboardFocus(info)) {
                mUrlFocusedWithoutAnimations = true;
                beginInput(
                        new AutocompleteInput(OmniboxFocusReason.KEYBOARD_NAVIGATION_FOCUS)
                                .setAutocompleteState(AutocompleteState.STANDBY)
                                .setDisplayState(DisplayState.DRAFTING)
                                .setSelection(TextSelection.SELECT_ALL));
            } else {
                FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
                if (session != null
                        && session.getAutocompleteInput().getAutocompleteState()
                                == AutocompleteState.DISABLED) {
                    session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
                }
            }
        } else {
            mUrlFocusedWithoutAnimations = false;
        }

        if (!mUrlFocusedWithoutAnimations) handleUrlFocusAnimation(hasFocus);

        if (mCurrentInput != null && hasFocus) {
            boolean wasDraftingNoFocus = displayStateEquals(DisplayState.DRAFTING_NO_FOCUS);
            if (wasDraftingNoFocus) {
                mCurrentInput.setSelection(TextSelection.SELECT_ALL);
            }
            // DisplayState transition. Upgrade to at least DRAFTING because we have focus now.
            if (mCurrentInput.getDisplayState() != DisplayState.SUGGESTIONS) {
                mCurrentInput.setDisplayState(DisplayState.DRAFTING);
            }
            // Push after the transition: what the UrlBar shows and reports to Autofill services
            // depends on the display state.
            if (wasDraftingNoFocus) {
                pushUrlBarDataFromCurrentInput();
            }
        }

        if (hasFocus
                && mLocationBarDataProvider.hasTab()
                && !mLocationBarDataProvider.isIncognito()) {
            TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
            if (templateUrlService != null) {
                GeolocationHeader.primeLocationForGeoHeaderIfEnabled(
                        assertNonNull(mProfileSupplier.get()), templateUrlService);
            } else {
                mTemplateUrlServiceSupplier.onAvailable(
                        (service) -> {
                            GeolocationHeader.primeLocationForGeoHeaderIfEnabled(
                                    assertNonNull(mProfileSupplier.get()), service);
                        });
            }
            if (shouldSkipDuplicateZeroSuggestPrefetch()) {
                maybeStartPrewarm();
            } else {
                hintZeroSuggestRefresh();
            }
        }
    }

    @VisibleForTesting
    /*package */ void onUrlFocusChange(boolean hasFocus) {
        onUrlFocusChange(new UrlBarFocusChangeInfo(hasFocus, View.FOCUS_DOWN));
    }

    /*package */ void onFinishNativeInitialization() {
        mNativeInitialized = true;
        mOmniboxPrerender = new OmniboxPrerender();
        mTemplateUrlServiceSupplier.onAvailable(
                mCallbackController.makeCancelable(
                        (templateUrlService) -> {
                            Profile profile = mProfileSupplier.get();
                            assert profile != null;
                            templateUrlService.addObserver(this);
                            if (mIsLensOnOmniboxEnabled != null) {
                                onTemplateURLServiceChanged();
                                updateLensButtonVisibility(/* notifyEmbedder= */ true);
                            }
                            GeolocationHeader.primeLocationForGeoHeaderIfEnabled(
                                    profile, templateUrlService);
                        }));

        mLocationBarLayout.onFinishNativeInitialization();
        Profile profile = mProfileSupplier.get();
        if (profile != null) {
            setProfile(profile);
        }

        mLocationBarLayout.setMicButtonDrawable(
                AppCompatResources.getDrawable(mContext, R.drawable.ic_mic_white_24dp));

        onPrimaryColorChanged();

        updateButtonVisibility();
    }

    /* package */ void setUrlFocusChangeFraction(
            float ntpSearchBoxScrollFraction, float urlFocusChangeFraction) {
        float fraction = Math.max(ntpSearchBoxScrollFraction, urlFocusChangeFraction);
        mUrlFocusChangeFraction = fraction;
        if (mIsTablet) {
            mLocationBarDataProvider
                    .getNewTabPageDelegate()
                    .setUrlFocusChangeAnimationPercent(fraction);
            mLocationBarLayout.setUrlFocusChangePercent(
                    fraction, fraction, mIsUrlFocusChangeInProgress);
        } else {
            // Determine when the focus state changes as a result of ntp scrolling.
            boolean isLocationBarFocusedFromNtpScroll =
                    fraction > 0f && !mIsUrlFocusChangeInProgress;
            if (isLocationBarFocusedFromNtpScroll != mIsLocationBarFocusedFromNtpScroll) {
                mIsLocationBarFocusedFromNtpScroll = isLocationBarFocusedFromNtpScroll;
                onUrlFocusedFromNtpScrollChanged();
            }

            if (!ChromeFeatures.ToolbarPhoneAnimationRefactor.isEnabled()) {
                if (fraction > 0f) {
                    setUrlActionContainerVisibility(true);
                } else if (fraction == 0f && !mIsUrlFocusChangeInProgress) {
                    // If a URL focus change is in progress, then it will handle setting the
                    // visibility correctly after it completes.  If done here, it would cause the
                    // URL to jump due to a badly timed layout call.
                    setUrlActionContainerVisibility(false);
                }
            }

            // Add expansion animation for the space besides status view in location bar.
            mLocationBarLayout.setUrlFocusChangePercent(
                    ntpSearchBoxScrollFraction,
                    urlFocusChangeFraction,
                    mIsUrlFocusChangeInProgress);
        }
    }

    /* package */ void onUrlFocusedFromNtpScrollChanged() {
        updateButtonVisibility();
    }

    /*package */ void setUnfocusedWidth(int unfocusedWidth) {
        mLocationBarLayout.setUnfocusedWidth(unfocusedWidth);
    }

    /*package */ void updateVisualsForState() {
        onPrimaryColorChanged();
    }

    /*package */ @BrandedColorScheme
    int getBrandedColorScheme() {
        return mBrandedColorScheme;
    }

    /*package */ void setShowTitle(boolean showTitle) {
        // This method is only used in CustomTabToolbar.
    }

    public void maybeShowOrClearCursorInLocationBar() {
        if (!DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext)) return;
        Tab tab = mLocationBarDataProvider.getTab();
        if (tab == null) return;
        boolean onNtp = OmniboxUrlUtils.isNtpUrl(mLocationBarDataProvider.getCurrentGurl());

        if (ChromeAccessibilityUtil.get().isAccessibilityEnabled()
                && mLocationBarDataProvider.getNewTabPageDelegate().isCurrentlyVisible()) {
            mUrlCoordinator.requestAccessibilityFocus();
        }

        // While a hardware keyboard is connected, loading the NTP should cause the URL bar to gain
        // focus with a blinking cursor and without focus animations. Loading a non-NTP URL should
        // clear such focus if it exists.
        if (!DeviceInput.supportsAlphabeticKeyboard()) return;
        if (onNtp) {
            showUrlBarCursorWithoutFocusAnimations();
        } else {
            clearUrlBarCursorWithoutFocusAnimations();
        }
    }

    /*package */ void showUrlBarCursorWithoutFocusAnimations() {
        if (!DeviceInput.supportsAlphabeticKeyboard()) return;

        // Verify if Hardware keyboard still requests Software keyboard (IME) to be used.
        // If that happens, suppress early focus to take Software keyboard out of the way.
        // This is specifically relevant in Incognito mode, where Soft keyboard clobbers relevant
        // messages.
        // The setting below is not explicitly itemized in Settings.Secure, but it corresponds
        // to whether Software keyboard would be called up when Physical keyboard is in use on
        // Pixel devices.
        if (KeyboardUtils.shouldShowImeWithHardwareKeyboard(mContext)) return;

        // Do not go to standby for existing NTPs that have already been unfocused.
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        if (session != null) {
            if (session.getAutocompleteInput().getAutocompleteState()
                    == AutocompleteState.DISABLED) {
                return;
            }
            // The session is already active (e.g. established in STANDBY mode), so avoid restarting
            // a new session. Ensure all components bind to the active session and UrlBar requests
            // focus.
            if (session.isSessionActive()) {
                beginOrResumeInput(/* activateNewSession= */ false);
                if (!mUrlCoordinator.hasFocus()) {
                    mUrlFocusedWithoutAnimations = true;
                    mUrlCoordinator.requestFocus();
                }
                return;
            }
        }

        mUrlFocusedWithoutAnimations = true;
        // This method should only be called on devices with a hardware keyboard attached, as
        // described in the documentation for LocationBar#showUrlBarCursorWithoutFocusAnimations.
        beginInput(
                new AutocompleteInput(OmniboxFocusReason.DEFAULT_WITH_HARDWARE_KEYBOARD)
                        .setAutocompleteState(AutocompleteState.STANDBY));
    }

    /**
     * If the URL bar was previously focused on the NTP due to a connected keyboard, an navigation
     * away from the NTP should clear this focus before filling the current tab's URL.
     */
    /*package */ void clearUrlBarCursorWithoutFocusAnimations() {
        if (mUrlFocusedWithoutAnimations) {
            // If we did not run the focus animations, then the user has not typed any text.
            // So, clear the focus and accept whatever URL the page is currently attempting to
            // display, given that the current tab is not displaying the NTP.
            endInput();
        }
    }

    /*package */ void revertChanges() {
        if (mCurrentInput != null) {
            // Propagate the requested update to both Autocomplete and the UrlBar.
            // Programmatic reselection of user text on UrlBar does not propagate the change to
            // TextChange listeners.
            mCurrentInput
                    .setRequestType(AutocompleteRequestType.SEARCH)
                    .setAutocompleteState(AutocompleteState.STANDBY)
                    .setDisplayState(DisplayState.DRAFTING)
                    .restoreInitialInput()
                    .setSelection(TextSelection.SELECT_ALL);
            pushUrlBarDataFromCurrentInput();
            mUrlCoordinator.setKeyboardVisibility(false);
        } else {
            updateUrl();
        }
    }

    /** Triggers on EACH key press to drive fast site-search triggers. */
    /* package */ void onUrlTextRichChanged(UrlBarTextChangeInfo info) {
        if (mCurrentInput == null) return;

        if (shouldTriggerSiteSearch(info) && mAutocompleteCoordinator != null) {
            mAutocompleteCoordinator.triggerSiteSearch(SiteSearchActivationSource.SPACE);
        }
    }

    /** Triggers only when IME input batch completes to drive autocomplete. */
    /* package */ void onUrlTextChanged(String text) {
        for (Callback<String> listener : mUrlTextChangeListeners) {
            listener.onResult(text);
        }
        updateButtonVisibility();
        updateActivationChipCompact();
        if (mCurrentInput == null) return;

        if (mSelectionController.getSelectedView() != mUrlBarSelectableView) {
            mSelectionController.reset();
        }

        TextSelection selection =
                new TextSelection(
                        mUrlCoordinator.getSelectionStart(), mUrlCoordinator.getSelectionEnd());
        mCurrentInput
                .setUserText(text, selection)
                .setAllowUserTextAutocompletion(mUrlCoordinator.shouldAutocomplete());
    }

    /**
     * Determines whether site-search should be triggered based on the current text change.
     * Expression triggers if a single space character was introduced.
     *
     * <p>Note that this is an initial check. The AutocompleteCoordinator will perform a more
     * thorough check to determine if site-search should be triggered based on whether the keyword
     * is valid.
     *
     * @param info Information about the text change.
     * @return True if site-search should be triggered, false otherwise.
     */
    @VisibleForTesting
    /* package */ boolean shouldTriggerSiteSearch(UrlBarTextChangeInfo info) {
        if (info.isDelete()) {
            // Deletions should never trigger site-search. This helps avoid accidentally activating
            // site-search when the user is trying to delete text.
            return false;
        }

        String text = info.getText();

        if (text.startsWith(" ")) {
            // Don't trigger site search if leading by spaces.
            return false;
        }

        // Check if a single space character was added (either by pure insertion or by replacing
        // selection with a single space).
        // This is the primary condition for site-search activation.
        boolean singleSpaceAdded =
                info.getAfter() == 1
                        && info.getStart() < text.length()
                        && text.charAt(info.getStart()) == ' ';
        if (!singleSpaceAdded) {
            return false;
        }

        String textBeforeSpace = text.substring(0, info.getStart());
        if (textBeforeSpace.trim().isEmpty()) {
            // No valid text before space (e.g. space as first character, or consecutive spaces).
            return false;
        }

        if (textBeforeSpace.contains(" ")) {
            // Multiple words before space. We only trigger site search if the user typed a space
            // after a single word (e.g. keywords + space). If there are multiple words, it is
            // likely a normal query.
            return false;
        }

        return true;
    }

    @Override
    public void onSuggestionDropdownScroll() {
        mIsKeyboardDismissedByScroll = true;
    }

    @Override
    public void onSuggestionDropdownOverscrolledToTop() {
        mIsKeyboardDismissedByScroll = false;
    }

    @Override
    public void onSuggestionDropdownScrollOffsetChanged(int scrollOffset) {
        mLocationBarLayout.onSuggestionsListScrollOffsetChanged(scrollOffset);
    }

    /* package */ void onSuggestionsChanged(
            @Nullable AutocompleteMatch defaultMatch, boolean hasSuggestions) {
        // Ensure layout is notified of cleared suggestions even after input is suspended.
        mLocationBarLayout.onSuggestionsChanged(hasSuggestions);

        if (mAutocompleteCoordinator == null || mCurrentInput == null) return;

        String userText = mCurrentInput.getUserText();
        if (mScrimHandler != null) {
            // Respond to events of user reverting back to suppressed state by pressing <Esc> key.
            // This only matters in scenarios where a physical keyboard is connected.
            // See handleEscPress below.
            mScrimHandler.setVisibility(
                    !OmniboxCapabilities.isDesktopPlatform()
                            && mCurrentInput.getAutocompleteState() == AutocompleteState.ENABLED);
        }
        updateScrimOpacity(hasSuggestions);

        if (mUrlCoordinator.shouldAutocomplete()) {
            String siteSearchLabel = null;
            if (mCurrentInput.getSiteSearchData() != null) {
                siteSearchLabel = mCurrentInput.getSiteSearchData().fullName;
            } else if (defaultMatch != null && defaultMatch.getAssociatedKeyword() != null) {
                TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
                if (templateUrlService != null) {
                    siteSearchLabel =
                            templateUrlService.getFullNameFromTemplateUrl(
                                    defaultMatch.getAssociatedKeyword());
                }
            }

            mUrlCoordinator.setAutocompleteText(
                    userText,
                    defaultMatch != null ? defaultMatch.getInlineAutocompletion() : null,
                    defaultMatch != null ? defaultMatch.getAdditionalText() : null,
                    siteSearchLabel);
        }

        // Handle the case where suggestions (in particular zero suggest) are received without the
        // URL focusing happening.
        if (mUrlFocusedWithoutAnimations && mUrlHasFocus) {
            handleUrlFocusAnimation(/* hasFocus= */ true);
        }

        Profile profile = mProfileSupplier.get();
        if (mNativeInitialized
                && profile != null
                && !CommandLine.getInstance().hasSwitch(ChromeSwitches.DISABLE_INSTANT)
                && DeviceClassManager.enablePrerendering()
                && PreloadPagesSettingsBridge.getState(profile) != PreloadPagesState.NO_PRELOADING
                && mLocationBarDataProvider.hasTab()
                && mCurrentInput.isConventionalRequestType()) {
            assumeNonNull(mOmniboxPrerender);
            mOmniboxPrerender.prerenderMaybe(
                    userText,
                    mOriginalUrl.getSpec(),
                    mAutocompleteCoordinator.getCurrentNativeAutocompleteResult(),
                    profile,
                    mLocationBarDataProvider.getTab());
        }

        boolean isAimRequest = ToolModeUtils.isAimRequest(mCurrentInput.getRequestType());
        if (hasSuggestions || isAimRequest) {
            mCurrentInput.setDisplayState(DisplayState.SUGGESTIONS);
        } else if (mCurrentInput.getDisplayState() == DisplayState.SUGGESTIONS) {
            mCurrentInput.setDisplayState(DisplayState.DRAFTING);
        }

        mUrlCoordinator.onUrlBarSuggestionsChanged(
                mAutocompleteCoordinator.getSuggestionCount() != 0);
    }

    @Override
    public void loadUrl(OmniboxLoadUrlParams omniboxLoadUrlParams) {
        try (TraceEvent e = TraceEvent.scoped("LocationBarMediator.loadUrl")) {
            // The code of the rest of this class ensures that this can't be called until the native
            // side is initialized
            assert mNativeInitialized : "Loading URL before native side initialized";

            // The navigation may be reported through onUrlChanged() before the input session is
            // ended by the task posted below.
            mIsLoadingUrlFromCurrentInput = mCurrentInput != null;
            if (!mNavigator.loadUrl(omniboxLoadUrlParams)) {
                mIsLoadingUrlFromCurrentInput = false;
            } else {
                // Without posting this task, focusCurrentTab runs on the critical path of
                // navigation. Post it to postpone running focusCurrentTab and prioritize running
                // navigation code.
                PostTask.postTask(TaskTraits.UI_USER_VISIBLE, this::endInputAndFocusCurrentTab);
            }
        }
    }

    /* package */ boolean didFocusUrlFromFakebox() {
        // Retrieve state for the tab in case we are in the process of activating the input session.
        var state = FuseboxSessionState.from(mLocationBarDataProvider);
        if (state == null) return false;

        return switch (state.getAutocompleteInput().getFocusReason()) {
            case OmniboxFocusReason.FAKE_BOX_TAP,
                    OmniboxFocusReason.FAKE_BOX_LONG_PRESS,
                    OmniboxFocusReason.TASKS_SURFACE_FAKE_BOX_LONG_PRESS,
                    OmniboxFocusReason.TASKS_SURFACE_FAKE_BOX_TAP,
                    OmniboxFocusReason.FAKE_BOX_PLUS_BUTTON_TAP ->
                    true;
            default -> false;
        };
    }

    /** Recalculates the visibility of the buttons inside the location bar. */
    /* package */ void updateButtonVisibility() {
        updateDeleteButtonVisibility();
        updateBackButtonVisibility();
        updateNavigateButtonVisibility();
        updateInstallButtonVisibility(/* notifyEmbedder= */ false);
        updateMicButtonVisibility(/* notifyEmbedder= */ false);
        updateLensButtonVisibility(/* notifyEmbedder= */ false);
        if (mIsTablet) {
            updateBookmarkButtonVisibility(/* notifyEmbedder= */ false);
            updateZoomButtonVisibility(/* notifyEmbedder= */ false);
        }

        mLocationBarEmbedder.onWidthConsumerVisibilityChanged();

        if (mOmniboxChipManager != null) {
            updateOmniboxChipVisibility();
        }

        updateActivationChip();
    }

    private void updateUrlBarAccessibilityWarning() {
        if (mUrlCoordinator == null) return;
        String warning = null;
        Tab tab = mLocationBarDataProvider.getTab();
        boolean isNtp = tab != null && OmniboxUrlUtils.isNtpUrl(tab.getUrl());
        boolean shouldShowWarning =
                BrowserUiUtils.isPageInfoMovedToAppMenu(mContext)
                        && mLocationBarDataProvider.getSecurityLevel()
                                != ConnectionSecurityLevel.SECURE
                        && !isNtp
                        && !mUrlHasFocus;
        if (shouldShowWarning) {
            warning = mContext.getString(R.string.page_info_not_secure_description);
        }
        mUrlCoordinator.setAccessibilityWarning(warning);
    }

    private void updateUrlBarAccessibilityOrder(boolean isChipVisible) {
        if (isChipVisible) {
            mLocationBarLayout
                    .getUrlBar()
                    .setAccessibilityTraversalBefore(R.id.fusebox_activation_chip);
        } else if (mLocationBarLayout.getDeleteButton().getVisibility() == VISIBLE) {
            mLocationBarLayout.getUrlBar().setAccessibilityTraversalBefore(R.id.delete_button);
        } else {
            mLocationBarLayout
                    .getUrlBar()
                    .setAccessibilityTraversalBefore(R.id.omnibox_suggestions_dropdown);
        }
    }

    /**
     * Sets the displayed URL according to the provided url string and UrlBarData.
     *
     * <p>The URL is converted to the most user friendly format (removing HTTP:// for example).
     *
     * <p>If the current tab is null, the URL text will be cleared.
     */
    /* package */ void setUrl(GURL currentUrl, UrlBarData urlBarData) {
        // If the URL is currently focused, do not replace the text they have entered with the URL.
        // Once they stop editing the URL, the current tab's URL will automatically be filled in.
        mOriginalUrl = currentUrl;

        if (mWaitingForInitialUrl && !GURL.isEmptyOrInvalid(currentUrl)) {
            mWaitingForInitialUrl = false;
            mLocationBarLayout.setUrlAndStatusGroupVisibility(true);
        }

        if (mCurrentInput != null) {
            return;
        }

        setUrlBarText(urlBarData, ScrollType.SCROLL_TO_TLD, TextSelection.SELECT_ALL);
    }

    /* package */ void deleteButtonClicked(View view) {
        if (!mNativeInitialized) return;
        RecordUserAction.record("MobileOmniboxDeleteUrl");
        if (mCurrentInput == null) return; // session not started yet.

        if (OmniboxCapabilities.hasDesktopExperience(mContext)) {
            @AutocompleteRequestType int requestType = mCurrentInput.getRequestType();
            boolean isAimRequest = ToolModeUtils.isAimRequest(requestType);
            boolean hasAttachments = fuseboxHasAttachments();
            boolean hasCustomTool = isAimRequest && requestType != AutocompleteRequestType.AI_MODE;
            boolean hasText = !TextUtils.isEmpty(mCurrentInput.getUserText());

            // The first button press removes everything else, staying in AI Mode only when the
            // session is fulfilling in AI Mode.
            if (hasAttachments || hasCustomTool || hasText) {
                boolean isFulfillingInAim =
                        assumeNonNull(mCurrentSession).getFulfillmentModeSupplier().get()
                                == FulfillmentMode.AIM;
                if (mFuseboxAttachmentModelList != null) {
                    mFuseboxAttachmentModelList.clear();
                }
                mCurrentInput.setRequestType(
                        isFulfillingInAim
                                ? AutocompleteRequestType.AI_MODE
                                : AutocompleteRequestType.SEARCH);
                clearText();
            } else if (isAimRequest) {
                exitAiMode();
            }
        } else {
            clearText();
        }

        updateButtonVisibility();
        mUrlCoordinator.requestAccessibilityFocus();
    }

    /** Returns to conventional search in standby with the original URL. */
    @RequiresNonNull("mCurrentInput")
    private void exitAiMode() {
        mCurrentInput
                .setRequestType(AutocompleteRequestType.SEARCH)
                .restoreInitialInput()
                .setAutocompleteState(AutocompleteState.STANDBY)
                .setDisplayState(DisplayState.DRAFTING);
        pushUrlBarDataFromCurrentInput();
    }

    private void clearText() {
        if (mCurrentInput == null) return;
        mCurrentInput.setUserText(null);
        pushUrlBarDataFromUserText();
    }

    private void pushUrlBarDataFromUserText() {
        if (mCurrentInput == null) return;
        pushUrlBarData(UrlBarData.forNonUrlText(mCurrentInput.getUserText()));
    }

    private void pushUrlBarDataFromCurrentInput() {
        if (mCurrentInput == null) return;
        pushUrlBarData(getUrlBarDataForCurrentInput(mCurrentInput));
    }

    private void pushUrlBarData(UrlBarData data) {
        if (mCurrentInput == null) return;
        mUrlCoordinator.setUrlBarData(data, ScrollType.NO_SCROLL, mCurrentInput.getSelection());
    }

    /* package */ void navigateButtonClicked(View view) {
        if (!mNativeInitialized) return;
        mUrlCoordinator.dispatchGoEvent();
    }

    /* package */ void micButtonClicked(View view) {
        if (!mNativeInitialized) return;
        // Hide keyboard before launch voice search to avoid keyboard action announcement in
        // TalkBack to be picked up by voice search.
        mUrlCoordinator.setKeyboardVisibility(false);

        RecordUserAction.record("MobileOmniboxVoiceSearch");
        mVoiceRecognitionHandler.startVoiceRecognition(
                mLocationBarLayout.getVoiceRecognitionSource(), CallbackUtils.emptyRunnable());
    }

    /** package */
    void lensButtonClicked(View view) {
        if (!mNativeInitialized || mLocationBarDataProvider == null) return;
        int entryPoint = mLocationBarLayout.getLensEntryPoint();
        // Lens does not track Search Widget metrics.
        // Enable once LensMetrics#getClickedActionName includes QUICK_ACTION_SEARCH_WIDGET.
        if (entryPoint != LensEntryPoint.QUICK_ACTION_SEARCH_WIDGET) {
            LensMetrics.recordClicked(entryPoint);
        }
        startLens(entryPoint);
    }

    /* package */ void zoomButtonClicked(View view) {
        if (mPageZoomIndicatorCoordinator == null) return;
        mPageZoomIndicatorCoordinator.show();
    }

    private @Nullable AddToHomescreenCoordinator getAddToHomescreenCoordinator() {
        if (mAddToHomescreenCoordinatorForTesting != null) {
            return mAddToHomescreenCoordinatorForTesting;
        }

        WebContents webContents = getWebContentsForCurrentTab();
        if (webContents == null) return null;

        return new AddToHomescreenCoordinator(
                webContents,
                mContext,
                mWindowAndroid,
                assertNonNull(mModalDialogManagerSupplier.get()));
    }

    /* package */ void installButtonClicked(View view) {
        AddToHomescreenCoordinator addToHomescreenCoordinator = getAddToHomescreenCoordinator();
        if (addToHomescreenCoordinator == null) return;

        addToHomescreenCoordinator.showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
    }

    /* package */ void setUrlFocusChangeInProgress(boolean inProgress) {
        if (mAutocompleteCoordinator == null || mUrlCoordinator == null) return;
        mIsUrlFocusChangeInProgress = inProgress;
        if (!inProgress) {
            updateButtonVisibility();

            // The accessibility bounding box is not properly updated when focusing the Omnibox
            // from the NTP fakebox.  Clearing/re-requesting focus triggers the bounding box to
            // be recalculated.
            //
            // This workaround is the direct cause of the keyboard flicker reported in
            // crbug.com/534375541: clearFocus() blurs the UrlBar, and
            // UrlBarCoordinator#onUrlFocusChangeInternal hides the keyboard on every blur. The
            // subsequent requestFocus() never brings it back, because #onUrlFocusChange is
            // suppressed by mAccessibilityFocusWorkaroundInProgress. The workaround only runs
            // when an accessibility service that can perform gestures is enabled, which is why
            // the flicker is limited to a subset of users.
            //
            // TODO(crbug.com/475620206): once the flag below is fully launched, verify that the
            // bounding box is recalculated correctly on supported OS versions and delete this
            // workaround along with mAccessibilityFocusWorkaroundInProgress.
            if (!OmniboxFeatures.isDebounceKeyboardVisibilityEnabled()
                    && didFocusUrlFromFakebox()
                    && mUrlHasFocus
                    && ChromeAccessibilityUtil.get().isAccessibilityEnabled()) {
                mAccessibilityFocusWorkaroundInProgress = true;
                mUrlCoordinator.clearFocus();
                mUrlCoordinator.requestFocus();
                mAccessibilityFocusWorkaroundInProgress = false;
                // Existing text (e.g. if the user pasted via the fakebox) from the fake box
                // should be restored after toggling the focus.
                if (mCurrentInput != null && !mCurrentInput.getUserText().isEmpty()) {
                    beginOrResumeInput(/* activateNewSession= */ false);
                }
            }

            for (UrlFocusChangeListener listener : mUrlFocusChangeListeners) {
                listener.onUrlAnimationFinished(mUrlHasFocus);
            }
        }
    }

    /**
     * Handles any actions to be performed after all other actions triggered by the URL focus
     * change. This will be called after any animations are performed to transition from one focus
     * state to the other.
     *
     * @param showExpandedState Whether the url bar is expanded.
     * @param shouldShowKeyboard Whether the keyboard should be shown. This value is determined by
     *     whether url bar has got focus. Most of the time this is the same as showExpandedState,
     *     but in some cases, e.g. url bar is scrolled to the top of the screen on homepage but not
     *     focused, we set it differently.
     */
    /* package */ void finishUrlFocusChange(boolean showExpandedState, boolean shouldShowKeyboard) {
        if (mUrlCoordinator == null) return;
        mUrlCoordinator.setKeyboardVisibility(shouldShowKeyboard);
        setUrlFocusChangeInProgress(false);
        updateShouldAnimateIconChanges();
        if (!mIsTablet && !showExpandedState) {
            setUrlActionContainerVisibility(false);
        }
        if (mIsTablet) {
            float urlFocusChangeFraction = showExpandedState ? 1.0f : 0.0f;
            mLocationBarLayout.setUrlFocusChangePercent(
                    urlFocusChangeFraction, urlFocusChangeFraction, false);
        }
    }

    /**
     * Begins a new Omnibox input session.
     *
     * @param activateNewSession Whether to begin a new input session if one is not already active.
     *     Active input sessions show Autocomplete and focused Omnibox.
     */
    @EnsuresNonNullIf("mCurrentInput")
    @VisibleForTesting
    void beginOrResumeInput(boolean activateNewSession) {
        // Do not instantiate a new ephemeral session unless we're activating it as well.
        var session = FuseboxSessionState.from(mLocationBarDataProvider);

        // Target session must be either active, or activated.
        if (session == null || !(session.isSessionActive() || activateNewSession)) {
            endInput();
            return;
        }

        // If we're switching tab (active -> active), just reanchor observer.
        if (mCurrentInput != null) {
            disconnectObservers(assumeNonNull(mCurrentSession));
        }
        // To avoid the async gap between now and on activate, null out here as well.
        setAttachmentModelList(null);

        // Acquire AutocompleteInput now, in case the `activate()` call below runs synchronously.
        // This guarantees that any calls to onSuggestionsChanged() will see the correct
        // mCurrentInput instance.
        mCurrentSession = session;
        mCurrentInput = session.getAutocompleteInput();

        // See if there's any existing user selection that we can pick and work with.
        var displayTextSelection =
                new TextSelection(
                        mUrlCoordinator.getSelectionStart(), mUrlCoordinator.getSelectionEnd());

        session.activate(
                mContext,
                mLocationBarDataProvider.getWebContents(),
                mProfileSupplier,
                mLocationBarDataProvider,
                () -> {
                    if (mAutocompleteCoordinator == null || mCurrentInput == null) return;

                    var editingTextSelection =
                            translateDisplaySelectionToEditing(
                                    displayTextSelection,
                                    mUrlCoordinator.getTextWithoutAutocomplete(),
                                    mCurrentInput.getUserText());
                    if (!editingTextSelection.isCollapsed() && !userInputDiffersFromInitial()) {
                        mCurrentInput.setSelection(editingTextSelection);
                    }

                    if (mScrimHandler != null) {
                        mScrimHandler.updateScrimVisualState();
                        mScrimHandler.setVisibility(
                                !OmniboxCapabilities.isDesktopPlatform()
                                        && mCurrentInput.getAutocompleteState()
                                                == AutocompleteState.ENABLED);
                    }
                    // This logic is fragile, the UrlBar must be told before Autocomplete. The later
                    // will synchronously notify that there are suggestions if they're cached, while
                    // the former asserts that it should always be in a session when suggestions
                    // arrive.
                    mUrlCoordinator.beginInput(session);
                    mAutocompleteCoordinator.beginInput(session);
                    mFuseboxCoordinator.beginInput(session);
                    mStatusCoordinator.beginInput(session);
                    mHintTextUpdater.beginInput(mCurrentInput);
                    // Trigger animation now that we have an up-to-date value for the fusebox state.
                    setupSuggestionsListShowAnimation();
                    setAttachmentModelList(session.getFuseboxAttachmentModelList());
                });

        connectObservers();
        updateButtonVisibility();
    }

    /**
     * Translates a text selection captured against the unfocused display text into the coordinate
     * space of the focused editing text.
     */
    @VisibleForTesting
    /* package */ static TextSelection translateDisplaySelectionToEditing(
            TextSelection displaySelection, String displayText, String editingText) {
        if (displaySelection.isCollapsed()) return displaySelection;

        if (editingText.endsWith(displayText)) {
            int delta = editingText.length() - displayText.length();
            return new TextSelection(displaySelection.from + delta, displaySelection.to + delta);
        }

        return TextSelection.SELECT_ALL;
    }

    @VisibleForTesting
    /* package */ UrlBarData getUrlBarDataForCurrentInput(
            @Nullable AutocompleteInput currentInput) {
        if (currentInput == null) return UrlBarData.EMPTY;

        String userText = currentInput.getUserText();
        if (TextUtils.equals(userText, currentInput.getInitialUserText())) {
            if (!TextUtils.isEmpty(userText)) {
                return UrlBarData.forUrlAndText(currentInput.getPageUrl(), userText);
            }
        }
        return UrlBarData.forNonUrlText(userText);
    }

    private void setupSuggestionsListShowAnimation() {
        if (mAutocompleteCoordinator == null) return;
        OmniboxAnimator autocompleteAnimator =
                mAutocompleteCoordinator.setupSuggestionsListShowAnimation();
        AnimatorSet animatorSet = new AnimatorSet();

        if (mAutocompleteCoordinator.shouldAnimateFuseboxPopover()) {
            mLocationBarLayout.setAlpha(autocompleteAnimator.getStartAlpha());
            ObjectAnimator alphaAnimator =
                    ObjectAnimator.ofFloat(
                            mLocationBarLayout,
                            View.ALPHA,
                            autocompleteAnimator.getStartAlpha(),
                            1.0f);
            alphaAnimator.addListener(
                    new AnimatorListenerAdapter() {
                        @Override
                        public void onAnimationCancel(Animator animation) {
                            mLocationBarLayout.setAlpha(1.0f);
                        }
                    });
            animatorSet.playTogether(alphaAnimator, autocompleteAnimator);
        } else {
            animatorSet.playTogether(autocompleteAnimator);
        }

        animatorSet.setDuration(autocompleteAnimator.getDuration());
        animatorSet.setInterpolator(Interpolators.LINEAR_INTERPOLATOR);
        animatorSet.start();
    }

    @VisibleForTesting
    boolean isParentedToSuggestionsContainer() {
        return mToolbarParent != null;
    }

    /**
     * Runs {@code action} while preserving {@link UrlBar} focus and its active IME session across
     * view reparenting.
     */
    /* package */ void runWhileReparenting(Runnable action) {
        if (mIsReparenting || !mUrlCoordinator.hasFocus()) {
            action.run();
            return;
        }
        mIsReparenting = true;
        mUrlCoordinator.startReparenting();
        try {
            action.run();
        } finally {
            mUrlCoordinator.finishReparenting(/* postReparentingFocus= */ true);
            mIsReparenting = false;
        }
    }

    private void reparentToSuggestionsContainer() {
        if (mAutocompleteCoordinator == null
                || mAutocompleteCoordinator.getSuggestionsContainer() == null
                || isPageClassIneligibleForPopover()) {
            return;
        }

        mIsReparenting = true;
        mUrlCoordinator.startReparenting();
        OmniboxSuggestionsContainer suggestionsContainer =
                mAutocompleteCoordinator.getSuggestionsContainer();
        MarginLayoutParams marginLayoutParams =
                (MarginLayoutParams) mLocationBarLayout.getLayoutParams();
        marginLayoutParams.width = MarginLayoutParams.MATCH_PARENT;
        marginLayoutParams.height = MarginLayoutParams.MATCH_PARENT;
        mToolbarParent = (ViewGroup) mLocationBarLayout.getParent();
        mIndexInToolbar = mToolbarParent.indexOfChild(mLocationBarLayout);
        detachLocationBarLayoutPreservingFocus(mToolbarParent);
        suggestionsContainer.addView(mLocationBarLayout, 0, marginLayoutParams);
        mDropdown = suggestionsContainer.takeDropdownView();
        // Ensure mDropdown is detached from any previous parent before adding. During
        // reparentToToolbar(), if mLocationBarLayout is in layout, removing mDropdown is
        // posted asynchronously. If reparentToSuggestionsContainer() is subsequently invoked
        // synchronously before that posted task executes, mDropdown remains attached to its
        // prior parent and calling addView() would throw an IllegalStateException.
        if (mDropdown.getParent() != null) {
            ((ViewGroup) mDropdown.getParent()).removeView(mDropdown);
        }
        int dropdownIndex =
                mLocationBarLayout.indexOfChild(
                        mLocationBarLayout.findViewById(R.id.suggestions_container_placeholder));
        mLocationBarLayout.addView(mDropdown, dropdownIndex);
        ConstraintSet set = new ConstraintSet();
        set.clone(mLocationBarLayout);

        set.connect(R.id.url_bar, ConstraintSet.TOP, ConstraintSet.PARENT_ID, ConstraintSet.TOP);
        set.connect(
                R.id.location_bar_status,
                ConstraintSet.TOP,
                ConstraintSet.PARENT_ID,
                ConstraintSet.TOP);
        set.connect(
                R.id.location_bar_attachments,
                ConstraintSet.TOP,
                R.id.url_bar,
                ConstraintSet.BOTTOM);
        set.connect(
                mDropdown.getId(),
                ConstraintSet.TOP,
                R.id.location_bar_attachments,
                ConstraintSet.BOTTOM);
        set.connect(
                mDropdown.getId(),
                ConstraintSet.BOTTOM,
                R.id.fusebox_plus_button,
                ConstraintSet.TOP);
        set.connect(
                mDropdown.getId(),
                ConstraintSet.START,
                ConstraintSet.PARENT_ID,
                ConstraintSet.START);
        set.connect(
                mDropdown.getId(), ConstraintSet.END, ConstraintSet.PARENT_ID, ConstraintSet.END);

        set.connect(R.id.delete_button, ConstraintSet.TOP, R.id.url_bar, ConstraintSet.TOP);
        set.clear(R.id.delete_button, ConstraintSet.BOTTOM);
        int deleteButtonTopMargin =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.delete_button_popover_top_margin);
        set.setMargin(R.id.delete_button, ConstraintSet.TOP, deleteButtonTopMargin);
        int deleteButtonEndMargin =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.delete_button_popover_end_margin);
        set.setMargin(R.id.delete_button, ConstraintSet.END, deleteButtonEndMargin);

        set.connect(
                R.id.fusebox_plus_button,
                ConstraintSet.TOP,
                mDropdown.getId(),
                ConstraintSet.BOTTOM);
        set.connect(
                R.id.fusebox_request_type,
                ConstraintSet.TOP,
                mDropdown.getId(),
                ConstraintSet.BOTTOM);
        set.connect(R.id.mic_button, ConstraintSet.TOP, mDropdown.getId(), ConstraintSet.BOTTOM);
        set.connect(
                R.id.navigate_button, ConstraintSet.TOP, mDropdown.getId(), ConstraintSet.BOTTOM);

        set.constrainWidth(mDropdown.getId(), ConstraintSet.MATCH_CONSTRAINT);
        set.constrainHeight(mDropdown.getId(), ConstraintSet.WRAP_CONTENT);
        set.constrainedHeight(mDropdown.getId(), true);
        set.applyTo(mLocationBarLayout);
        mLocationBarLayout.setReparentedToPopover(true);

        // Recalculate alignment to account for added width in popover mode and to prevent re-layout
        // causing a flicker in status view icon.
        mEmbedderImpl.recalculateOmniboxAlignment();
        mUrlCoordinator.finishReparenting(true);
        mIsReparenting = false;
    }

    private void reparentToToolbar() {
        if (mAutocompleteCoordinator == null
                || mAutocompleteCoordinator.getSuggestionsContainer() == null
                || isPageClassIneligibleForPopover()) {
            return;
        }

        mIsReparenting = true;
        mUrlCoordinator.startReparenting();
        MarginLayoutParams marginLayoutParams =
                (MarginLayoutParams) mLocationBarLayout.getLayoutParams();
        ViewGroup suggestionsContainer = mAutocompleteCoordinator.getSuggestionsContainer();
        detachLocationBarLayoutPreservingFocus(suggestionsContainer);
        assertNonNull(mToolbarParent)
                .addView(mLocationBarLayout, mIndexInToolbar, marginLayoutParams);
        if (mLocationBarLayout.isInLayout()) {
            LocationBarLayout locationBarLayout = mLocationBarLayout;
            View dropdown = mDropdown;
            if (dropdown != null) {
                PostTask.postDelayedTask(
                        TaskTraits.UI_USER_VISIBLE,
                        () -> locationBarLayout.removeView(dropdown),
                        0);
            }
        } else {
            mLocationBarLayout.removeView(mDropdown);
        }
        mToolbarParent = null;
        mLocationBarLayout.setReparentedToPopover(false);
        boolean postReparentingFocus =
                mCurrentInput != null
                        && mCurrentInput.getDisplayState() != DisplayState.DRAFTING_NO_FOCUS
                        && mCurrentInput.getDisplayState() != DisplayState.WEBSITE;
        mUrlCoordinator.finishReparenting(postReparentingFocus);
        mIsReparenting = false;
    }

    /**
     * Removes {@link #mLocationBarLayout} from {@code parent} without unfocusing its subtree.
     *
     * <p>ViewGroup#removeView() only unfocuses the removed child (and hands focus to the root) when
     * that child is the parent's focused child. Releasing the parent's reference first keeps the
     * UrlBar focused through the move, so TextView and InputMethodManager never observe a focus
     * loss and any in-progress IME composition survives; addView() on the new parent re-links the
     * focus chain. ViewGroup#clearChildFocus() ignores its argument and clears the chain up to the
     * root unconditionally, so it must only be called when the location bar actually holds focus,
     * otherwise it would orphan focus held elsewhere (e.g. web contents).
     *
     * @param parent The current parent of {@link #mLocationBarLayout}.
     */
    private void detachLocationBarLayoutPreservingFocus(ViewGroup parent) {
        if (parent.getFocusedChild() == mLocationBarLayout) {
            parent.clearChildFocus(mLocationBarLayout);
        }
        parent.removeView(mLocationBarLayout);
    }

    private boolean isPageClassIneligibleForPopover() {
        if (mLocationBarDataProvider == null) return false;

        @PageClassification int pageClass = mLocationBarDataProvider.getPageClassification(false);
        return pageClass == PageClassification.ANDROID_SHORTCUTS_WIDGET
                || pageClass == PageClassification.ANDROID_SEARCH_WIDGET
                || PageClassificationUtils.isHubOrTabSearch(pageClass);
    }

    /**
     * Sets a listener to be notified when the active session's {@link FulfillmentMode} changes.
     *
     * @param onFulfillmentModeChangedCallback Notified of {@link FulfillmentMode} changes.
     */
    void setOnFulfillmentModeChangedListener(
            @Nullable Callback<@FulfillmentMode Integer> onFulfillmentModeChangedCallback) {
        mOnFulfillmentModeChangedCallback = onFulfillmentModeChangedCallback;
    }

    /**
     * Handle and run any necessary animations that are triggered off focusing the UrlBar.
     *
     * @param hasFocus Whether focus was gained.
     */
    @VisibleForTesting
    /* package */ void handleUrlFocusAnimation(boolean hasFocus) {
        if (hasFocus) {
            mUrlFocusedWithoutAnimations = false;
        }

        // Propagate signals to AutocompleteCoordinator ahead of everyone else.
        // Autocomplete requires certain signals, such as AutocompleteRequestType
        // and PageClassification to be correct throughout from the moment the focus
        // is gained to the moment the focus is lost.
        //
        // This call is permitted to happen before anyone else is activated, and
        // must be called before everyone else cleans up.
        if (hasFocus) {
            // Session may be pre-focused from the NTP.
            if (mCurrentInput == null) {
                beginOrResumeInput(/* activateNewSession= */ true);
            }
            // TODO(b/548102274): See about removing this special casing for the DisplayState. I
            // think we should aim to remove all end/begin/suspend calls from the focus sequence,
            // because different focus change causes need to be handled differently. E.g., defocus
            // via scrim click should not detach the session, while defocus via tab change should.
        } else {
            if (devicePermitsDraftingNoFocus() && userInputDiffersFromInitial()) {
                enterDraftingNoFocus();
            } else if (!displayStateEquals(DisplayState.DRAFTING_NO_FOCUS)) {
                endInput();
            }
        }

        for (UrlFocusChangeListener listener : mUrlFocusChangeListeners) {
            listener.onUrlFocusChange(hasFocus);
        }

        // The focus animation for phones is driven by ToolbarPhone, so we don't currently have any
        // phone-specific animation logic in this class.
        if (mIsTablet) {
            if (mUrlFocusChangeAnimator != null && mUrlFocusChangeAnimator.isRunning()) {
                mUrlFocusChangeAnimator.cancel();
                mUrlFocusChangeAnimator = null;
            }

            if (mLocationBarDataProvider.getNewTabPageDelegate().isCurrentlyVisible()) {
                finishUrlFocusChange(hasFocus, /* shouldShowKeyboard= */ hasFocus);
                return;
            }

            mLocationBarLayout.getRootView().getLocalVisibleRect(mRootViewBounds);
            float screenSizeRatio =
                    (mRootViewBounds.height()
                            / (float) Math.max(mRootViewBounds.height(), mRootViewBounds.width()));
            mUrlFocusChangeAnimator =
                    ObjectAnimator.ofFloat(
                            this, mUrlFocusChangeFractionProperty, hasFocus ? 1f : 0f);
            mUrlFocusChangeAnimator.setDuration(
                    (long) (NTP_KEYBOARD_FOCUS_DURATION_MS * screenSizeRatio));
            mUrlFocusChangeAnimator.addListener(
                    new CancelAwareAnimatorListener() {
                        @Override
                        public void onEnd(Animator animator) {
                            finishUrlFocusChange(hasFocus, /* shouldShowKeyboard= */ hasFocus);
                        }

                        @Override
                        public void onCancel(Animator animator) {
                            setUrlFocusChangeInProgress(false);
                        }
                    });
            mUrlFocusChangeAnimator.start();
        }
    }

    /* package */ void setShouldShowMicButtonWhenUnfocusedForPhone(boolean shouldShow) {
        assert !mIsTablet;
        mShouldShowMicButtonWhenUnfocused = shouldShow;
    }

    /* package */ void setMiniOriginMode(boolean active) {
        mMiniOriginMode = active;
        updateBackButtonVisibility();
    }

    /**
     * @param shouldShow Whether buttons should be displayed in the URL bar when it's not focused.
     */
    /* package */ void setShouldShowButtonsWhenUnfocusedForTablet(boolean shouldShow) {
        assert mIsTablet;
        mShouldShowButtonsWhenUnfocused = shouldShow;
        updateButtonVisibility();
    }

    /**
     * Returns an animator to run for the given view when showing buttons in the unfocused location
     * bar. This should also be used to create animators for showing toolbar buttons.
     *
     * @param button The {@link View} of the button to show.
     * @return Animator for showing the button during tablet unfocus.
     */
    /* package */ ObjectAnimator createShowButtonAnimatorForTablet(View button) {
        assert mIsTablet;
        if (button.getVisibility() != VISIBLE) {
            button.setAlpha(0.f);
        }
        ObjectAnimator buttonAnimator = ObjectAnimator.ofFloat(button, View.ALPHA, 1.f);
        buttonAnimator.setInterpolator(Interpolators.LINEAR_OUT_SLOW_IN_INTERPOLATOR);
        buttonAnimator.setStartDelay(ICON_FADE_ANIMATION_DELAY_MS);
        buttonAnimator.setDuration(ICON_FADE_ANIMATION_DURATION_MS);
        return buttonAnimator;
    }

    /**
     * Returns an animator to run for the given view when hiding buttons in the unfocused location
     * bar. This should also be used to create animators for hiding toolbar buttons.
     *
     * @param button The {@link View} of the button to hide.
     * @return Animator for hiding the button during tablet unfocus.
     */
    /* package */ ObjectAnimator createHideButtonAnimatorForTablet(View button) {
        assert mIsTablet;
        ObjectAnimator buttonAnimator = ObjectAnimator.ofFloat(button, View.ALPHA, 0.f);
        buttonAnimator.setInterpolator(Interpolators.FAST_OUT_LINEAR_IN_INTERPOLATOR);
        buttonAnimator.setDuration(ICON_FADE_ANIMATION_DURATION_MS);
        return buttonAnimator;
    }

    /**
     * Creates animators for showing buttons in the unfocused tablet location bar. The buttons fade
     * in while the width of the location bar decreases. There are toolbar buttons that show at the
     * same time, causing the width of the location bar to change.
     *
     * @param toolbarStartPaddingDifference The difference in the toolbar's start padding between
     *     the beginning and end of the animation.
     * @return A List of animators to run.
     */
    /* package */ List<Animator> getShowButtonsWhenUnfocusedAnimatorsForTablet(
            int toolbarStartPaddingDifference) {
        assert mIsTablet;
        LocationBarTablet locationBarTablet = ((LocationBarTablet) mLocationBarLayout);

        ArrayList<Animator> animators = new ArrayList<>();

        Animator widthChangeAnimator =
                ObjectAnimator.ofFloat(this, mWidthChangeFractionPropertyTablet, 0f);
        widthChangeAnimator.setDuration(WIDTH_CHANGE_ANIMATION_DURATION_MS);
        widthChangeAnimator.setInterpolator(Interpolators.FAST_OUT_SLOW_IN_INTERPOLATOR);
        widthChangeAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationStart(Animator animation) {
                        locationBarTablet.startAnimatingWidthChange(toolbarStartPaddingDifference);
                        setShouldShowButtonsWhenUnfocusedForTablet(true);
                    }

                    @Override
                    public void onAnimationEnd(Animator animation) {
                        // Only reset values if the animation is ending because it's completely
                        // finished and not because it was canceled.
                        if (locationBarTablet.getWidthChangeFraction() == 0.f) {
                            locationBarTablet.finishAnimatingWidthChange();
                            locationBarTablet.resetValuesAfterAnimation();
                        }
                    }
                });
        animators.add(widthChangeAnimator);

        // When buttons show in the unfocused location bar, either the delete button or bookmark
        // button will be showing. If the delete button is currently showing, the bookmark button
        // should not fade in.
        if (!locationBarTablet.isDeleteButtonVisible()) {
            animators.add(
                    createShowButtonAnimatorForTablet(
                            locationBarTablet.getBookmarkButtonForAnimation()));
        }

        if (!locationBarTablet.isMicButtonVisible()
                || locationBarTablet.getMicButtonAlpha() != 1.f) {
            // If the microphone button is already fully visible, don't animate its appearance.
            animators.add(
                    createShowButtonAnimatorForTablet(
                            locationBarTablet.getMicButtonForAnimation()));
        }
        if (shouldShowLensButton()
                && (!locationBarTablet.isLensButtonVisible()
                        || locationBarTablet.getLensButtonAlpha() != 1.f)) {
            // If the Lens button is already fully visible, don't animate its appearance.
            animators.add(
                    createShowButtonAnimatorForTablet(
                            locationBarTablet.getLensButtonForAnimation()));
        }

        return animators;
    }

    /**
     * Creates animators for hiding buttons in the unfocused tablet location bar. The buttons fade
     * out while the width of the location bar increases. There are toolbar buttons that hide at the
     * same time, causing the width of the location bar to change.
     *
     * @param toolbarStartPaddingDifference The difference in the toolbar's start padding between
     *     the beginning and end of the animation.
     * @return A List of animators to run.
     */
    /* package */ List<Animator> getHideButtonsWhenUnfocusedAnimatorsForTablet(
            int toolbarStartPaddingDifference) {
        LocationBarTablet locationBarTablet = ((LocationBarTablet) mLocationBarLayout);

        ArrayList<Animator> animators = new ArrayList<>();

        Animator widthChangeAnimator =
                ObjectAnimator.ofFloat(this, mWidthChangeFractionPropertyTablet, 1f);
        widthChangeAnimator.setStartDelay(WIDTH_CHANGE_ANIMATION_DELAY_MS);
        widthChangeAnimator.setDuration(WIDTH_CHANGE_ANIMATION_DURATION_MS);
        widthChangeAnimator.setInterpolator(Interpolators.FAST_OUT_SLOW_IN_INTERPOLATOR);
        widthChangeAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationStart(Animator animation) {
                        locationBarTablet.startAnimatingWidthChange(toolbarStartPaddingDifference);
                    }

                    @Override
                    public void onAnimationEnd(Animator animation) {
                        // Only reset values if the animation is ending because it's completely
                        // finished and not because it was canceled.
                        if (locationBarTablet.getWidthChangeFraction() == 1.f) {
                            locationBarTablet.finishAnimatingWidthChange();
                            locationBarTablet.resetValuesAfterAnimation();
                            setShouldShowButtonsWhenUnfocusedForTablet(false);
                        }
                    }
                });
        animators.add(widthChangeAnimator);

        // When buttons show in the unfocused location bar, either the delete button or bookmark
        // button will be showing. If the delete button is currently showing, the bookmark button
        // should not fade out.
        if (!locationBarTablet.isDeleteButtonVisible()) {
            animators.add(
                    createHideButtonAnimatorForTablet(
                            locationBarTablet.getBookmarkButtonForAnimation()));
        }

        if (!(mUrlHasFocus && !locationBarTablet.isDeleteButtonVisible())) {
            // The microphone button always shows when buttons are shown in the unfocused location
            // bar. When buttons are hidden in the unfocused location bar, the microphone shows if
            // the location bar is focused and the delete button isn't showing. The microphone
            // button should not be hidden if the url bar is currently focused and the delete button
            // isn't showing.
            animators.add(
                    createHideButtonAnimatorForTablet(
                            locationBarTablet.getMicButtonForAnimation()));
            if (shouldShowLensButton()) {
                animators.add(
                        createHideButtonAnimatorForTablet(
                                locationBarTablet.getLensButtonForAnimation()));
            }
        }

        return animators;
    }

    /**
     * Changes the text on the url bar. The text update will be applied regardless of the current
     * focus state (comparing to {@link LocationBarMediator#setUrl} which only applies text updates
     * when not focused).
     *
     * @param urlBarData The contents of the URL bar, both for editing and displaying.
     * @param scrollType Specifies how the text should be scrolled in the unfocused state.
     * @param selection Specifies the range of text to be selected in the focused state.
     * @return Whether the URL was changed as a result of this call.
     */
    /* package */ boolean setUrlBarText(
            UrlBarData urlBarData, @ScrollType int scrollType, TextSelection selection) {
        return mUrlCoordinator.setUrlBarData(urlBarData, scrollType, selection);
    }

    // Private methods

    @VisibleForTesting
    void setProfile(Profile profile) {
        if (!mNativeInitialized) return;

        assumeNonNull(mOmniboxPrerender);
        mOmniboxPrerender.initializeForProfile(profile);

        if (mSearchEngineService != null) {
            mSearchEngineService
                    .getAiModeButtonUiConfigSupplier()
                    .removeObserver(mAiModeButtonUiConfigObserver);
            mSearchEngineService
                    .getAiModeButtonIconSupplier()
                    .removeObserver(mAiModeButtonIconObserver);
        }
        mSearchEngineService = SearchEngineService.getForProfile(profile);
        mSearchEngineServiceSupplier.set(mSearchEngineService);
        mLocationBarLayout.setSearchEngineService(mSearchEngineService);

        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
        mPrefChangeRegistrar = PrefServiceUtil.createFor(profile);
        mPrefChangeRegistrar.addObserver(
                Pref.SHOW_AI_MODE_OMNIBOX_BUTTON, this::updateActivationChip);
        mSearchEngineService
                .getAiModeButtonUiConfigSupplier()
                .addSyncObserverAndCall(mAiModeButtonUiConfigObserver);
        mSearchEngineService
                .getAiModeButtonIconSupplier()
                .addSyncObserverAndCallIfNonNull(mAiModeButtonIconObserver);
    }

    private void updateAlwaysShowAiModeCallback() {
        Profile profile = mProfileSupplier.get();
        if (profile == null) return;

        boolean isSuggestionsPopover =
                mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                        == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        boolean isInAimRequest =
                mCurrentInput != null && ToolModeUtils.isAimRequest(mCurrentInput.getRequestType());

        if (!isSuggestionsPopover
                || isInAimRequest
                || mAiModeButtonUiConfig == null
                || TextUtils.isEmpty(mAiModeButtonUiConfig.contextMenuLabel)) {
            mUrlCoordinator.setShowAiModeLabel(null);
            mUrlCoordinator.setShowAiModeCallback(null);
            return;
        }

        boolean currentPrefValue =
                UserPrefs.get(profile).getBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON);
        mUrlCoordinator.setShowAiMode(currentPrefValue);
        mUrlCoordinator.setShowAiModeLabel(mAiModeButtonUiConfig.contextMenuLabel);
        mUrlCoordinator.setShowAiModeCallback(
                (newValue) -> {
                    UserPrefs.get(profile).setBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON, newValue);
                    mUrlCoordinator.setShowAiMode(newValue);
                });
    }

    /**
     * Used when suggestions are done and it's time to pass focus back to the tab. However caution
     * needs to be exercised when calling this from cases where input session is intentionally
     * active (e.g. NTP on Desktop) such that we don't accidentally clear Omnibox input when, say,
     * returning to the NTP.
     */
    private void endInputAndFocusCurrentTab() {
        try (TraceEvent traceEvent =
                TraceEvent.scoped("LocationBarMediator.endInputAndFocusCurrentTab")) {
            mIsLoadingUrlFromCurrentInput = false;
            assert mLocationBarDataProvider != null;
            if (!mLocationBarDataProvider.hasTab()) return;

            mDeferredFocusCurrentTab =
                    mCurrentInput != null && mScrimHandler != null && mScrimHandler.isScrimShown();
            if (mCurrentInput != null) endInput();
            if (!mDeferredFocusCurrentTab) focusCurrentTab();
        }
    }

    /** Focuses the current tab if it exists. */
    private void focusCurrentTab() {
        if (mLocationBarDataProvider.hasTab()) {
            View view = assumeNonNull(mLocationBarDataProvider.getTab()).getView();
            if (view != null) {
                view.requestFocus();
            }
        }
    }

    /**
     * Updates the focus state if the scrim is dismissed and the user hasn't re-opened the scrim
     * during its dismissal animation.
     */
    private void onScrimVisibilityChanged(boolean visible) {
        if (mDeferredFocusCurrentTab && !visible) {
            focusCurrentTab();
        }
        mDeferredFocusCurrentTab = false;
    }

    /** Update visuals to use a correct color scheme depending on the primary color. */
    @VisibleForTesting
    /* package */ void updateBrandedColorScheme() {
        @BrandedColorScheme
        int newScheme =
                OmniboxResourceProvider.getBrandedColorScheme(
                        mContext,
                        mLocationBarDataProvider.isIncognitoBranded(),
                        getPrimaryBackgroundColor());
        if (newScheme == mBrandedColorScheme && mHasEverUpdatedBrandedColorScheme) return;
        mHasEverUpdatedBrandedColorScheme = true;
        mBrandedColorScheme = newScheme;
        mResourceProvider.setBrandedColorScheme(mBrandedColorScheme);

        // The delete button only appears when the url bar has focus, so its tint is rather static,
        // and need not be assigned in updateButtonTints().
        mLocationBarLayout.setDeleteButtonTint(
                ThemeUtils.getThemedToolbarIconTint(mContext, mBrandedColorScheme));
        mLocationBarLayout.updateVisualsForState();
        // The button's icons take on the text color only when set, so re-apply them.
        updateAiModeButtonIcons(computeAiModeButtonState());
        mUrlCoordinator.setBrandedColorScheme(mBrandedColorScheme);
        // This sets spans inside the data object that override the color.
        updateUrl();
        mStatusCoordinator.setBrandedColorScheme(mBrandedColorScheme);
        if (mAutocompleteCoordinator != null) {
            mAutocompleteCoordinator.updateVisualsForState(mBrandedColorScheme);
        }
        mFuseboxCoordinator.updateVisualsForState(mBrandedColorScheme);
    }

    /** Returns the primary color based on the url focus, and incognito state. */
    private @ColorInt int getPrimaryBackgroundColor() {
        // If the url bar is focused, the toolbar background color is the default color regardless
        // of whether it is branded or not.
        if (isUrlBarFocused()) {
            return ChromeColors.getDefaultThemeColor(
                    mContext, mLocationBarDataProvider.isIncognitoBranded());
        } else {
            return mLocationBarDataProvider.getPrimaryColor();
        }
    }

    private void updateShouldAnimateIconChanges() {
        boolean shouldAnimate;
        if (!OmniboxCapabilities.areAnimationsEnabled()) {
            shouldAnimate = false;
        } else if (mIsTablet) {
            shouldAnimate = isUrlBarFocused();
        } else {
            boolean isToolbarTopAnchored =
                    mBrowserControlsStateProvider != null
                            && mBrowserControlsStateProvider.getControlsPosition()
                                    == ControlsPosition.TOP;
            shouldAnimate =
                    isToolbarTopAnchored && (isUrlBarFocused() || mIsUrlFocusChangeInProgress);
        }
        mStatusCoordinator.setShouldAnimateIconChanges(shouldAnimate);
    }

    private void recordOmniboxFocusReason(@OmniboxFocusReason int reason) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.OmniboxFocusReason", reason, OmniboxFocusReason.NUM_ENTRIES);
    }

    /**
     * Updates the display of the mic button.
     *
     * @param notifyEmbedder Whether the {@link LocationBarEmbedder} should be notified of the
     *     visibility change. If false, the caller has the responsibility of alerting the embedder,
     *     if appropriate (e.g. update the embedder once after several visibility changes at once).
     */
    private void updateMicButtonVisibility(boolean notifyEmbedder) {
        boolean shouldShowMicButton = shouldShowMicButton();
        setMicButtonVisibility(shouldShowMicButton);
        if (notifyEmbedder) {
            mLocationBarEmbedder.onWidthConsumerVisibilityChanged();
        }
    }

    private void setMicButtonVisibility(boolean shouldShowMicButton) {
        boolean showMicButton =
                shouldShowMicButton && mMicButtonToolbarWidthConsumer.hasSpaceToShow();

        if (mPreviousMicButtonVisible == null || showMicButton != mPreviousMicButtonVisible) {
            LocationBarMetrics.recordMicButtonShown(showMicButton);
        }
        mPreviousMicButtonVisible = showMicButton;

        mLocationBarLayout.setMicButtonVisibility(showMicButton);
    }

    /**
     * Updates the display of the lens button.
     *
     * @param notifyEmbedder Whether the {@link LocationBarEmbedder} should be notified of the
     *     visibility change. If false, the caller has the responsibility of alerting the embedder,
     *     if appropriate (e.g. update the embedder once after several visibility changes at once).
     */
    private void updateLensButtonVisibility(boolean notifyEmbedder) {
        boolean shouldShowLensButton = shouldShowLensButton();
        setLensButtonVisibility(shouldShowLensButton);
        if (notifyEmbedder) {
            mLocationBarEmbedder.onWidthConsumerVisibilityChanged();
        }
    }

    private void setLensButtonVisibility(boolean shouldShowLensButton) {
        boolean actualLensButtonVisible =
                shouldShowLensButton && mLensButtonToolbarWidthConsumer.hasSpaceToShow();

        if (mPreviousLensButtonVisible == null
                || actualLensButtonVisible != mPreviousLensButtonVisible) {
            LensMetrics.recordShown(LensEntryPoint.OMNIBOX, actualLensButtonVisible);
        }
        mPreviousLensButtonVisible = actualLensButtonVisible;
        mLocationBarLayout.setLensButtonVisibility(actualLensButtonVisible);
    }

    // Note - the delete button is never restricted by the toolbar width availability, so the
    // embedder does not need to be updated after its visibility changes.
    private void updateDeleteButtonVisibility() {
        boolean showDeleteButton =
                isUrlBarFocusedWithUserInput()
                        && !OmniboxCapabilities.hasDesktopExperience(mContext);
        if (isParentedToSuggestionsContainer()) {
            showDeleteButton |=
                    mCurrentSession != null
                            && mCurrentSession.getFulfillmentModeSupplier().get()
                                    == FulfillmentMode.AIM
                            && !OmniboxFeatures.isStatefulAiModeButtonEnabled();
        }

        if (mPreviousDeleteButtonVisible == null
                || showDeleteButton != mPreviousDeleteButtonVisible) {
            LocationBarMetrics.recordDeleteButtonShown(showDeleteButton);
        }
        mPreviousDeleteButtonVisible = showDeleteButton;

        mLocationBarLayout.setDeleteButtonVisibility(showDeleteButton);
        updateUrlBarAccessibilityOrder(mActivationChipVisibilitySupplier.get());

        if (showDeleteButton) {
            if (mCurrentInput != null
                    && ToolModeUtils.isAimRequest(mCurrentInput.getRequestType())) {
                int tooltipRes =
                        TextUtils.isEmpty(mUrlCoordinator.getTextWithoutAutocomplete())
                                ? R.string.ntp_compose_cancel_button_a11y_label
                                : R.string.ntp_compose_cancel_button_a11y_label_input;
                mLocationBarLayout.setDeleteButtonTooltip(mContext.getString(tooltipRes));
            } else {
                mLocationBarLayout.setDeleteButtonTooltip(
                        mContext.getString(R.string.accessibility_toolbar_btn_delete_url));
            }
        }
    }

    /* package */ void updateBackButtonVisibility() {
        Tab tab = mLocationBarDataProvider.getTab();
        if (tab == null) {
            mLocationBarLayout.setBackButtonVisibility(false);
            return;
        }
        boolean isNtp = OmniboxUrlUtils.isNtpUrl(tab.getUrl());

        boolean showBackButton =
                ToolbarVariationUtils.isToolbarUiRefactorEnabled(mContext)
                        && ToolbarVariationUtils.shouldBackButtonBeInOmnibox()
                        && !mMiniOriginMode
                        && !mUrlHasFocus
                        && !isNtp;
        mLocationBarLayout.setBackButtonVisibility(showBackButton);
        mLocationBarLayout.setBackButtonEnabled(tab.canGoBack());
    }

    /* package */ void onBackButtonClicked() {
        RecordUserAction.record("MobileOmnibox.Back");
        Tab tab = mLocationBarDataProvider.getTab();
        if (tab != null) {
            if (tab.canGoBack()) {
                tab.goBack();
            }
        } else {
            // Tab-less environments should treat the esc press as a back press.
            backKeyPressed();
        }
    }

    /** Returns whether the fusebox attachment model list is non-null and has attachments. */
    private boolean fuseboxHasAttachments() {
        return mFuseboxAttachmentModelList != null && !mFuseboxAttachmentModelList.isEmpty();
    }

    /**
     * @see FuseboxAttachmentChangeListener#onAttachmentListChanged()
     */
    @Override
    public void onAttachmentListChanged() {
        // When attachments are added to the Fusebox (e.g. attaching a tab from the tab picker),
        // promote to SUGGESTIONS so the Fusebox expands to show the attachment shelf. In Incognito
        // mode, AI mode autocomplete is disabled, so onSuggestionsChanged() is never called and
        // the Omnibox would otherwise remain stuck in DRAFTING.
        //
        // Note: This is fragile. It relies on onAttachmentListChanged() never being triggered
        // during beginInput() (e.g. via setAttachmentModelList() when switching tabs or
        // initializing sessions). If this signal were triggered on beginInput, it would
        // prematurely promote the display state to SUGGESTIONS.
        // TODO(b/555311270): Decouple attachment shelf expansion from onAttachmentListChanged.
        if (mCurrentInput != null && fuseboxHasAttachments()) {
            mCurrentInput.setDisplayState(DisplayState.SUGGESTIONS);
        }
        updateNavigateButtonVisibility();
    }

    private void onFuseboxStateChanged(@FuseboxState int state) {
        if (mCurrentInput != null && state == FuseboxState.EXPANDED) {
            mCurrentInput.setDisplayState(DisplayState.SUGGESTIONS);
        }
        updateNavigateButtonVisibility();
        mLocationBarLayout.onFuseboxStateChanged(state);
    }

    private void onHasAttachmentsChanged(boolean hasAttachments) {
        updateActivationChip();
    }

    private void onFuseboxInteractionCompleted(boolean actionTaken) {
        AutocompleteInput currentInput = mCurrentInput;
        if (currentInput == null
                || currentInput.getAutocompleteState() != AutocompleteState.STANDBY_NO_FOCUS) {
            return;
        }

        if (actionTaken) {
            currentInput.setAutocompleteState(AutocompleteState.ENABLED);
            currentInput.setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP);
            beginOrResumeInput(/* activateNewSession= */ false);
            mUrlCoordinator.requestFocus();
        } else {
            // When no action is taken, just end the input session since the omnibox won't be
            // focused.
            endInput();
        }
    }

    private void updateNavigateButtonVisibility() {
        boolean isExpandedFusebox =
                mFuseboxCoordinator.getFuseboxStateSupplier().get() == FuseboxState.EXPANDED;
        // The navigate button is the original send button. In a send state, the AI Mode button
        // takes its place.
        boolean navigateButtonVisible =
                mUrlHasFocus
                        && isExpandedFusebox
                        && hasTextOrAttachments()
                        && !isSendState(computeAiModeButtonState());
        mLocationBarLayout.setNavigateButtonVisibility(navigateButtonVisible);
    }

    /* package */ void onZoomLevelChanged() {
        updateZoomButtonVisibility(/* notifyEmbedder= */ true);
    }

    @VisibleForTesting
    boolean shouldShowZoomButton() {
        if (mUrlHasFocus || mIsUrlFocusChangeInProgress) return false;
        if (!mIsTablet
                || mPageZoomIndicatorCoordinator == null
                || getWebContentsForCurrentTab() == null) {
            return false;
        }
        return !mPageZoomIndicatorCoordinator.isZoomLevelDefault()
                || mPageZoomIndicatorCoordinator.isPopupWindowShowing();
    }

    /**
     * Updates the display of the zoom button.
     *
     * @param notifyEmbedder Whether the {@link LocationBarEmbedder} should be notified of the
     *     visibility change. If false, the caller has the responsibility of alerting the embedder,
     *     if appropriate (e.g. update the embedder once after several visibility changes at once).
     */
    private void updateZoomButtonVisibility(boolean notifyEmbedder) {
        if (mPageZoomIndicatorCoordinator == null) return;

        setZoomButtonVisibility(shouldShowZoomButton());
        if (notifyEmbedder) {
            // Embedder will handle visibility changes.
            mLocationBarEmbedder.onWidthConsumerVisibilityChanged();
        }
    }

    private void setZoomButtonVisibility(boolean shouldShowZoomButton) {
        boolean showZoomButton =
                shouldShowZoomButton && mZoomButtonToolbarWidthConsumer.hasSpaceToShow();

        if (mPreviousZoomButtonVisible == null || showZoomButton != mPreviousZoomButtonVisible) {
            LocationBarMetrics.recordZoomButtonShown(showZoomButton);
        }
        mPreviousZoomButtonVisible = showZoomButton;

        mLocationBarLayout.setZoomButtonVisibility(showZoomButton);
    }

    private @Nullable WebContents getWebContentsForCurrentTab() {
        Tab currentTab = mLocationBarDataProvider.getTab();
        if (currentTab == null) return null;

        return currentTab.getWebContents();
    }

    /** Called every time the installability result on `manager` changes. */
    @Override
    public void onInstallabilityUpdated(AppBannerManager manager) {
        WebContents webContents = getWebContentsForCurrentTab();
        if (webContents == null || manager != AppBannerManager.forWebContents(webContents)) return;

        updateInstallButtonVisibility(/* notifyEmbedder= */ true);
    }

    /**
     * Returns true if the install button should be shown based on user focus and app promotability
     * status. The button is always hidden on phones since it is part of the URL action container
     * and is only shown when the omnibox is unfocused; the URL action container is hidden when the
     * omnibox is unfocused on phones.
     */
    @VisibleForTesting
    boolean shouldShowInstallButton() {
        // The install button is only shown on tablet layouts, so phones skip the checks below,
        // which can be expensive (see getAppInstallState()).
        if (!mIsTablet) return false;
        if (mUrlHasFocus || mIsUrlFocusChangeInProgress) return false;

        WebContents webContents = getWebContentsForCurrentTab();
        if (webContents == null || !AppBannerManager.isProbablyPromotable(webContents)) {
            return false;
        }

        // Check the install state last: getAppInstallState() can be expensive and can start a
        // PackageManager query, so only ask for pages that could otherwise show the install button.
        return mLocationBarDataProvider.getAppInstallState() == AppInstallState.NOT_INSTALLED;
    }

    /**
     * Updates the visibility of the install button.
     *
     * @param notifyEmbedder Whether the {@link LocationBarEmbedder} should be notified of the
     *     visibility change. If false, the caller has the responsibility of alerting the embedder,
     *     if appropriate (e.g. update the embedder once after several visibility changes at once).
     */
    private void updateInstallButtonVisibility(boolean notifyEmbedder) {
        setInstallButtonVisibility(shouldShowInstallButton());
        if (notifyEmbedder) {
            mLocationBarEmbedder.onWidthConsumerVisibilityChanged();
        }
    }

    private void setInstallButtonVisibility(boolean shouldShowInstallButton) {
        boolean showInstallButton =
                shouldShowInstallButton && mInstallButtonToolbarWidthConsumer.hasSpaceToShow();

        if (mPreviousInstallButtonVisible == null
                || showInstallButton != mPreviousInstallButtonVisible) {
            LocationBarMetrics.recordInstallButtonShown(showInstallButton);
        }
        mPreviousInstallButtonVisible = showInstallButton;

        mLocationBarLayout.setInstallButtonVisibility(showInstallButton);
    }

    /**
     * Updates the visibility of the bookmark button.
     *
     * @param notifyEmbedder Whether the {@link LocationBarEmbedder} should be notified of the
     *     visibility change. If false, the caller has the responsibility of alerting the embedder,
     *     if appropriate (e.g. update the embedder once after several visibility changes at once).
     */
    private void updateBookmarkButtonVisibility(boolean notifyEmbedder) {
        setBookmarkButtonVisibility(shouldShowBookmarkButton());
        if (notifyEmbedder) {
            mLocationBarEmbedder.onWidthConsumerVisibilityChanged();
        }
    }

    private void setBookmarkButtonVisibility(boolean shouldShowBookmarkButton) {
        LocationBarTablet locationBarTablet = (LocationBarTablet) mLocationBarLayout;
        boolean showBookmarkButton =
                shouldShowBookmarkButton && mBookmarkButtonToolbarWidthConsumer.hasSpaceToShow();

        if (mPreviousBookmarkButtonVisible == null
                || showBookmarkButton != mPreviousBookmarkButtonVisible) {
            LocationBarMetrics.recordBookmarkButtonShown(showBookmarkButton);
        }
        mPreviousBookmarkButtonVisible = showBookmarkButton;

        locationBarTablet.setBookmarkButtonVisibility(showBookmarkButton);
    }

    @VisibleForTesting
    boolean shouldShowBookmarkButton() {
        if (OmniboxUrlUtils.isNtpUrl(mLocationBarDataProvider.getCurrentGurl())) {
            return false;
        }

        return mShouldShowButtonsWhenUnfocused && shouldShowPageActionButtons();
    }

    /** Returns Whether the url bar is focused and has non-empty input. */
    @VisibleForTesting
    boolean isUrlBarFocusedWithUserInput() {
        boolean hasText =
                mUrlCoordinator != null
                        && !TextUtils.isEmpty(mUrlCoordinator.getTextWithAutocomplete());
        return hasText && (mUrlHasFocus || mIsUrlFocusChangeInProgress);
    }

    /**
     * Returns whether the Omnibox is focused on a desktop. Lens and mic buttons should be
     * suppressed if the Omnibox is focused and the device is in desktop mode.
     */
    @EnsuresNonNullIf("mCurrentInput")
    private boolean isUrlBarFocusedOnDesktop() {
        return mCurrentInput != null && OmniboxCapabilities.hasDesktopExperience(mContext);
    }

    @VisibleForTesting
    boolean shouldShowMicButton() {
        boolean useDesktopBehavior =
                mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                        == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        if (useDesktopBehavior) {
            boolean isConventionalRequest =
                    mCurrentInput != null
                            && ToolModeUtils.isConventionalRequest(mCurrentInput.getRequestType());
            // With any AI request, desktop also wants to avoid the early return from focus+user
            // input that's handled in the else if below.
            if (isConventionalRequest
                    || mFuseboxCoordinator.getFuseboxStateSupplier().get()
                            != FuseboxState.EXPANDED) {
                return false;
            }
        } else if (isUrlBarFocusedWithUserInput()) {
            return false;
        }

        if (!mNativeInitialized
                || mVoiceRecognitionHandler == null
                || !mVoiceRecognitionHandler.isVoiceSearchEnabled()
                || !mEmbedderUiOverrides.isVoiceEntrypointAllowed()) {
            return false;
        }
        boolean isAimRequest =
                mCurrentInput != null && ToolModeUtils.isAimRequest(mCurrentInput.getRequestType());
        boolean disableForToolbarMic = !isAimRequest && mIsToolbarMicEnabledSupplier.getAsBoolean();
        if (mIsTablet && mShouldShowButtonsWhenUnfocused) {
            return !disableForToolbarMic && (mUrlHasFocus || mIsUrlFocusChangeInProgress);
        } else {
            boolean canShowMicButton = !mIsTablet || !disableForToolbarMic;
            return canShowMicButton
                    && (mUrlHasFocus
                            || mIsUrlFocusChangeInProgress
                            || mIsLocationBarFocusedFromNtpScroll
                            || mShouldShowMicButtonWhenUnfocused);
        }
    }

    @VisibleForTesting
    boolean shouldShowLensButton() {
        if (mCurrentInput != null && !mCurrentInput.isConventionalRequestType()) return false;

        if (isUrlBarFocusedWithUserInput()) return false;

        if (isUrlBarFocusedOnDesktop()) return false;

        // When this method is called on UI inflation, return false as the native is not ready.
        if (!mNativeInitialized) {
            return false;
        }

        // Never show Lens in the old search widget page context.
        // This widget must guarantee consistent feature set regardless of search engine choice or
        // other aspects that may not be met by Lens.
        if (!mEmbedderUiOverrides.isLensEntrypointAllowed()) {
            return false;
        }

        // When this method is called after native initialized, check omnibox conditions and Lens
        // eligibility.
        if (mIsTablet && mShouldShowButtonsWhenUnfocused) {
            return (mUrlHasFocus || mIsUrlFocusChangeInProgress) && isLensOnOmniboxEnabled();
        }

        return (mUrlHasFocus || mIsUrlFocusChangeInProgress || mIsLocationBarFocusedFromNtpScroll)
                && isLensOnOmniboxEnabled();
    }

    @RequiresNonNull("mOmniboxChipManager")
    private void updateOmniboxChipVisibility() {
        boolean focused = mUrlHasFocus || mIsUrlFocusChangeInProgress;
        mOmniboxChipManager.setOmniboxFocused(focused);
    }

    private void onAutocompleteRequestTypeChanged() {
        updateButtonVisibility();
        updateAlwaysShowAiModeCallback();
        mSelectionController.reset();
        updateScrimOpacity(
                mAutocompleteCoordinator != null
                        && mAutocompleteCoordinator.getSuggestionCount() != 0);
    }

    private void onFulfillmentModeChanged(@FulfillmentMode int fulfillmentMode) {
        if (mOnFulfillmentModeChangedCallback != null) {
            mOnFulfillmentModeChangedCallback.onResult(fulfillmentMode);
        }
        mLocationBarLayout.onFulfillmentModeChanged(fulfillmentMode);
        updateDeleteButtonVisibility();
        updateActivationChip();
    }

    /**
     * Makes the scrim opaque when the current input uses an unconventional request type and there
     * are no suggestions to show; otherwise restores the default scrim appearance. The opaque scrim
     * is never used in incognito contexts or on tablets.
     *
     * @param hasSuggestions Whether any suggestions are currently present.
     */
    private void updateScrimOpacity(boolean hasSuggestions) {
        if (mScrimHandler == null) return;
        boolean useOpaqueScrim =
                mCurrentInput != null
                        && !mIsTablet
                        && !mLocationBarDataProvider.isIncognitoBranded()
                        && !mCurrentInput.isConventionalRequestType()
                        && !hasSuggestions;
        mScrimHandler.setUseOpaqueScrim(useOpaqueScrim);
    }

    private void onDisplayStateChanged(@DisplayState int displayState) {
        if (displayState == DisplayState.SUGGESTIONS) {
            mSelectionController.setSelectionMode(TraversalMode.WRAPPING);
        } else {
            mSelectionController.setSelectionMode(TraversalMode.SATURATING);
            mSelectionController.reset();
        }
        updateUrlBarSelection();
        updateShowFocusRing();
        updateReparentingState();
        updateButtonVisibility();
    }

    private void updateReparentingState() {
        @FuseboxLayoutMode
        int layoutMode = mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get();
        boolean isPopover = layoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER;

        boolean shouldBeInPopover =
                mCurrentInput != null
                        && mCurrentInput.getDisplayState() == DisplayState.SUGGESTIONS
                        && isPopover;

        if (shouldBeInPopover && !isParentedToSuggestionsContainer()) {
            reparentToSuggestionsContainer();
        } else if (!shouldBeInPopover && isParentedToSuggestionsContainer()) {
            reparentToToolbar();
        }
    }

    private boolean isLensOnOmniboxEnabled() {
        if (mIsLensOnOmniboxEnabled == null) {
            mIsLensOnOmniboxEnabled = isLensEnabled(LensEntryPoint.OMNIBOX);
        }

        return mIsLensOnOmniboxEnabled;
    }

    private boolean shouldShowPageActionButtons() {
        assert mIsTablet;
        if (!mNativeInitialized) return true;

        // There is one action, bookmark, and it should be shown if the omnibox isn't focused.
        return !(mUrlHasFocus || mIsUrlFocusChangeInProgress);
    }

    private void updateUrl() {
        setUrl(mLocationBarDataProvider.getCurrentGurl(), mLocationBarDataProvider.getUrlBarData());
    }

    private void updateOmniboxPrerender() {
        if (mOmniboxPrerender == null) return;
        // Profile may be null if switching to a tab that has not yet been initialized.
        Profile profile = mProfileSupplier.get();
        if (profile == null) return;
        mOmniboxPrerender.clear(profile);
    }

    @SuppressLint("GestureBackNavigation")
    private boolean handleKeyEvent(View view, int keyCode, KeyEvent event) {
        try (TraceEvent e = TraceEvent.scoped("LocationBarMediator.handleKeyEvent")) {
            if (keyCode == KeyEvent.KEYCODE_ESCAPE) return false;
            boolean isRtl = view.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
            if (handleKeyNavigationEvent(keyCode, event)) {
                return true;
            } else if ((!isRtl && KeyNavigationUtil.isGoRight(event))
                    || (isRtl && KeyNavigationUtil.isGoLeft(event))) {
                // Ensures URL bar doesn't lose focus, when RIGHT or LEFT (RTL) key is pressed while
                // the cursor is positioned at the end of the text.
                TextView tv = (TextView) view;
                return tv.getSelectionStart() == tv.getSelectionEnd()
                        && tv.getSelectionEnd() == tv.getText().length();
            } else if (keyCode == KeyEvent.KEYCODE_DEL) {
                if (mCurrentInput != null
                        && mCurrentInput.getSiteSearchData() != null
                        && TextUtils.isEmpty(mUrlCoordinator.getTextWithoutAutocomplete())) {
                    // When in zero prefix keyword mode, pressing backspace should remove current
                    // site search data and restore the keyword as user input.
                    var siteSearchData = mCurrentInput.getSiteSearchData();
                    String searchText =
                            siteSearchData.enteredViaSpace
                                    ? siteSearchData.keyword + " "
                                    : siteSearchData.keyword;
                    mCurrentInput
                            .setUserText(searchText)
                            .setSiteSearchData(null)
                            .setSelection(TextSelection.SELECT_END);
                    pushUrlBarDataFromUserText();
                    return true;
                }
            }
            return false;
        }
    }

    @VisibleForTesting
    boolean handleKeyNavigationEvent(int keyCode, KeyEvent event) {
        boolean isBackwardsTab = KeyNavigationUtil.isTabBackward(event);
        boolean isForwardTab = KeyNavigationUtil.isTabForward(event);
        boolean isUpKey = KeyNavigationUtil.isGoUp(event);
        boolean isDownKey = KeyNavigationUtil.isGoDown(event);
        boolean isActivation = KeyNavigationUtil.isButtonActivate(event);

        boolean isHandledKey =
                isBackwardsTab || isForwardTab || isUpKey || isDownKey || isActivation;

        if (mAutocompleteCoordinator == null
                || !KeyNavigationUtil.isActionDown(event)
                || !isHandledKey) {
            return false;
        }

        if (isDownKey || isUpKey) {
            if (!mIsTextWrapping
                    && mCurrentInput != null
                    && mCurrentInput.getAutocompleteState() == AutocompleteState.STANDBY) {
                mCurrentInput.setAutocompleteState(AutocompleteState.ENABLED);
                return true;
            }

            // Move selection focus to the autocomplete list so the delegated handling logic below
            // will route to suggestions, avoiding intermediate toolbar components (e.g. action
            // chips or buttons).
            if (!mSelectionController.isAutocompleteListSelected()
                    && !mSelectionController.selectAutocompleteList()) {
                return false;
            }
        }

        // Only accept inline autocomplete when forward Tab is moving into the AI Mode activation
        // chip (which immediately follows the URL bar in selectableViews), not when tabbing into
        // suggestions or other buttons.
        if (isForwardTab
                && mSelectionController.getSelectedView() == mUrlBarSelectableView
                && mUrlCoordinator.hasAutocomplete()
                && mActivationChipSelectableView.isVisible()) {
            mUrlCoordinator.maybeAcceptInlineSuggestion(event);
        }

        if (mSelectionController.getSelectedView() == mFuseboxAttachmentsSelectableView
                && mFuseboxAttachmentsSelectableView.isVisible()) {
            boolean fuseboxHandled = mFuseboxCoordinator.handleKeyEvent(keyCode, event);
            if (fuseboxHandled) return true;
        }

        boolean isFirstItemSelectedByDefault =
                mAutocompleteCoordinator.isFirstItemSelectedByDefault();
        if (mSelectionController.isAutocompleteListSelected()) {
            if (isActivation) {
                return mAutocompleteCoordinator.handleKeyEvent(keyCode, event);
            }

            Integer positionBeforeHandle = mAutocompleteCoordinator.getSelectedIndex();
            boolean autocompleteHandled = mAutocompleteCoordinator.handleKeyEvent(keyCode, event);
            Integer positionAfterHandle = mAutocompleteCoordinator.getSelectedIndex();
            boolean autocompleteSelectionMovedToFirst =
                    Objects.requireNonNullElse(positionAfterHandle, -1) == 0
                            && Objects.requireNonNullElse(positionBeforeHandle, -1) > 0;
            if (!autocompleteHandled) {
                mAutocompleteCoordinator.resetSelection();
                if (mCurrentInput != null && mCurrentInput.isInZeroPrefixContext()) {
                    mCurrentInput.setUserText("");
                    pushUrlBarDataFromCurrentInput();
                    mCurrentInput.setPreviewMatchUrl(null);
                    updateButtonVisibility();
                }
            } else if (isFirstItemSelectedByDefault
                    && isBackwardsTab
                    && autocompleteSelectionMovedToFirst) {
                // Ensure default-match preview state (e.g. previewMatchUrl / AIM chip visibility)
                // is synchronized before moving selection if view 0 was scrolled offscreen.
                mAutocompleteCoordinator.resetSelection();
                mSelectionController.selectPreviousItem();
                if (mSelectionController.getSelectedView() == mFuseboxAttachmentsSelectableView) {
                    mFuseboxCoordinator.selectLastAttachment();
                }
            }

            if (autocompleteHandled) return true;
        }

        if (isActivation) {
            SelectableView selectedView = mSelectionController.getSelectedView();
            if (!selectedView.isVisible()) {
                mSelectionController.reset();
                selectedView = mSelectionController.getSelectedView();
                if (!KeyNavigationUtil.isEnter(event)) {
                    return false;
                }
            }
            if (KeyNavigationUtil.isEnter(event)
                    && selectedView == mUrlBarSelectableView
                    && OmniboxFeatures.sOmniboxSearchPrefetchOnEnterKeyDown.isEnabled()) {
                mAutocompleteCoordinator.prefetchDefaultMatch(
                        event.getEventTime(), NavigationPredictor.ENTER_KEY_DOWN);
            }
            selectedView.handleActivationEvent(event);
            return true;
        }

        if (isBackwardsTab) {
            if (!mSelectionController.selectPreviousItem()) return false;
            if (mSelectionController.isAutocompleteListSelected()) {
                // We just moved backwards to the autocomplete list. The last item of that list
                // should be selected.
                boolean autocompleteHasSelectableItems = mAutocompleteCoordinator.selectLastItem();
                // Move past the autocomplete list if it is empty, or if it only contains the first
                // item when that item is already selected simultaneously with the URL bar.
                if (!autocompleteHasSelectableItems) {
                    mSelectionController.selectPreviousItem();
                } else if (isFirstItemSelectedByDefault
                        && mAutocompleteCoordinator.isFirstItemSelected()) {
                    mAutocompleteCoordinator.resetSelection();
                    mSelectionController.selectPreviousItem();
                }
            }
            if (mSelectionController.getSelectedView() == mFuseboxAttachmentsSelectableView) {
                mFuseboxCoordinator.selectLastAttachment();
            }
        } else if (isForwardTab) {
            if (!mSelectionController.selectNextItem()) return false;
            if (mSelectionController.isAutocompleteListSelected()) {
                // We just moved forwards to the autocomplete list. The first item of that list
                // should be selected.
                boolean autocompleteHasSelectableItems = mAutocompleteCoordinator.selectFirstItem();
                // Special case to avoid selecting an empty suggestions list: move past it if it's
                // empty.
                if (!autocompleteHasSelectableItems) {
                    mSelectionController.selectNextItem();
                } else if (isFirstItemSelectedByDefault) {
                    // Special case when the first item of the autocomplete list is selected
                    // simultaneously with the url bar. To avoid needing to tab an extra time to go
                    // past this view or to its own nested selection, we re-handle the event.
                    if (!mAutocompleteCoordinator.handleKeyEvent(keyCode, event)) {
                        mAutocompleteCoordinator.resetSelection();
                        mSelectionController.selectNextItem();
                    }
                }
            } else if (mSelectionController.getSelectedView()
                    == mFuseboxAttachmentsSelectableView) {
                mFuseboxCoordinator.selectFirstAttachment();
            }
        }

        updateShowFocusRing();
        return true;
    }

    private void onWindowFocusChanged(boolean windowHasFocus) {
        updateShowFocusRing();
        updateActivationChip();
        // Regaining window focus (e.g. after a popup closes) is not a new input request. Only
        // place the cursor when the location bar is not already attached to a session.
        if (windowHasFocus && mCurrentInput == null) maybeShowOrClearCursorInLocationBar();
    }

    private void onLocationBarSelectionChanged() {
        updateUrlBarSelection();
        updateShowFocusRing();
    }

    private void updateUrlBarSelection() {
        boolean shouldSelectUrlBar =
                mSelectionController.getSelectedView() == mUrlBarSelectableView
                        || displayStateEquals(DisplayState.SUGGESTIONS);
        mLocationBarLayout.getUrlBar().setSelected(shouldSelectUrlBar);
    }

    private void updateShowFocusRing() {
        boolean showFocusRing =
                mCurrentInput != null
                        && mCurrentInput.getDisplayState() == DisplayState.DRAFTING
                        && mSelectionController.getSelectedView() == mUrlBarSelectableView
                        && mWindowHasFocusSupplier.get();
        mLocationBarLayout.setShowFocusRing(showFocusRing);
    }

    @Override
    public Boolean handleEscPress() {
        if (mCurrentInput == null) return false;

        if (mCurrentInput.getDisplayState() == DisplayState.SUGGESTIONS) {
            if (mCurrentInput.hasPreviewText()) {
                mCurrentInput.commitPreviewText();
                pushUrlBarDataFromCurrentInput();
            }
            mCurrentInput
                    .setRequestType(AutocompleteRequestType.SEARCH)
                    .setAutocompleteState(AutocompleteState.STANDBY)
                    .setDisplayState(DisplayState.DRAFTING);
            // TODO(https://crbug.com/534359434): Remove bespoke update calls.
            updateButtonVisibility();
        } else if (userInputDiffersFromInitial()) {
            revertChanges();
            updateButtonVisibility();
        } else {
            if (mLocationBarDataProvider.hasTab()) {
                endInputAndFocusCurrentTab();
            } else {
                // Tab-less environments should treat the esc press as a back press.
                backKeyPressed();
            }
        }
        return true;
    }

    @Override
    public boolean invokeBackActionOnEscape() {
        return false;
    }

    private void updateSearchEngineStatusIconShownState() {
        // The search engine icon will be the first visible focused view when it's showing.
        boolean shouldShowSearchEngineLogo =
                mSearchEngineService == null || mSearchEngineService.shouldShowSearchEngineLogo();

        // This branch will be hit if the search engine logo should be shown.
        if (shouldShowSearchEngineLogo && mLocationBarLayout instanceof LocationBarPhone) {
            // When the search engine icon is enabled, icons are translations into the parent view's
            // padding area. Set clip padding to false to prevent them from getting clipped.
            mLocationBarLayout.setClipToPadding(false);
        }
    }

    // LocationBarData.Observer implementation.
    @Override
    public void onSecurityStateChanged() {
        updateUrlBarAccessibilityWarning();
    }

    @Override
    public void onAppInstallationStateChanged() {
        updateInstallButtonVisibility(/* notifyEmbedder= */ true);
    }

    @Override
    public void onIncognitoStateChanged() {
        mIsLensOnOmniboxEnabled = isLensEnabled(LensEntryPoint.OMNIBOX);
        updateButtonVisibility();
        updateSearchEngineStatusIconShownState();
        // Update the visuals to use correct incognito colors.
        mUrlCoordinator.setIncognitoColorsEnabled(mLocationBarDataProvider.isIncognitoBranded());
        updateBrandedColorScheme();
    }

    @Override
    public void onPrimaryColorChanged() {
        // Compute |mBrandedColorScheme| first.
        updateBrandedColorScheme();
        updateButtonTints();
    }

    @Override
    public void onTabChanged(@Nullable Tab previousTab) {
        boolean hadActiveInput = mCurrentInput != null;
        suspendInput();

        // Restore the saved tab state.
        FuseboxSessionState state = FuseboxSessionState.from(mLocationBarDataProvider);
        // Input retained across tab switches is assumed to be the user's own. Initial text that was
        // never edited is instead a rendering of the page the session started on, so it must not
        // be restored once the tab shows a different page. End such a session and let the
        // subsequent onUrlChanged() present the current page.
        if (state != null
                && state.isInitialInputForOtherPage(mLocationBarDataProvider.getCurrentGurl())) {
            state.deactivate();
        }
        if (state != null && state.isSessionActive()) {
            AutocompleteInput input = state.getAutocompleteInput();
            input.setFocusReason(OmniboxFocusReason.LOCATION_BAR_STATE_RESTORATION);
            mUrlFocusedWithoutAnimations = true;
            beginInput(input);
        } else {
            mUrlCoordinator.clearFocus();
            if (hadActiveInput) {
                focusCurrentTab();
            }
        }

        // Set zoom indicator tooltip
        if (mPageZoomIndicatorCoordinator != null) {
            mPageZoomIndicatorCoordinator.setTooltip();
        }
    }

    @Override
    public void onUrlChanged(boolean isTabChanging) {
        updateInstallButtonVisibility(/* notifyEmbedder= */ true);
        if (isTabChanging) {
            var currentSession = FuseboxSessionState.from(mLocationBarDataProvider);
            if (currentSession == null || !currentSession.isSessionActive()) {
                updateUrl();

                // Ensure the URL bar loses focus if the tab it was interacting with is changed from
                // underneath it.
                endInput();

                // Place the cursor in the Omnibox if applicable.  We always clear the focus above
                // to ensure the shield placed over the content is dismissed when switching tabs.
                // But if needed, we will refocus the omnibox and make the cursor visible here.
                maybeShowOrClearCursorInLocationBar();
            }
        } else {
            // When the url changes via a link click, page reload, home button press, etc, we want
            // to end the input session and exit drafting w/o focus mode.
            if (displayStateEquals(DisplayState.DRAFTING_NO_FOCUS)) {
                endInput();
            }
            refreshPageMetadataOfCurrentInput();
            updateUrl();
        }

        // Set zoom indicator tooltip
        if (mPageZoomIndicatorCoordinator != null) {
            mPageZoomIndicatorCoordinator.setTooltip();
        }

        updateOmniboxPrerender();
        updateButtonVisibility();
    }

    /**
     * Makes the current input session describe the page the tab shows now.
     *
     * <p>A session outlives navigations of its tab, and its page classification, URL and title are
     * read for as long as it lasts, so they have to follow the tab. The one exception is a
     * navigation started from the session itself: that session is about to end, and what it records
     * when it ends belongs to the page it was used on, not to its destination.
     */
    private void refreshPageMetadataOfCurrentInput() {
        if (mCurrentInput == null || mIsLoadingUrlFromCurrentInput) return;
        FuseboxSessionState.applyPageMetadata(mCurrentInput, mLocationBarDataProvider);
    }

    @Override
    public void onPageLoadStopped() {
        // Update back button visibility and enabled state when page stops loading.
        // When navigating from NTP, onUrlChanged might be called before tab.canGoBack()
        // returns true. Updating here ensures the button state is corrected when the page
        // finishes loading.
        updateBackButtonVisibility();
    }

    @Override
    public void hintZeroSuggestRefresh() {
        if (mAutocompleteCoordinator == null || !mNativeInitialized) return;
        AutocompleteCoordinator.prefetchZeroSuggestResults(
                assumeNonNull(mProfileSupplier.get()), mLocationBarDataProvider);
    }

    private void maybeStartPrewarm() {
        if (mAutocompleteCoordinator == null || !mNativeInitialized) return;
        AutocompleteCoordinator.maybeStartPrewarm(
                assumeNonNull(mProfileSupplier.get()), mLocationBarDataProvider);
    }

    /**
     * Returns whether the duplicate focus-time zero-suggest prefetch should be skipped because the
     * on-focus zero-suggest request is already running.
     */
    private boolean shouldSkipDuplicateZeroSuggestPrefetch() {
        return OmniboxFeatures.isSkipDuplicateZpsPrefetchEnabled()
                && mCurrentInput != null
                && mCurrentInput.getAutocompleteState() == AutocompleteState.ENABLED
                && mCurrentInput.isInZeroPrefixContext();
    }

    // TemplateUrlService.TemplateUrlServiceObserver implementation
    @Override
    public void onTemplateURLServiceChanged() {
        mIsLensOnOmniboxEnabled = Boolean.valueOf(isLensEnabled(LensEntryPoint.OMNIBOX));
    }

    private boolean shouldEnterStandbyForKeyboardFocus(UrlBarFocusChangeInfo info) {
        return mCurrentInput == null
                && OmniboxCapabilities.isDesktopPlatform()
                && (info.direction == View.FOCUS_FORWARD || info.direction == View.FOCUS_BACKWARD);
    }

    // OmniboxStub implementation.
    /**
     * Begins an Omnibox input session with the given input. This will typically focus the Omnibox
     * and initialize autocomplete.
     *
     * @param input The AutocompleteInput object with details for the focus operation.
     */
    @Override
    public void beginInput(AutocompleteInput input) {
        // Stamp the request with the current page so that applying it to the session below never
        // leaves the session with stale page metadata. FuseboxSessionState.activate() stamps the
        // session again, which also covers sessions begun without a request, e.g. on focus.
        FuseboxSessionState.applyPageMetadata(input, mLocationBarDataProvider);
        if (input.getDisplayState() == DisplayState.WEBSITE) {
            input.setDisplayState(
                    input.getAutocompleteState() == AutocompleteState.STANDBY_NO_FOCUS
                            ? DisplayState.DRAFTING_NO_FOCUS
                            : DisplayState.DRAFTING);
        }

        var state = FuseboxSessionState.from(mLocationBarDataProvider);
        if (state == null) return;

        // Guard against resetting active user text when a redundant beginInput() arrives
        // (e.g. from NTP load completion, fakebox touch, or keyboard focus transitions).
        // Exclude DRAFTING_NO_FOCUS so NTP AIM/fakebox taps focus the omnibox (and use new input).
        if (mCurrentInput == state.getAutocompleteInput()
                && !displayStateEquals(DisplayState.DRAFTING_NO_FOCUS)
                && userInputDiffersFromInitial()) {
            String newText = input.getUserText();
            if (TextUtils.isEmpty(newText)
                    || TextUtils.equals(newText, mCurrentInput.getUserText())) {
                return;
            }
            mUrlCoordinator.setUrlBarData(
                    UrlBarData.forNonUrlText(newText),
                    ScrollType.SCROLL_TO_BEGINNING,
                    TextSelection.SELECT_END);
            onUrlTextChanged(newText);
            return;
        }

        // Set guided tour mode before applyAutocompleteInput() so it is active before Fusebox
        // enters COMPACT (including when transitioning out of DRAFTING_NO_FOCUS).
        mFuseboxGuidedTourController.beginInput(input.getFocusReason());
        state.applyAutocompleteInput(input);

        if (!mUrlHasFocus) {
            recordOmniboxFocusReason(input.getFocusReason());
            // Record Lens button shown when Omnibox is focused.
            if (shouldShowLensButton()) LensMetrics.recordOmniboxFocusedWhenLensShown();
        }

        boolean hadCurrentInput = mCurrentInput != null;

        // The || !isParentedToSuggestionsContainer() is to handle if the URL bar already has focus
        // (e.g. restored after activity recreation) but hasn't been reparented to the suggestions
        // container. We need this to trigger the focus animation to complete the reparenting.
        @FuseboxLayoutMode
        int layoutMode = mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get();
        boolean isPopover = layoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        boolean shouldAnimateFocus =
                (input.getDisplayState() == DisplayState.SUGGESTIONS
                                && (mUrlFocusedWithoutAnimations
                                        || (isPopover && !isParentedToSuggestionsContainer())))
                        || (mUrlFocusedWithoutAnimations
                                && input.getAutocompleteState() == AutocompleteState.ENABLED);
        if (shouldAnimateFocus && !mIsReparenting) {
            handleUrlFocusAnimation(/* hasFocus= */ true);
        } else if (input.getAutocompleteState() != AutocompleteState.STANDBY_NO_FOCUS
                && input.getDisplayState() != DisplayState.DRAFTING_NO_FOCUS) {
            mUrlCoordinator.requestFocus();
        }

        // Wait for the Url focus change before refreshing autocomplete.
        // requestFocus() above can synchronously trigger onUrlFocusChange(), which
        // in turn calls beginOrResumeInput() if mCurrentInput is null. We check
        // mCurrentInput here to avoid double-initializing the session if it was
        // already started synchronously.
        if (hadCurrentInput) {
            beginOrResumeInput(/* activateNewSession= */ false);
        } else if (mCurrentInput == null) {
            beginOrResumeInput(/* activateNewSession= */ true);
        }
    }

    @VisibleForTesting
    /* package */ void suspendInput() {
        if (mAutocompleteCoordinator == null || mCurrentInput == null || mIsReparenting) return;

        AutocompleteInput input = mCurrentInput;
        FuseboxSessionState session = assumeNonNull(mCurrentSession);
        mCurrentInput = null;
        mCurrentSession = null;

        // Step down SUGGESTIONS -> DRAFTING when suspending input (e.g. tab switch)
        // so that backgrounded sessions retain their drafting state with popover hidden.
        if (input.getDisplayState() == DisplayState.SUGGESTIONS) {
            input.setDisplayState(DisplayState.DRAFTING);
        }

        if (input.getDisplayState() == DisplayState.DRAFTING_NO_FOCUS) {
            // Do not modify or change the input properties. We already committed the text and set
            // selection on entering DRAFTING_NO_FOCUS. @see #enterDraftingNoFocus().
        } else if (input.getAutocompleteState() == AutocompleteState.ENABLED
                && input.hasPreviewText()) {
            // TODO(https://crbug.com/540458873): Should not commit preview text here, but instead
            // retain it. When resumed, use it to calculate the autocomplete text and update urlbar.
            input.commitPreviewText();
        } else {
            input.setSelection(
                    new TextSelection(
                            mUrlCoordinator.getSelectionStart(),
                            mUrlCoordinator.getSelectionEnd()));
        }

        if (input.getAutocompleteState() == AutocompleteState.ENABLED) {
            input.setAutocompleteState(AutocompleteState.STANDBY);
        }

        updateReparentingState();

        mAutocompleteCoordinator.endInput();
        mStatusCoordinator.endInput();
        mUrlCoordinator.endInput();

        if (mScrimHandler != null) {
            mScrimHandler.setVisibility(
                    false, /* animate= */ OmniboxCapabilities.areAnimationsEnabled());
        }
        disconnectObservers(session);
        mFuseboxGuidedTourController.endInput();
        mFuseboxCoordinator.endInput();
        mHintTextUpdater.endInput();
        mIsTextWrapping = false;
        mIsKeyboardDismissedByScroll = false;
        setAttachmentModelList(null);
        updateShowFocusRing();
        updateActivationChip();
    }

    /**
     * Ends the current Omnibox input session. This will typically clear the focus from the Omnibox.
     */
    @Override
    public void endInput() {
        mUrlFocusedWithoutAnimations = false;
        mIsLoadingUrlFromCurrentInput = false;
        if (mAutocompleteCoordinator == null || mCurrentInput == null || mIsReparenting) return;

        FuseboxSessionState state = FuseboxSessionState.from(mLocationBarDataProvider);
        if (state == null) return;

        suspendInput();
        state.deactivate();
        updateUrl();
        mSelectionController.reset();
        clearUrlBarFocus();
    }

    @Override
    public void onScrimClicked() {
        if (devicePermitsDraftingNoFocus() && userInputDiffersFromInitial()) {
            enterDraftingNoFocus();
        } else {
            endInput();
        }
    }

    private boolean devicePermitsDraftingNoFocus() {
        return mIsTablet || OmniboxCapabilities.isDesktopPlatform();
    }

    /** Enter the DRAFTING_NO_FOCUS state, executing all necessary and convenient pre-processing. */
    @Override
    public void enterDraftingNoFocus() {
        if (displayStateEquals(DisplayState.DRAFTING_NO_FOCUS) || !userInputDiffersFromInitial()) {
            return;
        }

        assert mCurrentInput != null;
        // We set the selection to SELECT_END so that on resume, when we set the selection to
        // SELECT_ALL in @see #beginOrResumeInput(boolean), a view update actually occurs (the
        // UrlBarMediator guards against duplicate updates).
        mCurrentInput
                .commitPreviewText()
                .setSelection(TextSelection.SELECT_END)
                .setAutocompleteState(AutocompleteState.STANDBY)
                .setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mUrlCoordinator.setUrlBarData(
                getUrlBarDataForCurrentInput(mCurrentInput),
                ScrollType.SCROLL_TO_BEGINNING,
                mCurrentInput.getSelection());

        // TODO(b/550394727): Fix committing preview text on defocus via window change.
        // Clicking another window doesn't seem to commit the preview text. It looks like preview
        // text is null.

        // TODO(b/548101684): Figure out why the url text isn't highlighted on refocus if we put
        // this focus clearing in call @see #onDisplayStateChanged(int). First verify the truth of
        // this.
        clearUrlBarFocus();
    }

    /**
     * The display state of the current input, or {@link DisplayState#WEBSITE} when no input session
     * is in progress -- the two are equivalent, as WEBSITE denotes exactly that.
     */
    private @DisplayState int getDisplayState() {
        return mCurrentInput == null ? DisplayState.WEBSITE : mCurrentInput.getDisplayState();
    }

    /** True when the current input is non-null and the input display state matches the argument. */
    private boolean displayStateEquals(@DisplayState int displayState) {
        return mCurrentInput != null && mCurrentInput.getDisplayState() == displayState;
    }

    /**
     * True when the current input is non-null and either has an active site search chip or user
     * text differing from the initial text.
     */
    @VisibleForTesting
    /* package */ boolean userInputDiffersFromInitial() {
        return mCurrentInput != null && mCurrentInput.userInputDiffersFromInitial();
    }

    /** Clear focus from the url bar if we haven't already. */
    @VisibleForTesting
    public void clearUrlBarFocus() {
        if (mUrlCoordinator != null) {
            // Triggers @see #onUrlFocusChange(UrlBarFocusChangeInfo) setting mUrlHasFocus to false.
            mUrlCoordinator.clearFocus();
        }
        // Focus a different view when the UrlBar loses focus to sever any lingering IME
        // connections. Without this, there are cases where typing with a hardware keyboard can
        // enter text into an unfocused UrlBar.
        mLocationBarLayout.getFocusThief().requestFocus();
    }

    private void connectObservers() {
        if (mCurrentInput == null) return;

        mCurrentInput
                .getRequestTypeSupplier()
                .addSyncObserverAndCallIfNonNull(mAutocompleteRequestTypeObserver);
        assumeNonNull(mCurrentSession)
                .getFulfillmentModeSupplier()
                .addSyncObserverAndCallIfNonNull(mFulfillmentModeObserver);
        mCurrentInput
                .getDisplayStateSupplier()
                .addSyncObserverAndCallIfNonNull(mDisplayStateObserver);
        mCurrentInput
                .getSiteSearchDataSupplier()
                .addSyncObserverAndCallIfNonNull(mSiteSearchDataObserver);
        mCurrentInput.getPreviewMatchUrlSupplier().addSyncObserver(mPreviewMatchUrlObserver);
        mCurrentInput.getUserTextSupplier().addSyncObserver(mUserTextObserver);
    }

    /**
     * Unregisters session observers attached by {@link #connectObservers()}.
     *
     * @param session The {@link FuseboxSessionState} whose observers should be removed.
     */
    private void disconnectObservers(FuseboxSessionState session) {
        AutocompleteInput input = session.getAutocompleteInput();
        input.getRequestTypeSupplier().removeObserver(mAutocompleteRequestTypeObserver);
        session.getFulfillmentModeSupplier().removeObserver(mFulfillmentModeObserver);
        input.getDisplayStateSupplier().removeObserver(mDisplayStateObserver);
        input.getSiteSearchDataSupplier().removeObserver(mSiteSearchDataObserver);
        input.getPreviewMatchUrlSupplier().removeObserver(mPreviewMatchUrlObserver);
        input.getUserTextSupplier().removeObserver(mUserTextObserver);
    }

    @Override
    public @Nullable VoiceRecognitionHandler getVoiceRecognitionHandler() {
        return mVoiceRecognitionHandler;
    }

    @Override
    public void addUrlFocusChangeListener(UrlFocusChangeListener listener) {
        mUrlFocusChangeListeners.addObserver(listener);
    }

    @Override
    public void removeUrlFocusChangeListener(UrlFocusChangeListener listener) {
        mUrlFocusChangeListeners.removeObserver(listener);
    }

    @Override
    public void addUrlTextChangeListener(Callback<String> listener) {
        mUrlTextChangeListeners.addObserver(listener);
    }

    @Override
    public void removeUrlTextChangeListener(Callback<String> listener) {
        mUrlTextChangeListeners.removeObserver(listener);
    }

    @Override
    public boolean isUrlBarFocused() {
        return mUrlHasFocus;
    }

    /** Selects all text in the omnibox, committing any preview text first. */
    @VisibleForTesting
    void selectAllText() {
        if (mUrlCoordinator == null) return;
        if (mCurrentInput != null) {
            mCurrentInput.commitPreviewText().setSelection(TextSelection.SELECT_ALL);
        }
        mUrlCoordinator.selectAllText();
    }

    @Override
    public void focusAndSelectAllText(@OmniboxFocusReason int focusReason) {
        switch (getDisplayState()) {
            case DisplayState.DRAFTING_NO_FOCUS -> mUrlCoordinator.requestFocus();
            case DisplayState.DRAFTING, DisplayState.SUGGESTIONS -> selectAllText();
            default -> beginInput(new AutocompleteInput(focusReason));
        }
    }

    /** {@link OmniboxStub#loadUrlFromVoice(String)} */
    @Override
    public void loadUrlFromVoice(String query) {
        if (mAutocompleteCoordinator == null) return;
        mAutocompleteCoordinator.loadUrlFromVoice(query);
    }

    @Override
    public void onVoiceAvailabilityImpacted() {
        updateButtonVisibility();
    }

    boolean isUrlBarFocusedWithoutAnimation() {
        return mUrlFocusedWithoutAnimations;
    }

    /** Getter for LocationBarDataProvider. */
    public LocationBarDataProvider getLocationBarDataProvider() {
        return mLocationBarDataProvider;
    }

    // UrlBarDelegate implementation.

    @Override
    public UrlBarData getUrlBarDataForCurrentInput() {
        return getUrlBarDataForCurrentInput(mCurrentInput);
    }

    @Override
    public @Nullable View getViewForUrlBackFocus() {
        assert mLocationBarDataProvider != null;
        Tab tab = mLocationBarDataProvider.getTab();
        return tab == null ? null : tab.getView();
    }

    @Override
    public boolean allowKeyboardLearning() {
        return !mLocationBarDataProvider.isOffTheRecord();
    }

    @Override
    public boolean isKeyboardSuppressed() {
        // Suppress keyboard if it was dismissed by scrolling the suggestions dropdown, since it
        // should remain hidden across transient window-focus transfers until the dropdown is
        // overscrolled back to the top or the UrlBar is touched.
        if (OmniboxFeatures.isPrefetchSelectedSuggestionsOmtAndroidEnabled()
                && mIsKeyboardDismissedByScroll) {
            return true;
        }
        // Suppress the keyboard while the fusebox popup is showing as a bottom sheet.
        return mFuseboxCoordinator.getPopupStateSupplier().get() == PopupState.BOTTOM;
    }

    // Traditional way to intercept keycode_back, which is deprecated from T.
    @Override
    public void backKeyPressed() {
        if (mBackKeyBehavior.handleBackKeyPressed()) {
            return;
        }

        // Revert the URL to match the current page.
        updateUrl();
        endInputAndFocusCurrentTab();
    }

    @Override
    public void shareText(String text) {
        ShareParams params =
                new ShareParams.Builder(mWindowAndroid, /* title= */ "", /* url= */ "")
                        .setText(text)
                        .build();
        ShareHelper.shareWithSystemShareSheetUi(params);
    }

    @Override
    public void onFocusByTouch() {
        recordOmniboxFocusReason(OmniboxFocusReason.OMNIBOX_TAP);
    }

    @Override
    public void onPerformPasteAndGo(String text) {
        if (!mNativeInitialized || mAutocompleteCoordinator == null) return;
        mAutocompleteCoordinator.loadPastedText(
                text, TimeUtils.uptimeMillis(), NavigationTarget.CURRENT_TAB);
    }

    @Override
    public void onUrlBarTouchDown() {
        mIsKeyboardDismissedByScroll = false;
        if (mSelectionController.getSelectedView() != mUrlBarSelectableView) {
            mSelectionController.reset();
        }
    }

    @Override
    public void onImeActionKeyDown(@Nullable Long downTimeMs) {
        // The coordinator is only null after destruction; not worth recording.
        if (mAutocompleteCoordinator == null) return;
        // Mirror the Enter key-down prefetch: the IME action key activates the UrlBar text only
        // when the UrlBar is the selected view.
        if (mSelectionController.getSelectedView() != mUrlBarSelectableView) {
            OmniboxMetrics.recordImeActionKeyDownResult(
                    ImeActionKeyDownResult.DROPPED_URL_BAR_NOT_SELECTED);
            return;
        }
        mAutocompleteCoordinator.onImeActionKeyDown(downTimeMs);
    }

    @Override
    public void onTouchAfterFocus() {
        // The goal of this special logic is to support the following use case:
        // On opening the NTP, the URL bar gains focus with a blinking cursor and without showing
        // the zero-prefix dropdown when a hardware keyboard is connected. Subsequently, if the user
        // taps on the omnibox without typing any text into it, the zero-prefix dropdown will be
        // shown.
        //
        // A touch event will be handled after the omnibox is already focused only when the
        // following criteria are satisfied:
        // 1. |mUrlFocusedWithoutAnimations| is true, which means that the omnibox is focused on the
        // NTP without any focus animations while a hardware keyboard is connected.
        // 2. The omnibox does not contain any text. It is possible that the user has typed text
        // into the omnibox after it gains focus due to hardware keyboard availability and a
        // subsequent tap will hide the suggestions dropdown shown for the typed text, while keeping
        // the scrim on the web contents, which is not desirable.
        if (mCurrentInput == null
                || mCurrentInput.getFocusReason()
                        != OmniboxFocusReason.DEFAULT_WITH_HARDWARE_KEYBOARD
                || mCurrentInput.getAutocompleteState() != AutocompleteState.STANDBY) {
            return;
        }

        recordOmniboxFocusReason(OmniboxFocusReason.TAP_AFTER_FOCUS_FROM_KEYBOARD);
        mCurrentInput
                .setFocusReason(OmniboxFocusReason.TAP_AFTER_FOCUS_FROM_KEYBOARD)
                .setAutocompleteState(AutocompleteState.ENABLED);
        handleUrlFocusAnimation(/* hasFocus= */ true);
    }

    // BackPressHandler implementation.
    // Modern way to intercept back press starting from T.
    @Override
    public @BackPressResult int handleBackPress() {
        int res = mUrlHasFocus ? BackPressResult.SUCCESS : BackPressResult.FAILURE;
        backKeyPressed();
        return res;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressStateSupplier;
    }

    // OnKeyListener implementation.
    @Override
    public boolean onKey(View view, int keyCode, KeyEvent event) {
        return handleKeyEvent(view, keyCode, event);
    }

    // ComponentCallbacks implementation.

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        // If the user previously entered the STANDBY autocomplete state (no autocompletion), e.g.
        // by opening a NTP or by pressing physical ESC key (~desktop mode behavior) but upon
        // configuration change we detect we're no longer in desktop mode (e.g. keyboard has been
        // disconnected) then we can confidently state the user has typed no text and we can clear
        // the focus.
        if (mCurrentInput != null
                && mCurrentInput.getAutocompleteState() == AutocompleteState.STANDBY
                && !isUrlBarFocusedOnDesktop()) {
            endInput();
        }
    }

    @Override
    public void onLowMemory() {}

    @Override
    public boolean isLensEnabled(@LensEntryPoint int lensEntryPoint) {
        if (BrowserUiUtils.isAndroidAutoProjected(mContext)) return false;
        return mLensController.isLensEnabled(
                new LensQueryParams.Builder(
                                lensEntryPoint, mLocationBarDataProvider.isIncognito(), mIsTablet)
                        .withTemplateUrlService(mTemplateUrlServiceSupplier.get())
                        .build());
    }

    @Override
    public void startLens(@LensEntryPoint int lensEntryPoint) {
        // TODO(b/181067692): Report user action for this click.
        mLensController.startLens(
                mWindowAndroid,
                new LensIntentParams.Builder(lensEntryPoint, mLocationBarDataProvider.isIncognito())
                        .build());
    }

    // PauseResumeWithNativeObserver impl.
    @Override
    public void onResumeWithNative() {
        Profile profile = mProfileSupplier.get();
        TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
        if (profile != null && templateUrlService != null) {
            GeolocationHeader.primeLocationForGeoHeaderIfEnabled(profile, templateUrlService);
        }
    }

    @Override
    public void onPauseWithNative() {
        GeolocationHeader.stopListeningForLocationUpdates();
    }

    /* package */ void setLocationBarButtonTranslationForNtpAnimation(float translationX) {
        mLocationBarLayout.setLocationBarButtonTranslationForNtpAnimation(translationX);
    }

    /** Updates the tints of UI buttons. */
    private void updateButtonTints() {
        ColorStateList tint = ThemeUtils.getThemedToolbarIconTint(mContext, mBrandedColorScheme);
        mLocationBarLayout.setMicButtonTint(tint);
        mLocationBarLayout.setLensButtonTint(tint);
        mLocationBarLayout.setInstallButtonTint(tint);
        mLocationBarLayout.setZoomButtonTint(tint);
        mLocationBarLayout.setBackButtonTint(tint);
    }

    /**
     * Updates the color of the hint text in the search box.
     *
     * @param useDefaultUrlBarHintTextColor Whether to use the default color for the search text in
     *     the search box. If not we will use specific color for NTP's un-focus state.
     */
    public void updateUrlBarHintTextColor(boolean useDefaultUrlBarHintTextColor) {
        if (mUrlCoordinator == null) return;
        if (useDefaultUrlBarHintTextColor) {
            mUrlCoordinator.setUrlBarHintTextColorForDefault(mBrandedColorScheme);
        } else {
            mUrlCoordinator.setUrlBarHintTextColorForNtp();
        }
    }

    /**
     * Updates the value for the end margin of the url action container in the search box.
     *
     * @param useDefaultUrlActionContainerEndMargin Whether to use the default end margin for the
     *     url action container in the search box. If not we will use the specific end margin value
     *     for NTP's un-focus state.
     */
    public void updateUrlActionContainerEndMargin(boolean useDefaultUrlActionContainerEndMargin) {
        mLocationBarLayout.updateUrlActionContainerEndMargin(useDefaultUrlActionContainerEndMargin);
    }

    /**
     * Updates the location bar button background.
     *
     * @param backgroundResId The button background resource.
     */
    public void updateButtonBackground(@DrawableRes int backgroundResId) {
        mLocationBarLayout.setDeleteButtonBackground(backgroundResId);
    }

    public void maybeShowDefaultBrowserPromo() {
        DefaultBrowserPromoUtils.getInstance()
                .maybeShowDefaultBrowserPromoMessages(
                        mContext, mWindowAndroid, assertNonNull(mProfileSupplier.get()));
    }

    /* package */ void updateActivationChipCompact() {
        if (!OmniboxCapabilities.isDesktopPlatform()) return;
        boolean shouldBeCompact =
                mLocationBarLayout.isTooNarrowForExpandedActivationChip()
                        || mLocationBarLayout.isUrlBarTextOverflowing()
                        || mIsTextWrapping;
        if (shouldBeCompact == mLocationBarLayout.isActivationChipCompact()) return;
        mLocationBarLayout.setActivationChipCompact(shouldBeCompact);
        updateAiModeButtonIcons(computeAiModeButtonState());
    }

    private void onTextWrappingChanged(boolean isTextWrapping) {
        if (mIsTextWrapping == isTextWrapping) return;
        mIsTextWrapping = isTextWrapping;
        if (isTextWrapping && mSelectionController.getSelectedView() != mUrlBarSelectableView) {
            mSelectionController.reset();
        }
        updateActivationChipCompact();
    }

    /* package */ ToolbarWidthConsumer getBookmarkButtonToolbarWidthConsumer() {
        return mBookmarkButtonToolbarWidthConsumer;
    }

    /* package */ ToolbarWidthConsumer getInstallButtonToolbarWidthConsumer() {
        return mInstallButtonToolbarWidthConsumer;
    }

    /* package */ ToolbarWidthConsumer getMicButtonToolbarWidthConsumer() {
        return mMicButtonToolbarWidthConsumer;
    }

    /* package */ ToolbarWidthConsumer getLensButtonToolbarWidthConsumer() {
        return mLensButtonToolbarWidthConsumer;
    }

    /* package */ ToolbarWidthConsumer getZoomButtonToolbarWidthConsumer() {
        return mZoomButtonToolbarWidthConsumer;
    }

    /* package */ @Nullable ToolbarWidthConsumer getOmniboxChipCollapsedToolbarWidthConsumer() {
        return mOmniboxChipManager != null
                ? mOmniboxChipManager.getCollapsedToolbarWidthConsumer()
                : null;
    }

    /* package */ @Nullable ToolbarWidthConsumer getOmniboxChipExpandedToolbarWidthConsumer() {
        return mOmniboxChipManager != null
                ? mOmniboxChipManager.getExpandedToolbarWidthConsumer()
                : null;
    }

    private static class ButtonToolbarWidthConsumer implements ToolbarWidthConsumer {
        protected final int mButtonWidth;
        protected final Supplier<Boolean> mShouldShowButton;
        protected final Callback<Boolean> mUpdateButtonVisibility;
        private final boolean mIsTablet;
        private boolean mHasSpaceToShow;

        ButtonToolbarWidthConsumer(
                Context context,
                boolean isTablet,
                Supplier<Boolean> shouldShowButton,
                Callback<Boolean> updateButtonVisibility) {
            mShouldShowButton = shouldShowButton;
            mIsTablet = isTablet;
            mUpdateButtonVisibility = updateButtonVisibility;
            mButtonWidth =
                    context.getResources()
                            .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        }

        @Override
        public boolean hasSpaceToShow() {
            if (!mIsTablet) {
                return true;
            }
            return mHasSpaceToShow;
        }

        @Override
        public boolean isVisible() {
            return hasSpaceToShow() && mShouldShowButton.get();
        }

        @Override
        public int updateVisibility(int availableWidth) {
            mHasSpaceToShow = availableWidth >= mButtonWidth;
            if (mShouldShowButton.get() && mHasSpaceToShow) {
                mUpdateButtonVisibility.onResult(true);
                return mButtonWidth;
            }
            mUpdateButtonVisibility.onResult(false);
            return 0;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    /**
     * Set the visibility of the URL action buttons as a whole.
     *
     * <p>Visibility of each button is guarded by two states: visibility of a specific button and
     * visibility of the entire group, ensuring that only requested buttons are shown/hidden when
     * the value passed to this method is toggled.
     */
    void setUrlActionContainerVisibility(boolean shouldShow) {
        mLocationBarLayout.setUrlActionContainerVisibility(shouldShow);
    }

    @VisibleForTesting
    /* package */ void setAttachmentModelList(
            @Nullable FuseboxAttachmentModelList fuseboxAttachmentModelList) {
        if (mFuseboxAttachmentModelList != null) {
            mFuseboxAttachmentModelList.removeAttachmentChangeListener(this);
        }
        mFuseboxAttachmentModelList = fuseboxAttachmentModelList;
        if (mFuseboxAttachmentModelList != null) {
            mFuseboxAttachmentModelList.addAttachmentChangeListener(this);
        }
    }

    /**
     * Caches the AI Mode entry point configuration resolved by native and refreshes everything
     * gated on it. A null {@code config} means the entry point may not be shown, so this both shows
     * and hides the activation chip as the default search engine or eligibility changes.
     */
    private void onAiModeButtonUiConfigChanged(@Nullable AiModeButtonUiConfig config) {
        mIsFuseboxEligible =
                assumeNonNull(mSearchEngineService).isDefaultSearchEngineGoogle()
                        && ComposeboxQueryControllerBridge.isFuseboxEligibleForProfile(
                                assumeNonNull(mProfileSupplier.get()));
        mAiModeButtonUiConfig = config;
        mLocationBarLayout.getActivationChip().setText(config != null ? config.text : "");
        updateActivationChip();
        updateAlwaysShowAiModeCallback();
    }

    /** Caches the AI Mode button's icon whenever the search engine supplies a new one. */
    private void onAiModeButtonIconChanged(StatusIconResource icon) {
        mAiModeButtonIcon = icon.getDrawable(mContext);
        mTintAiModeButtonIcon = icon.getIconRes() != 0;
        updateAiModeButtonIcons(computeAiModeButtonState());
    }

    private static boolean isSendState(@AiModeButtonState int state) {
        return state == AiModeButtonState.VISIBLE_ACTIVE_SEND
                || state == AiModeButtonState.VISIBLE_INACTIVE_SEND;
    }

    private void updateAiModeButtonIcons(@AiModeButtonState int state) {
        if (mAiModeButtonIcon == null) return;
        boolean isCompact = mLocationBarLayout.isActivationChipCompact();
        if (isSendState(state)) {
            Drawable sendIcon =
                    mResourceProvider.getDrawable(R.drawable.ic_arrow_forward_accent1_24dp);
            mLocationBarLayout.setAiModeButtonStartIcon(
                    isCompact ? sendIcon.mutate() : null, /* tintWithTextColor= */ true);
            mLocationBarLayout.setAiModeButtonEndIcon(isCompact ? null : sendIcon);
        } else if (state == AiModeButtonState.VISIBLE_ACTIVE
                && !isCompact
                && OmniboxFeatures.isStatefulAiModeButtonExitIconEnabled()) {
            mLocationBarLayout.setAiModeButtonStartIcon(null, /* tintWithTextColor= */ false);
            mLocationBarLayout.setAiModeButtonEndIcon(
                    mResourceProvider.getDrawable(R.drawable.material_ic_close_24dp));
        } else {
            mLocationBarLayout.setAiModeButtonStartIcon(mAiModeButtonIcon, mTintAiModeButtonIcon);
            mLocationBarLayout.setAiModeButtonEndIcon(null);
        }
    }

    /* package */ void updateActivationChip() {
        @AiModeButtonState int state = computeAiModeButtonState();
        mLocationBarLayout.setAiModeButtonState(state);
        updateAiModeButtonIcons(state);
        updateAiModeButtonLabels(state);
        mActivationChipVisibilitySupplier.set(state != AiModeButtonState.HIDDEN);
        updateUrlBarAccessibilityOrder(state != AiModeButtonState.HIDDEN);
        updateActivationChipCompact();
        // The navigate button is hidden while the AI Mode button is in a send state.
        updateNavigateButtonVisibility();
    }

    /**
     * Derives how the AI Mode button should be presented from where the current query will be
     * fulfilled and whether there is content to submit. Without {@link
     * OmniboxFeatures#isStatefulAiModeButtonEnabled()}, the button is hidden during AI Mode
     * fulfillment. During SRP fulfillment it stays unpressed, and shows the send arrow when {@link
     * #canSubmitToAiModeFromSrp()}.
     */
    /* package */ @AiModeButtonState
    int computeAiModeButtonState() {
        if (!isAiModeButtonEligible()) return AiModeButtonState.HIDDEN;

        if (mCurrentSession.getFulfillmentModeSupplier().get() == FulfillmentMode.AIM) {
            if (!OmniboxFeatures.isStatefulAiModeButtonEnabled()) {
                return AiModeButtonState.HIDDEN;
            }
            return hasTextOrAttachments()
                    ? AiModeButtonState.VISIBLE_ACTIVE_SEND
                    : AiModeButtonState.VISIBLE_ACTIVE;
        }
        // Queries fulfilled on the SRP keep the button unpressed, even for implicit AI Mode or
        // SRP-routed tools. Like desktop, it shows the send arrow once there is content to submit.
        @AutocompleteRequestType int requestType = mCurrentInput.getRequestType();
        if (requestType == AutocompleteRequestType.SEARCH
                || ToolModeUtils.isAimRequest(requestType)) {
            return canSubmitToAiModeFromSrp()
                    ? AiModeButtonState.VISIBLE_INACTIVE_SEND
                    : AiModeButtonState.VISIBLE_INACTIVE;
        }
        return AiModeButtonState.HIDDEN;
    }

    /** Returns whether the AI Mode button may be shown at all, regardless of the request type. */
    @EnsuresNonNullIf({"mCurrentInput", "mCurrentSession"})
    private boolean isAiModeButtonEligible() {
        if (!(mIsFuseboxEligible || mAiModeButtonUiConfig != null)
                || mCurrentInput == null
                || mCurrentSession == null
                || !mWindowHasFocusSupplier.get()
                || mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                        != FuseboxLayoutMode.SUGGESTIONS_POPOVER
                || mCurrentInput.getSiteSearchData() != null
                || (mCurrentInput.getPreviewMatchUrl() != null
                        && !mCurrentInput.isInZeroPrefixContext())
                || mCurrentInput.getDisplayState() == DisplayState.DRAFTING_NO_FOCUS) {
            return false;
        }
        boolean isOneStepAimAccessEnabled = ChromeFeatureList.sOneStepAimAccess.isEnabled();
        if (!PageClassificationUtils.isFuseboxSupportedPageClassification(
                mCurrentInput.getRawPageClassification(), isOneStepAimAccessEnabled)) {
            return false;
        }
        Profile profile = mProfileSupplier.get();
        return profile == null
                || profile.getNativeBrowserContextPointer() == 0
                || UserPrefs.get(profile).getBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON);
    }

    private boolean hasTextOrAttachments() {
        return !TextUtils.isEmpty(mUrlCoordinator.getTextWithAutocomplete())
                || mFuseboxCoordinator.getHasAttachmentsSupplier().get();
    }

    /**
     * Returns whether the unpressed AI Mode button submits the SRP-fulfilled query to AI Mode, like
     * desktop. This needs Google's Fusebox with dynamic fulfillment, and text the user entered or
     * attachments. The unchanged page URL does not count, and third party engines keep navigating
     * to their own AI Mode destination.
     */
    @RequiresNonNull("mCurrentInput")
    private boolean canSubmitToAiModeFromSrp() {
        if (!mIsFuseboxEligible || !OmniboxFeatures.isDynamicAimFulfillmentEnabled()) {
            return false;
        }
        boolean hasEnteredText =
                mCurrentInput.userInputDiffersFromInitial()
                        && !TextUtils.isEmpty(mCurrentInput.getUserText());
        return hasEnteredText || mFuseboxCoordinator.getHasAttachmentsSupplier().get();
    }

    /**
     * Updates the AI Mode button's accessibility label and tooltip to describe its click action.
     */
    private void updateAiModeButtonLabels(@AiModeButtonState int state) {
        @Nullable String label;
        @Nullable String tooltip;
        switch (state) {
            case AiModeButtonState.VISIBLE_ACTIVE_SEND -> {
                label = mResourceProvider.getString(R.string.ntp_compose_send_a11y_label);
                tooltip = label;
            }
            case AiModeButtonState.VISIBLE_ACTIVE -> {
                label = mResourceProvider.getString(R.string.ntp_compose_exit_a11y_label);
                tooltip = label;
            }
            // Like desktop, the unpressed send state keeps the enter AI Mode label.
            default -> {
                label = mAiModeButtonUiConfig != null ? mAiModeButtonUiConfig.a11yLabel : null;
                tooltip = mAiModeButtonUiConfig != null ? mAiModeButtonUiConfig.tooltip : null;
            }
        }
        ChipView activationChip = mLocationBarLayout.getActivationChip();
        activationChip.setContentDescription(label);
        activationChip.setTooltipText(tooltip);
    }

    /* package */ void onActivationChipSelectionChanged(boolean selected) {
        boolean previewsAiMode =
                selected && mCurrentInput != null && mCurrentInput.isConventionalRequestType();
        if (previewsAiMode) {
            if (displayStateEquals(DisplayState.SUGGESTIONS)
                    && isUrlBarTextUnchanged()
                    && !TextUtils.isEmpty(mUrlCoordinator.getTextWithoutAutocomplete())) {
                clearEditingAndUserText();
            }
        }
    }

    /**
     * Navigates to the AI Mode destination declared by the current search engine, if it declares
     * one. Only third party engines do: Google's AI Mode is fulfilled in product by the paths
     * below, so its config carries no navigation URLs.
     *
     * @return whether the click was consumed by navigating.
     */
    private boolean maybeLoadAiModeNavigationUrl() {
        if (mAiModeButtonUiConfig == null) return false;

        String userText =
                (mCurrentInput != null && !isUrlBarTextUnchanged())
                        ? mCurrentInput.getUserText()
                        : null;

        GURL destination = null;
        if (!TextUtils.isEmpty(userText)
                && !TextUtils.isEmpty(mAiModeButtonUiConfig.navigationUrl)) {
            TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
            if (templateUrlService != null) {
                destination =
                        templateUrlService.expandUrlTemplate(
                                mAiModeButtonUiConfig.navigationUrl, userText);
            }
        }

        if (destination == null || !destination.isValid()) {
            destination = mAiModeButtonUiConfig.navigationUrlEmpty;
        }

        if (GURL.isEmptyOrInvalid(destination)) return false;

        loadUrl(
                new OmniboxLoadUrlParams.Builder(
                                destination.getSpec(), PageTransition.FROM_ADDRESS_BAR)
                        .setNavigationInitiator(ChromeNavigationInitiator.OMNIBOX_AI_MODE)
                        .build());
        return true;
    }

    void onActivationChipClicked(boolean viaKeyboard) {
        if (mCurrentInput == null) return;

        switch (computeAiModeButtonState()) {
            case AiModeButtonState.VISIBLE_INACTIVE -> enterAiMode(viaKeyboard);
            case AiModeButtonState.VISIBLE_INACTIVE_SEND -> {
                activateExplicitAiMode(viaKeyboard);
                mSelectionController.reset();
                mUrlCoordinator.dispatchGoEvent();
            }
            // Unlike the delete button, exits even with a custom tool active, matching desktop.
            case AiModeButtonState.VISIBLE_ACTIVE -> exitAiMode();
            case AiModeButtonState.VISIBLE_ACTIVE_SEND -> {
                mSelectionController.reset();
                mUrlCoordinator.dispatchGoEvent();
            }
        }
    }

    /**
     * Records the AI Mode entrypoint metrics, switches the session to explicit AI Mode, and routes
     * the request to AI Mode.
     */
    @RequiresNonNull("mCurrentInput")
    private void activateExplicitAiMode(boolean viaKeyboard) {
        boolean userTextPresent =
                !isUrlBarTextUnchanged()
                        && (!TextUtils.isEmpty(mCurrentInput.getUserText())
                                || !TextUtils.isEmpty(
                                        mUrlCoordinator.getTextWithoutAutocomplete()));
        boolean isGoogle =
                mSearchEngineService == null || mSearchEngineService.isDefaultSearchEngineGoogle();
        OmniboxMetrics.recordAimEntrypointActivatedUserTextPresent(isGoogle, userTextPresent);
        OmniboxMetrics.recordAimEntrypointActivatedViaKeyboard(isGoogle, viaKeyboard);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        if (session != null) {
            session.enterExplicitAimMode();
        }
        // Like desktop, keep an active tool (e.g. an SRP-routed one) and only route it to AI Mode.
        if (!ToolModeUtils.isAimRequest(mCurrentInput.getRequestType())) {
            mCurrentInput.setRequestType(AutocompleteRequestType.AI_MODE);
        }
        FuseboxMetrics.notifyAiModeActivated(AiModeActivationSource.DEDICATED_BUTTON);
    }

    @RequiresNonNull("mCurrentInput")
    private void enterAiMode(boolean viaKeyboard) {
        activateExplicitAiMode(viaKeyboard);

        if (maybeLoadAiModeNavigationUrl()) return;

        if (!mIsFuseboxEligible
                && (isUrlBarTextUnchanged()
                        || TextUtils.isEmpty(mUrlCoordinator.getTextWithoutAutocomplete()))) {
            @Nullable TemplateUrlService templateUrlService = mTemplateUrlServiceSupplier.get();
            if (templateUrlService == null || templateUrlService.getComposeplateUrl() == null) {
                return;
            }
            OmniboxLoadUrlParams params =
                    new OmniboxLoadUrlParams.Builder(
                                    templateUrlService.getComposeplateUrl().getSpec(),
                                    PageTransition.FROM_ADDRESS_BAR)
                            .setNavigationInitiator(ChromeNavigationInitiator.OMNIBOX_AI_MODE)
                            .build();
            loadUrl(params);
            return;
        }

        if (isUrlBarTextUnchanged()) {
            clearEditingAndUserText();
        } else if (!TextUtils.isEmpty(mUrlCoordinator.getTextWithoutAutocomplete())) {
            // TODO(https://crbug.com/520528598): Call commit on the AutocompleteInput and then
            // reimplement this runnable to navigate via the current input state, instead of reading
            // from the views.
            if (mAutocompleteCoordinator != null) {
                mAutocompleteCoordinator.loadTypedOmniboxText(
                        TimeUtils.uptimeMillis(), NavigationTarget.CURRENT_TAB);
            }
            return;
        }

        mCurrentInput.setAutocompleteState(AutocompleteState.ENABLED);
    }

    private boolean isUrlBarTextUnchanged() {
        if (mCurrentInput == null || mUrlCoordinator == null) return false;
        String currentUrlBarText = mUrlCoordinator.getTextWithoutAutocomplete();
        String initialUserText = mCurrentInput.getInitialUserText();
        return TextUtils.equals(currentUrlBarText, initialUserText);
    }

    private void clearEditingAndUserText() {
        if (mCurrentInput == null || mUrlCoordinator == null) return;
        mUrlCoordinator.setUrlBarData(
                UrlBarData.forNonUrlText(""), ScrollType.NO_SCROLL, TextSelection.SELECT_END);
        mCurrentInput.setUserText("");
    }

    /* package */ void setVoiceRecognitionHandlerForTesting(
            VoiceRecognitionHandler voiceRecognitionHandler) {
        if (mVoiceRecognitionHandler != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mVoiceRecognitionHandler.destroy());
        }
        mVoiceRecognitionHandler = voiceRecognitionHandler;
    }

    /* package */ void setLensControllerForTesting(LensController lensController) {
        mLensController = lensController;
    }

    /* package */ void resetLastCachedIsLensOnOmniboxEnabledForTesting() {
        mIsLensOnOmniboxEnabled = null;
    }

    /* package */ void setIsUrlBarFocusedWithoutAnimationsForTesting(
            boolean isUrlBarFocusedWithoutAnimations) {
        mUrlFocusedWithoutAnimations = isUrlBarFocusedWithoutAnimations;
    }

    /* package */ void setAddToHomescreenCoordinatorForTesting(
            AddToHomescreenCoordinator addToHomescreenCoordinator) {
        mAddToHomescreenCoordinatorForTesting = addToHomescreenCoordinator;
    }

    /* package */ void setShouldShowMicButtonWhenUnfocusedForTesting(boolean shouldShow) {
        assert mIsTablet;
        mShouldShowMicButtonWhenUnfocused = shouldShow;
    }

    /* package */ void updateZoomButtonVisibilityForTesting() {
        updateZoomButtonVisibility(/* notifyEmbedder= */ true);
    }

    /* package */ ToolbarWidthConsumer getBookmarkButtonToolbarWidthConsumerForTesting() {
        return mBookmarkButtonToolbarWidthConsumer;
    }

    /* package */ LocationBarSelectionController getSelectionControllerForTesting() {
        return mSelectionController;
    }

    @Override
    public @Nullable AutocompleteInput getAutocompleteInputForTesting() {
        return mCurrentInput;
    }
}
