// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.app.Activity;
import android.content.Context;
import android.os.Build;
import android.os.Handler;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.View;

import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedObserver;
import org.chromium.chrome.browser.omnibox.DeferredIMEWindowInsetApplicationCallback;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.LocationBarEmbedderUiOverrides;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics;
import org.chromium.chrome.browser.omnibox.OmniboxUrlUtils;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.UrlBarEditingTextStateProvider;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList.FuseboxAttachmentChangeListener;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController.OnSuggestionsReceivedListener;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.NavigationTarget;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.OmniboxSuggestionsVisualStateObserver;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteDelegate.AutocompleteLoadCallback;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties.RoundSides;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionFactory;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxContextualSearchFulfillmentAction;
import org.chromium.chrome.browser.omnibox.suggestions.basic.BasicSuggestionProcessor.BookmarkState;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionIntentHandler;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.Tab.LoadUrlResult;
import org.chromium.chrome.browser.ui.extensions.ExtensionUi;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.RefineActionUsage;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.AutocompleteResult;
import org.chromium.components.omnibox.AutocompleteStopReason;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.PageClassificationUtils;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.omnibox.action.OmniboxActionId;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;

import java.util.List;
import java.util.function.Supplier;

/**
 * Mediator for the autocomplete component.
 *
 * <p>The Mediator is responsible for observing the {@link FuseboxSessionState} and providing
 * suggestions to the omnibox. It receives the {@link AutocompleteController} from the {@link
 * FuseboxSessionState} and handles all interactions with it.
 *
 * <p>The lifecycle of this component is tied to an omnibox input session, which begins with {@link
 * #beginInput(FuseboxSessionState)} and ends with {@link #endInput()}. When an input session is
 * active, this Mediator will listen for text changes and forward them to the {@link
 * AutocompleteController} to retrieve suggestions. The suggestions are then processed and passed to
 * the {@link AutocompleteCoordinator} to be displayed to the user.
 *
 * <p>This component's design is simplified by the guarantees provided by {@link
 * FuseboxSessionState}. It is guaranteed to have a valid {@link Profile} and {@link
 * AutocompleteController} whenever an input session is active, removing the need to handle
 * pre-native or pre-profile edge cases.
 */
@NullMarked
class AutocompleteMediator
        implements OnSuggestionsReceivedListener,
                OmniboxSuggestionsDropdown.GestureObserver,
                OmniboxSuggestionsDropdownScrollListener,
                TopResumedActivityChangedObserver,
                FuseboxAttachmentChangeListener,
                SuggestionHost,
                SideUiObserver {

    // Delay triggering the omnibox results upon key press to allow the location bar to repaint
    // with the new characters. Only used when OmniboxFeatures.isPostFrameAutocompleteStartEnabled()
    // is false; otherwise the request is scheduled right after the next frame instead.
    private static final long OMNIBOX_SUGGESTION_START_DELAY_MS = 30;

    @VisibleForTesting
    static final String KEYWORD_SPACE_TRIGGERING_ENABLED_PREF =
            "omnibox.keyword_space_triggering_enabled";

    private final Context mContext;
    private final OmniboxResourceProvider mResourceProvider;
    private final AutocompleteDelegate mDelegate;
    private final UrlBarEditingTextStateProvider mUrlBarEditingTextProvider;
    private final PropertyModel mListPropertyModel;
    private final ModelList mSuggestionModels;
    private final Handler mHandler;
    private final LocationBarDataProvider mDataProvider;
    private final Supplier<@Nullable ModalDialogManager> mModalDialogManagerSupplier;
    private final DropdownItemViewInfoListBuilder mDropdownViewInfoListBuilder;
    private final DropdownItemViewInfoListManager mDropdownViewInfoListManager;
    private final Callback<String> mBringTabGroupToFrontCallback;
    private final OmniboxActionDelegateImpl mOmniboxActionDelegate;
    private final ActivityLifecycleDispatcher mLifecycleDispatcher;
    private final SuggestionsListAnimation mAnimationDriver;
    private final WindowAndroid mWindowAndroid;
    private final DeferredIMEWindowInsetApplicationCallback
            mDeferredIMEWindowInsetApplicationCallback;
    private final OmniboxSuggestionsDropdownEmbedder mEmbedder;
    private @Nullable AutocompleteInput mAutocompleteInput;
    private @Nullable FuseboxSessionState mSessionState;
    private int mAdjustGurlGeneration;
    private @Nullable FuseboxAttachmentModelList mFuseboxAttachmentModelList;
    private final LocationBarEmbedderUiOverrides mUiOverrides;
    private final SettableNonNullObservableSupplier<Integer> mRoundSidesSupplier =
            ObservableSuppliers.createNonNull(RoundSides.TOP_AND_BOTTOM);
    private final Callback<@ControlsPosition Integer> mToolbarPositionChangedCallback =
            _ -> onToolbarPositionChanged();
    private final Callback<@AutocompleteRequestType Integer> mOnAutocompleteRequestTypeChanged =
            this::onAutocompleteRequestTypeChanged;
    private final Callback<@Nullable SiteSearchData> mOnSiteSearchDataChanged =
            this::onSiteSearchDataChanged;
    private final Callback<Integer> mOnFuseboxStateChanged = this::onFuseboxStateChanged;
    private final Callback<String> mOnUserTextChanged = text -> onInputChanged();
    private final Callback<Boolean> mOnShouldAutocompleteChanged = state -> onInputChanged();
    private final Callback<@AutocompleteState Integer> mOnAutocompleteStateChanged =
            this::onAutocompleteStateChanged;
    private @AutocompleteState int mLastAutocompleteState = AutocompleteState.DISABLED;
    private final NonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier;
    private final Callback<Boolean> mOnUrlTextWrappingChanged = _ -> onUrlTextWrappingChanged();

    private @Nullable AutocompleteController mAutocomplete;
    private @Nullable AutocompleteResult mAutocompleteResult;
    private @Nullable Runnable mCurrentAutocompleteRequest;
    // Posts mCurrentAutocompleteRequest once the frame containing the new text has been produced.
    // Only queued while a request is pending; cancelAutocompleteRequests() removes it before
    // clearing the request, so the null check is defensive.
    private final Choreographer.FrameCallback mPostAutocompleteRequestAfterFrame =
            new Choreographer.FrameCallback() {
                @Override
                public void doFrame(long frameTimeNanos) {
                    if (mCurrentAutocompleteRequest != null) {
                        mHandler.post(mCurrentAutocompleteRequest);
                    }
                }
            };
    private @Nullable PropertyModel mDeleteDialogModel;

    // When set, specifies the system time of the most recent suggestion list request.
    private @Nullable Long mLastSuggestionRequestTime;
    // When set, specifies the time when the suggestion list was shown the first time.
    // Suggestions are refreshed several times per keystroke.
    private @Nullable Long mFirstSuggestionListModelCreatedTime;

    private @Nullable Boolean mOmniboxInZeroPrefixState;

    // The timestamp (using SystemClock.elapsedRealtime()) at the point when the user started
    // modifying the omnibox with new input.
    private long mNewOmniboxEditSessionTimestamp = -1;
    // Set at the end of the Omnibox interaction to indicate whether the user selected an item
    // from the list (true) or left the Omnibox and suggestions list with no action taken (false).
    private boolean mOmniboxFocusResultedInNavigation;

    /**
     * The text shown in the URL bar (user text + inline autocomplete) after the most recent set of
     * omnibox suggestions was received. When the user presses enter in the omnibox, this value is
     * compared to the URL bar text to determine whether the first suggestion is still valid.
     */
    private @Nullable String mUrlTextAfterSuggestionsReceived;

    private boolean mShouldPreventOmniboxAutocomplete;
    private long mLastActionUpTimestamp;
    private boolean mIgnoreOmniboxItemSelection = true;
    private boolean mActivityWindowFocused;

    // Forwards navigation-likely signals to native for prefetch, and owns the per-session prefetch
    // state.
    private final NavigationPrefetcher mNavigationPrefetcher = new NavigationPrefetcher();

    // Observer watching for changes to the visual state of the omnibox suggestions.
    private @Nullable OmniboxSuggestionsVisualStateObserver mOmniboxSuggestionsVisualStateObserver;
    private final FuseboxCoordinator mFuseboxCoordinator;
    private @Nullable SideUiStateProvider mSideUiStateProvider;
    private final Callback<@Nullable SideUiStateProvider> mSideUiStateProviderObserver =
            this::setSideUiStateProvider;
    private int mLeftSideUiMarginPx = -1;

    AutocompleteMediator(
            Context context,
            OmniboxResourceProvider resourceProvider,
            AutocompleteDelegate delegate,
            UrlBarEditingTextStateProvider textProvider,
            PropertyModel listPropertyModel,
            Handler handler,
            Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable Tab> activityTabSupplier,
            @Nullable Supplier<ShareDelegate> shareDelegateSupplier,
            LocationBarDataProvider locationBarDataProvider,
            Callback<String> bringTabGroupToFrontCallback,
            BookmarkState bookmarkState,
            OmniboxActionDelegateImpl omniboxActionDelegate,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            OmniboxSuggestionsDropdownEmbedder embedder,
            WindowAndroid windowAndroid,
            DeferredIMEWindowInsetApplicationCallback deferredIMEWindowInsetApplicationCallback,
            FuseboxCoordinator fuseboxCoordinator,
            LocationBarEmbedderUiOverrides uiOverrides,
            NonNullObservableSupplier<Boolean> urlTextWrappingSupplier) {
        mContext = context;
        mResourceProvider = resourceProvider;
        mDelegate = delegate;
        mUrlBarEditingTextProvider = textProvider;
        mListPropertyModel = listPropertyModel;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mHandler = handler;
        mDataProvider = locationBarDataProvider;
        mBringTabGroupToFrontCallback = bringTabGroupToFrontCallback;
        mFuseboxCoordinator = fuseboxCoordinator;
        mSuggestionModels = mListPropertyModel.get(SuggestionListProperties.SUGGESTION_MODELS);
        mOmniboxActionDelegate = omniboxActionDelegate;
        mOmniboxActionDelegate.setOnKeywordModeEnteredCb(this::onKeywordModeEntered);
        mWindowAndroid = windowAndroid;
        mEmbedder = embedder;
        mDropdownViewInfoListBuilder =
                new DropdownItemViewInfoListBuilder(
                        activityTabSupplier,
                        bookmarkState,
                        locationBarDataProvider.getToolbarPositionSupplier(),
                        mResourceProvider);
        mDropdownViewInfoListBuilder.setShareDelegateSupplier(shareDelegateSupplier);
        mDropdownViewInfoListManager =
                new DropdownItemViewInfoListManager(
                        mSuggestionModels, mContext, mRoundSidesSupplier);
        mLifecycleDispatcher = lifecycleDispatcher;
        mLifecycleDispatcher.register(this);
        Activity activity = windowAndroid.getActivity().get();
        mActivityWindowFocused =
                hasUnreliableTopResumedSignal() || (activity != null && activity.hasWindowFocus());
        mDeferredIMEWindowInsetApplicationCallback = deferredIMEWindowInsetApplicationCallback;
        mUiOverrides = uiOverrides;
        mUiOverrides
                .getSideUiStateProviderSupplier()
                .addSyncObserverAndCallIfNonNull(mSideUiStateProviderObserver);

        OmniboxActionFactory.preloadDialerAvailability();

        mAnimationDriver = initializeAnimationDriver();

        mFuseboxCoordinator
                .getFuseboxStateSupplier()
                .addSyncObserverAndCallIfNonNull(mOnFuseboxStateChanged);

        mDataProvider
                .getToolbarPositionSupplier()
                .addSyncObserverAndCallIfNonNull(mToolbarPositionChangedCallback);

        mUrlTextWrappingSupplier = urlTextWrappingSupplier;
        mUrlTextWrappingSupplier.addSyncObserver(mOnUrlTextWrappingChanged);
    }

    /**
     * Sets the observer watching the state of the omnibox suggestions. This observer will be
     * notifying of visual changes to the omnibox suggestions view, such as visibility or background
     * color changes.
     */
    void setOmniboxSuggestionsVisualStateObserver(
            @Nullable OmniboxSuggestionsVisualStateObserver omniboxSuggestionsVisualStateObserver) {
        mOmniboxSuggestionsVisualStateObserver = omniboxSuggestionsVisualStateObserver;
    }

    /** Initialize the Mediator with default set of suggestion processors. */
    void initDefaultProcessors() {
        mDropdownViewInfoListBuilder.initDefaultProcessors(
                mContext, this, mUrlBarEditingTextProvider, mOmniboxActionDelegate);
    }

    /**
     * @return DropdownItemViewInfoListBuilder instance used to convert OmniboxSuggestions to list
     *     of ViewInfos.
     */
    DropdownItemViewInfoListBuilder getDropdownItemViewInfoListBuilderForTest() {
        return mDropdownViewInfoListBuilder;
    }

    /**
     * Returns the URL bar text (including inline autocompletion) at the time the most recent
     * suggestions were received, or null if none have been received in this session. This is the
     * text that {@link #loadTypedOmniboxText} compares against to decide whether the current
     * suggestions apply to what the user typed.
     */
    @Nullable String getUrlTextAfterSuggestionsReceivedForTesting() {
        return mUrlTextAfterSuggestionsReceived;
    }

    public void destroy() {
        stopAutocomplete(AutocompleteStopReason.INTERACTION);
        endInput();
        mUrlTextWrappingSupplier.removeObserver(mOnUrlTextWrappingChanged);
        mDataProvider.getToolbarPositionSupplier().removeObserver(mToolbarPositionChangedCallback);

        mFuseboxCoordinator.getFuseboxStateSupplier().removeObserver(mOnFuseboxStateChanged);
        mUiOverrides.getSideUiStateProviderSupplier().removeObserver(mSideUiStateProviderObserver);
        setSideUiStateProvider(null);
        mHandler.removeCallbacksAndMessages(null);
        mDropdownViewInfoListBuilder.destroy();
        mDropdownViewInfoListManager.destroy();
        mLifecycleDispatcher.unregister(this);
    }

    /**
     * @return The ModelList for currently shown suggestions.
     */
    ModelList getSuggestionModelListForTest() {
        return mSuggestionModels;
    }

    /**
     * Check if the suggestion is created from clipboard.
     *
     * @param suggestion The AutocompleteMatch to check.
     * @return Whether or not the suggestion is from clipboard.
     */
    private boolean isSuggestionFromClipboard(AutocompleteMatch suggestion) {
        return (suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_URL
                || suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_TEXT
                || suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_IMAGE);
    }

    /**
     * Check if the suggestion is a link created from clipboard. It can be either a suggested
     * clipboard URL, or pasting an URL into the omnibox.
     *
     * @param suggestion The AutocompleteMatch to check.
     * @return Whether or not the suggestion is a link from clipboard.
     */
    private boolean isSuggestionLinkFromClipboard(AutocompleteMatch suggestion) {
        return (suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_URL
                || (suggestion.getType() == OmniboxSuggestionType.URL_WHAT_YOU_TYPED
                        && mUrlBarEditingTextProvider.wasLastEditPaste()));
    }

    /**
     * @return The number of current autocomplete suggestions.
     */
    public int getSuggestionCount() {
        return mAutocompleteResult != null ? mAutocompleteResult.getSuggestionsList().size() : 0;
    }

    /**
     * @return Whether the mediator has an AutocompleteController.
     */
    public boolean hasAutocompleteController() {
        return mAutocomplete != null;
    }

    /**
     * Retrieve the default (first) omnibox suggestion, if available.
     *
     * @return The default suggestion, or {@code null} if unavailable.
     */
    @Nullable AutocompleteMatch getDefaultMatch() {
        if (mAutocompleteResult == null) return null;
        var suggestions = mAutocompleteResult.getSuggestionsList();
        return suggestions.isEmpty() ? null : suggestions.get(0);
    }

    /**
     * Retrieve the omnibox suggestion at the specified index. The index represents the ordering in
     * the underlying model. The index does not represent visibility due to the current scroll
     * position of the list.
     *
     * @param matchIndex The index of the suggestion to fetch.
     * @return The suggestion at the given index, or {@code null} if unavailable or out of bounds.
     */
    @Nullable AutocompleteMatch getSuggestionAtForTest(int matchIndex) {
        if (mAutocompleteResult == null) return null;
        var suggestions = mAutocompleteResult.getSuggestionsList();
        return (matchIndex >= 0 && matchIndex < suggestions.size())
                ? suggestions.get(matchIndex)
                : null;
    }

    /**
     * Sets the layout direction to be used for any new suggestion views.
     *
     * @see View#setLayoutDirection(int)
     */
    void setLayoutDirection(int layoutDirection) {
        mDropdownViewInfoListManager.setLayoutDirection(layoutDirection);
    }

    /**
     * Specifies the visual state to be used by the suggestions.
     *
     * @param brandedColorScheme The {@link BrandedColorScheme}.
     */
    void updateVisualsForState(@BrandedColorScheme int brandedColorScheme) {
        @FuseboxLayoutMode int fuseboxLayoutMode = getFuseboxLayoutMode();
        mListPropertyModel.set(SuggestionListProperties.COLOR_SCHEME, brandedColorScheme);
        mListPropertyModel.set(SuggestionListProperties.FUSEBOX_LAYOUT_MODE, fuseboxLayoutMode);
        mDropdownViewInfoListManager.setBrandedColorScheme(brandedColorScheme);
        mDropdownViewInfoListManager.setFuseboxLayoutMode(fuseboxLayoutMode);
        if (mOmniboxSuggestionsVisualStateObserver != null) {
            mOmniboxSuggestionsVisualStateObserver.onOmniboxSuggestionsBackgroundColorChanged(
                    mResourceProvider.getSuggestionsDropdownBackgroundColor());
        }
    }

    /** Kicks off a zero-suggest request. */
    void startZeroSuggest() {
        if (!isInInputSession()) return;

        // Reset "edited" state in the omnibox if zero suggest is triggered -- new edits
        // now count as a new session.
        mNewOmniboxEditSessionTimestamp = -1;
        startMeasuringSuggestionRequestToUiModelTime();
        mAutocomplete.startZeroSuggest(
                mSessionState.getContextualTasksWebContents(), mAutocompleteInput);
    }

    /** Notify the mediator that a item selection is pending and should be accepted. */
    void allowPendingItemSelection() {
        mIgnoreOmniboxItemSelection = false;
    }

    /** Notify the mediator that an item selection was cancelled or failed. */
    void ignorePendingItemSelection() {
        mIgnoreOmniboxItemSelection = true;
    }

    /**
     * Returns whether the suggestions list selects the first (default) item simultaneously with the
     * URL bar (i.e. uses {@link TraversalMode#WRAPPING}).
     */
    boolean isFirstItemSelectedByDefault() {
        return mListPropertyModel.get(SuggestionListProperties.SELECTION_MODE)
                == TraversalMode.WRAPPING;
    }

    /**
     * Synchronizes omnibox preview state after dropdown selection is reset. When resetting back to
     * the default match (index 0) while the view is detached (e.g. scrolled offscreen), the view's
     * selection callback cannot run synchronously, so focus the default match directly to restore
     * the omnibox editing text and preview match URL.
     *
     * @param selectedIndex The dropdown index selected after reset, or null if parked at sentinel.
     */
    void onSelectionReset(@Nullable Integer selectedIndex) {
        if (selectedIndex != null && selectedIndex == 0 && !mIgnoreOmniboxItemSelection) {
            AutocompleteMatch match = getDefaultMatch();
            if (match != null) {
                onSuggestionFocused(match);
            }
        }
        mIgnoreOmniboxItemSelection = true;
    }

    /** Signals that native initialization has completed. */
    void onNativeInitialized() {
        mDropdownViewInfoListManager.onNativeInitialized();
        mDropdownViewInfoListBuilder.onNativeInitialized();
    }

    /**
     * Starts a new / resumes existing omnibox session.
     *
     * <p>This method initializes the mediator's state for a new omnibox interaction, including
     * setting up the {@link AutocompleteInput}, attaching necessary observers, and triggering the
     * initial zero-prefix suggestion request.
     *
     * @param session The session state for this session. A new session may be applied without going
     *     through the endInput() (valid -> valid). This is the case for tab switching.
     */
    void beginInput(FuseboxSessionState session) {
        boolean alreadyInInput = mSessionState != null;

        // Allow resuming session with no AutocompleteController for cases where suggestions are
        // not wanted (e.g. cobrowse).
        //
        // The contract outlined in FuseboxSessionState file outlines that all the instances of the
        // State object are to be considered `final` between the `beginInput()` and `endInput()`
        // calls. This means we should assume Autocomplete to be completely suppressed if the
        // corresponding Controller instance is unavailable, and expect this to be final.
        if (session.getAutocompleteController() == null) {
            // This is it. The end of the road for Autocomplete. The input session was started, but
            // the caller explicitly disallows suggestions. This is binding until the next call to
            // beginInput().
            endInput();
            return;
        }

        setAutocompleteInput(session.getAutocompleteInput());
        setAutocompleteController(session.getAutocompleteController());
        mSessionState = session;
        setFuseboxAttachmentModelList(mSessionState.getFuseboxAttachmentModelList());
        mNavigationPrefetcher.beginInput();

        boolean shouldArmFocusToImeMetric =
                mAutocompleteInput != null
                        && mAutocompleteInput.getAutocompleteState() == AutocompleteState.ENABLED;
        if (!alreadyInInput) {
            // Propagate the information about omnibox session state change to all the processors
            // first.
            // Processors need this for accounting purposes.
            // The change information should be passed before Processors receive first
            // batch of suggestions, that is:
            // - before any call to startZeroSuggest() (when first suggestions are populated), and
            // - before stopAutocomplete() (when current suggestions are erased).
            mDropdownViewInfoListBuilder.onOmniboxSessionStateChange(true);

            updateModel();

            mDeferredIMEWindowInsetApplicationCallback.attach(
                    mWindowAndroid, shouldArmFocusToImeMetric);

            dismissDeleteDialog(DialogDismissalCause.DISMISSED_BY_NATIVE);

            mOmniboxFocusResultedInNavigation = false;
        } else if (!shouldArmFocusToImeMetric) {
            mDeferredIMEWindowInsetApplicationCallback.cancelFocusToImeAnimationMetric();
        }

        if (mAutocompleteInput == null) return;

        if (mAutocompleteInput.getAutocompleteState() != AutocompleteState.ENABLED) {
            // Ensure we don't show any lingering suggestions if the user jumps between
            // an active input session and NTP on LFF where the omnibox is prefocused but
            // suggestions list are not shown.
            stopAutocomplete(AutocompleteStopReason.CLOBBERED);
        } else {
            // Ask directly for zero-suggestions related to current input, unless the user is
            // currently visiting SearchActivity and the input is populated from the launch intent.
            // In all contexts, the input will most likely be empty, triggering the same response
            // (starting zero suggestions), but if the SearchActivity was launched with a QUERY,
            // then the query might point to a different URL than the reported Page, and the
            // suggestion would take the user to the DSE home page.
            // This is tracked by MobileStartup.LaunchCause / EXTERNAL_SEARCH_ACTION_INTENT
            // metric.
            onInputChanged();
        }
    }

    /**
     * Concludes the current omnibox session.
     *
     * <p>This method records metrics for the completed session, detaches observers, and cleans up
     * the mediator's state.
     */
    void endInput() {
        // Always terminate animation driver in case Cached Suggestions were shown.
        mAnimationDriver.onOmniboxSessionStateChange(false);

        propagateOmniboxSessionStateChange(false);

        // Notify processors that the omnibox session has ended so they can release
        // per-session state.
        mDropdownViewInfoListBuilder.onOmniboxSessionStateChange(false);

        mFuseboxCoordinator.notifyOmniboxSessionEnded(mOmniboxFocusResultedInNavigation);
        mDeferredIMEWindowInsetApplicationCallback.detach();
        stopMeasuringSuggestionRequestToUiModelTime();
        cancelAutocompleteRequests();

        if (isInInputSession()) {
            OmniboxMetrics.recordOmniboxFocusResultedInNavigation(
                    mAutocompleteInput.getRequestType(),
                    mOmniboxFocusResultedInNavigation,
                    hasAttachments());
            OmniboxMetrics.recordRefineActionUsage(mAutocompleteInput.getRefineActionUsage());

            OmniboxMetrics.recordSuggestionsListScrolled(
                    mAutocompleteInput.getPageClassification(),
                    mAutocompleteInput.isSuggestionsListScrolled());
        }

        mNavigationPrefetcher.endInput(/* wasInInputSession= */ isInInputSession());

        mOmniboxInZeroPrefixState = null;
        mNewOmniboxEditSessionTimestamp = -1;

        // Prevent any upcoming omnibox suggestions from showing once a URL is loaded (and as
        // a consequence the omnibox is unfocused).
        clearSuggestions();

        setAutocompleteInput(null);
        setAutocompleteController(null);

        ++mAdjustGurlGeneration;
        mSessionState = null;
        setFuseboxAttachmentModelList(null);
    }

    OmniboxAnimator setupSuggestionsListShowAnimation() {
        OmniboxAnimator omniboxAnimator = mAnimationDriver.getAnimator();

        omniboxAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationStart(Animator animation) {
                        propagateOmniboxSessionStateChange(true);
                        if (!shouldAnimateFuseboxPopover()) {
                            if (mAutocompleteInput == null
                                    || mAutocompleteInput.getAutocompleteState()
                                            != AutocompleteState.STANDBY_NO_FOCUS) {
                                mDelegate.setKeyboardVisibility(true);
                            }
                        }
                    }

                    @Override
                    public void onAnimationCancel(Animator animation) {
                        propagateOmniboxSessionStateChange(true);
                    }
                });

        return omniboxAnimator;
    }

    private void setAutocompleteController(@Nullable AutocompleteController controller) {
        removeAutocompleteObservers();
        mAutocomplete = controller;
        installAutocompleteObservers();
    }

    private void installAutocompleteObservers() {
        if (mAutocomplete == null) return;
        // Hub and Tab Search overlays can be invoked in multi-window / split-screen before the
        // target window acquires system focus. Allow attaching observers so suggestions can
        // populate.
        boolean isHubOrTabSearch =
                mAutocompleteInput != null
                        && PageClassificationUtils.isHubOrTabSearch(
                                mAutocompleteInput.getPageClassification());
        if (!mActivityWindowFocused && !isHubOrTabSearch) return;
        mAutocomplete.addOnSuggestionsReceivedListener(this);
    }

    private void removeAutocompleteObservers() {
        if (mAutocomplete == null) return;
        cancelAutocompleteRequests();
        mAutocomplete.removeOnSuggestionsReceivedListener(this);
    }

    private void setAutocompleteInput(@Nullable AutocompleteInput input) {
        if (mAutocompleteInput != null) {
            mAutocompleteInput
                    .getRequestTypeSupplier()
                    .removeObserver(mOnAutocompleteRequestTypeChanged);
            mAutocompleteInput.getSiteSearchDataSupplier().removeObserver(mOnSiteSearchDataChanged);
            mUrlBarEditingTextProvider.setSiteSearchChip(null);
            mAutocompleteInput.getUserTextSupplier().removeObserver(mOnUserTextChanged);
            mAutocompleteInput
                    .getShouldAllowUserTextAutocompletionSupplier()
                    .removeObserver(mOnShouldAutocompleteChanged);
            mAutocompleteInput
                    .getAutocompleteStateSupplier()
                    .removeObserver(mOnAutocompleteStateChanged);
        }
        mAutocompleteInput = input;
        if (mAutocompleteInput != null) {
            mLastAutocompleteState = mAutocompleteInput.getAutocompleteState();
            mAutocompleteInput
                    .getRequestTypeSupplier()
                    .addSyncObserver(mOnAutocompleteRequestTypeChanged);
            mAutocompleteInput
                    .getSiteSearchDataSupplier()
                    .addSyncObserver(mOnSiteSearchDataChanged);
            SiteSearchData siteSearchData = mAutocompleteInput.getSiteSearchData();
            if (siteSearchData != null) {
                mUrlBarEditingTextProvider.setSiteSearchChip(siteSearchData.fullName);
            }
            // Don't call onTextChange right away, wait for the user text supplier to be added.
            mAutocompleteInput
                    .getShouldAllowUserTextAutocompletionSupplier()
                    .addSyncObserver(mOnShouldAutocompleteChanged);
            mAutocompleteInput.getUserTextSupplier().addSyncObserver(mOnUserTextChanged);
            mAutocompleteInput
                    .getAutocompleteStateSupplier()
                    .addSyncObserver(mOnAutocompleteStateChanged);
        } else {
            mLastAutocompleteState = AutocompleteState.DISABLED;
        }
    }

    /**
     * Updates the profile used for generating autocomplete suggestions.
     *
     * <p>TODO(crbug.com/474616308): pass profile associated with session state and remove this.
     *
     * @param profile The profile to be used.
     */
    void setAutocompleteProfile(Profile profile) {
        mDropdownViewInfoListBuilder.setProfile(profile);
    }

    /** Whether omnibox autocomplete should currently be prevented from generating suggestions. */
    void setShouldPreventOmniboxAutocomplete(boolean prevent) {
        mShouldPreventOmniboxAutocomplete = prevent;
    }

    /**
     * @see AutocompleteController#onVoiceResults(List)
     */
    void onVoiceResults(@Nullable List<VoiceRecognitionIntentHandler.VoiceResult> results) {
        if (!isInInputSession()) return;
        mAutocomplete.onVoiceResults(results);
    }

    /**
     * TODO(crbug.com/40725530): Figure out how to remove this.
     *
     * @return The current native pointer to the autocomplete results.
     */
    long getCurrentNativeAutocompleteResult() {
        return mAutocompleteResult != null ? mAutocompleteResult.getNativeObjectRef() : 0L;
    }

    private boolean maybeEnterKeywordMode(AutocompleteMatch suggestion) {
        if (!isInInputSession()) return false;
        // Other suggestions with an associated keyword (e.g. SEARCH_OTHER_ENGINE) represent
        // actual searches that should trigger a navigation.
        if (suggestion.getType() != OmniboxSuggestionType.STARTER_PACK) return false;

        String keyword = suggestion.getAssociatedKeyword();
        if (keyword == null) return false;

        if (mSessionState.getProfile() == null) {
            return false;
        }

        TemplateUrlService service =
                TemplateUrlServiceFactory.getForProfile(mSessionState.getProfile());
        if (service == null || !service.isLoaded()) return false;

        String name = service.getFullNameFromTemplateUrl(keyword);
        if (name == null) return false;

        onKeywordModeEntered(
                new SiteSearchData(
                        keyword,
                        name,
                        /* enteredViaSpace= */ false,
                        suggestion.getStarterPackId(),
                        /* isStarterPackPreview= */ true));
        return true;
    }

    /**
     * Triggered when the user selects one of the omnibox suggestions to navigate to.
     *
     * @param suggestion The AutocompleteMatch which was selected.
     * @param matchIndex Position of the suggestion in the drop down view.
     * @param url The URL associated with the suggestion.
     * @param modifiers The modifier keys pressed during click/activation (metaState).
     */
    @Override
    public void onSuggestionClicked(
            AutocompleteMatch suggestion, int matchIndex, GURL url, int modifiers) {
        if (!isInInputSession()) return;

        OmniboxAction takeoverAction = suggestion.getTakeoverAction();
        if (takeoverAction != null) {
            if (!maybeFulfillContextualSuggestionInAiMode(
                    suggestion, takeoverAction, matchIndex, url)) {
                onOmniboxActionClicked(suggestion, takeoverAction, matchIndex);
            }
            return;
        }

        // Android hub and @tabs starter pack should always switch to tab if one is available.
        // TODO(crbug.com/369438026): Remove this block once switch-to-tab is the default action.
        boolean isAndroidHubOrTabSearch =
                PageClassificationUtils.isHubOrTabSearch(
                        mAutocompleteInput.getPageClassification());
        boolean isTabsResult = suggestion.getType() == OmniboxSuggestionType.OPEN_TAB;
        @Nullable SiteSearchData siteSearchData = mAutocompleteInput.getSiteSearchData();
        boolean isInTabsKeywordMode =
                siteSearchData != null && siteSearchData.starterPackId == StarterPackId.TABS;
        if ((isAndroidHubOrTabSearch || isTabsResult || isInTabsKeywordMode)
                && suggestion.hasTabMatch()) {
            // Consider switching to tab for all other suggestion types that are not tab groups.
            if (suggestion.getType() == OmniboxSuggestionType.TAB_GROUP) {
                switchToTabGroup(suggestion);
                return;
            } else {
                if (mOmniboxActionDelegate.switchToTab(suggestion.getAndroidTabId(), url)) {
                    // This bypasses the execution flow that captures histograms for all
                    // other cases.
                    recordMetrics(
                            suggestion, null, matchIndex, WindowOpenDisposition.SWITCH_TO_TAB);
                    return;
                }
            }
        }

        if (maybeEnterKeywordMode(suggestion)) {
            return;
        }

        boolean isAltOrCtrlPressed =
                (modifiers & (KeyEvent.META_ALT_ON | KeyEvent.META_CTRL_ON)) != 0;
        boolean isShiftPressed = (modifiers & KeyEvent.META_SHIFT_ON) != 0;
        // Shift alone opens in the current tab(intended behavior, not in a new window).
        // Alt/Ctrl opens a new tab (in the background when combined with Shift).
        boolean openInNewTab =
                isAltOrCtrlPressed || (!isShiftPressed && shouldOpenAimRequestInNewTab());
        boolean openInNewWindow = !openInNewTab && isShiftPressed;
        boolean openInBackground = isAltOrCtrlPressed && isShiftPressed;

        loadUrlForOmniboxMatch(
                matchIndex,
                suggestion,
                url,
                mLastActionUpTimestamp,
                openInNewTab,
                openInNewWindow,
                openInBackground);
    }

    /**
     * Triggered when the user touches down on a search suggestion.
     *
     * @param suggestion The AutocompleteMatch which was selected.
     * @param matchIndex Position of the suggestion in the drop down view.
     * @param eventTime Uptime of the touch down event in milliseconds.
     */
    @Override
    public void onSuggestionTouchDown(
            AutocompleteMatch suggestion, int matchIndex, long eventTime) {
        if (!isInInputSession() || !mAutocompleteInput.isConventionalRequestType()) {
            return;
        }
        mNavigationPrefetcher.onNavigationLikely(
                mAutocomplete,
                mSessionState.getContextualTasksWebContents(),
                suggestion,
                matchIndex,
                eventTime,
                NavigationPredictor.TOUCH_DOWN);
    }

    @Override
    public void onOmniboxActionClicked(
            AutocompleteMatch suggestion, OmniboxAction action, int position) {
        if (action.actionId == OmniboxActionId.CONTEXTUAL_SEARCH_OPEN_LENS
                && isContextualFulfillmentInAiModeEnabled()
                && mFuseboxCoordinator.attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT)) {
            return;
        }
        recordMetrics(suggestion, action, position, action.disposition);
        if (action.execute(mOmniboxActionDelegate)) {
            finishInteraction();
        }
    }

    @EnsuresNonNullIf(
            value = {"mAutocompleteInput", "mSessionState", "mAutocomplete"},
            result = true)
    private boolean isContextualFulfillmentInAiModeEnabled() {
        return isInInputSession() && OmniboxFeatures.isMobileContextualSuggestionsEnabled();
    }

    private boolean maybeFulfillContextualSuggestionInAiMode(
            AutocompleteMatch suggestion, OmniboxAction action, int matchIndex, GURL url) {
        if (action.actionId != OmniboxActionId.CONTEXTUAL_SEARCH_FULFILLMENT
                || !isContextualFulfillmentInAiModeEnabled()) {
            return false;
        }

        recordMetrics(suggestion, action, matchIndex, action.disposition);
        if (!mFuseboxCoordinator.attachCurrentTab(
                FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                AiModeActivationSource.CONTEXTUAL_SUGGESTION)) {
            if (action.execute(mOmniboxActionDelegate)) {
                finishInteraction();
            }
            return true;
        }

        FuseboxSessionState sessionState = mSessionState;
        boolean openInNewTab = shouldOpenAimRequestInNewTab();
        int transition = suggestion.getTransition();
        long inputStart = mLastActionUpTimestamp;
        GURL fulfillmentUrl =
                action instanceof OmniboxContextualSearchFulfillmentAction fulfillmentAction
                                && !GURL.isEmptyOrInvalid(fulfillmentAction.fulfillmentUrl)
                        ? fulfillmentAction.fulfillmentUrl
                        : url;
        adjustGurlForRequestType(
                fulfillmentUrl,
                finalUrl -> {
                    if (mSessionState != sessionState) return;
                    if (GURL.isEmptyOrInvalid(finalUrl)) {
                        mOmniboxActionDelegate.issueContextualSearchQuery(fulfillmentUrl);
                        finishInteraction();
                        return;
                    }
                    mOmniboxFocusResultedInNavigation = true;
                    mDelegate.loadUrl(
                            new OmniboxLoadUrlParams.Builder(finalUrl.getSpec(), transition)
                                    .setInputStartTimestamp(inputStart)
                                    .setOpenInNewTab(openInNewTab)
                                    .build());
                    mHandler.post(this::finishInteraction);
                });
        return true;
    }

    private String stripKeywordIfNecessary(String text) {
        if (mAutocompleteInput == null || mAutocompleteInput.getSiteSearchData() == null) {
            return text;
        }
        String keywordPrefix = mAutocompleteInput.getSiteSearchData().keyword + " ";
        return text.startsWith(keywordPrefix) ? text.substring(keywordPrefix.length()) : text;
    }

    /**
     * Triggered when the user selects to refine one of the omnibox suggestions.
     *
     * @param suggestion The suggestion selected.
     */
    @Override
    public void onRefineSuggestion(AutocompleteMatch suggestion) {
        if (!isInInputSession()) return;
        stopAutocomplete(AutocompleteStopReason.INTERACTION);
        boolean isSearchSuggestion = suggestion.isSearchSuggestion();
        boolean isZeroPrefix = mAutocompleteInput.isInZeroPrefixContext();
        String refineText = stripKeywordIfNecessary(suggestion.getFillIntoEdit());
        if (isSearchSuggestion) refineText = TextUtils.concat(refineText, " ").toString();

        if (mAutocompleteInput != null) {
            mAutocompleteInput.setUserText(refineText);
        }
        mDelegate.setOmniboxEditingText(refineText);
        onInputChanged();

        if (isSearchSuggestion) {
            // Note: the logic below toggles assumes individual values to be represented by
            // individual bits. This allows proper reporting of different refine button uses
            // during single interaction with the Omnibox.
            assumeNonNull(mAutocompleteInput)
                    .setRefineActionUsage(
                            mAutocompleteInput.getRefineActionUsage()
                                    | (isZeroPrefix
                                            ? RefineActionUsage.SEARCH_WITH_ZERO_PREFIX
                                            : RefineActionUsage.SEARCH_WITH_PREFIX));
        }
    }

    @VisibleForTesting
    public void switchToTabGroup(AutocompleteMatch match) {
        mBringTabGroupToFrontCallback.onResult(assumeNonNull(match.getTabGroupUuid()));
    }

    @Override
    public void onGesture(boolean isGestureUp, long timestamp) {
        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.onGesture")) {
            stopAutocomplete(AutocompleteStopReason.INTERACTION);
            if (isGestureUp) {
                mLastActionUpTimestamp = timestamp;
            }
        }
    }

    /* package */ void onSuggestionDropdownNavigation(boolean isParkedAtSentinel) {
        if (isParkedAtSentinel && Boolean.TRUE.equals(mOmniboxInZeroPrefixState)) {
            mDelegate.setOmniboxEditingText("");
        }
    }

    /**
     * Triggered when the user long presses the omnibox suggestion. A delete confirmation dialog
     * will be shown.
     *
     * @param suggestion The suggestion selected.
     * @param titleText The title to display in the delete dialog.
     */
    @Override
    public void confirmDeleteMatch(AutocompleteMatch suggestion, String titleText) {
        showDeleteDialog(
                suggestion,
                titleText,
                () -> {
                    RecordUserAction.record("MobileOmniboxRemoveSuggestion.LongPress");
                    deleteMatch(suggestion);
                });
    }

    /**
     * Triggered when the user clicks on the remove button to delete the suggestion immediately.
     *
     * @param suggestion The suggestion selected.
     */
    @Override
    public void deleteMatch(AutocompleteMatch suggestion) {
        if (!isInInputSession()) return;
        mAutocomplete.deleteMatch(suggestion);
    }

    /**
     * Triggered when the user long presses the omnibox suggestion element (eg. a tile).
     *
     * @param suggestion The suggestion selected.
     * @param titleText The title to display in the delete dialog.
     * @param elementIndex The element of the suggestion to be deleted.
     */
    @Override
    public void onDeleteMatchElement(
            AutocompleteMatch suggestion, String titleText, int elementIndex) {
        showDeleteDialog(
                suggestion,
                titleText,
                () -> {
                    if (mAutocomplete != null) {
                        mAutocomplete.deleteMatchElement(suggestion, elementIndex);
                    }
                });
    }

    /** Terminate the interaction with the Omnibox. */
    @Override
    public void finishInteraction() {
        mDelegate.clearOmniboxFocus();
        mListPropertyModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, false);
    }

    public void showDeleteDialog(
            AutocompleteMatch suggestion, String titleText, Runnable deleteAction) {
        RecordUserAction.record("MobileOmniboxDeleteGesture");

        // Prevent updates to the shown omnibox suggestions list while the dialog is open.
        // Each update invalidates previous result set, making it impossible to perform the delete
        // action (there is no native match to delete). Calling `stopAutocomplete()` here will
        // ensure that suggestions don't change the moment the User is presented with the dialog,
        // allowing us to complete the deletion.
        stopAutocomplete(AutocompleteStopReason.INTERACTION);
        if (!suggestion.isDeletable()) return;
        // Do not attempt to delete matches that have been detached from their native counterpart.
        // These matches likely come from cache, or the delete request came for a previous set of
        // matches.
        if (suggestion.getNativeObjectRef() == 0) return;

        ModalDialogManager manager = mModalDialogManagerSupplier.get();
        if (manager == null) {
            assert false : "No modal dialog manager registered for this activity.";
            return;
        }

        ModalDialogProperties.Controller dialogController =
                new ModalDialogProperties.Controller() {
                    @Override
                    public void onClick(PropertyModel model, int buttonType) {
                        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
                            RecordUserAction.record("MobileOmniboxDeleteRequested");
                            deleteAction.run();
                            manager.dismissDialog(
                                    model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
                        } else if (buttonType == ModalDialogProperties.ButtonType.NEGATIVE) {
                            manager.dismissDialog(
                                    model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
                        }
                    }

                    @Override
                    public void onDismiss(PropertyModel model, int dismissalCause) {
                        mDeleteDialogModel = null;
                    }
                };

        @StringRes int dialogMessageId = R.string.omnibox_confirm_delete;
        if (isSuggestionFromClipboard(suggestion)) {
            dialogMessageId = R.string.omnibox_confirm_delete_from_clipboard;
        }

        mDeleteDialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, dialogController)
                        .with(ModalDialogProperties.TITLE, titleText)
                        .with(ModalDialogProperties.TITLE_MAX_LINES, 1)
                        .with(
                                ModalDialogProperties.MESSAGE_PARAGRAPH_1,
                                mResourceProvider.getString(dialogMessageId))
                        .with(
                                ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                                mResourceProvider.getString(R.string.ok))
                        .with(
                                ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                                mResourceProvider.getString(R.string.cancel))
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true)
                        .build();

        manager.showDialog(mDeleteDialogModel, ModalDialogType.APP);
    }

    /**
     * Dismiss the delete suggestion dialog if it is showing.
     *
     * @param cause The cause of dismiss.
     */
    private void dismissDeleteDialog(@DialogDismissalCause int cause) {
        var manager = mModalDialogManagerSupplier.get();
        if (mDeleteDialogModel != null) {
            assumeNonNull(manager).dismissDialog(mDeleteDialogModel, cause);
        }
    }

    /**
     * Triggered when the user navigates to one of the suggestions without clicking on it.
     *
     * @param text The text to be displayed in the Omnibox.
     */
    @Override
    public void setOmniboxEditingText(String text) {
        setOmniboxEditingText(text, /* suggestion= */ null);
    }

    private void setOmniboxEditingText(String text, @Nullable AutocompleteMatch suggestion) {
        if (!isInInputSession()) return;
        if (mIgnoreOmniboxItemSelection) return;
        mIgnoreOmniboxItemSelection = true;

        // In most cases the AutocompleteInput needs to be the source of truth.
        // This method is used to communicate user selection back to the UrlBar without
        // committing UserText -- the most recently committed UserText is what the user typed,
        // and the DPAD selection triggered here represents text that is uncommitted until
        // - the user amends the input (by typing), or
        // - the user accepts the input (by pressing Enter).
        // for that reason this logic should not apply UserText.
        String strippedText = stripKeywordIfNecessary(text);
        mAutocompleteInput.setPreviewText(strippedText);
        mDelegate.setOmniboxEditingText(strippedText);
        if (suggestion != null) {
            mAutocompleteInput.setPreviewMatchUrl(getPreviewMatchUrl(suggestion));
        }
    }

    @Override
    public void onSuggestionFocused(AutocompleteMatch suggestion) {
        if (!isInInputSession()) return;
        if (mIgnoreOmniboxItemSelection) return;

        if (!maybeEnterKeywordMode(suggestion)) {
            // Clear keyword mode only if it was a temporary preview triggered by highlighting
            // a starter pack.
            if (mAutocompleteInput != null
                    && mAutocompleteInput.getSiteSearchData() != null
                    && mAutocompleteInput.getSiteSearchData().isStarterPackPreview) {
                onKeywordModeEntered(null);
            }
            setOmniboxEditingText(suggestion.getFillIntoEdit(), suggestion);
        }
    }

    /**
     * Updates the URL we will navigate to from suggestion, if needed. This will update the search
     * URL to be of the corpus type if query in the omnibox is displayed and update gs_lcrp=
     * parameter on regular web search URLs.
     *
     * @param suggestion The chosen omnibox suggestion.
     * @param url The URL associated with the suggestion to navigate to.
     * @return The url to navigate to.
     */
    private GURL updateSuggestionUrlIfNeeded(AutocompleteMatch suggestion, GURL url) {
        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.updateSuggestionUrlIfNeeded")) {
            if (mAutocomplete == null) return url;
            // TODO(crbug.com/40279214): this should exclude TILE variants when horizontal render
            // group is ready.
            if (suggestion.getType() == OmniboxSuggestionType.TILE_NAVSUGGEST) {
                return url;
            }

            GURL updatedGurl =
                    mAutocomplete.updateMatchDestinationUrlWithQueryFormulationTime(
                            suggestion, getElapsedTimeSinceInputChange());

            return updatedGurl != null ? updatedGurl : url;
        }
    }

    /**
     * Notifies the autocomplete system that the text has changed that drives autocomplete and the
     * autocomplete suggestions should be updated.
     *
     * <p>The isOnFocusContext parameter signifies that the Zero Prefix Suggestions should be
     * retrieved even if the Omnibox content is not empty. This is relevant to Desktop mode Chrome,
     * where, if both physical keyboard and pointer device is attached, the Page URL should not be
     * cleared.
     */
    public void onInputChanged() {
        if (!isInInputSession()) return;
        if (mShouldPreventOmniboxAutocomplete) return;

        if (mAutocompleteInput.getAutocompleteState() != AutocompleteState.ENABLED) {
            return;
        }

        if (ToolModeUtils.isAimRequest(mAutocompleteInput.getRequestType())
                && mDataProvider.isOffTheRecord()) {
            stopAutocomplete(AutocompleteStopReason.CLOBBERED);

            // Since we are not querying native autocomplete, onSuggestionsReceived() will not be
            // called. Explicitly push an empty result to clear any existing suggestions and
            // remove inline autocompletion from the URL bar.
            showSuggestions(
                    mAutocompleteInput, AutocompleteResult.EMPTY_RESULT, /* isFinal= */ true);
            return;
        }

        // Always re-set the list's final state when we're about to request new suggestions.
        // This avoids a problem, where the property does not get an explicit update that the list
        // is final, which, in turn, may suppress certain functionality from getting invoked if the
        // subsequent push is immediately `final`.
        mListPropertyModel.set(SuggestionListProperties.LIST_IS_FINAL, false);
        mIgnoreOmniboxItemSelection = true;
        boolean isInZeroPrefixContext = mAutocompleteInput.isInZeroPrefixContext();
        boolean isUnconventional = !mAutocompleteInput.isConventionalRequestType();
        boolean hasDesktopExperience = OmniboxCapabilities.hasDesktopExperience(mContext);
        @TraversalMode int selectionMode;
        if (mAutocompleteInput.getPageClassification()
                == PageClassification.ANDROID_TAB_SEARCH_OVERLAY) {
            selectionMode = TraversalMode.SATURATING_WITH_SENTINEL;
        } else if (!hasDesktopExperience || isUnconventional) {
            selectionMode = TraversalMode.WRAPPING_WITH_SENTINEL;
        } else if (isInZeroPrefixContext) {
            // In desktop experiences, we use SENTINEL_THEN_WRAPPING to match the behavior of the
            // desktop browser.
            selectionMode = TraversalMode.SENTINEL_THEN_WRAPPING;
        } else {
            selectionMode = TraversalMode.WRAPPING;
        }
        mListPropertyModel.set(SuggestionListProperties.SELECTION_MODE, selectionMode);
        mListPropertyModel.set(SuggestionListProperties.RESET_SELECTION, null);
        cancelAutocompleteRequests();

        // The user recently focused the Omnibox, began typing, or cleared the Omnibox.
        if (mOmniboxInZeroPrefixState == null
                || mOmniboxInZeroPrefixState != isInZeroPrefixContext) {
            mOmniboxInZeroPrefixState = isInZeroPrefixContext;
            if (!isInZeroPrefixContext) {
                // User started typing.
                mAutocomplete.resetSession();
                mNewOmniboxEditSessionTimestamp = SystemClock.elapsedRealtime();
            }
        }

        stopAutocomplete(AutocompleteStopReason.INACTIVITY);

        if (isInZeroPrefixContext) {
            startZeroSuggest();
        } else {
            boolean preventAutocomplete = !mUrlBarEditingTextProvider.shouldAutocomplete();
            int cursorPosition =
                    mUrlBarEditingTextProvider.getSelectionStart()
                                    == mUrlBarEditingTextProvider.getSelectionEnd()
                            ? mUrlBarEditingTextProvider.getSelectionStart()
                            : -1;

            postAutocompleteRequest(
                    () -> {
                        startMeasuringSuggestionRequestToUiModelTime();
                        if (isInInputSession()) {
                            mAutocomplete.start(
                                    mSessionState.getContextualTasksWebContents(),
                                    mAutocompleteInput,
                                    cursorPosition,
                                    preventAutocomplete);
                        }
                    });
        }
    }

    @Override
    public void onSuggestionsReceived(AutocompleteResult autocompleteResult, boolean isFinal) {
        if (!isInInputSession()) return;

        if (PreloadingFeatureMap.getInstance().shouldPrewarmOnAutocomplete()) {
            Tab tab = mDataProvider.getTab();
            WebContents webContents = tab != null ? tab.getWebContents() : null;
            mAutocomplete.startPrewarm(webContents);
        }

        showSuggestions(mAutocompleteInput, autocompleteResult, isFinal);
    }

    /**
     * Render suggestions list.
     *
     * <p>This may get called before native libraries are initialized.
     *
     * @param input The corresponding AutocompleteInput instance.
     * @param autocompleteResult The Suggestions list to render.
     * @param isFinal Whether this list is final or should expect more updates.
     */
    private void showSuggestions(
            AutocompleteInput input, AutocompleteResult autocompleteResult, boolean isFinal) {
        @Nullable AutocompleteMatch defaultMatch = autocompleteResult.getDefaultMatch();
        String inlineAutocompleteText =
                defaultMatch != null ? defaultMatch.getInlineAutocompletion() : "";

        String userText = input.getUserText();
        mUrlTextAfterSuggestionsReceived = userText + inlineAutocompleteText;
        if (!TextUtils.isEmpty(inlineAutocompleteText)) {
            input.setPreviewText(userText + inlineAutocompleteText);
        } else {
            input.resetPreviewText();
        }

        // If the defaultMatch is null, but user text is non-empty, then we've just focused the url
        // bar on a webpage on desktop. In that case, we don't want to overwrite the preview url
        // set by FuseboxSessionState#activate. If the default match is null, and the user text is
        // empty, then the only reasonable preview url is the default match, and given that's null,
        // the preview url should be null. Currently, this happens when the user deletes their query
        // on desktop.
        if (defaultMatch != null || TextUtils.isEmpty(input.getUserText())) {
            input.setPreviewMatchUrl(getPreviewMatchUrl(defaultMatch));
        }

        if (!(mAutocompleteResult != null && mAutocompleteResult.equals(autocompleteResult))) {
            mAutocompleteResult = autocompleteResult;
            boolean hasSuggestions = populateSuggestions();
            mDelegate.onSuggestionsChanged(defaultMatch, hasSuggestions);
        }

        mListPropertyModel.set(SuggestionListProperties.LIST_IS_FINAL, isFinal);
        boolean shouldApplyVerticalPadding =
                input.getRequestType() != AutocompleteRequestType.AI_MODE
                        || getFuseboxLayoutMode() != FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        mListPropertyModel.set(
                SuggestionListProperties.APPLY_VERTICAL_PADDING, shouldApplyVerticalPadding);
        measureSuggestionRequestToUiModelTime(isFinal);
    }

    /**
     * Populates the dropdown suggestion list from the current autocomplete result. Returns whether
     * any suggestions were populated into the dropdown, or whether the underlying result is
     * non-empty when suggestions are temporarily hidden due to multiline text wrapping on desktop.
     *
     * @return Whether any suggestions are available for the autocomplete delegate.
     */
    private boolean populateSuggestions() {
        if (!isInInputSession() || mAutocompleteResult == null) return false;

        boolean hasPreviewText =
                mAutocompleteInput.hasPreviewText()
                        && !TextUtils.equals(
                                mAutocompleteInput.getPreviewText(),
                                mAutocompleteInput.getUserText());
        boolean shouldHideSuggestions =
                OmniboxCapabilities.hasDesktopExperience(mContext)
                        && Boolean.TRUE.equals(mUrlTextWrappingSupplier.get())
                        && !hasPreviewText;

        var autocompleteResult =
                shouldHideSuggestions ? AutocompleteResult.EMPTY_RESULT : mAutocompleteResult;

        var viewInfoList =
                mDropdownViewInfoListBuilder.buildDropdownViewInfoList(
                        mAutocompleteInput, autocompleteResult);
        mDropdownViewInfoListManager.setSourceViewInfoList(viewInfoList);
        return shouldHideSuggestions
                ? !mAutocompleteResult.getSuggestionsList().isEmpty()
                : !viewInfoList.isEmpty();
    }

    private void onUrlTextWrappingChanged() {
        populateSuggestions();
    }

    private @Nullable GURL getPreviewMatchUrl(@Nullable AutocompleteMatch defaultMatch) {
        if (mAutocompleteInput == null) return null;

        // Non-conventional modes will not have site favicons.
        if (!mAutocompleteInput.isConventionalRequestType()) return null;

        // Zero suggest is always considered Search, there may be a match, but we shouldn't show it.
        if (TextUtils.isEmpty(mAutocompleteInput.getUserText())) return null;

        // Search suggestions will not have site favicons.
        if (defaultMatch == null || defaultMatch.isSearchSuggestion()) return null;

        return defaultMatch.getUrl();
    }

    /**
     * Executes the site search action if available in the current autocomplete results. We look at
     * the first suggestion match and check if it has a SITE_SEARCH action.
     *
     * @param source The source that triggered this site search.
     * @return Whether the site search was successfully triggered.
     */
    public boolean triggerSiteSearch(@SiteSearchActivationSource int source) {
        // Escape early if checks below do not pass
        if (!isInInputSession()) {
            return false;
        }

        if (ToolModeUtils.isAimRequest(mAutocompleteInput.getRequestType())) {
            return false;
        }

        // If a site search is already active, do not trigger another site search.
        if (mAutocompleteInput.getSiteSearchData() != null) {
            return false;
        }

        Profile profile = mSessionState.getProfile();
        if (profile == null) {
            return false;
        }

        TemplateUrlService service = TemplateUrlServiceFactory.getForProfile(profile);
        if (service == null || !service.isLoaded()) {
            return false;
        }

        // Determine the keyword for site-search
        @Nullable TemplateUrl templateUrl = null;

        if (source == SiteSearchActivationSource.SPACE) {
            if (!UserPrefs.get(profile).getBoolean(KEYWORD_SPACE_TRIGGERING_ENABLED_PREF)) {
                return false;
            }

            String text = mUrlBarEditingTextProvider.getTextWithoutAutocomplete();
            if (text.isEmpty()) return false;

            // Pass full text, C++ handles the splitting and lookup
            templateUrl = mAutocomplete.getTemplateUrlForText(text);

            if (templateUrl == null) return false;
            String fullName = service.getFullNameFromTemplateUrl(templateUrl.getKeyword());
            SiteSearchData data =
                    new SiteSearchData(
                            templateUrl.getKeyword(),
                            TextUtils.isEmpty(fullName) ? templateUrl.getShortName() : fullName,
                            /* enteredViaSpace= */ true,
                            templateUrl.getStarterPackId());
            onKeywordModeEntered(data);
            return true;
        }

        return false;
    }

    private void onAutocompleteRequestTypeChanged(@AutocompleteRequestType int type) {
        if (!isInInputSession()) return;
        onInputChanged();
    }

    private void onKeywordModeEntered(@Nullable SiteSearchData siteSearchData) {
        if (!isInInputSession()) return;

        // Detect preview based on the item selection lock state.
        // If mIgnoreOmniboxItemSelection is false, it means we are actively navigating
        // suggestions (e.g. via DPAD/TAB) and focusing on the action button.
        boolean isPreview = !mIgnoreOmniboxItemSelection && siteSearchData != null;

        // If explicitly requested to exit keyword mode (siteSearchData == null),
        // we should only do so if we are actively moving focus (mIgnoreOmniboxItemSelection is
        // false).
        // Otherwise, it might be the chip losing focus because the user started typing.
        // Bypass this check if we are exiting a preview.
        if (mIgnoreOmniboxItemSelection
                && siteSearchData == null
                && !mAutocompleteInput.hasPreviewText()) {
            return;
        }

        mShouldPreventOmniboxAutocomplete = true;
        boolean wasPreview = mAutocompleteInput.hasPreviewText();

        if (siteSearchData != null) {
            mIgnoreOmniboxItemSelection = true;
            // In keyword mode, the query string starts fresh/empty. The keyword is presented as a
            // UI chip outside the URL bar text input field.
            // Note: The order here is critical. The internal state and UI text must be cleared
            // *before* the keyword chip is updated. Applying the chip can trigger a text change
            // notification, and if the state/UI text are not already perfectly aligned (empty),
            // the suppression flag above will fail, triggering an unintended suggestion request.
            String currentText = mUrlBarEditingTextProvider.getTextWithoutAutocomplete();
            if (currentText == null) currentText = "";
            String query = "";

            int firstSpaceIndex = currentText.indexOf(' ');

            // Extract any text typed after the keyword (e.g. "cr abc" -> query "abc").
            if (firstSpaceIndex >= 0 && firstSpaceIndex < currentText.length() - 1) {
                query = currentText.substring(firstSpaceIndex + 1).trim();
            }

            if (isPreview) {
                mAutocompleteInput.setPreviewText(query);
            } else {
                mAutocompleteInput.setUserText(query);
            }
            mAutocompleteInput.setSiteSearchData(siteSearchData);
            mDelegate.setOmniboxEditingText(mAutocompleteInput.getPreviewText());

        } else {
            // When explicitly clearing keyword mode, we just update the data.
            // Do not clear the text. The text belongs to the user or the suggestion.
            mAutocompleteInput.setSiteSearchData(null);
            if (wasPreview) {
                mAutocompleteInput.resetPreviewText();
                String restoredText = mAutocompleteInput.getPreviewText();
                mDelegate.setOmniboxEditingText(restoredText);
                mIgnoreOmniboxItemSelection = false;
            }
        }

        mShouldPreventOmniboxAutocomplete = false;

        if (siteSearchData != null) {
            if (isPreview) {
                stopAutocomplete(AutocompleteStopReason.INTERACTION);
            } else {
                onInputChanged();
            }
        } else {
            if (!wasPreview) {
                onInputChanged();
            }
        }
    }

    private void onAutocompleteStateChanged(@AutocompleteState int state) {
        @AutocompleteState int previousState = mLastAutocompleteState;
        mLastAutocompleteState = state;
        if (state == AutocompleteState.ENABLED) {
            // Only re-arm when exiting STANDBY_NO_FOCUS (which subsequently requests UrlBar focus
            // and the soft IME). STANDBY -> ENABLED transitions (e.g. hardware-keyboard typing,
            // arrow navigation, enterAiMode()) do not request the soft IME.
            if (previousState == AutocompleteState.STANDBY_NO_FOCUS) {
                mDeferredIMEWindowInsetApplicationCallback.armFocusToImeAnimationMetric();
            }
            onInputChanged();
        } else {
            mDeferredIMEWindowInsetApplicationCallback.cancelFocusToImeAnimationMetric();
            if (state == AutocompleteState.STANDBY) {
                stopAutocomplete(AutocompleteStopReason.CLOBBERED);
            }
        }
    }

    private void onSiteSearchDataChanged(@Nullable SiteSearchData siteSearchData) {
        mUrlBarEditingTextProvider.setSiteSearchChip(
                siteSearchData != null ? siteSearchData.fullName : null);

        if (isInInputSession()) {
            onInputChanged();
        }
    }

    private void onFuseboxStateChanged(@FuseboxState int fuseboxState) {
        boolean suggestionsSeparated =
                !mEmbedder.isPhoneStyleWindow()
                        && (fuseboxState == FuseboxState.DISABLED
                                || getFuseboxLayoutMode() == FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        mListPropertyModel.set(SuggestionListProperties.ROUND_TOP_CORNERS, suggestionsSeparated);
        mListPropertyModel.set(SuggestionListProperties.DRAW_OVER_ANCHOR, suggestionsSeparated);
        mRoundSidesSupplier.set(calculateRoundSides());
    }

    boolean shouldAnimateFuseboxPopover() {
        return mFuseboxCoordinator.getFuseboxStateSupplier().get() != FuseboxState.DISABLED
                && mEmbedder.isWideWindow()
                && !OmniboxCapabilities.isDesktopPlatform()
                && (mAutocompleteInput == null || !mAutocompleteInput.isStandby());
    }

    private @FuseboxLayoutMode int getFuseboxLayoutMode() {
        return mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get();
    }

    private @RoundSides int calculateRoundSides() {
        if (getFuseboxLayoutMode() == FuseboxLayoutMode.SUGGESTIONS_POPOVER) {
            return RoundSides.NONE;
        }
        return RoundSides.TOP_AND_BOTTOM;
    }

    /**
     * Navigate using the current typed omnibox text.
     *
     * @param eventTime The timestamp when the navigation was triggered (e.g., uptimeMillis).
     * @param target The target destination for the navigation (current tab, new tab, new window).
     */
    void loadTypedOmniboxText(long eventTime, @NavigationTarget int target) {
        // TODO(crbug.com/478783240): investigate what flows lead to <enter> key triggering
        // navigation while the Omnibox input session is not active.
        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.loadTypedOmniboxText")) {
            if (!isInInputSession()) return;
            mNavigationPrefetcher.onTypedTextActivated(eventTime);
            boolean openInBackground = target == NavigationTarget.NEW_BACKGROUND_TAB;
            boolean openInNewTab =
                    target == NavigationTarget.NEW_TAB
                            || openInBackground
                            || (target == NavigationTarget.CURRENT_TAB
                                    && shouldOpenAimRequestInNewTab());
            boolean openInNewWindow = target == NavigationTarget.NEW_WINDOW;

            final String urlText = mUrlBarEditingTextProvider.getTextWithAutocomplete();
            cancelAutocompleteRequests();

            if (PageClassificationUtils.isHubOrTabSearch(
                    mAutocompleteInput.getPageClassification())) {
                RecordUserAction.record("HubSearch.KeyboardEnterPressed");
                // For Hub Search and Tab Search Overlay, default behavior kicks off search by
                // pressing enter, do not return.
            }

            if (TextUtils.isEmpty(urlText)
                    && mFuseboxCoordinator.getHasAttachmentsSupplier().get()) {
                loadUrlAttachmentsOnly(eventTime, openInNewTab, openInNewWindow, openInBackground);
            } else {
                findMatchAndLoadUrl(
                        urlText, eventTime, openInNewTab, openInNewWindow, openInBackground);
            }
        }
    }

    /**
     * Navigate using the pasted omnibox text, disabling inline autocompletion.
     *
     * <p>The text is only loaded when {@link #canLoadPastedMatchWithoutReview} permits its
     * destination. Otherwise it is treated as a regular paste: it stays in the Omnibox and
     * suggestions are requested for it.
     *
     * @param text The pasted text to load.
     * @param eventTime The timestamp when the navigation was triggered (e.g., uptimeMillis).
     * @param target The target destination for the navigation (current tab, new tab, new window).
     */
    void loadPastedText(String text, long eventTime, @NavigationTarget int target) {
        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.loadPastedText")) {
            if (!isInInputSession() || TextUtils.isEmpty(text)) return;
            boolean openInBackground = target == NavigationTarget.NEW_BACKGROUND_TAB;
            boolean openInNewTab =
                    target == NavigationTarget.NEW_TAB
                            || target == NavigationTarget.NEW_BACKGROUND_TAB
                            || (target == NavigationTarget.CURRENT_TAB
                                    && shouldOpenAimRequestInNewTab());
            boolean openInNewWindow = target == NavigationTarget.NEW_WINDOW;

            cancelAutocompleteRequests();

            AutocompleteMatch suggestionMatch =
                    mAutocomplete != null ? mAutocomplete.classify(text) : null;
            if (suggestionMatch == null) return;
            if (!canLoadPastedMatchWithoutReview(suggestionMatch)) {
                // classify() replaced the autocomplete results. Request suggestions for the pasted
                // text, as a regular paste does.
                onInputChanged();
                return;
            }
            loadUrlForOmniboxMatch(
                    0,
                    suggestionMatch,
                    suggestionMatch.getUrl(),
                    eventTime,
                    openInNewTab,
                    openInNewWindow,
                    openInBackground,
                    text);
        }
    }

    /**
     * Returns whether a match classified from pasted text may be loaded before the user has seen
     * the text in the Omnibox.
     *
     * <p>Typed input is visible while it is being committed, pasted text is not. Loading it right
     * away is therefore limited to valid HTTP(S) destinations, i.e. the ones any web link can lead
     * to. The destination URL decides, not the type of the match: a search is loaded because its
     * results page is an HTTP(S) URL. Anything else has to be committed from the Omnibox
     * explicitly.
     *
     * @param match The match classified from the pasted text.
     */
    private static boolean canLoadPastedMatchWithoutReview(AutocompleteMatch match) {
        GURL url = match.getUrl();
        return url.isValid() && UrlUtilities.isHttpOrHttps(url);
    }

    /**
     * Returns whether the user typed an explicit http:// URL and is opening the URL as typed. This
     * matches AutocompleteInput::typed_url_had_http_scheme() as used by OmniboxEditModel on
     * Desktop.
     *
     * <p>The URL scheme alone is not enough. The omnibox does not add https:// to input without a
     * scheme, so typing "example.com" also gives an http:// URL_WHAT_YOU_TYPED match.
     *
     * @param match The match being opened.
     * @param url The URL of the match.
     * @param inputText The text that the user typed or pasted.
     */
    private static boolean isTypedExplicitHttpUrl(
            AutocompleteMatch match, GURL url, String inputText) {
        return match.getType() == OmniboxSuggestionType.URL_WHAT_YOU_TYPED
                && UrlConstants.HTTP_SCHEME.equals(url.getScheme())
                && inputText.regionMatches(
                        /* ignoreCase= */ true,
                        /* toffset= */ 0,
                        UrlConstants.HTTP_URL_PREFIX,
                        /* ooffset= */ 0,
                        UrlConstants.HTTP_URL_PREFIX.length());
    }

    /**
     * Search for a suggestion with the same associated URL as the supplied one.
     *
     * @param urlText The URL text to search for.
     * @param inputStart The timestamp the load was triggered by the user.
     * @param openInNewTab Whether the URL will be loaded in a new tab. If {@code true}, the URL
     *     will be loaded in a new tab. If {@code false}, The URL will be loaded in the current tab.
     * @param openInNewWindow Whether the URL will be loaded in a new window. If {@code true}, the
     *     URL will be loaded in a new window. If {@code false}, The URL will be loaded in the
     *     current window.
     */
    private void findMatchAndLoadUrl(
            String urlText,
            long inputStart,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground) {
        AutocompleteMatch suggestionMatch = getSuggestionMatchForUrlText(urlText);

        if (suggestionMatch == null) return;
        loadUrlForOmniboxMatch(
                0,
                suggestionMatch,
                suggestionMatch.getUrl(),
                inputStart,
                openInNewTab,
                openInNewWindow,
                openInBackground,
                urlText);
    }

    /**
     * Handles the IME signal for a touch-down on its action key (e.g. Go/Search), sent before the
     * key is released. Prefetches the default match, only if the current suggestions were computed
     * for the current Omnibox text in a conventional search request. Non-conventional requests,
     * stale suggestions (e.g. when the latest keystroke has not been processed by autocomplete yet)
     * and zero-prefix suggestions are not prefetched.
     *
     * @param downTimeMs The validated touch-down time in the uptimeMillis time base, or {@code
     *     null} if the IME did not provide a valid timestamp.
     */
    void onImeActionKeyDown(@Nullable Long downTimeMs) {
        if (!isInInputSession()) {
            mNavigationPrefetcher.onImeActionKeyDownOutsideInputSession();
            return;
        }
        // Null if the current suggestions are stale. Otherwise areSuggestionsForUrlText()
        // guarantees that there is at least one suggestion.
        AutocompleteMatch defaultMatchForCurrentText =
                areSuggestionsForUrlText(mUrlBarEditingTextProvider.getTextWithAutocomplete())
                        ? getDefaultMatch()
                        : null;
        mNavigationPrefetcher.onImeActionKeyDown(
                mAutocomplete,
                mSessionState.getContextualTasksWebContents(),
                downTimeMs,
                mAutocompleteInput.isInZeroPrefixContext(),
                mAutocompleteInput.isConventionalRequestType(),
                defaultMatchForCurrentText);
    }

    /**
     * Triggers a prefetch for the default match. On Enter key-down, the match is skipped if the IME
     * action key-down signal already forwarded it in this session (see {@link
     * NavigationPrefetcher#onNavigationLikely}).
     *
     * @param eventTime Uptime of the triggering input event in milliseconds.
     * @param navigationPredictor The user interaction that triggered this signal.
     */
    void prefetchDefaultMatch(
            long eventTime, @NavigationPredictor.EnumType int navigationPredictor) {
        AutocompleteMatch defaultMatch = getDefaultMatch();
        if (defaultMatch == null
                || !isInInputSession()
                || !mAutocompleteInput.isConventionalRequestType()) {
            return;
        }
        mNavigationPrefetcher.onNavigationLikely(
                mAutocomplete,
                mSessionState.getContextualTasksWebContents(),
                defaultMatch,
                /* matchIndex= */ 0,
                eventTime,
                navigationPredictor);
    }

    /** Returns whether the current suggestions were computed for the supplied Omnibox text. */
    private boolean areSuggestionsForUrlText(String urlText) {
        return getSuggestionCount() > 0
                && mUrlTextAfterSuggestionsReceived != null
                && urlText.trim().equals(mUrlTextAfterSuggestionsReceived.trim());
    }

    private @Nullable AutocompleteMatch getSuggestionMatchForUrlText(String urlText) {
        if (areSuggestionsForUrlText(urlText)) {
            // Common case: the user typed something, received suggestions, then pressed enter.
            // This triggers the Default Match.
            return getDefaultMatch();
        } else {
            // Less common case: there are no valid omnibox suggestions. This can happen if the
            // user tapped the URL bar to dismiss the suggestions, then pressed enter. This can
            // also happen if the user presses enter before any suggestions have been received
            // from the autocomplete controller.
            // For Tab Search Overlay, do nothing if there are no matching suggestions so that
            // focus is not cleared and no web search navigation is performed.
            if (mAutocompleteInput != null
                    && mAutocompleteInput.getPageClassification()
                            == PageClassification.ANDROID_TAB_SEARCH_OVERLAY) {
                return null;
            }
            return mAutocomplete != null ? mAutocomplete.classify(urlText) : null;
            // If urlText couldn't be classified, bail.
        }
    }

    /**
     * Loads the specified omnibox suggestion.
     *
     * @param matchIndex The position of the selected omnibox suggestion.
     * @param suggestion The suggestion selected.
     * @param url The URL to load.
     * @param inputStart The timestamp the input was started.
     * @param openInNewTab Whether the suggestion will be loaded in a new tab. If {@code true}, the
     *     suggestion will be loaded in a new tab. If {@code false}, the suggestion will be loaded
     *     in the current tab.
     * @param openInNewWindow Whether the URL will be loaded in a new window. If {@code true}, the
     *     URL will be loaded in a new window. If {@code false}, The URL will be loaded in the
     *     current window.
     *     <p>The current {@link AutocompleteInput} text is used as the text that produced {@code
     *     suggestion}.
     */
    @VisibleForTesting
    /* package */ void loadUrlForOmniboxMatch(
            int matchIndex,
            AutocompleteMatch suggestion,
            GURL url,
            long inputStart,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground) {
        if (!isInInputSession()) return;
        loadUrlForOmniboxMatch(
                matchIndex,
                suggestion,
                url,
                inputStart,
                openInNewTab,
                openInNewWindow,
                openInBackground,
                assumeNonNull(mAutocompleteInput).getTextForAutocomplete());
    }

    /**
     * Same as above, with the text that produced {@code suggestion}. Use it when that text may not
     * be the current {@link AutocompleteInput} text, e.g. for pasted text.
     *
     * @param inputText The text that the user typed or pasted.
     */
    private void loadUrlForOmniboxMatch(
            int matchIndex,
            AutocompleteMatch suggestion,
            GURL url,
            long inputStart,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground,
            String inputText) {
        if (!isInInputSession()) return;

        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.loadUrlFromOmniboxMatch")) {
            OmniboxMetrics.recordFocusToOpenTime(
                    System.currentTimeMillis()
                            - assumeNonNull(mAutocompleteInput).getUrlFocusTime());

            // Check the match URL before updateSuggestionUrlIfNeeded() rewrites it.
            final boolean urlTypedWithHttpScheme =
                    isTypedExplicitHttpUrl(suggestion, url, inputText);

            url = updateSuggestionUrlIfNeeded(suggestion, url);

            // loadUrl modifies AutocompleteController's state clearing the native
            // AutocompleteResults needed by onSuggestionsSelected. Therefore,
            // loadUrl should should be invoked last.
            int transition = suggestion.getTransition();
            int type = suggestion.getType();

            recordMetrics(suggestion, null, matchIndex, WindowOpenDisposition.CURRENT_TAB);
            if (type == OmniboxSuggestionType.URL_WHAT_YOU_TYPED
                    && mUrlBarEditingTextProvider.wasLastEditPaste()) {
                // It's important to use the page transition from the suggestion or we might end
                // up saving generated URLs as typed URLs, which would then pollute the subsequent
                // omnibox results. There is one special case where the suggestion text was pasted,
                // where we want the transition type to be LINK.

                transition = PageTransition.LINK;
            }

            if (isSuggestionLinkFromClipboard(suggestion)) {
                mDelegate.maybeShowDefaultBrowserPromo();
            }

            final int finalTransition = transition;
            FuseboxSessionState sessionState = mSessionState;
            ComposeboxQueryControllerBridge aimBridge = getAimBridgeForAdjustment();
            @ChromeNavigationInitiator
            Integer navigationInitiator =
                    getNavigationInitiatorForMatch(suggestion, aimBridge != null);
            Callback<GURL> onUrlReady =
                    (finalUrl) -> {
                        if (mSessionState != sessionState || GURL.isEmptyOrInvalid(finalUrl)) {
                            return;
                        }
                        mOmniboxFocusResultedInNavigation = true;
                        finishLoadUrlForOmniboxMatch(
                                suggestion,
                                finalUrl,
                                inputStart,
                                openInNewTab,
                                openInNewWindow,
                                openInBackground,
                                finalTransition,
                                urlTypedWithHttpScheme,
                                navigationInitiator);
                    };

            adjustGurlWithBridge(aimBridge, url, onUrlReady);
        }
    }

    private void loadUrlAttachmentsOnly(
            long eventTime,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground) {
        @Nullable FuseboxSessionState sessionState = mSessionState;
        Callback<GURL> onUrlReady =
                (finalUrl) -> {
                    if (mSessionState != sessionState || GURL.isEmptyOrInvalid(finalUrl)) return;
                    mOmniboxFocusResultedInNavigation = true;
                    mDelegate.loadUrl(
                            new OmniboxLoadUrlParams.Builder(
                                            finalUrl.getSpec(), PageTransition.TYPED)
                                    .setInputStartTimestamp(eventTime)
                                    .setOpenInNewTab(openInNewTab)
                                    .setOpenInNewWindow(openInNewWindow)
                                    .setOpenInBackground(openInBackground)
                                    .setNavigationInitiator(
                                            ChromeNavigationInitiator.OMNIBOX_AI_MODE)
                                    .build());
                    mHandler.post(this::finishInteraction);
                };
        adjustGurlForRequestType(GURL.emptyGURL(), onUrlReady);
    }

    private @Nullable ComposeboxQueryControllerBridge getAimBridgeForAdjustment() {
        if (!isInInputSession()
                || ToolModeUtils.isConventionalRequest(mAutocompleteInput.getRequestType())) {
            return null;
        }
        return mSessionState.getComposeboxQueryControllerBridge();
    }

    private static @Nullable @ChromeNavigationInitiator Integer getNavigationInitiatorForMatch(
            AutocompleteMatch suggestion, boolean isAimUrlAdjustment) {
        if (isAimUrlAdjustment) {
            return ChromeNavigationInitiator.OMNIBOX_AI_MODE;
        }
        return switch (suggestion.getTransition() & PageTransition.CORE_MASK) {
            case PageTransition.TYPED -> ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT;
            case PageTransition.GENERATED ->
                    ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE;
            default -> null;
        };
    }

    /**
     * Potentially adjust the given URL based on the input state, and invoke the callback with that
     * URL.
     *
     * @param url The base {@link GURL} to potentially be adjusted.
     * @param callback The callback to be invoked with the potentially adjusted URL.
     */
    @VisibleForTesting
    /* package */ void adjustGurlForRequestType(GURL url, Callback<GURL> callback) {
        adjustGurlWithBridge(getAimBridgeForAdjustment(), url, callback);
    }

    private void adjustGurlWithBridge(
            @Nullable ComposeboxQueryControllerBridge bridge, GURL url, Callback<GURL> callback) {
        int generation = ++mAdjustGurlGeneration;
        if (bridge == null) {
            callback.onResult(url);
            return;
        }
        bridge.getAimUrlFromInputState(
                url,
                finalUrl -> {
                    if (mAdjustGurlGeneration != generation) return;
                    callback.onResult(finalUrl);
                });
    }

    private void finishLoadUrlForOmniboxMatch(
            AutocompleteMatch suggestion,
            GURL url,
            long inputStart,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground,
            int transition,
            boolean urlTypedWithHttpScheme,
            @Nullable @ChromeNavigationInitiator Integer navigationInitiator) {
        try (TraceEvent e =
                TraceEvent.scoped("AutocompleteMediator.finishLoadUrlForOmniboxMatch")) {
            if (suggestion.isExtensionMatch()) {
                Tab tab = mDataProvider.getTab();
                WebContents webContents = tab != null ? tab.getWebContents() : null;
                if (webContents != null) {
                    @WindowOpenDisposition.EnumType
                    int disposition = WindowOpenDisposition.CURRENT_TAB;
                    if (openInNewWindow) {
                        disposition = WindowOpenDisposition.NEW_WINDOW;
                    } else if (openInNewTab) {
                        disposition =
                                openInBackground
                                        ? WindowOpenDisposition.NEW_BACKGROUND_TAB
                                        : WindowOpenDisposition.NEW_FOREGROUND_TAB;
                    }
                    ExtensionUi.onOmniboxExtensionInputEntered(
                            webContents, url.getSpec(), disposition);
                }
                // Dismiss the suggestions list and clear focus immediately. This is an extension
                // match, so an event is fired to the extension rather than having any kind of
                // page navigation.
                finishInteraction();
                return;
            }

            // Kick off an action to clear focus and dismiss the suggestions list.
            // This normally happens when the target site loads and focus is moved to the
            // webcontents. On Android T we occasionally observe focus events to be lost, resulting
            // with Suggestions list obscuring the view.
            var autocompleteLoadCallback =
                    new AutocompleteLoadCallback() {
                        @Override
                        public void onLoadUrl(LoadUrlParams params, LoadUrlResult loadUrlResult) {
                            if (loadUrlResult.navigationHandle != null) {
                                if (mAutocomplete != null) {
                                    mAutocomplete.createNavigationObserver(
                                            loadUrlResult.navigationHandle, suggestion);
                                }
                            }
                        }
                    };

            mDelegate.loadUrl(
                    new OmniboxLoadUrlParams.Builder(url.getSpec(), transition)
                            .setInputStartTimestamp(inputStart)
                            .setPostData(suggestion.getPostData())
                            .setOpenInNewTab(openInNewTab)
                            .setOpenInNewWindow(openInNewWindow)
                            .setOpenInBackground(openInBackground)
                            .setExtraHeaders(suggestion.getExtraHeaders())
                            .setAutocompleteLoadCallback(autocompleteLoadCallback)
                            .setIsRecentlyClosedTab(
                                    suggestion.getType()
                                            == OmniboxSuggestionType.RECENTLY_CLOSED_TAB)
                            .setUrlTypedWithHttpScheme(urlTypedWithHttpScheme)
                            .setNavigationInitiator(navigationInitiator)
                            .build());

            mHandler.post(this::finishInteraction);
        }
    }

    /**
     * Uses the provided voice search query to generate a URL, and then loads that URL. Works even
     * when no session is active (e.g., via NTP fakebox), so long as the fallback profile is
     * provided.
     *
     * @param query The voice search query used to generate the URL to load.
     * @param fallbackProfile Profile to use for URL generation and classification if not in a
     *     session.
     */
    /* package */ void loadUrlFromVoice(String query, @Nullable Profile fallbackProfile) {
        // TODO(b/542187860) Preferably, we avoid using a fallback profile by always initializing
        // a session before this function is called.
        final Profile profile;
        final @AutocompleteRequestType int requestType;
        final @Nullable AutocompleteController autocomplete;

        if (!isInInputSession()) {
            if (fallbackProfile == null) return;
            profile = fallbackProfile;
            autocomplete = AutocompleteController.getForProfile(profile);
            requestType = AutocompleteRequestType.SEARCH;
        } else {
            @Nullable Profile sessionProfile = mSessionState.getProfile();
            if (sessionProfile == null) return;
            profile = sessionProfile;
            autocomplete = mAutocomplete;
            requestType = mAutocompleteInput.getRequestType();
        }

        @Nullable AutocompleteMatch match =
                autocomplete != null ? autocomplete.classify(query) : null;

        @Nullable GURL directUrl =
                ToolModeUtils.isAimRequest(requestType)
                        ? null
                        : OmniboxUrlUtils.getDirectVoiceNavigationUrl(match);
        GURL url =
                directUrl != null
                        ? directUrl
                        : TemplateUrlServiceFactory.getForProfile(profile)
                                .getUrlForVoiceSearchQuery(query);
        if (GURL.isEmptyOrInvalid(url)) return;

        @Nullable FuseboxSessionState sessionState = mSessionState;
        ComposeboxQueryControllerBridge aimBridge = getAimBridgeForAdjustment();
        @ChromeNavigationInitiator int navigationInitiator;
        if (aimBridge != null) {
            navigationInitiator = ChromeNavigationInitiator.OMNIBOX_AI_MODE;
        } else if (directUrl != null) {
            navigationInitiator = ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT;
        } else {
            navigationInitiator = ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE;
        }
        boolean openInNewTab = shouldOpenAimRequestInNewTab();
        adjustGurlWithBridge(
                aimBridge,
                url,
                finalUrl -> {
                    if (mSessionState != sessionState || GURL.isEmptyOrInvalid(finalUrl)) return;
                    finishLoadUrlFromVoice(finalUrl, openInNewTab, navigationInitiator);
                });
    }

    private void finishLoadUrlFromVoice(
            GURL url, boolean openInNewTab, @ChromeNavigationInitiator int navigationInitiator) {
        mDelegate.loadUrl(
                new OmniboxLoadUrlParams.Builder(url.getSpec(), PageTransition.TYPED)
                        .setOpenInNewTab(openInNewTab)
                        .setNavigationInitiator(navigationInitiator)
                        .build());
    }

    private boolean shouldOpenAimRequestInNewTab() {
        if (!OmniboxFeatures.isAimOpenInNewTabEnabled()
                || OmniboxCapabilities.isDesktopPlatform()
                || !isInInputSession()) {
            return false;
        }
        boolean isAimRequest = ToolModeUtils.isAimRequest(mAutocompleteInput.getRequestType());
        boolean isNtp = OmniboxUrlUtils.isNtpUrl(mDataProvider.getCurrentGurl());
        return isAimRequest && !isNtp;
    }

    /**
     * Sends a zero suggest request to the server in order to pre-populate the result cache.
     *
     * <p>This call must be static to guarantee no dependency on AutocompleteMediator's internal
     * state, specifically this method must not depend on mAutocomplete being available.
     *
     * @param profile The profile to prefetch ZPS for.
     * @param dataProvider Context describing page to prefetch ZPS for.
     */
    /* package */ static void startPrefetch(Profile profile, LocationBarDataProvider dataProvider) {
        if (dataProvider.isLoading()) return;

        var autocomplete = AutocompleteController.getForProfile(profile);
        if (autocomplete == null) return;

        AutocompleteInput input =
                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP)
                        .setPageClassification(dataProvider.getPageClassification(true))
                        .setPageUrl(dataProvider.getCurrentGurl())
                        .setPageTitle(dataProvider.getTitle());
        PostTask.postTask(
                TaskTraits.UI_BEST_EFFORT,
                () -> autocomplete.startPrefetch(dataProvider.getWebContents(), input));
    }

    /**
     * Triggers prewarming on focus when focus-time zero-suggest prefetch is skipped, preserving the
     * {@code PrewarmZeroSuggestTrigger} experiment behavior without issuing a duplicate ZPS
     * prefetch.
     *
     * <p>This call must be static to guarantee no dependency on AutocompleteMediator's internal
     * state, specifically this method must not depend on mAutocomplete being available.
     *
     * @param profile The profile to prewarm for.
     * @param dataProvider Context describing page to prewarm for.
     */
    static void maybeStartPrewarm(Profile profile, LocationBarDataProvider dataProvider) {
        if (dataProvider.isLoading()
                || !PreloadingFeatureMap.getInstance().shouldPrewarmOnZeroSuggest()) {
            return;
        }

        var autocomplete = AutocompleteController.getForProfile(profile);
        if (autocomplete == null) return;

        PostTask.postTask(
                TaskTraits.UI_BEST_EFFORT,
                () -> {
                    WebContents webContents = dataProvider.getWebContents();
                    if (webContents != null && !webContents.isDestroyed()) {
                        autocomplete.startPrewarm(webContents);
                    }
                });
    }

    /** Update whether the Omnibox session is active. */
    @VisibleForTesting
    void propagateOmniboxSessionStateChange(boolean isActive) {
        boolean wasActive = mListPropertyModel.get(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE);

        if (isActive != wasActive) {
            // Determine if a left margin should be applied to the suggestions list. It is the
            // responsibility of the AutocompleteMediator to evaluate whether the current omnibox
            // instance is for the main browser and whether Vertical Tabs is enabled. If enabled,
            // it inflates a left side panel which shifts the main browser page, including the
            // omnibox, by an offset amount. An edge case exists for Tab Search (which embeds an
            // omnibox) when its entry point in the Vertical Tabs panel is clicked, causing it to
            // inflate a floating container and overlay on top of Vertical Tabs when shown. This
            // embedded omnibox is inflated via SearchActivity rather than ToolbarManager (main
            // browser). Ensure that this use case does not have a left margin.
            if (isActive) {
                updateLeftSideUiMargin();
            }
            mListPropertyModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, isActive);
            mIgnoreOmniboxItemSelection |= isActive;
            if (mOmniboxSuggestionsVisualStateObserver != null) {
                mOmniboxSuggestionsVisualStateObserver.onOmniboxSessionStateChange(isActive);
            }
        }
    }

    private void updateLeftSideUiMargin() {
        boolean applyMargin =
                mUiOverrides.isMainBrowserOmnibox()
                        && VerticalTabUtils.isVerticalTabsEnabled(mContext);
        mListPropertyModel.set(
                SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR, applyMargin);
        if (mSideUiStateProvider != null) {
            updateLeftSideBarMarginPx(mSideUiStateProvider.getCurrentSideUiSpecs());
        }
    }

    private void setSideUiStateProvider(@Nullable SideUiStateProvider provider) {
        if (provider == mSideUiStateProvider) return;

        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.removeObserver(this);
        }
        mSideUiStateProvider = provider;
        if (provider != null) provider.addObserver(this);
        updateLeftSideUiMargin();
    }

    @Override
    public void onSideUiSpecsChangeStarted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        updateLeftSideBarMarginPx(sideUiSpecs);
    }

    @Override
    public void onSideUiSpecsChangeCompleted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {}

    /**
     * Updates the suggestions list's left margin to account for the given {@link SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     */
    private void updateLeftSideBarMarginPx(SideUiSpecs sideUiSpecs) {
        int leftMarginPx = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        if (mLeftSideUiMarginPx != leftMarginPx) {
            mLeftSideUiMarginPx = leftMarginPx;
            mListPropertyModel.set(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX, leftMarginPx);
        }
    }

    /**
     * Clear the list of suggestions.
     *
     * <p>This call is used to terminate the Autocomplete session and hide the suggestions list
     * while the Omnibox session is active.
     *
     * <p>This call *does not* terminate the Omnibox session.
     *
     * @see the {@link AutocompleteController#stop(boolean)}
     */
    @VisibleForTesting
    void clearSuggestions() {
        stopAutocomplete(AutocompleteStopReason.CLOBBERED);
        dismissDeleteDialog(DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

        mDropdownViewInfoListManager.clear();
        mAutocompleteResult = null;
        mUrlTextAfterSuggestionsReceived = null;
    }

    /**
     * Signals the autocomplete controller to stop generating omnibox suggestions and cancels the
     * queued task to start the autocomplete controller, if any.
     *
     * @param stopReason The reason to stop autocomplete. If {@link
     *     AutocompleteStopReason#CLOBBERED} is passed, the most recent autocomplete results will be
     *     cleared.
     */
    @VisibleForTesting
    void stopAutocomplete(@AutocompleteStopReason int stopReason) {
        if (!isInInputSession()) return;
        mAutocomplete.stop(stopReason);
        // All suggestions are now removed.
        cancelAutocompleteRequests();
    }

    /**
     * Initialize the AutocompleteInput with the data from the active tab. This method is invoked
     * every time the new Omnibox session is started.
     */
    @VisibleForTesting
    void updateModel() {
        if (!isInInputSession()) return;
        mListPropertyModel.set(
                SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE,
                PageClassificationUtils.isHubOrTabSearch(mAutocompleteInput.getPageClassification())
                        // The popover contains UI elements other than suggestions, e.g. the omnibox
                        // itself and must always remain visible.
                        || getFuseboxLayoutMode() == FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mListPropertyModel.set(
                SuggestionListProperties.IS_LARGE_SCREEN,
                !mUiOverrides.isForcedPhoneStyleOmnibox()
                        && DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext)
                        && mContext.getResources().getConfiguration().screenWidthDp
                                >= DeviceFormFactor.MINIMUM_TABLET_WIDTH_DP);
    }

    /** Trigger autocomplete for the given query. */
    void startAutocompleteForQuery(String query) {
        assert isInInputSession();

        if (!isInInputSession()) return;
        stopAutocomplete(AutocompleteStopReason.INACTIVITY);
        mAutocompleteInput.setUserText(query);
        mAutocomplete.start(
                mSessionState.getContextualTasksWebContents(), mAutocompleteInput, -1, false);
    }

    /**
     * Respond to Suggestion list height change and update list of presented suggestions.
     *
     * <p>This typically happens as a result of soft keyboard being shown or hidden.
     *
     * @param newHeight New height of the suggestion list in pixels.
     */
    public void onSuggestionDropdownHeightChanged(@Px int newHeight) {
        // Report the dropdown height whenever we intend to - or do show soft keyboard. This
        // addresses cases where hardware keyboard is attached to a device, or where user explicitly
        // called the keyboard back after we hid it.
        if (mDelegate.isKeyboardActive()) {
            int suggestionHeight =
                    mResourceProvider.getDimen(R.dimen.omnibox_suggestion_content_height);
            if (!isInInputSession()) return;
            mAutocomplete.onSuggestionDropdownHeightChanged(newHeight, suggestionHeight);
        }
    }

    @Override
    public void onSuggestionDropdownScroll() {
        if (mAutocompleteInput == null) return;
        mAutocompleteInput.setSuggestionsListScrolled();
        mDelegate.setKeyboardVisibility(false);
    }

    /**
     * Called whenever a navigation happens from the omnibox to record metrics about the user's
     * interaction with the omnibox.
     *
     * @param match the selected AutocompleteMatch
     * @param suggestionLine the index of the suggestion line that holds selected match
     * @param disposition the window open disposition
     * @param action the OmniboxAction associated with the suggestion
     */
    private void recordMetrics(
            AutocompleteMatch match,
            @Nullable OmniboxAction action,
            int suggestionLine,
            int disposition) {
        try (TraceEvent e = TraceEvent.scoped("AutocompleteMediator.recordMetrics")) {
            if (mAutocompleteResult == null) return;
            assert isInInputSession();

            mNavigationPrefetcher.onSuggestionOpened(match);

            GURL currentPageUrl = mAutocompleteInput.getPageUrl();
            long elapsedTimeSinceModified = getElapsedTimeSinceInputChange();
            int autocompleteLength =
                    mUrlBarEditingTextProvider.getTextWithAutocomplete().length()
                            - mAutocompleteInput.getUserText().length();

            if (mAutocomplete != null) {
                mAutocomplete.onSuggestionSelected(
                        mSessionState.getContextualTasksWebContents(),
                        match,
                        suggestionLine,
                        disposition,
                        currentPageUrl,
                        mAutocompleteInput.getPageClassification(),
                        elapsedTimeSinceModified,
                        autocompleteLength,
                        action);
            }
        }
    }

    @Override
    public void onSuggestionDropdownOverscrolledToTop() {
        mDelegate.setKeyboardVisibility(true);
    }

    /**
     * @return elapsed time (in milliseconds) since last input or -1 if user has chosen a
     *     zero-prefix suggestion.
     */
    private long getElapsedTimeSinceInputChange() {
        return mNewOmniboxEditSessionTimestamp > 0
                ? (SystemClock.elapsedRealtime() - mNewOmniboxEditSessionTimestamp)
                : -1;
    }

    /**
     * Schedule Autocomplete action for execution once the location bar has had a chance to repaint
     * with the newly typed characters. Each Autocomplete action posted here will cancel any
     * previously posted Autocomplete action, ensuring that the actions don't compete against each
     * other and that multiple edits arriving within the deferral window are coalesced into a single
     * request.
     *
     * <p>With {@link OmniboxFeatures#isPostFrameAutocompleteStartEnabled()} false, the action is
     * deferred by a fixed {@link #OMNIBOX_SUGGESTION_START_DELAY_MS}. Otherwise the action runs
     * right after the next frame has been produced: Choreographer frame callbacks run in the
     * animation phase of a frame, i.e. before that frame's layout and draw traversal, so posting
     * the request to the Handler from within the callback places it behind the traversal in the
     * message queue. Running the action directly inside the frame callback would instead execute it
     * before the new text is drawn and put the autocomplete work on the frame's critical path. This
     * is equivalent to {@code View.postOnAnimation(() -> view.post(request))} without requiring a
     * View reference.
     *
     * <p>This call should only be used for regular suggest flows. Do not post arbitrary tasks here.
     *
     * @param action Autocomplete action to execute.
     */
    private void postAutocompleteRequest(Runnable action) {
        if (!isInInputSession()) return;

        // TODO(crbug.com/475620206) carefully reenable and chase down any cases where the
        // input session restarts may lead to unnecessary, redundant autocomplete requests.
        // This assert shows good optimization opportunities, not real bugs, but leads to
        // unfortunate reverts of relevant changes.
        // Facilitate detection of Autocomplete actions being scheduled from an Autocomplete action.
        // static boolean mIsExecutingAutocompleteAction;
        // assert !mIsExecutingAutocompleteAction : "Don't schedule recurring autocomplete action";

        cancelAutocompleteRequests();
        Runnable request =
                new Runnable() {
                    @Override
                    public void run() {
                        // TODO(crbug.com/475620206) carefully reenable.
                        // mIsExecutingAutocompleteAction = true;
                        action.run();
                        // mIsExecutingAutocompleteAction = false;
                        // Release completed Runnable, unless the action itself scheduled a new
                        // request (re-entrantly), in which case that request now owns the slot.
                        if (mCurrentAutocompleteRequest == this) {
                            mCurrentAutocompleteRequest = null;
                        }
                    }
                };
        mCurrentAutocompleteRequest = request;

        if (OmniboxFeatures.isPostFrameAutocompleteStartEnabled()) {
            Choreographer.getInstance().postFrameCallback(mPostAutocompleteRequestAfterFrame);
        } else {
            mHandler.postDelayed(request, OMNIBOX_SUGGESTION_START_DELAY_MS);
        }
    }

    /** Cancel any pending autocomplete actions. */
    private void cancelAutocompleteRequests() {
        stopMeasuringSuggestionRequestToUiModelTime();
        if (OmniboxFeatures.isPostFrameAutocompleteStartEnabled()) {
            Choreographer.getInstance().removeFrameCallback(mPostAutocompleteRequestAfterFrame);
        }
        if (mCurrentAutocompleteRequest != null) {
            mHandler.removeCallbacks(mCurrentAutocompleteRequest);
        }
        mCurrentAutocompleteRequest = null;
    }

    /**
     * Start measuring time between - the request for suggestions and - the suggestions UI model
     * being built. This should be invoked right before we issue a request for suggestions.
     */
    private void startMeasuringSuggestionRequestToUiModelTime() {
        mLastSuggestionRequestTime = SystemClock.uptimeMillis();
        mFirstSuggestionListModelCreatedTime = null;
    }

    /**
     * Measure the time it took to build Suggestions UI model. The time is measured since the moment
     * suggestions were requested. Two histograms are recorded by this method:
     *
     * <ul>
     *   <li>Omnibox.SuggestionList.RequestToUiModel.First for the first reply associated with the
     *       request and
     *   <li>Omnibox.SuggestionList.RequestToUiModel.Last for the final reply associated with the
     *       request.
     * </ul>
     *
     * Any other replies that happen meantime are ignored and are accounted for by the last/final
     * measurement.
     *
     * @param isFinal whether the measurement is for the final suggestions repsponse
     */
    private void measureSuggestionRequestToUiModelTime(boolean isFinal) {
        if (mLastSuggestionRequestTime == null) return;

        if (mFirstSuggestionListModelCreatedTime == null) {
            mFirstSuggestionListModelCreatedTime = SystemClock.uptimeMillis();
            OmniboxMetrics.recordSuggestionRequestToModelTime(
                    /* isFirst= */ true,
                    mFirstSuggestionListModelCreatedTime - mLastSuggestionRequestTime);
        }

        if (isFinal) {
            OmniboxMetrics.recordSuggestionRequestToModelTime(
                    /* isFirst= */ false, SystemClock.uptimeMillis() - mLastSuggestionRequestTime);
            stopMeasuringSuggestionRequestToUiModelTime();
        }
    }

    /** Cancel any measurements related to the time it takes to build Suggestions UI model. */
    private void stopMeasuringSuggestionRequestToUiModelTime() {
        mLastSuggestionRequestTime = null;
        mFirstSuggestionListModelCreatedTime = null;
    }

    @VisibleForTesting
    SuggestionsListAnimation initializeAnimationDriver() {
        return new UnsyncedSuggestionsListAnimation(
                mListPropertyModel,
                () -> propagateOmniboxSessionStateChange(mAutocompleteInput != null),
                mDelegate::isToolbarBottomAnchored,
                mEmbedder::getVerticalTranslationForAnimation,
                this::shouldAnimateFuseboxPopover,
                mContext);
    }

    private void onToolbarPositionChanged() {
        if (isInInputSession()) {
            // Hacky solution: rebuild the list if we're active when the position changes,
            // triggering recalculation of refine arrow icon. TODO(http://crbug.com/446058347):
            // refactor to enable updates to the icon property of the model once the list is already
            // built.
            onInputChanged();
        }
    }

    /**
     * @see FuseboxAttachmentChangeListener#onAttachmentListChanged()
     */
    @Override
    public void onAttachmentListChanged() {
        if (!isInInputSession()) return;
        // Re-request ZPS in the event of attachments being removed/replaced.
        onInputChanged();
    }

    /**
     * @see FuseboxAttachmentChangeListener#onAttachmentUploadStatusChanged()
     */
    @Override
    public void onAttachmentUploadStatusChanged() {
        if (!isInInputSession()) return;

        // Re-request ZPS in the event of new attachments being uploaded.
        onInputChanged();
    }

    @Override
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        if (hasUnreliableTopResumedSignal()) return;

        mActivityWindowFocused = isTopResumedActivity;
        boolean showSuggestionsContainer = isTopResumedActivity;

        if (isInInputSession()) {
            boolean isHubOrTabSearch =
                    PageClassificationUtils.isHubOrTabSearch(
                            mAutocompleteInput.getPageClassification());

            // Always set the window activity focused property to true for hub search so that the
            // dropdown container persists when search activity is dismissed.
            // TODO(crbug.com/390011136): Find a better way to create a seamless animation when
            // exiting hub search that dismisses the URL bar and suggestions list together.
            showSuggestionsContainer |= isHubOrTabSearch;

            if (isTopResumedActivity) {
                installAutocompleteObservers();
                onInputChanged();
            } else if (!isHubOrTabSearch) {
                // Hub and Tab Search manage their own dismissal lifecycle and retain observers
                // and requests when inactive in multi-window mode or across window transitions.
                dismissDeleteDialog(DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);
                stopAutocomplete(AutocompleteStopReason.CLOBBERED);
                removeAutocompleteObservers();
            }
        }

        // TODO(crbug.com/390011136): Find a better / more appropriate name for this property. It is
        // a misnomer: this property doesn't reflect activity window focus, but the intent to show
        // the suggestions list container.
        mListPropertyModel.set(
                SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, showSuggestionsContainer);
    }

    /**
     * @return Whether there is currently an active omnibox session, regardless of whether the
     *     current activity window is active.
     */
    @EnsuresNonNullIf(
            value = {"mAutocompleteInput", "mSessionState", "mAutocomplete"},
            result = true)
    /* package */ boolean isInInputSession() {
        return mSessionState != null && mAutocompleteInput != null && mAutocomplete != null;
    }

    private void setFuseboxAttachmentModelList(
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
     * Returns whether the current device is known to have unreliable {@link
     * Activity#onTopResumedActivityChanged(boolean)} signaling (Xiaomi and vivo devices), which can
     * prevent the Omnibox suggestions list from showing up (https://crbug.com/553658291,
     * https://crbug.com/590200905).
     */
    private static boolean hasUnreliableTopResumedSignal() {
        return "xiaomi".equalsIgnoreCase(Build.MANUFACTURER)
                || "vivo".equalsIgnoreCase(Build.MANUFACTURER);
    }

    private boolean hasAttachments() {
        if (!isInInputSession()) return false;
        FuseboxAttachmentModelList attachments = mSessionState.getFuseboxAttachmentModelList();
        return attachments != null && !attachments.isEmpty();
    }

    /** Returns the current AutocompleteInput instance. */
    @Nullable AutocompleteInput getAutocompleteInputForTesting() {
        return mAutocompleteInput;
    }

    /** Returns whether Omnibox session is active (the user is interacting with the Omnibox). */
    boolean isOmniboxSessionActiveForTesting() {
        return isInInputSession();
    }

    /** Returns the current Animation Driver instance. */
    SuggestionsListAnimation getAnimationDriverForTesting() {
        return mAnimationDriver;
    }
}
