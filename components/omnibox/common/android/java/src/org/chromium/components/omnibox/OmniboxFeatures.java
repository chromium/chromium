// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.omnibox;

import android.content.Context;
import android.os.Build;

import androidx.annotation.ChecksSdkIntAtLeast;
import androidx.annotation.IntDef;

import org.chromium.base.MutableFlagWithSafeDefault;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.cached_flags.BooleanCachedFeatureParam;
import org.chromium.components.cached_flags.CachedFeatureParam;
import org.chromium.components.cached_flags.CachedFlag;
import org.chromium.components.cached_flags.IntCachedFeatureParam;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;

/** This is the place where we define these: List of Omnibox features and parameters. */
@NullMarked
public class OmniboxFeatures {
    /**
     * Specifies the default state of a {@link CachedFlag} in production and in tests.
     *
     * <p>Because {@link CachedFlag} may be queried before native is initialized, it requires both
     * the production default (matching {@code omnibox_features.cc}) and the test/developer-build
     * default (matching {@code fieldtrial_testing_config.json}) to be known statically in Java.
     */
    @IntDef({
        FeatureState.DISABLED_IN_PROD,
        FeatureState.DISABLED_IN_TEST,
        FeatureState.ENABLED_IN_TEST,
        FeatureState.ENABLED_IN_PROD
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface FeatureState {
        /**
         * Disabled in both production ({@code omnibox_features.cc}) and tests (not enabled in
         * {@code fieldtrial_testing_config.json}).
         */
        int DISABLED_IN_PROD = 0;

        /**
         * Enabled by default in production ({@code omnibox_features.cc}), but disabled in tests via
         * {@code fieldtrial_testing_config.json} (e.g. when evaluating a feature deprecation or
         * holdback).
         */
        int DISABLED_IN_TEST = 1;

        /**
         * Disabled by default in production ({@code omnibox_features.cc}), but enabled in tests via
         * {@code fieldtrial_testing_config.json} (e.g. when rolling out a new feature).
         */
        int ENABLED_IN_TEST = 2;

        /**
         * Enabled in both production ({@code omnibox_features.cc}) and tests (not disabled in
         * {@code fieldtrial_testing_config.json}).
         */
        int ENABLED_IN_PROD = 3;
    }

    // Maximum number of attempts to retrieve page behind the default match per Omnibox input
    // session.
    public static final int DEFAULT_MAX_PREFETCHES_PER_OMNIBOX_SESSION = 5;

    // Minimum number of characters required to trigger rich inline autocomplete.
    private static final int DEFAULT_RICH_INLINE_MIN_CHAR = 3;

    private static final String MOBILE_CONTEXTUAL_SUGGESTIONS_ARM_PARAM = "arm";
    private static final String MOBILE_CONTEXTUAL_SUGGESTIONS_MVT_ABLATION_ARM = "mvt_ablation";

    // Autopopulated list of Omnibox cached feature flags.
    // Each flag created via newFlag() will be automatically added to this list.
    private static final List<CachedFlag> sCachedFlags = new ArrayList<>();
    private static final List<CachedFeatureParam<?>> sCachedParams = new ArrayList<>();
    private static @Nullable Boolean sUrlBarAimNaturalTextImeForTesting;

    public static final CachedFlag sTouchDownTriggerForPrefetch =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_TOUCH_DOWN_TRIGGER_FOR_PREFETCH,
                    FeatureState.ENABLED_IN_PROD);

    public static final CachedFlag sPrefetchSelectedSuggestionsOmtAndroid =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_PREFETCH_SELECTED_SUGGESTIONS_OMT_ANDROID,
                    FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sOmniboxSearchPrefetchOnEnterKeyDown =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN,
                    FeatureState.ENABLED_IN_PROD);

    /**
     * Starts a search prefetch when the soft keyboard signals a touch-down on its Search/Go action
     * key, ahead of the key release that triggers {@link #sOmniboxSearchPrefetchOnEnterKeyDown}.
     */
    public static final CachedFlag sOmniboxSearchPrefetchOnImeActionKeyDown =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_IME_ACTION_KEY_DOWN,
                    FeatureState.DISABLED_IN_PROD);

    public static final CachedFlag sZeroSuggestPrefetchOnPageLoadAndTabSwitch =
            newFlag(
                    OmniboxFeatureList.ZERO_SUGGEST_PREFETCH_ON_PAGE_LOAD_AND_TAB_SWITCH,
                    FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sUrlBarAimNaturalTextIme =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_URL_BAR_AIM_NATURAL_TEXT_IME,
                    FeatureState.DISABLED_IN_PROD);

    public static final CachedFlag sPlatformAgnosticXGeo =
            newFlag(OmniboxFeatureList.PLATFORM_AGNOSTIC_X_GEO, FeatureState.ENABLED_IN_PROD);

    public static final CachedFlag sInlineLocationSignaling =
            newFlag(OmniboxFeatureList.INLINE_LOCATION_SIGNALING, FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sEarlyInflation =
            newFlag(OmniboxFeatureList.OMNIBOX_EARLY_INFLATION, FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sOmniboxAimImageDownscaling =
            newFlag(OmniboxFeatureList.OMNIBOX_AIM_IMAGE_DOWNSCALING, FeatureState.ENABLED_IN_PROD);

    public static final CachedFlag sForceAndroidRealbox =
            newFlag(OmniboxFeatureList.FORCE_ANDROID_REALBOX, FeatureState.DISABLED_IN_PROD);

    public static final CachedFlag sDebounceKeyboardVisibility =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_DEBOUNCE_KEYBOARD_VISIBILITY,
                    FeatureState.ENABLED_IN_PROD);

    private static final BooleanCachedFeatureParam sDebounceKeyboardVisibilityInUrlBar =
            newBooleanParam(sDebounceKeyboardVisibility, "debounce_url_bar", false);
    public static final CachedFlag sOmniboxSiteSearch =
            newFlag(OmniboxFeatureList.OMNIBOX_SITE_SEARCH, FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sStarterPackExpansion =
            newFlag(OmniboxFeatureList.STARTER_PACK_EXPANSION, FeatureState.ENABLED_IN_PROD);

    /**
     * Opens AI Mode queries submitted from the Omnibox while on a web page in a new tab, instead of
     * navigating away from the current page.
     */
    private static final CachedFlag sOmniboxAimOpenInNewTab =
            newFlag(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB, FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sOmniboxSuggestSecureUrls =
            newFlag(OmniboxFeatureList.OMNIBOX_SUGGEST_SECURE_URLS, FeatureState.ENABLED_IN_PROD);

    private static final CachedFlag sOmniboxMultimodalInput =
            newFlag(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT, FeatureState.ENABLED_IN_PROD);

    public static final CachedFlag sOmniboxFuseboxPopupVariations =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS,
                    FeatureState.ENABLED_IN_TEST);

    public static final CachedFlag sFuseboxUserEdModelSubtitles =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_FUSEBOX_USER_ED_MODEL_SUBTITLES,
                    FeatureState.DISABLED_IN_PROD);

    public static final CachedFlag sFuseboxUserEdGuidedTour =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_FUSEBOX_USER_ED_GUIDED_TOUR,
                    FeatureState.ENABLED_IN_TEST);

    public static final BooleanCachedFeatureParam sRedirectComposeplateButton =
            newBooleanParam(sOmniboxMultimodalInput, "redirect_composeplate_button", false);

    /** A necessary but not sufficient condition to show the current tab button. */
    public static final BooleanCachedFeatureParam sAllowCurrentTab =
            newBooleanParam(sOmniboxMultimodalInput, "allow_current_tab", true);

    /**
     * Whether the bottom sheet popup should be shown for multimodal input.
     */
    private static final BooleanCachedFeatureParam sMultimodalShowBottomSheetPopup =
            newBooleanParam(sOmniboxMultimodalInput, "show_bottom_sheet_popup", false);

    /**
     * Whether the bottom sheet popup should be shown for fusebox popup variations.
     *
     * <p>Defaults to true: the bottom sheet is the pre-variations behavior on mobile, so it must
     * remain in place both when {@link #sOmniboxFuseboxPopupVariations} is disabled and when an arm
     * of that study leaves this param unset. Arms that want the anchored context menu must opt out
     * explicitly. Desktop is unaffected, as {@link #shouldShowBottomSheetPopup()} returns early
     * there and always shows the context menu.
     */
    private static final BooleanCachedFeatureParam sFuseboxPopupShowBottomSheet =
            newBooleanParam(sOmniboxFuseboxPopupVariations, "show_bottom_sheet_popup", true);

    /**
     * Whether the popup should use a horizontal carousel for attachments. This is private to ensure
     * that callers use {@link #shouldUseCarousel()} which also checks if the platform is desktop.
     *
     * <p>Defaults to true: the carousel is the pre-variations behavior, so it must remain in place
     * both when {@link #sOmniboxFuseboxPopupVariations} is disabled and when an arm of that study
     * leaves this param unset. Arms that want the vertical list must opt out explicitly.
     */
    private static final BooleanCachedFeatureParam sFuseboxPopupCarousel =
            newBooleanParam(sOmniboxFuseboxPopupVariations, "fusebox_popup_carousel", true);

    /**
     * Whether the horizontal attachments carousel should be scrollable. This is private to ensure
     * that callers use {@link #shouldUseScrollableCarousel()}.
     */
    private static final BooleanCachedFeatureParam sFuseboxPopupScrollableCarousel =
            newBooleanParam(
                    sOmniboxFuseboxPopupVariations, "fusebox_popup_scrollable_carousel", false);

    /**
     * Whether the popup should use an accordion for tools. This is private to ensure that callers
     * use {@link #hasAccordion()} which also checks if the platform is desktop.
     */
    private static final BooleanCachedFeatureParam sFuseboxPopupAccordion =
            newBooleanParam(sOmniboxFuseboxPopupVariations, "fusebox_popup_use_accordion", false);

    /** Whether the "Ask about this page" item should be placed first, before attachments. */
    private static final BooleanCachedFeatureParam sFuseboxPopupPutCurrentTabFirst =
            newBooleanParam(
                    sOmniboxFuseboxPopupVariations, "fusebox_popup_put_current_tab_first", false);

    public static final BooleanCachedFeatureParam sUseAskHintForNtp =
            newBooleanParam(sOmniboxMultimodalInput, "use_ask_hint_for_ntp", false);

    public static final BooleanCachedFeatureParam sShowNtpPlusButton =
            newBooleanParam(sOmniboxMultimodalInput, "show_ntp_plus_button", true);

    public static final BooleanCachedFeatureParam sFocusFuseboxFromNtpPlusButton =
            newBooleanParam(sOmniboxMultimodalInput, "focus_fusebox_from_ntp_plus_button", false);

    /**
     * Gates the AI Mode entrypoint for third party search engines. Even when enabled, the
     * entrypoint is additionally gated per search engine on whether that engine declares an {@code
     * AiModeButtonUiConfig}.
     */
    public static final CachedFlag sAim3pEntrypoint =
            newFlag(OmniboxFeatureList.AIM3P_ENTRYPOINT, FeatureState.ENABLED_IN_PROD);

    public static final CachedFlag sResetSuggestionsScroll =
            newFlag(OmniboxFeatureList.RESET_SUGGESTIONS_SCROLL, FeatureState.DISABLED_IN_PROD);

    /**
     * Starts the typed-text autocomplete request right after the next frame is drawn rather than
     * after a fixed delay. See b/578525544.
     */
    private static final CachedFlag sOmniboxPostFrameAutocompleteStart =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START,
                    FeatureState.ENABLED_IN_TEST);

    /**
     * Skips the duplicate focus-time zero-suggest prefetch when the on-focus zero-suggest request
     * is already running. See b/580965524.
     */
    private static final CachedFlag sOmniboxSkipDuplicateZpsPrefetch =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH,
                    FeatureState.ENABLED_IN_TEST);

    /** Shows a close button on open tab suggestions in the Android Tab Search overlay. */
    public static final CachedFlag sAndroidTabSearchCloseTabButton =
            newFlag(
                    OmniboxFeatureList.ANDROID_TAB_SEARCH_CLOSE_TAB_BUTTON,
                    FeatureState.DISABLED_IN_PROD);

    /**
     * Delegates Omnibox, New Tab Page and toolbar mic voice capture and transcription to the Google
     * app Voice Plate.
     */
    public static final CachedFlag sOmniboxVoicePlateIntent =
            newFlag(OmniboxFeatureList.OMNIBOX_VOICE_PLATE_INTENT, FeatureState.ENABLED_IN_TEST);

    /**
     * Sources Omnibox suggestion icons from native vector icon definitions (rasterized SkPaths,
     * shared with desktop) instead of Android XML drawables.
     */
    private static final CachedFlag sOmniboxNativeVectorIcons =
            newFlag(OmniboxFeatureList.OMNIBOX_NATIVE_VECTOR_ICONS, FeatureState.DISABLED_IN_PROD);

    /**
     * Renders Fusebox icons identified by IconResourceIds from the native OmniboxIconSource,
     * falling back to bundled Android drawables when an icon is unavailable.
     */
    private static final CachedFlag sOmniboxFuseboxNativeIcons =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_FUSEBOX_NATIVE_ICONS,
                    FeatureState.DISABLED_IN_PROD);

    /**
     * Makes the AI Mode button in the desktop omnibox stateful: it stays visible in AI Mode, and
     * turns into a send button once there is text or an attachment to submit.
     */
    public static final CachedFlag sOmniboxStatefulAiModeButton =
            newFlag(
                    OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
                    FeatureState.ENABLED_IN_TEST);

    public static final BooleanCachedFeatureParam sOmniboxStatefulAiModeButtonShowExitIcon =
            newBooleanParam(sOmniboxStatefulAiModeButton, "show_exit_icon", false);

    private static final MutableFlagWithSafeDefault sDynamicAimFulfillment =
            OmniboxFeatureMap.getInstance()
                    .mutableFlagWithSafeDefault(
                            OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT, /* defaultValue= */ false);

    private static final MutableFlagWithSafeDefault sDynamicAimFulfillmentAndroidOmnibox =
            OmniboxFeatureMap.getInstance()
                    .mutableFlagWithSafeDefault(
                            OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX,
                            /* defaultValue= */ false);

    /**
     * Contextual suggestions about the current page in the mobile Omnibox, fulfilled in AI Mode
     * with the current tab attached.
     */
    private static final MutableFlagWithSafeDefault sMobileContextualSuggestions =
            OmniboxFeatureMap.getInstance()
                    .mutableFlagWithSafeDefault(
                            OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS,
                            /* defaultValue= */ false);

    public static final IntCachedFeatureParam sTouchDownTriggerMaxPrefetchesPerSession =
            newIntParam(
                    sTouchDownTriggerForPrefetch,
                    "max_prefetches_per_omnibox_session",
                    DEFAULT_MAX_PREFETCHES_PER_OMNIBOX_SESSION);

    // Omnibox Diagnostics
    private static final CachedFlag sDiagnostics =
            newFlag(OmniboxFeatureList.DIAGNOSTICS, FeatureState.DISABLED_IN_PROD);
    public static final BooleanCachedFeatureParam sDiagInputConnection =
            newBooleanParam(sDiagnostics, "omnibox_diag_input_connection", false);

    /**
     * Create an instance of a CachedFeatureFlag.
     *
     * @param featureName the name of the feature flag
     * @param state the state of the feature flag
     */
    private static CachedFlag newFlag(String featureName, @FeatureState int state) {
        var cachedFlag =
                new CachedFlag(
                        OmniboxFeatureMap.getInstance(),
                        featureName,
                        /* defaultValue= */ state == FeatureState.ENABLED_IN_PROD
                                || state == FeatureState.DISABLED_IN_TEST,
                        /* defaultValueInTests= */ state == FeatureState.ENABLED_IN_PROD
                                || state == FeatureState.ENABLED_IN_TEST);
        sCachedFlags.add(cachedFlag);
        return cachedFlag;
    }

    /**
     * Create an instance of a BooleanCachedFeatureParam.
     *
     * <p>Newly created flag will be automatically added to list of persisted feature flags.
     *
     * @param flag the Feature flag the parameter is associated with
     * @param variationName the name of the associated parameter
     * @param defaultValue the default value to return if the feature state is unknown
     */
    private static BooleanCachedFeatureParam newBooleanParam(
            CachedFlag flag, String variationName, boolean defaultValue) {
        var param =
                new BooleanCachedFeatureParam(
                        OmniboxFeatureMap.getInstance(),
                        flag.getFeatureName(),
                        variationName,
                        defaultValue);
        sCachedParams.add(param);
        return param;
    }

    /**
     * Create an instance of a IntCachedFeatureParam.
     *
     * <p>Newly created flag will be automatically added to list of persisted feature flags.
     *
     * @param flag the Feature flag the parameter is associated with
     * @param variationName the name of the associated parameter
     * @param defaultValue the default value to return if the feature state is unknown
     */
    private static IntCachedFeatureParam newIntParam(
            CachedFlag flag, String variationName, int defaultValue) {
        var param =
                new IntCachedFeatureParam(
                        OmniboxFeatureMap.getInstance(),
                        flag.getFeatureName(),
                        variationName,
                        defaultValue);
        sCachedParams.add(param);
        return param;
    }

    /** Retrieve list of CachedFlags that should be cached. */
    public static List<CachedFlag> getFlagsToCache() {
        return sCachedFlags;
    }

    /** Retrieve list of FeatureParams that should be cached. */
    public static List<CachedFeatureParam<?>> getFeatureParamsToCache() {
        return sCachedParams;
    }

    /**
     * Returns whether a touch-down event on a search suggestion should send a signal to prefetch
     * the corresponding page.
     */
    public static boolean isTouchDownTriggerForPrefetchEnabled() {
        return sTouchDownTriggerForPrefetch.isEnabled();
    }

    /**
     * Returns whether off-main-thread (OMT) prefetch of search suggestions upon touch down is
     * enabled on Android.
     */
    @ChecksSdkIntAtLeast(api = Build.VERSION_CODES.BAKLAVA)
    public static boolean isPrefetchSelectedSuggestionsOmtAndroidEnabled() {
        return sPrefetchSelectedSuggestionsOmtAndroid.isEnabled()
                && Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA;
    }

    /**
     * Returns whether the AI Mode entrypoint is permitted for third party search engines. A true
     * value does not imply the entrypoint is shown: the active search engine must also declare an
     * {@code AiModeButtonUiConfig}.
     */
    public static boolean isAim3pEntrypointEnabled() {
        return sAim3pEntrypoint.isEnabled();
    }

    /** Returns whether AI Mode queries submitted from a web page should open in a new tab. */
    public static boolean isAimOpenInNewTabEnabled() {
        return sOmniboxAimOpenInNewTab.isEnabled();
    }

    /** Returns whether mobile contextual suggestions are fulfilled in AI Mode in the Omnibox. */
    public static boolean isMobileContextualSuggestionsEnabled() {
        if (OmniboxCapabilities.isDesktopPlatform()
                || !OmniboxCapabilities.isFuseboxSupportedDeviceType()
                || !sOmniboxMultimodalInput.isEnabled()
                || !sMobileContextualSuggestions.isEnabled()) {
            return false;
        }
        String arm =
                OmniboxFeatureMap.getInstance()
                        .getFieldTrialParamByFeature(
                                OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS,
                                MOBILE_CONTEXTUAL_SUGGESTIONS_ARM_PARAM);
        return !MOBILE_CONTEXTUAL_SUGGESTIONS_MVT_ABLATION_ARM.equals(arm);
    }

    /** Returns whether the AI Mode button stays visible in AI Mode and doubles as send button. */
    public static boolean isStatefulAiModeButtonEnabled() {
        return OmniboxCapabilities.isDesktopPlatform() && sOmniboxStatefulAiModeButton.isEnabled();
    }

    /**
     * Returns whether the active stateful AI Mode button shows a close ("X") icon when there is no
     * text or attachment to submit.
     */
    public static boolean isStatefulAiModeButtonExitIconEnabled() {
        return isStatefulAiModeButtonEnabled()
                && sOmniboxStatefulAiModeButtonShowExitIcon.getValue();
    }

    /** Returns whether dynamic AI Mode fulfillment routing is enabled for the Android Omnibox. */
    public static boolean isDynamicAimFulfillmentEnabled() {
        return sDynamicAimFulfillment.isEnabled()
                && sDynamicAimFulfillmentAndroidOmnibox.isEnabled();
    }

    private static @Nullable Boolean sDebounceKeyboardVisibilityForTesting;

    /**
     * Returns whether the base Omnibox keyboard-visibility mitigation kill switch is enabled
     * (suppresses the legacy NTP fakebox accessibility focus reset and gates {@link
     * #shouldDebounceKeyboardVisibilityInUrlBar()}).
     */
    public static boolean isDebounceKeyboardVisibilityEnabled() {
        if (sDebounceKeyboardVisibilityForTesting != null) {
            return sDebounceKeyboardVisibilityForTesting;
        }
        return sDebounceKeyboardVisibility.isEnabled();
    }

    /** Modifies the output of {@link #isDebounceKeyboardVisibilityEnabled()} for testing. */
    public static void setDebounceKeyboardVisibilityForTesting(@Nullable Boolean value) {
        sDebounceKeyboardVisibilityForTesting = value;
        ResettersForTesting.register(() -> sDebounceKeyboardVisibilityForTesting = null);
    }

    /**
     * Returns whether {@code UrlBarCoordinator} should debounce keyboard visibility transitions.
     * Gated separately from {@link #isDebounceKeyboardVisibilityEnabled()} so the legacy NTP
     * fakebox accessibility workaround stays suppressed even when UrlBar debouncing is disabled.
     */
    public static boolean shouldDebounceKeyboardVisibilityInUrlBar() {
        return isDebounceKeyboardVisibilityEnabled()
                && sDebounceKeyboardVisibilityInUrlBar.getValue();
    }

    /** Modifies the {@code debounce_url_bar} parameter for testing. */
    public static void setDebounceKeyboardVisibilityInUrlBarForTesting(boolean value) {
        sDebounceKeyboardVisibilityInUrlBar.setForTesting(value);
    }

    /**
     * Returns whether the UrlBar should switch IME configuration between URL entry and natural text
     * composition based on the active request type.
     */
    public static boolean isUrlBarAimNaturalTextImeEnabled() {
        if (sUrlBarAimNaturalTextImeForTesting != null) {
            return sUrlBarAimNaturalTextImeForTesting;
        }
        return sUrlBarAimNaturalTextIme.isEnabled();
    }

    /** Modifies the output of {@link #isUrlBarAimNaturalTextImeEnabled()} for testing. */
    public static void setUrlBarAimNaturalTextImeForTesting(@Nullable Boolean value) {
        sUrlBarAimNaturalTextImeForTesting = value;
        ResettersForTesting.register(() -> sUrlBarAimNaturalTextImeForTesting = null);
    }

    /**
     * Returns whether zero-suggest prefetch should be triggered when a page finishes loading on
     * Android, aligning with Desktop's page-load and tab-switch behavior.
     */
    public static boolean isZeroSuggestPrefetchOnPageLoadAndTabSwitchEnabled() {
        return sZeroSuggestPrefetchOnPageLoadAndTabSwitch.isEnabled();
    }

    /**
     * Returns whether the typed-text autocomplete request should be started right after the next
     * frame is drawn, rather than after a fixed delay.
     */
    public static boolean isPostFrameAutocompleteStartEnabled() {
        return sOmniboxPostFrameAutocompleteStart.isEnabled();
    }

    /**
     * Returns whether the duplicate focus-time zero-suggest prefetch should be skipped when the
     * on-focus zero-suggest request is already running.
     */
    public static boolean isSkipDuplicateZpsPrefetchEnabled() {
        return sOmniboxSkipDuplicateZpsPrefetch.isEnabled();
    }

    /**
     * Returns whether suggestion icons should be sourced from native vector icon definitions
     * (rasterized SkPaths) rather than Android XML drawables.
     */
    public static boolean isNativeVectorIconsEnabled() {
        return sOmniboxNativeVectorIcons.isEnabled();
    }

    /**
     * Returns whether Fusebox icons identified by IconResourceIds should be rendered from the
     * native OmniboxIconSource rather than bundled Android drawables.
     */
    public static boolean isFuseboxNativeIconsEnabled() {
        return sOmniboxFuseboxNativeIcons.isEnabled();
    }

    /**
     * Returns the maximum number of prefetches that can be triggered by touch down events within an
     * omnibox session.
     */
    public static int getMaxPrefetchesPerOmniboxSession() {
        return sTouchDownTriggerMaxPrefetchesPerSession.getValue();
    }

    /**
     * Returns whether the rich inline autocomplete URL should be shown.
     *
     * @param inputCount the count of characters user input.
     * @return Whether the rich inline autocomplete URL should be shown.
     */
    public static boolean shouldShowRichInlineAutocompleteUrl(int inputCount) {
        return inputCount >= DEFAULT_RICH_INLINE_MIN_CHAR;
    }

    /** Modifies the output of {@link #shouldShowBottomSheetPopup()} for testing. */
    public static void setShowBottomSheetPopupForTesting(boolean value) {
        sMultimodalShowBottomSheetPopup.setForTesting(value);
        sFuseboxPopupShowBottomSheet.setForTesting(value);
    }

    /** Modifies the output of {@link #shouldUseCarousel()} for testing. */
    public static void setUseCarouselForTesting(boolean value) {
        sFuseboxPopupCarousel.setForTesting(value);
    }

    /** Modifies the output of {@link #shouldUseScrollableCarousel()} for testing. */
    public static void setUseScrollableCarouselForTesting(boolean value) {
        sFuseboxPopupScrollableCarousel.setForTesting(value);
    }

    /** Modifies the output of {@link #hasAccordion()} for testing. */
    public static void setUseAccordionForTesting(boolean value) {
        sFuseboxPopupAccordion.setForTesting(value);
    }

    /** Modifies the output of {@link #shouldPutCurrentTabFirst()} for testing. */
    public static void setPutCurrentTabFirstForTesting(boolean value) {
        sFuseboxPopupPutCurrentTabFirst.setForTesting(value);
    }

    /** Returns whether the bottom sheet popup should be shown. */
    public static boolean shouldShowBottomSheetPopup() {
        if (OmniboxCapabilities.isDesktopPlatform()) {
            return false;
        }
        return sOmniboxFuseboxPopupVariations.isEnabled()
                ? sFuseboxPopupShowBottomSheet.getValue()
                : sMultimodalShowBottomSheetPopup.getValue();
    }

    /** Returns whether the popup should use a horizontal carousel for attachments. */
    public static boolean shouldUseCarousel() {
        return shouldShowBottomSheetPopup() && sFuseboxPopupCarousel.getValue();
    }

    /** Returns whether the popup should use a scrollable carousel for attachments. */
    public static boolean shouldUseScrollableCarousel() {
        return shouldUseCarousel() && sFuseboxPopupScrollableCarousel.getValue();
    }

    /** Returns whether the popup should use a collapsible accordion for tools. */
    public static boolean hasAccordion() {
        if (OmniboxCapabilities.isDesktopPlatform()) {
            return false;
        }
        return sFuseboxPopupAccordion.getValue();
    }

    /** Returns whether "Ask about this page" should be placed first before attachments. */
    public static boolean shouldPutCurrentTabFirst() {
        return sFuseboxPopupPutCurrentTabFirst.getValue();
    }

    /**
     * Returns whether the popup has a pinned section between the attachments and the "More options"
     * button, which holds the pinned current tab and pinned tools.
     */
    public static boolean hasFuseboxPinnedSection() {
        return sOmniboxFuseboxPopupVariations.isEnabled() && !shouldUseScrollableCarousel();
    }

    /**
     * Checks whether the fusebox is enabled for the current combination of context, device and flag
     * state, disabling the fusebox on unsupported device and experience configurations.
     */
    public static boolean isMultimodalInputEnabled(Context context) {
        if (!OmniboxCapabilities.isFuseboxSupportedDeviceType()) {
            return false;
        }
        return sOmniboxMultimodalInput.isEnabled();
    }
}
