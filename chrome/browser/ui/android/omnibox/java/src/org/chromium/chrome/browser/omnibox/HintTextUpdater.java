// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import android.graphics.Paint;
import android.graphics.Paint.FontMetricsInt;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.ImageSpan;

import org.chromium.base.Callback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineNameObserver;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.ModelConfigProto.ModelConfig;
import org.chromium.components.omnibox.ToolConfigProto.ToolConfig;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.ToolModeUtils;
import org.chromium.components.search_engines.AiModeButtonUiConfig;

/**
 * Handles tracking updates and calculating the visual and accessibility hint text for the omnibox.
 * Accepts callbacks to push updated text back to the client.
 */
@NullMarked
public class HintTextUpdater implements LocationBarDataProvider.Observer {
    private final OmniboxResourceProvider mResourceProvider;
    private final LocationBarDataProvider mLocationBarDataProvider;
    private final LocationBarEmbedderUiOverrides mEmbedderUiOverrides;
    private final Callback<CharSequence> mUpdateHintTextCallback;
    private final Callback<@Nullable CharSequence> mUpdateAccessibilityHintTextCallback;
    private final MonotonicObservableSupplier<SearchEngineService> mSearchEngineServiceSupplier;
    private final FuseboxCoordinator mFuseboxCoordinator;
    private final NonNullObservableSupplier<Boolean> mActivationChipVisibilitySupplier;
    private final NonNullObservableSupplier<Boolean> mActivationChipSelectedSupplier;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final SearchEngineNameObserver mSearchEngineNameObserver = this::updateHintText;
    private final Callback<@Nullable AiModeButtonUiConfig> mAiModeButtonUiConfigObserver =
            _ -> updateHintText();
    private final Callback<@AutocompleteRequestType Integer> mAutocompleteRequestTypeObserver =
            _ -> updateHintText();
    private final Callback<@Nullable SiteSearchData> mSiteSearchDataObserver =
            _ -> updateHintText();
    private final Callback<SearchEngineService> mSearchEngineServiceObserver =
            this::onSearchEngineServiceChanged;
    private final Callback<@FuseboxState Integer> mFuseboxStateObserver = _ -> updateHintText();
    private final Callback<@FuseboxLayoutMode Integer> mFuseboxLayoutModeObserver =
            _ -> updateHintText();
    private final Callback<Boolean> mActivationChipVisibilityObserver = _ -> updateHintText();
    private final Callback<Boolean> mActivationChipSelectedObserver = _ -> updateHintText();
    private final Callback<Profile> mProfileObserver = _ -> updateHintText();
    private final Callback<String> mUserTextObserver = _ -> updateHintText();
    private final Callback<@DisplayState Integer> mDisplayStateObserver = _ -> updateHintText();
    private final Callback<InputState> mInputStateObserver = _ -> updateHintText();
    private final Callback<@FulfillmentMode Integer> mFulfillmentModeObserver =
            _ -> updateHintText();

    private @Nullable SearchEngineService mSearchEngineService;
    private @Nullable AutocompleteInput mCurrentInput;
    private @Nullable ComposeboxQueryControllerBridge mObservedBridge;
    private @Nullable NonNullObservableSupplier<@FulfillmentMode Integer>
            mObservedFulfillmentModeSupplier;
    private boolean mAimHintShownThisSession;

    public HintTextUpdater(
            OmniboxResourceProvider resourceProvider,
            LocationBarDataProvider locationBarDataProvider,
            LocationBarEmbedderUiOverrides embedderUiOverrides,
            MonotonicObservableSupplier<SearchEngineService> searchEngineServiceSupplier,
            FuseboxCoordinator fuseboxCoordinator,
            NonNullObservableSupplier<Boolean> activationChipVisibilitySupplier,
            NonNullObservableSupplier<Boolean> activationChipSelectedSupplier,
            MonotonicObservableSupplier<Profile> profileSupplier,
            Callback<CharSequence> updateHintTextCallback,
            Callback<@Nullable CharSequence> updateAccessibilityHintTextCallback) {
        mResourceProvider = resourceProvider;
        mLocationBarDataProvider = locationBarDataProvider;
        mEmbedderUiOverrides = embedderUiOverrides;
        mSearchEngineServiceSupplier = searchEngineServiceSupplier;
        mFuseboxCoordinator = fuseboxCoordinator;
        mActivationChipVisibilitySupplier = activationChipVisibilitySupplier;
        mActivationChipSelectedSupplier = activationChipSelectedSupplier;
        mProfileSupplier = profileSupplier;
        mUpdateHintTextCallback = updateHintTextCallback;
        mUpdateAccessibilityHintTextCallback = updateAccessibilityHintTextCallback;
        mLocationBarDataProvider.addObserver(this);

        mSearchEngineServiceSupplier.addSyncObserver(mSearchEngineServiceObserver);
        mFuseboxCoordinator.getFuseboxStateSupplier().addSyncObserver(mFuseboxStateObserver);
        mFuseboxCoordinator
                .getFuseboxLayoutModeSupplier()
                .addSyncObserver(mFuseboxLayoutModeObserver);
        mActivationChipVisibilitySupplier.addSyncObserver(mActivationChipVisibilityObserver);
        mActivationChipSelectedSupplier.addSyncObserver(mActivationChipSelectedObserver);
        mProfileSupplier.addSyncObserver(mProfileObserver);

        updateHintText();
    }

    /** Clean up resources used by this class. */
    public void destroy() {
        mLocationBarDataProvider.removeObserver(this);
        mSearchEngineServiceSupplier.removeObserver(mSearchEngineServiceObserver);
        if (mSearchEngineService != null) {
            mSearchEngineService.removeSearchEngineNameObserver(mSearchEngineNameObserver);
            mSearchEngineService
                    .getAiModeButtonUiConfigSupplier()
                    .removeObserver(mAiModeButtonUiConfigObserver);
        }
        mFuseboxCoordinator.getFuseboxStateSupplier().removeObserver(mFuseboxStateObserver);
        mFuseboxCoordinator
                .getFuseboxLayoutModeSupplier()
                .removeObserver(mFuseboxLayoutModeObserver);
        mActivationChipVisibilitySupplier.removeObserver(mActivationChipVisibilityObserver);
        mActivationChipSelectedSupplier.removeObserver(mActivationChipSelectedObserver);
        mProfileSupplier.removeObserver(mProfileObserver);
        endInput();
    }


    /**
     * Begins a new input session.
     *
     * @param input The input for the current session.
     */
    public void beginInput(AutocompleteInput input) {
        if (mCurrentInput != null) {
            endInput();
        }
        mCurrentInput = input;
        mCurrentInput.getRequestTypeSupplier().addSyncObserver(mAutocompleteRequestTypeObserver);
        mCurrentInput.getSiteSearchDataSupplier().addSyncObserver(mSiteSearchDataObserver);
        mCurrentInput.getUserTextSupplier().addSyncObserver(mUserTextObserver);
        mCurrentInput.getDisplayStateSupplier().addSyncObserver(mDisplayStateObserver);
        observeFulfillmentMode(FuseboxSessionState.from(mLocationBarDataProvider));
        observeInputState(getComposeboxQueryControllerBridge());
        updateHintText();
    }

    /** Ends the current input session. */
    public void endInput() {
        if (mCurrentInput != null) {
            mCurrentInput.getRequestTypeSupplier().removeObserver(mAutocompleteRequestTypeObserver);
            mCurrentInput.getSiteSearchDataSupplier().removeObserver(mSiteSearchDataObserver);
            mCurrentInput.getUserTextSupplier().removeObserver(mUserTextObserver);
            mCurrentInput.getDisplayStateSupplier().removeObserver(mDisplayStateObserver);
        }
        observeFulfillmentMode(null);
        observeInputState(null);
        dismissAimHintIph();
        mCurrentInput = null;
        updateHintText();
    }

    @Override
    public void onTitleChanged() {
        updateHintText();
    }

    /**
     * Observes the session's {@link FulfillmentMode} so the hint switches between SRP and AI Mode
     * placeholders when routing changes without a request type change. Pass null to stop observing.
     */
    private void observeFulfillmentMode(@Nullable FuseboxSessionState session) {
        if (mObservedFulfillmentModeSupplier != null) {
            mObservedFulfillmentModeSupplier.removeObserver(mFulfillmentModeObserver);
        }
        mObservedFulfillmentModeSupplier =
                session != null ? session.getFulfillmentModeSupplier() : null;
        if (mObservedFulfillmentModeSupplier != null) {
            mObservedFulfillmentModeSupplier.addSyncObserver(mFulfillmentModeObserver);
        }
    }

    /**
     * Observes the {@link InputState} of {@code bridge} so the hint follows active model changes,
     * which do not otherwise change the request type. Pass null to stop observing.
     */
    private void observeInputState(@Nullable ComposeboxQueryControllerBridge bridge) {
        if (mObservedBridge != null) {
            mObservedBridge.getInputStateSupplier().removeObserver(mInputStateObserver);
        }
        mObservedBridge = bridge;
        if (mObservedBridge != null) {
            mObservedBridge.getInputStateSupplier().addSyncObserver(mInputStateObserver);
        }
    }

    /** Returns the session's bridge if it exposes an {@link InputState} supplier, else null. */
    private @Nullable ComposeboxQueryControllerBridge getComposeboxQueryControllerBridge() {
        FuseboxSessionState fuseboxSessionState =
                FuseboxSessionState.from(mLocationBarDataProvider);
        if (fuseboxSessionState == null) {
            return null;
        }

        ComposeboxQueryControllerBridge bridge =
                fuseboxSessionState.getComposeboxQueryControllerBridge();
        if (bridge == null || bridge.getInputStateSupplier() == null) {
            return null;
        }
        return bridge;
    }

    private void onSearchEngineServiceChanged(@Nullable SearchEngineService service) {
        if (mSearchEngineService != null) {
            mSearchEngineService.removeSearchEngineNameObserver(mSearchEngineNameObserver);
            mSearchEngineService
                    .getAiModeButtonUiConfigSupplier()
                    .removeObserver(mAiModeButtonUiConfigObserver);
        }
        mSearchEngineService = service;
        if (mSearchEngineService != null) {
            mSearchEngineService.addSearchEngineNameObserver(mSearchEngineNameObserver);
            mSearchEngineService
                    .getAiModeButtonUiConfigSupplier()
                    .addSyncObserver(mAiModeButtonUiConfigObserver);
        }
        updateHintText();
    }

    private void updateHintText() {
        if (mSearchEngineService == null) return;
        if (mEmbedderUiOverrides.isEmbedderControlledHint()) return;

        if (mCurrentInput != null && mCurrentInput.getSiteSearchData() != null) {
            applyHintText("", /* accessibilityHint= */ null);
            return;
        }

        boolean previewsAiMode =
                mActivationChipSelectedSupplier.get()
                        && mCurrentInput != null
                        && mCurrentInput.isConventionalRequestType();
        if (previewsAiMode) {
            boolean showDefaultHint =
                    mCurrentInput != null
                            && mCurrentInput.getDisplayState() != DisplayState.SUGGESTIONS
                            && TextUtils.isEmpty(mCurrentInput.getUserText());
            String defaultHint = getOmniboxHintText();
            applyHintText(showDefaultHint ? defaultHint : "", defaultHint);
            return;
        }

        if (useAimActivationOrEmptyHint()) {
            AiModeButtonUiConfig config =
                    mSearchEngineService.getAiModeButtonUiConfigSupplier().get();
            if (config != null
                    && !TextUtils.isEmpty(config.placeholderText)
                    && triggerOrAlreadyShowingActivationHint()) {
                applyHintText(
                        getAimActivationHintWithSpan(config.placeholderText),
                        config.placeholderText);
            } else {
                applyHintText("", getOmniboxHintText());
            }
            return;
        }

        String defaultHint = getOmniboxHintText();
        if (isSuggestionsPopover() && isConventionalSearchFocused()) {
            applyHintText("", defaultHint);
            return;
        }

        applyHintText(defaultHint, defaultHint);
    }

    private void applyHintText(CharSequence visualHint, @Nullable CharSequence accessibilityHint) {
        mUpdateHintTextCallback.onResult(visualHint);
        mUpdateAccessibilityHintTextCallback.onResult(accessibilityHint);
    }

    private String getOmniboxHintText() {
        assert mSearchEngineService != null;
        SearchEngineService searchEngineService = mSearchEngineService;
        String searchEngineName = searchEngineService.getSearchEngineName();
        if (TextUtils.isEmpty(searchEngineName)) {
            return mResourceProvider.getString(R.string.omnibox_empty_hint);
        }

        if (mCurrentInput != null && ToolModeUtils.isAimRequest(mCurrentInput.getRequestType())) {
            if (isFulfillingInSrp()) {
                // TODO(crbug.com/595723940): Temporary workaround while SearchboxConfig lacks an
                // SRP hint field. Read the server-provided SRP hint once proto support lands.
                return mResourceProvider.getString(
                        R.string.omnibox_empty_ask_hint_short_with_dse_name, searchEngineName);
            }
            String inputStateHint = getHintFromInputState(mCurrentInput.getRequestType());
            if (inputStateHint != null) {
                return inputStateHint;
            }
            return mResourceProvider.getString(R.string.omnibox_ai_mode_scope_placeholder_text);
        }

        return mResourceProvider.getString(
                searchEngineService.getOmniboxHintStringRes(), searchEngineName);
    }

    private boolean isFulfillingInSrp() {
        return mObservedFulfillmentModeSupplier != null
                && mObservedFulfillmentModeSupplier.get() == FulfillmentMode.SRP;
    }

    /**
     * Returns the hint text from the server-provided {@link InputState}, or null when no server
     * hint applies. The active tool's hint takes precedence, followed by the active model's hint
     * and then the default searchbox hint.
     */
    private @Nullable String getHintFromInputState(@AutocompleteRequestType int requestType) {
        // The input state lives on the session state, so it is only consulted while an input
        // session is active and an AIM request type is fulfilling in AI Mode.
        ComposeboxQueryControllerBridge bridge = getComposeboxQueryControllerBridge();
        if (bridge == null) {
            return null;
        }

        InputState inputState = bridge.getInputStateSupplier().get();
        if (inputState == null) {
            return null;
        }

        @ToolMode
        int activeTool =
                ToolModeUtils.getToolModeForRequestType(requestType, /* hasAttachments= */ false);
        ToolConfig toolConfig = inputState.getToolConfig(activeTool);
        if (toolConfig != null && !toolConfig.getHintText().isEmpty()) {
            return toolConfig.getHintText();
        }

        ModelConfig modelConfig = inputState.getModelConfig(inputState.activeModel);
        if (modelConfig != null && !modelConfig.getHintText().isEmpty()) {
            return modelConfig.getHintText();
        }

        return TextUtils.isEmpty(inputState.hintText) ? null : inputState.hintText;
    }

    private boolean useAimActivationOrEmptyHint() {
        return isSuggestionsPopover()
                && mActivationChipVisibilitySupplier.get()
                && mCurrentInput != null
                && mCurrentInput.isConventionalRequestType();
    }

    private boolean isSuggestionsPopover() {
        return mFuseboxCoordinator.getFuseboxLayoutModeSupplier().get()
                == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
    }

    private boolean isConventionalSearchFocused() {
        if (mCurrentInput == null) return false;
        @DisplayState int displayState = mCurrentInput.getDisplayState();
        boolean isFocused =
                displayState == DisplayState.DRAFTING || displayState == DisplayState.SUGGESTIONS;
        return isFocused && mCurrentInput.isConventionalRequestType();
    }

    private boolean triggerOrAlreadyShowingActivationHint() {
        boolean isFullyFocused =
                mCurrentInput != null
                        && mCurrentInput.getAutocompleteState() == AutocompleteState.ENABLED;
        boolean isUrlBarEmpty =
                mCurrentInput != null && TextUtils.isEmpty(mCurrentInput.getUserText());
        Profile profile = mProfileSupplier.get();
        Tracker tracker = profile != null ? TrackerFactory.getTrackerForProfile(profile) : null;

        if (tracker != null && isFullyFocused && isUrlBarEmpty) {
            if (mAimHintShownThisSession) {
                return true;
            } else {
                mAimHintShownThisSession =
                        tracker.shouldTriggerHelpUi(FeatureConstants.AIM_ACTIVATION_HINT);
                return mAimHintShownThisSession;
            }
        }

        return false;
    }

    private void dismissAimHintIph() {
        if (mAimHintShownThisSession) {
            Profile profile = mProfileSupplier.get();
            Tracker tracker = profile != null ? TrackerFactory.getTrackerForProfile(profile) : null;
            if (tracker != null) {
                tracker.dismissed(FeatureConstants.AIM_ACTIVATION_HINT);
            }
            mAimHintShownThisSession = false;
        }
    }

    /**
     * An ImageSpan that dynamically scales its drawable to match the text size of the rendering
     * view's paint.
     */
    static class TextSizedImageSpan extends ImageSpan {
        public TextSizedImageSpan(Drawable drawable) {
            super(drawable, ImageSpan.ALIGN_CENTER);
        }

        @Override
        public int getSize(
                Paint paint, CharSequence text, int start, int end, @Nullable FontMetricsInt fm) {
            Drawable drawable = getDrawable();
            int size = Math.round(paint.getTextSize());
            drawable.setBounds(0, 0, size, size);
            return super.getSize(paint, text, start, end, fm);
        }
    }

    private CharSequence getAimActivationHintWithSpan(String placeholderText) {
        Drawable keyboardTabDrawable = mResourceProvider.getDrawable(R.drawable.ic_keyboard_tab);
        if (keyboardTabDrawable == null) {
            return placeholderText;
        }
        // The first space is replaced by the ImageSpan; the second separates the icon from text.
        SpannableString spanned = new SpannableString("  " + placeholderText);
        spanned.setSpan(
                new TextSizedImageSpan(keyboardTabDrawable),
                /* start= */ 0,
                /* end= */ 1,
                Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
        return spanned;
    }
}
