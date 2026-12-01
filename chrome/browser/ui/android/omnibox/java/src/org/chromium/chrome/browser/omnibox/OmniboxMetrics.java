// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.TimingMetric;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.suggestions.mostvisited.SuggestTileType;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput.RefineActionUsage;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** This class collects a variety of different Omnibox related metrics. */
@NullMarked
public class OmniboxMetrics {
    /**
     * Maximum number of suggest tile types we want to record. Anything beyond this will be reported
     * in the overflow bucket.
     */
    private static final int MAX_SUGGEST_TILE_TYPE_POSITION = 15;

    /**
     * Duration between the request for suggestions and the time the first (synchronous) reply is
     * converted to the UI model.
     */
    @VisibleForTesting
    public static final String HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_FIRST =
            "Android.Omnibox.SuggestionList.RequestToUiModel.First";

    /**
     * Duration between the request for suggestions and the time the last (asynchronous) reply is
     * converted to the UI model.
     */
    @VisibleForTesting
    public static final String HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_LAST =
            "Android.Omnibox.SuggestionList.RequestToUiModel.Last";

    /** Android.Omnibox.OmniboxAction.* histograms */
    @VisibleForTesting
    public static final String HISTOGRAM_OMNIBOX_ACTION_USED = "Android.Omnibox.OmniboxAction.Used";

    @VisibleForTesting
    public static final String HISTOGRAM_OMNIBOX_ACTION_VALID =
            "Android.Omnibox.OmniboxAction.Valid";

    @VisibleForTesting
    public static final String HISTOGRAM_ZERO_SUGGEST_SUPPRESSED_ON_INCOGNITO_NTP =
            "NewTabPage.Incognito.OmniboxAutofocus.OnFocus.ZeroSuggestSuppressed";

    public static final String HISTOGRAM_FOCUS_TO_IME_ANIMATION_START =
            "Android.Omnibox.SuggestionList.FocusToImeAnimationStart";

    /**
     * The amount of time it takes to process a touch down event. A touch down event can send a
     * signal to native to start a prefetch for the suggestion.
     */
    public static final String HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PROCESS_TIME =
            "Android.Omnibox.SearchPrefetch.TouchDownProcessTime.NavigationPrefetch";

    /**
     * The amount of time from touch down on an omnibox suggestion to when a prefetch may start.
     * Specifically, this compares the event time of the first ACTION_DOWN event to when
     * `AutocompleteMediator.onSuggestionTouchDown` is reached.
     */
    public static final String HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY =
            "Android.Omnibox.SearchPrefetch.TouchDownDelay.NavigationPrefetch";

    /** The number of prefetches started in an omnibox session via the touch down trigger. */
    public static final String HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION =
            "Android.Omnibox.SearchPrefetch.NumPrefetchesStartedInOmniboxSession.NavigationPrefetch";

    /** The result of prefetches started by touch down events within an omnibox session. */
    public static final String HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PREFETCH_RESULT =
            "Android.Omnibox.SearchPrefetch.TouchDownPrefetchResult.NavigationPrefetch";

    /** The outcome of each IME action key-down signal received by the Omnibox. */
    public static final String HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT =
            "Android.Omnibox.ImeActionKeyDown.Result";

    /**
     * The time from the IME action key touch-down to the activation of the typed Omnibox text that
     * follows it, i.e. how much earlier than the activation the signal arrived.
     */
    public static final String HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME =
            "Android.Omnibox.ImeActionKeyDown.LeadTime";

    /** Validation status of the touch-down timestamp carried by an IME action key-down signal. */
    public static final String HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS =
            "Android.Omnibox.ImeActionKeyDown.TimestampStatus";

    public static final String HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_USER_TEXT_PRESENT =
            "Omnibox.AimEntrypoint.Activated.UserTextPresent";

    public static final String HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_VIA_KEYBOARD =
            "Omnibox.AimEntrypoint.Activated.ViaKeyboard";

    @IntDef({
        ActionInSuggestIntentResult.SUCCESS,
        ActionInSuggestIntentResult.BAD_URI_SYNTAX,
        ActionInSuggestIntentResult.ACTIVITY_NOT_FOUND,
        ActionInSuggestIntentResult.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ActionInSuggestIntentResult {
        /// Intent started successfully.
        int SUCCESS = 0;
        /// Unable to deserialize intent: invalid syntax. Never recorded: http://b/279756377.
        int BAD_URI_SYNTAX = 1;
        /// Unable to start intent: no activity.
        int ACTIVITY_NOT_FOUND = 2;
        int COUNT = 3;
    }

    @IntDef({
        PrefetchResult.HIT,
        PrefetchResult.MISS,
        PrefetchResult.NO_PREFETCH,
        PrefetchResult.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface PrefetchResult {
        // The last prefetch started matches the suggestion navigated to.
        int HIT = 0;
        // The last prefetch started does NOT match the suggestion navigated to.
        int MISS = 1;
        // No prefetches were started in the omnibox session.
        int NO_PREFETCH = 2;
        int COUNT = 3;
    }

    @IntDef({
        ImeActionKeyDownResult.PREFETCH_STARTED,
        ImeActionKeyDownResult.PREFETCH_NOT_STARTED,
        ImeActionKeyDownResult.DROPPED_URL_BAR_NOT_SELECTED,
        ImeActionKeyDownResult.DROPPED_NO_INPUT_SESSION,
        ImeActionKeyDownResult.DROPPED_ZERO_PREFIX,
        ImeActionKeyDownResult.DROPPED_STALE_SUGGESTIONS,
        ImeActionKeyDownResult.DROPPED_PREFETCH_LIMIT_REACHED,
        ImeActionKeyDownResult.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ImeActionKeyDownResult {
        // These values are persisted to logs. Entries should not be renumbered and numeric values
        // should never be reused.
        // LINT.IfChange(ImeActionKeyDownResult)
        /// The default match was forwarded for prefetch, and a prefetch was started.
        int PREFETCH_STARTED = 0;

        /// The default match was forwarded for prefetch, but no prefetch was started (e.g. the
        /// match is not a search, prefetch is not allowed, or it was already prefetched).
        int PREFETCH_NOT_STARTED = 1;

        /// Another view (e.g. a button) was selected with the keyboard, so the action key does not
        /// activate the Omnibox text.
        int DROPPED_URL_BAR_NOT_SELECTED = 2;

        /// No omnibox input session was active.
        int DROPPED_NO_INPUT_SESSION = 3;

        /// The input was in zero-prefix context.
        int DROPPED_ZERO_PREFIX = 4;

        /// There were no suggestions, or they were not computed for the current Omnibox text.
        int DROPPED_STALE_SUGGESTIONS = 5;

        /// The per-session limit of touch down events forwarded for prefetch was reached.
        int DROPPED_PREFETCH_LIMIT_REACHED = 6;

        int COUNT = 7;
        // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:OmniboxImeActionKeyDownResult)
    }

    @IntDef({
        ImeActionKeyDownTimestampStatus.VALID,
        ImeActionKeyDownTimestampStatus.MISSING_OR_MALFORMED_BUNDLE,
        ImeActionKeyDownTimestampStatus.MISSING_TIMESTAMP,
        ImeActionKeyDownTimestampStatus.NOT_A_LONG,
        ImeActionKeyDownTimestampStatus.NON_POSITIVE,
        ImeActionKeyDownTimestampStatus.IN_FUTURE,
        ImeActionKeyDownTimestampStatus.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ImeActionKeyDownTimestampStatus {
        // These values are persisted to logs. Entries should not be renumbered and numeric values
        // should never be reused.
        // LINT.IfChange(ImeActionKeyDownTimestampStatus)
        /// Valid positive non-future long timestamp sent via a valid Bundle.
        int VALID = 0;

        /// The command Bundle was null or could not be unparcelled.
        int MISSING_OR_MALFORMED_BUNDLE = 1;

        /// The command Bundle did not contain the timestamp key.
        int MISSING_TIMESTAMP = 2;

        /// The timestamp key was present, but its value was not a long (or was null).
        int NOT_A_LONG = 3;

        /// The timestamp value was zero or negative.
        int NON_POSITIVE = 4;

        /// The timestamp value was in the future (greater than uptimeMillis()).
        int IN_FUTURE = 5;

        int COUNT = 6;
        // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:OmniboxImeActionKeyDownTimestampStatus)
    }

    @IntDef({
        FocusResultedInNavigationTypes.NO_NAV_NO_ATTACHMENT,
        FocusResultedInNavigationTypes.NO_NAV_WITH_ATTACHMENT,
        FocusResultedInNavigationTypes.NAV_NO_ATTACHMENT,
        FocusResultedInNavigationTypes.NAV_WITH_ATTACHMENT
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface FocusResultedInNavigationTypes {
        // LINT.IfChange(FocusResultedInNavigationTypes)
        int NO_NAV_NO_ATTACHMENT = 0;
        int NAV_NO_ATTACHMENT = 1;
        int NO_NAV_WITH_ATTACHMENT = 2;
        int NAV_WITH_ATTACHMENT = 3;
        int COUNT = 4;
        // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FocusResultedInNavigationTypes)
    }

    /**
     * Record how long the Suggestion List needed to layout its content and children in thread time.
     */
    public static TimingMetric recordSuggestionListLayoutTime() {
        return TimingMetric.shortThreadTime("Android.Omnibox.SuggestionList.LayoutTime2");
    }

    /**
     * Record how long the Suggestion List needed to layout its content and children in wall time.
     */
    public static TimingMetric recordSuggestionListLayoutWallTime() {
        return TimingMetric.shortUptime("Android.Omnibox.SuggestionList.LayoutTime3");
    }

    /**
     * Record how long the Suggestion List needed to measure its content and children in thread
     * time.
     */
    public static TimingMetric recordSuggestionListMeasureTime() {
        return TimingMetric.shortThreadTime("Android.Omnibox.SuggestionList.MeasureTime2");
    }

    /**
     * Record how long the Suggestion List needed to measure its content and children in wall time.
     */
    public static TimingMetric recordSuggestionListMeasureWallTime() {
        return TimingMetric.shortUptime("Android.Omnibox.SuggestionList.MeasureTime3");
    }

    /**
     * Record the amount of time needed to create a new suggestion view. The type of view is
     * intentionally ignored for this call.
     */
    public static TimingMetric recordSuggestionViewCreateTime() {
        return TimingMetric.shortThreadTime("Android.Omnibox.SuggestionView.CreateTime2");
    }

    /** Record the amount of wall time needed to create a new suggestion view. */
    public static TimingMetric recordSuggestionViewCreateWallTime() {
        return TimingMetric.shortUptime("Android.Omnibox.SuggestionView.CreateTime3");
    }

    /** Record thread time spent inflating the Suggestion dropdown. */
    public static @Nullable TimingMetric recordSuggestionsDropdownInflationThreadTime() {
        return TimingMetric.shortThreadTime("Android.Omnibox.SuggestionsDropdown.InflationTime2");
    }

    /** Record wall time spent inflating the Suggestion dropdown. */
    public static @Nullable TimingMetric recordSuggestionsDropdownInflationWallTime() {
        return TimingMetric.shortUptime("Android.Omnibox.SuggestionsDropdown.InflationTime3");
    }

    /** Record thread time spent inflating the suggestions container. */
    public static TimingMetric recordSuggestionsContainerInflationThreadTime() {
        return TimingMetric.shortThreadTime(
                "Android.Omnibox.SuggestionsDropdown.ContainerInflationThreadTime");
    }

    /** Record wall time spent inflating the suggestions container. */
    public static TimingMetric recordSuggestionsContainerInflationWallTime() {
        return TimingMetric.shortUptime(
                "Android.Omnibox.SuggestionsDropdown.ContainerInflationWallTime");
    }

    /**
     * Record whether the background suggestion dropdown inflation completed before the UI thread
     * required it.
     */
    public static void recordAsyncInflationDropdownAvailable(boolean dropdownAvailable) {
        RecordHistogram.recordBooleanHistogram(
                "Android.Omnibox.SuggestionsDropdown.AsyncInflationDropdownAvailable",
                dropdownAvailable);
    }

    /** Record whether the SuggestionsDropdown inflation thread matches the expected thread. */
    public static void recordSuggestionsDropdownInflationThreadMatchesExpectedThread(
            boolean runsOnExpectedThread) {
        RecordHistogram.recordBooleanHistogram(
                "Android.Omnibox.SuggestionsDropdown.InflationThreadMatches", runsOnExpectedThread);
    }

    /** Record whether the prewarming thread matches the expected thread. */
    public static void recordPreWarmingThreadMatchesExpectedThread(boolean runsOnExpectedThread) {
        RecordHistogram.recordBooleanHistogram(
                "Android.Omnibox.SuggestionsDropdown.PreWarmingThreadMatches",
                runsOnExpectedThread);
    }

    /** Record whether forced synchronous inflation occurred for the suggestions container. */
    public static void recordForcedSyncInflation(boolean isForced) {
        RecordHistogram.recordBooleanHistogram(
                "Android.Omnibox.SuggestionsDropdown.ForcedSyncInflation", isForced);
    }

    /**
     * Record the total cumulative thread time spent creating all views in the
     * PreWarmingRecycledViewPool.
     */
    public static void recordPreWarmingViewsThreadTime(long totalThreadTimeMs) {
        RecordHistogram.recordMediumTimesHistogram(
                "Android.Omnibox.SuggestionsDropdown.PreWarmingViewsThreadTime", totalThreadTimeMs);
    }

    /**
     * Record the total cumulative wall time spent creating all views in the
     * PreWarmingRecycledViewPool.
     */
    public static void recordPreWarmingViewsWallTime(long totalWallTimeMs) {
        RecordHistogram.recordMediumTimesHistogram(
                "Android.Omnibox.SuggestionsDropdown.PreWarmingViewsWallTime", totalWallTimeMs);
    }

    /**
     * Record whether suggestion view was successfully reused.
     *
     * @param viewsCreated Number of views created during the input session. This should not be
     *     higher than the sum of all limits in HistogramRecordingRecycledViewPool.
     * @param viewsReused Ratio of views re-used to total views bound. Effectively captures the
     *     efficiency of view recycling.
     */
    public static void recordSuggestionViewReuseStats(int viewsCreated, int viewsReused) {
        RecordHistogram.recordCount100Histogram(
                "Android.Omnibox.SuggestionView.SessionViewsCreated", viewsCreated);
        RecordHistogram.recordCount100Histogram(
                "Android.Omnibox.SuggestionView.SessionViewsReused", viewsReused);
    }

    /**
     * Record the type of the suggestion view that had to be constructed. Recorded view type could
     * not be retrieved from the Recycled View Pool and had to be re-created. Relevant for Omnibox
     * recycler view improvements.
     *
     * @param type The type of view that needed to be recreated.
     */
    public static void recordSuggestionsViewCreatedType(@OmniboxSuggestionUiType int type) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Omnibox.SuggestionView.CreatedType", type, OmniboxSuggestionUiType.COUNT);
    }

    /**
     * Record the type of the suggestion view that was re-used. Recorded view type was retrieved
     * from the Recycled View Pool. Relevant for Omnibox recycler view improvements.
     *
     * @param type The type of view that was reused from pool.
     */
    public static void recordSuggestionsViewReusedType(@OmniboxSuggestionUiType int type) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Omnibox.SuggestionView.ReusedType", type, OmniboxSuggestionUiType.COUNT);
    }

    /**
     * Record whether the interaction with the Omnibox resulted with a navigation (true) or user
     * leaving the omnibox and suggestions list.
     *
     * @param requestType The request type at session end.
     * @param focusResultedInNavigation Whether the user completed interaction with navigation.
     * @param withAttachments Whether there were any attachments at session end.
     */
    public static void recordOmniboxFocusResultedInNavigation(
            @AutocompleteRequestType int requestType,
            boolean focusResultedInNavigation,
            boolean withAttachments) {
        String specializedHistogramSuffix =
                switch (requestType) {
                    case AutocompleteRequestType.AI_MODE -> ".AIMode";
                    case AutocompleteRequestType.IMAGE_GENERATION -> ".ImageGeneration";
                    case AutocompleteRequestType.CANVAS -> ".Canvas";
                    case AutocompleteRequestType.DEEP_SEARCH -> ".DeepSearch";
                    case AutocompleteRequestType.PTM -> ".PTM";
                    default -> ".Search";
                };

        @FocusResultedInNavigationTypes
        int recordedValue =
                focusResultedInNavigation
                        ? withAttachments
                                ? FocusResultedInNavigationTypes.NAV_WITH_ATTACHMENT
                                : FocusResultedInNavigationTypes.NAV_NO_ATTACHMENT
                        : withAttachments
                                ? FocusResultedInNavigationTypes.NO_NAV_WITH_ATTACHMENT
                                : FocusResultedInNavigationTypes.NO_NAV_NO_ATTACHMENT;

        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.FocusResultedInNavigation",
                recordedValue,
                FocusResultedInNavigationTypes.COUNT);
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.FocusResultedInNavigation" + specializedHistogramSuffix,
                recordedValue,
                FocusResultedInNavigationTypes.COUNT);
    }

    /**
     * Record the length of time between when omnibox gets focused and when a omnibox match is open.
     */
    public static void recordFocusToOpenTime(long focusToOpenTimeInMillis) {
        RecordHistogram.deprecatedRecordMediumTimesHistogram(
                "Omnibox.FocusToOpenTimeAnyPopupState3", focusToOpenTimeInMillis);
    }

    /**
     * Record the Refine action button usage. Unlike the MobileOmniobxRefineSuggestion UserAction,
     * this is recorded only once at the end of an Omnibox interaction, and includes the cases where
     * the user has not interacted with the Refine button at all.
     *
     * @param refineActionUsage Whether - and how Refine action button was used.
     */
    public static void recordRefineActionUsage(@RefineActionUsage int refineActionUsage) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Omnibox.RefineActionUsage", refineActionUsage, RefineActionUsage.COUNT);
    }

    /**
     * Record page class specific histogram reflecting whether the user scrolled the suggestions
     * list.
     *
     * @param pageClass Page classification.
     * @param wasScrolled Whether the suggestions list was scrolled.
     */
    public static void recordSuggestionsListScrolled(
            @PageClassification int pageClass, boolean wasScrolled) {
        RecordHistogram.recordBooleanHistogram(
                histogramName("Android.Omnibox.SuggestionsListScrolled", pageClass), wasScrolled);
    }

    /**
     * Record the kind of (MostVisitedURL/OrganicRepeatableSearch) Tile type the User opened.
     *
     * @param position The position of a tile in the carousel.
     * @param isSearchTile Whether tile being opened is a Search tile.
     */
    public static void recordSuggestTileTypeUsed(int position, boolean isSearchTile) {
        @SuggestTileType int tileType = isSearchTile ? SuggestTileType.SEARCH : SuggestTileType.URL;
        RecordHistogram.recordExactLinearHistogram(
                "Omnibox.SuggestTiles.SelectedTileIndex", position, MAX_SUGGEST_TILE_TYPE_POSITION);
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.SuggestTiles.SelectedTileType", tileType, SuggestTileType.COUNT);
    }

    /**
     * Records the time elapsed between the two events:
     *
     * <ul>
     *   <li>the suggestions were requested (as a result of User input), and
     *   <li>the suggestions response was transformed to a UI model.
     * </ul>
     *
     * @param isFirst specifies whether this is the first (synchronous), or the last (final)
     *     asynchronous, suggestions response received from the AutocompleteController
     * @param elapsedTimeMs specifies how much time has elapsed between the two events
     */
    public static void recordSuggestionRequestToModelTime(boolean isFirst, long elapsedTimeMs) {
        RecordHistogram.recordCustomTimesHistogram(
                isFirst
                        ? HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_FIRST
                        : HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_LAST,
                elapsedTimeMs,
                1,
                1000,
                50);
    }

    /**
     * Record the outcome of ActionInSuggest chip interaction.
     *
     * @param intentResult the {@link #ActionInSuggestIntentResult} to record
     */
    public static final void recordActionInSuggestIntentResult(
            @ActionInSuggestIntentResult int intentResult) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.Omnibox.ActionInSuggest.IntentResult",
                intentResult,
                ActionInSuggestIntentResult.COUNT);
    }

    /**
     * Record whether an OmniboxAction was still valid when the user finished the interaction with
     * the Omnibox.
     *
     * <p>Recorded once for every action currently offered to the user at the time when the user
     * completed the interaction with the Omnibox.
     */
    public static void recordOmniboxActionIsValid(boolean isValid) {
        RecordHistogram.recordBooleanHistogram(HISTOGRAM_OMNIBOX_ACTION_VALID, isValid);
    }

    /**
     * Record whether any OmniboxAction was used by the User to complete interaction with the
     * Omnibox.
     *
     * <p>Recorded once for *every interaction with the Omnibox* where OmniboxActions were shown to
     * the user at the final stage of interaction.
     */
    public static void recordOmniboxActionIsUsed(boolean wasUsed) {
        RecordHistogram.recordBooleanHistogram(HISTOGRAM_OMNIBOX_ACTION_USED, wasUsed);
    }

    /**
     * Record the amount of time it takes to process a touch down event. This can include sending
     * event to native and then starting a prefetch for the suggestion.
     */
    public static TimingMetric recordTouchDownProcessTime() {
        return TimingMetric.shortThreadTime(HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PROCESS_TIME);
    }

    /**
     * Records the delay from physical touch down on a suggestion in the suggestions dropdown to the
     * start of prefetch processing on the Java main thread.
     */
    public static void recordSuggestionTouchDownDelay(long delayMs) {
        RecordHistogram.recordMediumTimesHistogram(
                HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY, delayMs);
    }

    /**
     * Records the number of prefetches started by touch down events in an omnibox session.
     *
     * @param numPrefetchesStarted the number of prefetches started within the omnibox session.
     */
    public static void recordNumPrefetchesStartedInOmniboxSession(int numPrefetchesStarted) {
        RecordHistogram.recordCount100Histogram(
                HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION,
                numPrefetchesStarted);
    }

    /**
     * Records the result of prefetches started by touch down events within an omnibox session.
     *
     * @param navSuggestion the suggestion that was navigated to.
     * @param prefetchSuggestion the most recent suggestion that a prefetch was started for. This
     *     value is null if no prefetches have been started in the current omnibox session.
     */
    public static void recordTouchDownPrefetchResult(
            AutocompleteMatch navSuggestion, @Nullable AutocompleteMatch prefetchSuggestion) {
        @PrefetchResult
        int result =
                prefetchSuggestion == null
                        ? PrefetchResult.NO_PREFETCH
                        : prefetchSuggestion.getNativeObjectRef()
                                        == navSuggestion.getNativeObjectRef()
                                ? PrefetchResult.HIT
                                : PrefetchResult.MISS;

        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PREFETCH_RESULT, result, PrefetchResult.COUNT);
    }

    /**
     * Records the outcome of an IME action key-down signal received by the Omnibox.
     *
     * @param result The outcome of the signal.
     */
    public static void recordImeActionKeyDownResult(@ImeActionKeyDownResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT, result, ImeActionKeyDownResult.COUNT);
    }

    /**
     * Records the time from the IME action key touch-down to the activation of the typed Omnibox
     * text that follows it.
     *
     * @param leadTimeMs The time between the touch-down and the activation, in milliseconds.
     */
    public static void recordImeActionKeyDownLeadTime(long leadTimeMs) {
        RecordHistogram.recordTimesHistogram(HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME, leadTimeMs);
    }

    /**
     * Records the validation status of the touch-down timestamp carried by an IME action key-down
     * signal.
     *
     * @param status The validation status of the timestamp.
     */
    public static void recordImeActionKeyDownTimestampStatus(
            @ImeActionKeyDownTimestampStatus int status) {
        RecordHistogram.recordEnumeratedHistogram(
                HISTOGRAM_IME_ACTION_KEY_DOWN_TIMESTAMP_STATUS,
                status,
                ImeActionKeyDownTimestampStatus.COUNT);
    }

    /**
     * Records the wall time elapsed between focusing the omnibox and the onPrepare event of the IME
     * WindowInsets animation.
     */
    public static TimingMetric recordTimeFromFocusToImeAnimation() {
        return TimingMetric.shortUptime(HISTOGRAM_FOCUS_TO_IME_ANIMATION_START);
    }

    /** Records whether zero-prefix suggestions were suppressed on the Incognito NTP. */
    public static void recordZeroSuggestSuppressedOnIncognitoNtp(boolean suppressed) {
        RecordHistogram.recordBooleanHistogram(
                HISTOGRAM_ZERO_SUGGEST_SUPPRESSED_ON_INCOGNITO_NTP, suppressed);
    }

    /**
     * Records whether non-empty user text was present in the Omnibox when the AI Mode entrypoint
     * was activated, unsliced and sliced by search engine party (1P Google vs 3P).
     *
     * @param isGoogle Whether the default search engine is Google.
     * @param userTextPresent Whether non-empty user-entered text was present at activation.
     */
    public static void recordAimEntrypointActivatedUserTextPresent(
            boolean isGoogle, boolean userTextPresent) {
        recordAimEntrypointMetric(
                HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_USER_TEXT_PRESENT, isGoogle, userTextPresent);
    }

    /**
     * Records whether the AI Mode entrypoint was activated via keyboard (as opposed to touch or
     * mouse click), unsliced and sliced by search engine party (1P Google vs 3P).
     *
     * @param isGoogle Whether the default search engine is Google.
     * @param viaKeyboard Whether activation was triggered via keyboard navigation.
     */
    public static void recordAimEntrypointActivatedViaKeyboard(
            boolean isGoogle, boolean viaKeyboard) {
        recordAimEntrypointMetric(
                HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_VIA_KEYBOARD, isGoogle, viaKeyboard);
    }

    private static void recordAimEntrypointMetric(String name, boolean isGoogle, boolean value) {
        String partySuffix = isGoogle ? ".google" : ".3p";
        RecordHistogram.recordBooleanHistogram(name, value);
        RecordHistogram.recordBooleanHistogram(name + partySuffix, value);
    }

    /**
     * Translate the pageClass to a histogram suffix.
     *
     * @param prefix Histogram prefix.
     * @param pageClass Page classification to translate.
     * @return Metric name.
     */
    private static String histogramName(String prefix, @PageClassification int pageClass) {
        String suffix = "Other";

        switch (pageClass) {
            case PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS:
            case PageClassification.NTP_REALBOX:
            case PageClassification.NTP:
            case PageClassification.NTP_ZPS_PREFETCH:
            case PageClassification.NTP_ACTION_CHIPS:
            case PageClassification.SEARCH_BUTTON_AS_STARTING_FOCUS:
            case PageClassification.START_SURFACE_HOMEPAGE:
            case PageClassification.START_SURFACE_NEW_TAB:
                suffix = "NTP";
                break;

            case PageClassification.LENS_SIDE_PANEL_SEARCHBOX:
            case PageClassification.SEARCH_RESULT_PAGE_DOING_SEARCH_TERM_REPLACEMENT:
            case PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT:
            case PageClassification.SEARCH_RESULT_PAGE_ON_CCT:
            case PageClassification.SEARCH_SIDE_PANEL_SEARCHBOX:
            case PageClassification.SRP_ZPS_PREFETCH:
                suffix = "SRP";
                break;

            case PageClassification.ANDROID_SEARCH_WIDGET:
            case PageClassification.ANDROID_SHORTCUTS_WIDGET:
                suffix = "Widget";
                break;

            case PageClassification.ANDROID_HUB:
                suffix = "HUB";
                break;

            case PageClassification.ANDROID_TAB_SEARCH_OVERLAY:
                suffix = "TabSearch";
                break;

            case PageClassification.BLANK:
            case PageClassification.CONTEXTUAL_SEARCHBOX:
            case PageClassification.HOME_PAGE:
            case PageClassification.JOURNEYS:
            case PageClassification.OTHER_ON_CCT:
            case PageClassification.OTHER:
            case PageClassification.OTHER_ZPS_PREFETCH:
                // use default value for websites.
                break;

            case PageClassification.NTP_COMPOSEBOX:
            case PageClassification.NTP_OMNIBOX_COMPOSEBOX:
            case PageClassification.OTHER_OMNIBOX_COMPOSEBOX:
            case PageClassification.SRP_OMNIBOX_COMPOSEBOX:
                suffix = "ComposeBox";
                break;

            case PageClassification.OBSOLETE_INSTANT_NTP:
            case PageClassification.OBSOLETE_INSTANT_NTP_WITH_FAKEBOX_AS_STARTING_FOCUS:
                assert false
                        : "Obsolete page classification. Please use the OMNIBOX variant instead.";
                break;

            default:
                break;
        }

        return prefix + "." + suffix;
    }
}
