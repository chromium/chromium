// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge.NativeComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionIntentHandler.VoiceResult;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteResult;
import org.chromium.components.omnibox.AutocompleteResult.VerificationPoint;
import org.chromium.components.omnibox.AutocompleteStopReason;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.NavigationHandle.NativeNavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.url.GURL;

import java.util.List;
import java.util.Optional;

/**
 * Bridge to the native AutocompleteControllerAndroid.
 *
 * <p>The bridge is created and maintained by the AutocompleteControllerAndroid native class. The
 * Native class is created on request for supplied profiles and remains available until the Profile
 * gets destroyed, making this instance follow the same life cycle.
 *
 * <p>Instances of this class should not be acquired directly; instead, when a profile-specific
 * AutocompleteController is required, please acquire one using the AutocompleteControllerFactory.
 *
 * <p>When User Profile gets destroyed, native class gets destroyed as well, and during the
 * destruction calls the #notifyNativeDestroyed() method, which signals the Java
 * AutocompleteController is no longer valid, and removes it from the AutocompleteControllerFactory
 * cache.
 */
@NullMarked
public class AutocompleteController {
    /** Instance to be used for testing - null value permitted to signify no controller. */
    private static @Nullable Optional<AutocompleteController> sInstanceForTesting;

    // Maximum number of voice suggestions to show.
    private static final int MAX_VOICE_SUGGESTION_COUNT = 3;

    private final ObserverList<OnSuggestionsReceivedListener> mListeners = new ObserverList<>();
    private long mNativeController;
    private @Nullable AutocompleteResult mAutocompleteResult;

    /** Listener for receiving OmniboxSuggestions. */
    public interface OnSuggestionsReceivedListener {
        /**
         * Receive autocomplete matches for currently executing query.
         *
         * @param autocompleteResult The current set of autocomplete matches for previously supplied
         *     query.
         * @param isFinal Whether this result is transitory (false) or final (true). Final result
         *     always comes in last, even if the query is canceled.
         */
        void onSuggestionsReceived(AutocompleteResult autocompleteResult, boolean isFinal);
    }

    /**
     * Acquire an instance of AutocompleteController associated with the supplied Profile.
     *
     * @param nativeController Pointer to the native AutocompleteControllerAndroid object.
     */
    @CalledByNative
    private AutocompleteController(long nativeController) {
        mNativeController = nativeController;
    }

    /**
     * @param listener The listener to be notified when new suggestions are available.
     */
    public void addOnSuggestionsReceivedListener(OnSuggestionsReceivedListener listener) {
        mListeners.addObserver(listener);
    }

    /**
     * @param listener A previously registered new suggestions listener to be removed.
     */
    public void removeOnSuggestionsReceivedListener(OnSuggestionsReceivedListener listener) {
        mListeners.removeObserver(listener);
    }

    /**
     * Starts querying for omnibox suggestions for a given text.
     *
     * @param webContents The WebContents for the current tab.
     * @param input The AutocompleteInput describing current input context.
     * @param cursorPosition The position of the cursor within the text. Set to -1 if the cursor is
     *     not focused on the text.
     * @param preventInlineAutocomplete Whether autocomplete suggestions should be prevented.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void start(
            @Nullable WebContents webContents,
            AutocompleteInput input,
            int cursorPosition,
            boolean preventInlineAutocomplete) {
        if (mNativeController == 0) return;

        AutocompleteControllerJni.get()
                .start(
                        mNativeController,
                        webContents,
                        input.getTextForAutocomplete(),
                        input.getCursorPositionForAutocomplete(cursorPosition),
                        null,
                        input.getPageUrl(),
                        input.getPageClassification(),
                        input.getToolMode(),
                        preventInlineAutocomplete,
                        /* inKeywordMode= */ input.getSiteSearchData() != null,
                        input.allowExactKeywordMatch(),
                        true);
    }

    /**
     * Kicks off loading a prewarm page.
     *
     * @param webContents The {@link WebContents} for the current tab.
     */
    public void startPrewarm(@Nullable WebContents webContents) {
        if (mNativeController == 0) return;
        AutocompleteControllerJni.get().startPrewarm(mNativeController, webContents);
    }

    /**
     * Issue a prefetch request for zero prefix suggestions. Prefetch is a fire-and-forget operation
     * that yields no results.
     *
     * @param webContents The WebContents for the current tab.
     * @param input The AutocompleteInput containing page URL and classification.
     */
    public void startPrefetch(@Nullable WebContents webContents, AutocompleteInput input) {
        if (mNativeController == 0) return;
        if (PreloadingFeatureMap.getInstance().shouldPrewarmOnZeroSuggest()) {
            startPrewarm(webContents);
        }
        AutocompleteControllerJni.get()
                .startPrefetch(
                        mNativeController,
                        webContents,
                        input.getPageUrl(),
                        input.getPageClassification());
    }

    /**
     * Given some string |text| that the user wants to use for navigation, determines how it should
     * be interpreted. This is a fallback in case the user didn't select a visible suggestion (e.g.
     * the user pressed enter before omnibox suggestions had been shown).
     *
     * <p>Note: this updates the internal state of the autocomplete controller just as start() does.
     * Future calls that reference autocomplete results by index, e.g. onSuggestionSelected(),
     * should reference the returned suggestion by index 0.
     *
     * @param text The user's input text to classify (i.e. what they typed in the omnibox)
     * @return The AutocompleteMatch specifying where to navigate, the transition type, etc. May be
     *     null if the input is invalid.
     */
    public @Nullable AutocompleteMatch classify(String text) {
        if (mNativeController == 0) return null;
        return AutocompleteControllerJni.get().classify(mNativeController, text);
    }

    /**
     * Starts a query for suggestions before any input is available from the user.
     *
     * @param webContents The WebContents for the current tab.
     * @param input The AutocompleteInput describing current input context.
     */
    public void startZeroSuggest(@Nullable WebContents webContents, AutocompleteInput input) {
        if (mNativeController == 0) return;

        AutocompleteControllerJni.get()
                .onOmniboxFocused(
                        mNativeController,
                        webContents,
                        input.getUserText(),
                        input.getPageUrl(),
                        input.getPageClassification(),
                        input.getToolMode(),
                        input.getPageTitle());
    }

    /**
     * Stops generating autocomplete suggestions for the currently specified text from {@link
     * #start(AutocompleteInput, int, boolean)}.
     *
     * @param stopReason The reason for stopping the autocomplete controller. If {@link
     *     AutocompleteStopReason#CLOBBERED} is passed, {@link
     *     #onSuggestionsReceived(AutocompleteResult, String)} will be called with an empty result
     *     set.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void stop(@AutocompleteStopReason int stopReason) {
        if (mNativeController == 0) return;
        AutocompleteControllerJni.get().stop(mNativeController, stopReason);
    }

    /**
     * Resets session for autocomplete controller. This happens every time we start typing new input
     * into the omnibox.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void resetSession() {
        if (mNativeController == 0) return;
        AutocompleteControllerJni.get().resetSession(mNativeController);
    }

    private boolean hasValidNativeObjectRef(
            AutocompleteMatch match, @VerificationPoint int reason) {
        if (match.getNativeObjectRef() == 0L) return false;
        return mAutocompleteResult != null
                && mAutocompleteResult.verifyCoherency(
                        AutocompleteResult.NO_SUGGESTION_INDEX, reason);
    }

    /**
     * Partially deletes an omnibox suggestion. This call should be used by compound suggestion
     * types (such as carousel) that host multiple components inside (eg. MostVisitedTiles).
     *
     * @param match the match to delete elements of
     * @param elementIndex the element within the match that needs to be deleted
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void deleteMatchElement(AutocompleteMatch match, int elementIndex) {
        if (mNativeController == 0) return;
        if (!hasValidNativeObjectRef(match, VerificationPoint.DELETE_MATCH)) return;

        // Skip suggestions from cache.
        if (match.getNativeObjectRef() == 0L) return;
        AutocompleteControllerJni.get()
                .deleteMatchElement(mNativeController, match.getNativeObjectRef(), elementIndex);
    }

    /**
     * Deletes an omnibox suggestion, if possible.
     *
     * @param match the match to delete
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void deleteMatch(AutocompleteMatch match) {
        if (mNativeController == 0) return;
        if (!hasValidNativeObjectRef(match, VerificationPoint.DELETE_MATCH)) return;

        // Skip suggestions from cache.
        if (match.getNativeObjectRef() == 0L) return;
        AutocompleteControllerJni.get().deleteMatch(mNativeController, match.getNativeObjectRef());
    }

    @CalledByNative
    @VisibleForTesting
    public void onSuggestionsReceived(AutocompleteResult autocompleteResult, boolean isFinal) {
        mAutocompleteResult = autocompleteResult;

        for (OnSuggestionsReceivedListener listener : mListeners) {
            listener.onSuggestionsReceived(autocompleteResult, isFinal);
        }
    }

    @CalledByNative
    private void notifyNativeDestroyed() {
        mNativeController = 0;
    }

    /**
     * Called whenever a navigation happens from the omnibox to record metrics about the user's
     * interaction with the omnibox.
     *
     * @param webContents the web contents for the tab where the selected suggestion will be shown
     * @param match AutocompleteMatch that was selected by the user
     * @param suggestionLine the index of the line the match is presented on
     * @param disposition the window open disposition
     * @param currentPageUrl the URL of the current page
     * @param pageClassification the page classification of the current tab
     * @param elapsedTimeSinceModified the number of ms that passed between the user first modifying
     *     text in the omnibox and selecting a suggestion
     * @param completedLength the length of the default match's inline autocompletion if any
     * @param action Optional OmniboxAction executed alongside the suggestion selection.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void onSuggestionSelected(
            @Nullable WebContents webContents,
            AutocompleteMatch match,
            int suggestionLine,
            int disposition,
            GURL currentPageUrl,
            @PageClassification int pageClassification,
            long elapsedTimeSinceModified,
            int completedLength,
            @Nullable OmniboxAction action) {
        if (mNativeController == 0) return;
        if (!hasValidNativeObjectRef(match, VerificationPoint.SELECT_MATCH)) return;

        AutocompleteControllerJni.get()
                .onSuggestionSelected(
                        mNativeController,
                        webContents,
                        match.getNativeObjectRef(),
                        suggestionLine,
                        disposition,
                        currentPageUrl,
                        pageClassification,
                        elapsedTimeSinceModified,
                        completedLength,
                        action != null ? action.getNativeInstance() : 0);
    }

    /**
     * Create a native navigation observer on native side.
     *
     * @param navigationHandle The NavigationHandle for the current navigation.
     * @param match AutocompleteMatch that was selected by the user
     */
    void createNavigationObserver(NavigationHandle navigationHandle, AutocompleteMatch match) {
        if (mNativeController == 0) return;
        if (!hasValidNativeObjectRef(match, VerificationPoint.SELECT_MATCH)) return;

        AutocompleteControllerJni.get()
                .createNavigationObserver(
                        mNativeController,
                        navigationHandle.nativeNavigationHandlePtr(),
                        match.getNativeObjectRef());
    }

    /**
     * Signals that the user is likely about to navigate to a suggestion (non-search matches are
     * ignored natively).
     *
     * @param webContents the web contents for the tab where the suggestion will be shown
     * @param match the match that is about to be opened
     * @param matchIndex the vertical position at which the match is located
     * @param navigationPredictor the user interaction that triggered this signal
     * @return whether or not a prefetch was started
     */
    boolean onNavigationLikely(
            @Nullable WebContents webContents,
            AutocompleteMatch match,
            int matchIndex,
            @NavigationPredictor.EnumType int navigationPredictor) {
        if (mNativeController == 0) return false;
        if (!hasValidNativeObjectRef(match, VerificationPoint.ON_TOUCH_MATCH)) return false;

        return AutocompleteControllerJni.get()
                .onNavigationLikely(
                        mNativeController,
                        webContents,
                        match.getNativeObjectRef(),
                        matchIndex,
                        navigationPredictor);
    }

    public void setComposeboxQueryControllerBridge(
            @Nullable ComposeboxQueryControllerBridge bridge) {
        // This may - and occasionally will - happen during shutdown.
        if (mNativeController == 0) return;
        AutocompleteControllerJni.get()
                .setComposeboxQueryControllerBridge(
                        mNativeController, bridge == null ? null : bridge.getNativeInstance());
    }

    /**
     * Pass the voice provider a list representing the results of a voice recognition.
     *
     * @param results A list containing the results of a voice recognition.
     */
    void onVoiceResults(@Nullable List<VoiceResult> results) {
        if (mNativeController == 0) return;
        if (results == null || results.size() == 0) return;
        final int count = Math.min(results.size(), MAX_VOICE_SUGGESTION_COUNT);
        String[] voiceMatches = new String[count];
        float[] confidenceScores = new float[count];
        for (int i = 0; i < count; i++) {
            voiceMatches[i] = results.get(i).getMatch();
            confidenceScores[i] = results.get(i).getConfidence();
        }
        AutocompleteControllerJni.get()
                .setVoiceMatches(mNativeController, voiceMatches, confidenceScores);
    }

    /**
     * Updates searchbox stats parameters on the selected match that we will navigate to and returns
     * the updated URL.
     *
     * @param match the AutocompleteMatch object to get the updated destination URL for
     * @param elapsedTimeSinceInputChange the number of ms between the time the user started typing
     *     in the omnibox and the time the user has selected a suggestion
     * @return The updated destination GURL with searchbox stats, or null if native is invalid.
     */
    @Nullable GURL updateMatchDestinationUrlWithQueryFormulationTime(
            AutocompleteMatch match, long elapsedTimeSinceInputChange) {
        if (mNativeController == 0) return null;
        if (!hasValidNativeObjectRef(match, VerificationPoint.UPDATE_MATCH)) return null;

        return AutocompleteControllerJni.get()
                .updateMatchDestinationURLWithAdditionalSearchboxStats(
                        mNativeController, match.getNativeObjectRef(), elapsedTimeSinceInputChange);
    }

    /**
     * Pass the UI specific measurement information to Native code to aid Adaptive Suggestions.
     *
     * @param dropdownHeightWithKeyboardActive the height of visible part of the suggestions
     *     dropdown with software keyboard showing, expressed in pixels
     * @param suggestionHeight the nominal height of a suggestion, expressed in pixels
     */
    void onSuggestionDropdownHeightChanged(
            @Px int dropdownHeightWithKeyboardActive, @Px int suggestionHeight) {
        if (mNativeController == 0) return;
        AutocompleteControllerJni.get()
                .onSuggestionDropdownHeightChanged(
                        mNativeController, dropdownHeightWithKeyboardActive, suggestionHeight);
    }

    /**
     * Acquire an instance of AutocompleteController associated with the supplied Profile.
     *
     * @param profile The profile to get the AutocompleteController for.
     * @return An existing (if one is available) or new (otherwise) instance of the
     *     AutocompleteController associated with the supplied profile.
     */
    public static @Nullable AutocompleteController getForProfile(Profile profile) {
        if (sInstanceForTesting != null) return sInstanceForTesting.orElse(null);
        return AutocompleteControllerJni.get().getForProfile(profile);
    }

    /**
     * Extracts a valid keyword from the provided text and returns the corresponding TemplateUrl.
     *
     * @param text The text to evaluate (e.g. "youtube.com query").
     * @return A valid TemplateUrl if the text begins with a valid, active keyword; null otherwise.
     */
    public @Nullable TemplateUrl getTemplateUrlForText(String text) {
        if (mNativeController == 0) return null;
        return AutocompleteControllerJni.get().getTemplateUrlForText(mNativeController, text);
    }

    public static void setInstanceForTesting(@Nullable AutocompleteController instance) {
        sInstanceForTesting = Optional.ofNullable(instance);
        ResettersForTesting.register(AutocompleteController::resetInstanceForTesting);
    }

    public static void resetInstanceForTesting() {
        sInstanceForTesting = null;
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    @NativeMethods
    public interface Natives {
        void start(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents,
                @JniType("std::u16string") String text,
                int cursorPosition,
                @Nullable @JniType("std::string") String desiredTld,
                @JniType("GURL") GURL currentUrl,
                @PageClassification @JniType("metrics::OmniboxEventProto::PageClassification")
                        int pageClassification,
                @ToolMode @JniType("omnibox::ToolKey") int toolMode,
                boolean preventInlineAutocomplete,
                boolean inKeywordMode,
                boolean allowExactKeywordMatch,
                boolean wantAsynchronousMatches);

        @Nullable AutocompleteMatch classify(
                long nativeAutocompleteControllerAndroid, @JniType("std::u16string") String text);

        void stop(
                long nativeAutocompleteControllerAndroid,
                @JniType("AutocompleteStopReason") int stopReason);

        void resetSession(long nativeAutocompleteControllerAndroid);

        void onSuggestionSelected(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents,
                long nativeAutocompleteMatch,
                int matchIndex,
                int disposition,
                @JniType("GURL") GURL currentPageUrl,
                @PageClassification @JniType("metrics::OmniboxEventProto::PageClassification")
                        int pageClassification,
                long elapsedTimeSinceModified,
                int completedLength,
                long nativeOmniboxAction);

        boolean onNavigationLikely(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents,
                long nativeAutocompleteMatch,
                int matchIndex,
                @NavigationPredictor.EnumType @JniType("omnibox::mojom::NavigationPredictor")
                        int navigationPredictor);

        void onOmniboxFocused(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents,
                @JniType("std::u16string") String omniboxText,
                @JniType("GURL") GURL currentUrl,
                @PageClassification @JniType("metrics::OmniboxEventProto::PageClassification")
                        int pageClassification,
                @ToolMode @JniType("omnibox::ToolKey") int toolMode,
                @JniType("std::u16string") String currentTitle);

        void deleteMatchElement(
                long nativeAutocompleteControllerAndroid,
                long nativeAutocompleteMatch,
                int elementIndex);

        void deleteMatch(long nativeAutocompleteControllerAndroid, long nativeAutocompleteMatch);

        @JniType("GURL")
        GURL updateMatchDestinationURLWithAdditionalSearchboxStats(
                long nativeAutocompleteControllerAndroid,
                long nativeAutocompleteMatch,
                long elapsedTimeSinceInputChange);

        void setComposeboxQueryControllerBridge(
                long nativeAutocompleteControllerAndroid,
                @Nullable JniPtr<NativeComposeboxQueryControllerBridge>
                        composeboxQueryControllerBridge);

        void setVoiceMatches(
                long nativeAutocompleteControllerAndroid,
                @JniType("std::vector<std::u16string>") String[] matches,
                @JniType("std::vector<float>") float[] confidenceScores);

        // Sends a zero suggest request to the server in order to pre-populate the result cache.
        void startPrefetch(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents,
                @JniType("GURL") GURL currentUrl,
                @PageClassification @JniType("metrics::OmniboxEventProto::PageClassification")
                        int pageClassification);

        // Create a navigation observer.
        void createNavigationObserver(
                long nativeAutocompleteControllerAndroid,
                @Nullable JniPtr<NativeNavigationHandle> navigationHandle,
                long nativeAutocompleteMatch);

        // Pass the information about the height of the visible Omnibox Dropdown area and
        // Suggestion Height expressed in Pixels.
        void onSuggestionDropdownHeightChanged(
                long nativeAutocompleteControllerAndroid,
                @Px int dropdownHeightWithKeyboardActive,
                @Px int suggestionHeight);

        // Start prewarming a tab.
        void startPrewarm(
                long nativeAutocompleteControllerAndroid,
                @Nullable @JniType("content::WebContents*") WebContents webContents);

        /** Acquire an instance of AutocompleteController associated with the supplied profile. */
        AutocompleteController getForProfile(@JniType("Profile*") Profile profile);

        /** Get TemplateUrl for the given text. */
        TemplateUrl getTemplateUrlForText(
                long nativeAutocompleteControllerAndroid, @JniType("std::u16string") String text);
    }
}
