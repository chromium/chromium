// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.common;

import org.chromium.base.BaseFeatures;
import org.chromium.base.BaseSwitches;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.cc.base.CcFeatures;
import org.chromium.cc.base.CcSwitches;
import org.chromium.components.autofill.AndroidAutofillFeatures;
import org.chromium.components.autofill.AutofillFeatures;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.gwp_asan.GwpAsanFeatures;
import org.chromium.components.metrics.MetricsFeatures;
import org.chromium.components.metrics.MetricsSwitches;
import org.chromium.components.network_session_configurator.NetworkSessionSwitches;
import org.chromium.components.payments.PaymentFeatureList;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.components.safe_browsing.SafeBrowsingFeatures;
import org.chromium.components.sensitive_content.SensitiveContentFeatures;
import org.chromium.components.variations.VariationsSwitches;
import org.chromium.components.viz.common.VizFeatures;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.gpu.config.GpuFeatures;
import org.chromium.gpu.config.GpuSwitches;
import org.chromium.media.MediaFeatures;
import org.chromium.net.NetFeatures;
import org.chromium.services.network.NetworkServiceFeatures;
import org.chromium.services.tracing.TracingServiceFeatures;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.base.UiBaseFeatures;
import org.chromium.ui.events.UiEventsFeatures;
import org.chromium.ui.gfx.GfxSwitches;

/**
 * List of experimental features/flags supported for user devices. Add features/flags to this list
 * with scrutiny: any feature/flag in this list can be enabled for production Android devices, and
 * so it must not compromise the Android security model (i.e., WebView must still protect the app's
 * private data from being user visible).
 *
 * <p>This lives in the common package so it can be shared by dev UI (to know which features/flags
 * to display) as well as the WebView implementation (so it knows which features/flags are safe to
 * honor).
 */
@NullMarked
public final class ProductionSupportedFlagList {
    // Do not instantiate this class.
    private ProductionSupportedFlagList() {}

    /**
     * A list of commandline flags supported on user devices. See
     * android_webview/docs/developer-ui.md for info about how this is used
     * (https://chromium.googlesource.com/chromium/src/+/HEAD/android_webview/docs/developer-ui.md#Adding-your-flags-and-features-to-the-UI).
     *
     * <p>See
     * https://chromium.googlesource.com/chromium/src/+/HEAD/tools/metrics/histograms/README.md#Flag-Histograms
     * for more info about flag labels if you want histogram data about usage. This involves
     * updating the "LoginCustomFlags" field in tools/metrics/histograms/enums.xml.
     */
    public static final Flag[] sFlagList = {
        // These initial entries are kept at the top of the list for ease of access.
        // New entries should be added to the sorted section below.
        Flag.commandLine(
                AwSwitches.HIGHLIGHT_ALL_WEBVIEWS,
                "Highlight the contents (including web contents) of all WebViews with a yellow "
                        + "tint. This is useful for identifying WebViews in an Android "
                        + "application."),
        Flag.commandLine(
                AwSwitches.NET_LOG,
                "Enables net logs for WebViews within an application, all network activity"
                        + " will be recorded to a JSON file. Can only"
                        + " be used when WebContentsDebuggingEnabled is enabled."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_VERBOSE_LOGGING,
                "WebView will log additional debugging information to logcat, such as "
                        + "variations and commandline state."),
        Flag.commandLine(
                CcSwitches.SHOW_COMPOSITED_LAYER_BORDERS,
                "Renders a border around compositor layers to help debug and study layer "
                        + "compositing."),
        Flag.commandLine(
                AwSwitches.FINCH_SEED_EXPIRATION_AGE,
                "Forces all variations seeds to be considered stale.",
                "0"),
        Flag.commandLine(
                AwSwitches.FINCH_SEED_IGNORE_PENDING_DOWNLOAD,
                "Forces the WebView service to reschedule a variations seed download job even "
                        + "if one is already pending."),
        Flag.commandLine(
                AwSwitches.FINCH_SEED_NO_CHARGING_REQUIREMENT,
                "Forces WebView's service to always schedule a new variations seed download "
                        + "job, even if the device is not charging. Note this switch may be "
                        + "necessary for testing on Android emulators as these are not always "
                        + "considered to be charging."),
        Flag.commandLine(
                AwSwitches.FINCH_SEED_MIN_DOWNLOAD_PERIOD,
                "Disables throttling of variations seed download jobs.",
                "0"),
        Flag.commandLine(
                AwSwitches.FINCH_SEED_MIN_UPDATE_PERIOD,
                "Disables throttling of new variations seed requests to the WebView service.",
                "0"),
        Flag.commandLine(
                MetricsSwitches.FORCE_ENABLE_METRICS_REPORTING,
                "Forces WebView's metrics reporting to be enabled. This overrides user "
                        + "settings and capacity sampling, but does not override the app's "
                        + "choice to opt-out."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_LOG_JS_CONSOLE_MESSAGES,
                "Mirrors JavaScript console messages to system logs."),
        Flag.commandLine(
                BaseSwitches.ENABLE_CRASH_REPORTER_FOR_TESTING,
                "Used for turning on Breakpad crash reporting in a debug environment where "
                        + "crash reporting is typically compiled but disabled."),
        Flag.commandLine(
                GpuSwitches.DISABLE_GPU_RASTERIZATION,
                "Disables GPU rasterization, i.e. rasterizes on the CPU only."),
        Flag.commandLine(
                GpuSwitches.IGNORE_GPU_BLOCKLIST,
                "Overrides the built-in software rendering list and enables "
                        + "GPU acceleration on unsupported device configurations."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_ENABLE_MODERN_COOKIE_SAME_SITE,
                "Enables modern SameSite cookie behavior: 1) SameSite=Lax by default "
                        + "(cookies without a SameSite attribute are treated as SameSite=Lax); "
                        + "2) Schemeful Same-Site (site boundaries include the URL scheme)."),
        Flag.commandLine(
                ContentSwitches.SITE_PER_PROCESS,
                "Security mode that enables site isolation for all sites inside WebView. In "
                        + "this mode, each renderer process will contain pages from at most "
                        + "one site, using out-of-process iframes when needed. Highly "
                        + "experimental."),
        Flag.commandLine(
                NetworkSessionSwitches.ENABLE_HTTP2_GREASE_SETTINGS,
                "Enable sending HTTP/2 SETTINGS parameters with reserved identifiers."),
        Flag.commandLine(
                NetworkSessionSwitches.DISABLE_HTTP2_GREASE_SETTINGS,
                "Disable sending HTTP/2 SETTINGS parameters with reserved identifiers."),
        Flag.commandLine(
                VariationsSwitches.ENABLE_FINCH_SEED_DELTA_COMPRESSION,
                "Enables delta-compression when requesting a new seed from the server."),
        Flag.commandLine(
                VariationsSwitches.VARIATIONS_SEED_CORPUS,
                "Requests the experimental variations seed from the variations server.",
                "experimental"),
        Flag.commandLine(
                AwSwitches.WEBVIEW_FENCED_FRAMES,
                "Enables fenced frames. Also enables PrivacySandboxAdsAPIsOverride."),
        Flag.commandLine(
                AwSwitches.DEBUG_BSA,
                "Override and enable features useful for BSA library testing/debugging."),
        Flag.commandLine(
                ContentSwitches.DISABLE_DOMAIN_BLOCKING_FOR3DAP_IS,
                "Disable the per-domain blocking for 3D APIs after GPU reset. "
                        + "This switch is intended only for tests."),
        // Add new commandline switches and features below.
        // Entries below are sorted alphabetically by the feature/switch identifier
        // (ignoring any Java class prefix and '_'/'-' characters, case-insensitively).
        //
        // This uses a block syntax comment to avoid getting reformatted.
        /* go/keep-sorted start block=yes case=no allow_yaml_lists=yes by_regex=[{'(?:^.*?\(\s*\w*\s*[."]|[_-]+)([^\W_]+)|\W.*': $1}] presubmit: ignore-long-line */
        Flag.baseFeature(
                GpuFeatures.AAPM_BLOCKS_WEB_GPU,
                "Android Advanced Protection Mode (AAPM) blocks WebGPU for At-Risk Users."),
        Flag.baseFeature(
                "AAudioVariableSizedCallbacks",
                "Enables support for variable sized callbacks in AAudio."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_ANDROID_MATH,
                "Enables exposing additional MathML information in"
                        + " AccessibilityNodeInfoCompat.MathInfoCompat to screen readers."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_CLEAR_CACHE_ON_CROSS_DOCUMENT_NAV,
                "Clear AccessibilityNodeInfo cache on cross-document navigation"),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_DOCUMENT_STRUCTURE_ROLE_DESCRIPTIONS,
                "When enabled alongside AccessibilityMapToNewDocumentStructureClassNames, stops"
                        + " populating the role string in roleDescription for document structure"
                        + " roles (aria-roledescription is preserved)."),
        Flag.baseFeature(
                AccessibilityFeatures
                        .ACCESSIBILITY_DEPRECATE_EDITORIAL_ANNOTATIONS_ROLE_DESCRIPTIONS,
                "When enabled alongside AccessibilityMapToNewEditorialAnnotationsClassNames,"
                        + " stops populating roleDescription for editorial annotation roles."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_LANDMARK_ROLE_DESCRIPTIONS,
                "When enabled alongside AccessibilityMapToNewLandmarkClassNames, stops populating"
                        + " the role string in roleDescription for landmark roles"
                        + " (aria-roledescription is preserved)."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_DEPRECATE_TEXT_FORMATTING_ROLE_DESCRIPTIONS,
                "When enabled alongside AccessibilityMapToNewTextFormattingClassNames, stops"
                        + " populating the role string in roleDescription for text formatting"
                        + " roles (aria-roledescription is preserved)."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_KEYBOARD_ATTACHED,
                "When enabled, the Android framework will be notified when the text cursor or input"
                        + " focus moves and a physical keyboard is attached."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_NO_KEYBOARD,
                "When enabled, the Android framework will be notified when the text cursor or input"
                        + " focus moves and no physical keyboard is attached."),
        Flag.baseFeature(
                ContentFeatures.ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND,
                "Register, un-register Accessibility broadcast receiver on a background thread."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_DOCUMENT_STRUCTURE_CLASS_NAMES,
                "When enabled, maps Android a11y document structure roles to their new className"
                        + " strings."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_EDITORIAL_ANNOTATIONS_CLASS_NAMES,
                "When enabled, maps Android a11y editorial annotation roles to their new"
                        + " className strings."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_LANDMARK_CLASS_NAMES,
                "When enabled, maps Android a11y landmark roles to their new className strings."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_MAP_TO_NEW_TEXT_FORMATTING_CLASS_NAMES,
                "When enabled, maps Android a11y text formatting roles to their new className"
                        + " strings."),
        Flag.baseFeature(
                ContentFeatures.ACCESSIBILITY_SEQUENTIAL_FOCUS,
                "When enabled, keyboard focus starting point will be synchronized with"
                        + " accessibility focus."),
        Flag.baseFeature(
                AccessibilityFeatures.ACCESSIBILITY_TEXT_FORMATTING,
                "Enables text formatting information to be surfaced as Spans on"
                    + " AccessibilityNodeInfo text for consumption by ATs like screen readers."),
        Flag.baseFeature(
                VizFeatures.ACK_ON_SURFACE_ACTIVATION_WHEN_INTERACTIVE,
                "Enable immediately sending acks to clients when a viz surface activates and when"
                        + " that surface is a dependency of an interactive frame (i.e., when there"
                        + " is an active scroll or a touch interaction). This effectively removes"
                        + " back-pressure in this case. This can result in wasted work and "
                        + " contention, but should regularize the timing of client rendering."),
        Flag.baseFeature(
                NetFeatures.ADDITIONAL_DELAY_MAIN_JOB,
                "Adds an additional delay to the main job to increase HTTP/3 usage."),
        Flag.baseFeature(
                NetFeatures.ADDRESS_SORTER_CONNECT_CACHE,
                "Enables caching the results of UDP connect() results in AddressSorterPosix."),
        Flag.baseFeature(
                SafeBrowsingFeatures.ADD_WARNING_SHOWN_TS_TO_CLIENT_SAFE_BROWSING_REPORT,
                "When enabled, client reports will include a timestamp of when the warning was "
                        + "shown to the user"),
        Flag.baseFeature(
                NetFeatures.ADJUST_I_PV6_FALLBACK_TIME,
                "Enables controlling the Happy Eyeballs slow timer (IPv6 fallback time)"),
        Flag.baseFeature(
                NetFeatures.ADJUST_QUIC_SLOW_TIMER_DELAY,
                "Enables controlling the QUIC slow timer"),
        Flag.baseFeature(BaseFeatures.ALIGN_WAKE_UPS, "Align delayed wake ups at 125 Hz"),
        Flag.baseFeature(
                BlinkFeatures.ALLOW_DATAPIPE_DRAINED_AS_BYTES_CONSUMER_IN_BF_CACHE,
                "When enabled, allow pages with drained datapipe into bfcache."),
        Flag.baseFeature(
                VizFeatures.ALLOW_UNDAMAGED_NONROOT_RENDER_PASS_TO_SKIP,
                "Enable optimization for skipping undamaged nonroot render passes."),
        Flag.baseFeature(
                "AlwaysUse64BitCrashHandlerIfAvailable",
                "When enabled, 32-bit browser processes launch a 64-bit Crashpad handler for"
                        + " client processes if a 64-bit handler is available."),
        Flag.baseFeature(
                "AlwaysUseAudioManagerOutputFramesPerBuffer",
                "Use buffer size from AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER for "
                        + "optimal output frame size."),
        Flag.baseFeature(
                "AndroidAutofillBlockOnCertificateError",
                "When enabled, Android Autofill is not offered on pages with certificate"
                        + " errors."),
        Flag.baseFeature(
                "AndroidAutofillDisablePrefillKeyboardSuppression",
                "When enabled, disables keyboard suppression for prefill bottom sheets on all"
                        + " Android versions while keeping CredMan suppression."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_FETCH_SERVICE_INFO_ASYNC_NAME,
                "When enabled, fetches the Android autofill service component name on a"
                        + " background thread instead of blocking the UI thread."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_FIELDS_UPDATED_ON_SELECT_NAME,
                "Enable updating autofill field origin on select control change."),
        Flag.baseFeature(
                "AndroidAutofillFillNonSensitiveCardFieldsInMainFrame",
                "When filling from a cross-origin payment iframe, lets cardholder name and"
                        + " expiration date fields in the main frame be filled if their values"
                        + " pass strict checks."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_IMPROVED_VISIBILITY_DETECTION_NAME,
                "Enable improved visibility detection form fields sent to the Android "
                        + "Autofill framework."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_INCLUDE_ADDRESS_SELECT_OPTION_VALUES_NAME,
                "When enabled, state and country select elements include both option display"
                        + " texts and non-numeric option values in"
                        + " ViewStructure.setAutofillOptions."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER_NAME,
                "Enable lazily initializing framework Autofill wrapper."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_REFETCH_MANAGER_IF_DISABLED_NAME,
                "When enabled, fetches the Android AutofillManager again if it's disabled or"
                        + " after an app moves a WebView to a different Activity."),
        Flag.baseFeature(
                "AndroidAutofillSkipPrefillKeyboardSuppression",
                "When enabled, skips prefill bottom-sheet keyboard suppression on Android 16+ and"
                        + " when the form has changed since the prefill request."),
        Flag.baseFeature(
                AndroidAutofillFeatures.ANDROID_AUTOFILL_SUPPRESS_OFFSCREEN_DATALIST_NAME,
                "When enabled, datalist popups are suppressed when the field is outside the"
                        + " container view's visible bounds."),
        Flag.baseFeature(
                ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
                "When enabled, forces pushing active text input state update calculation "
                        + "whenever focus is gained on an editable text field."),
        Flag.baseFeature(
                ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS,
                "When enabled, forces pushing active text input state update calculation "
                        + "whenever window focus is gained and resets input state when window "
                        + "focus is lost."),
        Flag.baseFeature(UiAndroidFeatures.ANDROID_HDR, "Enables HDR support"),
        Flag.baseFeature(
                ContentFeatures.ANDROID_MEDIA_INSERTION,
                "When enabled, IMEs should be able to insert media content such as images, gifs and"
                        + " stickers."),
        Flag.baseFeature(
                PaymentFeatureList.ANDROID_PAYMENT_INTENTS_OMIT_DEPRECATED_PARAMETERS,
                "Omit the deprecated parameters from the intents that are sent to "
                        + "Android payment apps in the PaymentRequest API."),
        Flag.baseFeature(
                ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE,
                "When enabled, physical keyboard autocorrect underline will display"),
        Flag.baseFeature(
                ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE_V2,
                "When enabled, physical keyboard autocorrect underline will display. V2 simplifies"
                        + " V1, while improving the input compatibility."),
        Flag.baseFeature(
                ContentFeatures.ANDROID_REMOVE_SET_LOCAL_FOCUS_WORKAROUND_ON_BAKLAVA,
                "Removes the setLocalFocus workaround and delay for multi-display setups on "
                        + "Baklava and above."),
        Flag.baseFeature(
                VizFeatures.ANDROID_SURFACE_CONTROL_HDR_OVERLAYS,
                "Enable the use of overlays on devices which support them for HDR content"
                        + " playback."),
        Flag.baseFeature(
                "AndroidSurfaceControlLegacySetSecure",
                "Uses the legacy SurfaceControl.Transaction setFlags reflection path to mark"
                        + " secure overlays on Android versions before the NDK API."),
        Flag.baseFeature(
                "AndroidSurfaceControlSetSecure",
                "Marks software-protected video SurfaceControl overlays secure to prevent"
                        + " screen capture."),
        Flag.baseFeature(
                BlinkFeatures.ANDROID_SYSTEM_FONT_PREWARMING,
                "Prewarms system fonts on Android to improve initial rendering latency."),
        Flag.baseFeature(
                BaseFeatures.ANDROID_THREAD_PRIORITY,
                "Allows fine-grained control of thread priorities on Android."),
        Flag.baseFeature(
                UiAndroidFeatures.ANDROID_USE_CORRECT_DISPLAY_WORK_AREA,
                "Enable accounting system UI for computing the display work area."),
        Flag.baseFeature(
                "AndroidYuvOverlayEvenAlignment",
                "Enforces 2-pixel even boundary alignment for YUV hardware video overlays in"
                        + " SurfaceControl to prevent odd-coordinate display scaling rejections."),
        Flag.baseFeature(
                NetFeatures.ASSUME_QUIC_BROKEN_UNTIL_VERIFIED_ON_CURRENT_NETWORK,
                "When enabled, assumes QUIC is broken until a QUIC handshake succeeds on"
                        + " the current network."),
        Flag.baseFeature(
                "AsyncBeforeUnload",
                "If enabled, runs beforeunload handlers asynchronously when the user"
                        + " hasn't interacted with the frame."),
        Flag.baseFeature(
                NetFeatures.ASYNC_DNS_QUIC_JOB, "Enables asynchronous DNS resolutions for QUIC"),
        Flag.baseFeature(
                NetFeatures.ASYNC_QUIC_SESSION, "Enables asynchronous QUIC session creation"),
        Flag.baseFeature(NetFeatures.ASYNC_RETRY_ON_TOO_MANY_CONNECTION_ERRORS),
        Flag.baseFeature(
                GpuFeatures.ASYNC_WEB_GL_COMMAND_BUFFER_TEARDOWN,
                "Tears down unshared main-thread WebGL command buffers asynchronously to avoid"
                        + " synchronous teardown IPC waits."),
        Flag.baseFeature(
                MediaFeatures.AUDIO_RENDERER_MIXER_IMMEDIATE_PAUSE,
                "Immediately pauses the underlying audio output stream on explicit media"
                        + " player pauses instead of waiting for the 10-second mixer pause delay."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_ACCEPT_DOM_MUTATION_AFTER_AUTOFILL_SUBMISSION,
                "Accepts DOM_MUTATION_AFTER_AUTOFILL submissions detected on password forms."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_ANDROID_USE_GLOBAL_ID_FOR_FORM_COMPARISON,
                "When enabled, forms are compared using FormGlobalIds instead of attribute-based"
                        + " similarity."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_BETTER_LOCAL_HEURISTIC_PLACEHOLDER_SUPPORT,
                "Treats placeholders as a separate signal for Autofill local heuristics"),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_BETTER_METADATA_RANDOMIZATION_AND_THROTTLING,
                "When enabled, randomized field metadata is seeded per upload and uploads are"
                        + " throttled independently."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_DEFER_SAME_DOCUMENT_SUBMISSION_INFERENCE,
                "When enabled, defers same-document navigation form submission inference"
                        + " to avoid forcing synchronous style and layout updates."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_DISALLOW_MORE_HYPHEN_LIKE_LABELS,
                "Disallows labels that only contain em dashes, minuses, fullwidth hyphens and other"
                        + " special characters."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_ENABLE_EXPIRATION_DATE_IMPROVEMENTS,
                "Enables various improvements to handling expiration dates."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_EXTEND_ZIP_CODE_VALIDATION,
                "When enabled, zip code validation is extended to support more countries."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_EXTRACT_SHADOW_DOM_IFRAMES,
                "When enabled, Autofill also extracts iframes inside shadow DOM."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_FIX_STATE_COUNTRY_MISCLASSIFICATION,
                "When enabled, the rationalization engine will fix misclassifications where"
                        + " a field is detected as a COUNTRY when it should be a STATE or vice"
                        + " versa."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_GREEK_REGEXES,
                "When enabled, Greek regexes are used for parsing in branded builds."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_IMPROVE_CLASSIFICATION_FOR_TWO_WORD_LAST_NAMES,
                "When enabled, corrects misclassification of NAME_LAST as NAME_LAST_SECOND"
                        + " when NAME_LAST_FIRST is absent."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_IMPROVE_ZIP_CODE_REGEX_PRECISION,
                "When enabled, stricter zip code regex patterns are applied to avoid false"
                        + " positives."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_MOVE_SMALL_FORM_LOGIC_TO_CLIENT,
                "Moves the small form handling from Autofill server to client."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_ONLY_CONSIDER_SINGLE_FIELD_FORMS_AS_SEARCH_FORMS,
                "When enabled, only single-field forms can be considered search forms."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_PAGE_LANGUAGE_DETECTION,
                "Enables Autofill to retrieve the page language for form parsing."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_POLICY_CONTROLLED_FEATURE_AUTOFILL,
                "Enables the policy-controlled feature \"autofill\"."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_POLICY_CONTROLLED_FEATURE_MANUAL_TEXT,
                "Enables the policy-controlled feature \"manual-text\"."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_QUERY_PER_IFRAME_STRUCTURAL_SIGNATURES,
                "Controls whether iframe subqueries use their host form's structural signature and"
                        + " omit main-form-only metadata."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_SERVER_EXPERIMENTAL_SIGNATURES,
                "When enabled, Autofill will send the structural form signature and low-precision"
                    + " hashes of form and field metadata, and evaluate the accuracy of returned"
                    + " experimental predictions."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_STRICTER_PHONE_EXTENSION_REGEX,
                "When enabled, applies a stricter phone extension regex to avoid false"
                        + " positives."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_SUPPORT_COMBINED_ZIP_AND_CITY_FR,
                "When enabled, fields that combine postal code and city in France will be parsed"
                        + " correctly."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_SUPPORT_SPLIT_ZIP_CODE,
                "When enabled, two-part zip codes are splitted into two fields while filling and"
                        + " imported from two adjacent fields."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_SUPPORT_STANDALONE_ZIP_CODE_GLOBALLY,
                "When enabled, standalone zip code fields are detected globally."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_USE_CO_ADDRESS_MODEL,
                "When enabled, Autofill uses a custom address model for Colombia."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_USE_IN_ADDRESS_MODEL,
                "When enabled, Autofill uses a custom address model for India."),
        Flag.baseFeature(
                AutofillFeatures.AUTOFILL_USE_NEGATIVE_PATTERN_FOR_ALL_ATTRIBUTES,
                "When enabled, parser won't try to match other attributes if any of the negative"
                        + " patterns matched."),
        Flag.baseFeature(
                NetFeatures.AVOID_DLOPEN_FOR_NETWORK_BLOCKED_REASON,
                "Calls android_getnetworkblockedreason via weak linking instead of dlopen/dlsym."),
        Flag.baseFeature(
                NetFeatures.AVOID_ENTRY_CREATION_FOR_NO_STORE,
                "Avoid creating net cache entries for transactions that are most likely no-store."),
        Flag.baseFeature("AvoidScheduleWorkDuringNativeEventProcessing"),
        Flag.baseFeature(
                "AvoidUnnecessaryBeforeUnloadCheckSync",
                "If enabled, synchronously continues navigation when beforeunload handlers are"
                        + " not registered, or runs reentrancy investigation checks depending on"
                        + " mode."),
        Flag.baseFeature(
                "AwMetricsLogTrimming",
                "Controls WebView-specific trimming thresholds for metrics logs."),
        Flag.baseFeature(
                BlinkFeatures.BACK_FORWARD_CACHE_SEND_NOT_RESTORED_REASONS,
                "Expose NotRestoredReasons via PerformanceNavigationTiming API."),
        Flag.baseFeature(
                "BackForwardCacheSizeOnMemoryPressure",
                "Overrides the number of pages kept in the back/forward cache on memory"
                        + " pressure. Without params, memory pressure doesn't prune the cache."),
        Flag.baseFeature(
                BlinkFeatures.BACKGROUND_RESOURCE_FETCH,
                "Process resource requests in a background thread inside Blink."),
        Flag.baseFeature(
                BaseFeatures.BASE_LOCK_TRY_SPIN,
                "When enabled, base::Lock will try to acquire the lock in user space multiple times"
                        + " before blocking in the kernel."),
        Flag.baseFeature("BatchNativeEventsInMessagePumpEpoll"),
        Flag.baseFeature(
                "BatteryStatusManagerBroadcastReceiverInBackground",
                "Register, unregister Battery Status Manager broadcast receiver on a background"
                        + " thread."),
        Flag.baseFeature(
                AutofillFeatures.BETTER_VALIDATION_FOR_STRINGS_FROM_RENDERER,
                "When enabled, stricter validation is applied to strings received from the"
                        + " renderer."),
        Flag.baseFeature(
                BlinkFeatures.BF_CACHE_OPEN_BROADCAST_CHANNEL,
                "Start putting pages with broadcast channel into bfcache."),
        Flag.baseFeature(
                BlinkFeatures.BIG_STRING16_USE8_BIT_IF_POSSIBLE,
                "Stores incoming large 16-bit strings in Blink as 8-bit when possible."),
        Flag.baseFeature(
                NetworkServiceFeatures.BIND_RESTRICTED_COOKIE_MANAGER_TO_HIGH_PRIORITY_TASK_RUNNER,
                "Bind RestrictedCookieManager Mojo receivers to the highest priority"
                        + " NetTaskScheduler task runner."),
        Flag.baseFeature(
                NetworkServiceFeatures.BIND_URL_LOADER_FACTORY_TO_HIGH_PRIORITY_TASK_RUNNER),
        Flag.baseFeature(
                BlinkFeatures.BLINK_LIFECYCLE_SCRIPT_FORBIDDEN,
                "Disallow script execution during blink lifecycle update."),
        Flag.baseFeature(
                "BlinkUseLargeEmptySlotSpanRingForBufferRoot",
                "Tuning memory allocator for speed - large empty slot span ring for Blink buffer"
                        + " root"),
        Flag.baseFeature(
                PermissionsAndroidFeatureList.BLOCK_MIDI_BY_DEFAULT,
                "This flag won't block MIDI by default in WebView. In fact "
                        + "it makes sure the changes made to do so in "
                        + "Chromium won't affect WebView."),
        Flag.baseFeature(
                BlinkFeatures.BOOST_FONT_LOADING_TASK_PRIORITY,
                "If enabled, font loading tasks have higher priority on visible pages"),
        Flag.baseFeature(
                BlinkFeatures.BOOST_IMAGE_SET_LOADING_TASK_PRIORITY,
                "If enabled, image set loading tasks have higher priority on visible pages"),
        Flag.baseFeature(
                BlinkFeatures.BOOST_NON_RENDER_BLOCKING_STYLE_LOADING_TASK_PRIORITY,
                "If enabled, non-render-blocking style loading tasks have higher priority on"
                        + " visible pages"),
        Flag.baseFeature(
                BlinkFeatures.BOOST_RENDER_BLOCKING_STYLE_LOADING_TASK_PRIORITY,
                "If enabled, render-blocking style loading tasks have higher priority on visible"
                        + " pages"),
        Flag.baseFeature(
                BlinkFeatures.BOOST_VIDEO_LOADING_TASK_PRIORITY,
                "If enabled, video loading tasks have higher priority on visible pages"),
        Flag.baseFeature("BrowserThreadPoolAdjustment"),
        Flag.baseFeature(
                NetFeatures.CACHE_CERT_VERIFICATION,
                "Enables caching of certificate verification results"),
        Flag.baseFeature(
                NetworkServiceFeatures.CACHE_SHARING_FOR_PERVASIVE_RESOURCES,
                "When enabled, enables a singled-keyed HTTP cache for well-known privacy-safe"
                        + " resources."),
        Flag.baseFeature(
                ContentFeatures.CASE_INSENSITIVE_MHTML_MUST_DOWNLOAD,
                "When enabled, MHTML responses with mixed-case MIME types (e.g."
                        + " \"Multipart/Related\") for URLs other than file: and content: are"
                        + " treated as downloads, matching lowercase MHTML MIME types."),
        Flag.baseFeature(CcFeatures.CC_SLIMMING, "Reduce unnecessary work in CC frame updates."),
        Flag.baseFeature("ChangeGeneratedCodeCacheSize"),
        Flag.baseFeature(
                NetFeatures.CLEAR_BROKEN_ALTERNATIVE_SERVICES_ON_DEFAULT_NETWORK_CHANGE,
                "When enabled, clears all broken and recently-broken alternative services when"
                        + " the default network changes."),
        Flag.baseFeature(
                UiEventsFeatures.COMPENSATE_GESTURE_DETECTOR_TIMEOUTS,
                "Componesate for event processing delay for calculating gesture timeouts."),
        Flag.baseFeature(
                BlinkFeatures.COMPOSITE_CLIP_PATH_ANIMATION,
                "When enabled, clip-path animations run on the compositor thread."),
        Flag.baseFeature(
                NetworkServiceFeatures.COMPRESSION_DICTIONARY_LIMIT_EARLY_MATCHING,
                "When enabled, limits the early loading of compression dictionaries to document"
                        + " requests."),
        Flag.baseFeature(
                NetworkServiceFeatures.COMPRESSION_DICTIONARY_TTL,
                "When enabled, adds support an explicit compression dictionary lifetime using the"
                        + " `ttl` parameter in the `use-as-dictionary` HTTP response header."),
        Flag.baseFeature(GpuFeatures.CONDITIONALLY_SKIP_GPU_CHANNEL_FLUSH),
        Flag.baseFeature(
                NetFeatures.CONNECTION_KEEP_ALIVE_FOR_HTTP2,
                "When enabled, WebView#preconnect will use a ConnectionKeepAliveConfig for"
                    + " NetworkContext::PreconnectSocket in HTTP2, and will be informed when the"
                    + " connection drops"),
        Flag.baseFeature(
                MetricsFeatures.CONSOLIDATE_METRICS_SERVICE_LOCALES,
                "Consolidate the source of locale used by MetricsService."),
        Flag.baseFeature(
                BlinkFeatures.CONSTRUCTABLE_STYLESHEET_CACHE,
                "Enables StyleSheetContents cache for constructible stylesheets."),
        Flag.baseFeature(
                NetFeatures.COOKIE_MONSTER_PER_KEY_DELETE,
                "Uses per-key loading for single-domain CookieMonster deletes instead of"
                        + " triggering a global cookie store load."),
        Flag.baseFeature(
                AwFeatures.CREATE_SPARE_RENDERER_FOR_DEFAULT_PROFILE,
                "When enabled, creates a spare renderer process for the default WebView profile."),
        Flag.baseFeature(
                SafeBrowsingFeatures.CREATE_WARNING_SHOWN_CLIENT_SAFE_BROWSING_REPORTS,
                "When enabled, WARNING_SHOWN client reports will be sent when a warning is "
                        + "shown to the user"),
        Flag.baseFeature(
                NetFeatures.DATA_URL_MIME_TYPE_PARAMETER_PRESERVATION,
                "Preserve parameters in the MIME type of data: URLs."),
        Flag.baseFeature("DefaultANGLEVulkan", "Use the Vulkan backend of ANGLE."),
        Flag.baseFeature(
                "DefaultPassthroughCommandDecoder", "Use the passthrough GLES2 command decoder."),
        Flag.baseFeature(
                CcFeatures.DEFER_IMPL_INVALIDATION,
                "Allow main thread additional time to respond before creating a pending tree"),
        Flag.baseFeature(
                BlinkFeatures.DEFER_RENDERER_TASKS_AFTER_INPUT,
                "If enabled, some renderer tasks will be deferred after discrete input events, e.g."
                        + " keypress, and the subsequent frame"),
        Flag.baseFeature(
                NetworkServiceFeatures.DEPRECATE_UNLOAD,
                "If false prevents the gradual deprecation of the unload event."),
        Flag.baseFeature(
                NetworkServiceFeatures.DEPRECATE_UNLOAD_BY_ALLOW_LIST,
                "Unload Deprecation respects a list of allowed origins."),
        Flag.baseFeature(
                "DisableMemoryCacheRevalidation",
                "Disables Blink MemoryCache revalidation, falling back to reload."),
        Flag.baseFeature(
                BlinkFeatures.DISCARD_INPUT_EVENTS_TO_RECENTLY_MOVED_FRAMES,
                "Enables a browser intervention which silently ignores input events "
                        + "targeting a cross-origin iframe which has moved within its "
                        + "embedding page recently."),
        Flag.baseFeature(
                NetFeatures.DISK_CACHE_BACKEND_EXPERIMENT,
                "Enables the experimental disk cache backend for HTTP Cache"),
        Flag.baseFeature(
                NetworkServiceFeatures.DNS_HOST_MAPPING_EXPERIMENT,
                "Enables scoped DNS host-mapping rules from Finch for DNS latency experiments."),
        Flag.baseFeature(
                NetFeatures.DNS_TASK_ALLOW_PARTIAL_ADDRESS_RESULTS,
                "Allows the built-in DNS resolver (HostResolverDnsTask) to succeed when one"
                        + " address transaction (A or AAAA) succeeds and the sibling address"
                        + " transaction fails."),
        Flag.baseFeature(
                BlinkFeatures.DOCUMENT_POLICY_EXPECT_NO_LINKED_RESOURCES,
                "Enables the ability to use Document Policy header to control feature"
                        + " ExpectNoLinkedResources."),
        Flag.baseFeature(
                "DomStorageSqliteNewDatabases",
                "Controls the on-disk rollout of the SQLite backend for DomStorage on new"
                        + " databases."),
        Flag.baseFeature(
                "DoNotEvictOnAXLocationChange",
                "When enabled, do not evict the bfcache entry even when AXLocationChange happens."),
        Flag.baseFeature(
                UiAndroidFeatures.DRAG_DROP_REQUIRES_URI_PERMISSIONS,
                "When enabled, content URIs from other apps in a drop are ignored unless the drop"
                        + " granted URI permissions for them."),
        Flag.baseFeature(
                BlinkFeatures.DRAG_THRESHOLD_REQUIRES_MOUSE_MOVEMENT,
                "When enabled, the cursor needs to move past the drag start threshold in absolute"
                        + " screen coordinates rather than window-relative coordinates."),
        Flag.baseFeature(
                NetFeatures.DRAIN_SPDY_SESSION_SYNCHRONOUSLY_ON_REMOTE_ENDPOINT_DISCONNECT),
        Flag.baseFeature(
                NetFeatures.EARLY_COOKIE_LOAD_ON_PRECONNECT,
                "When enabled, cookies are loaded early on preconnect requests."),
        Flag.baseFeature("EnableCustomInputStreamBufferSize"),
        Flag.baseFeature(
                "EnableHangWatcher", "Controls whether hooks for hang detection are active"),
        Flag.baseFeature(
                NetFeatures.ENABLE_INTERMEDIATE_DNS_RESULTS,
                "Enables intermediate DNS results to ServiceEndpointRequest delegates"),
        Flag.baseFeature(
                TracingServiceFeatures.ENABLE_PERFETTO_SYSTEM_BACKGROUND_TRACING,
                "When enabled, WebView can write data in background during system tracing."),
        Flag.baseFeature(
                TracingServiceFeatures.ENABLE_PERFETTO_SYSTEM_TRACING,
                "When enabled, WebView exports trace events to the Android Perfetto service."),
        Flag.baseFeature(
                NetFeatures.ENABLE_QUIC_V6_TO_V4_MIGRATION,
                "Enables falling back to the initial DNS-resolved IPv4 address when a QUIC"
                        + " session connected over IPv6 attempts to migrate to an IPv4-only"
                        + " network."),
        Flag.baseFeature(NetFeatures.ENABLE_TLS13_EARLY_DATA, "Enables TLS 1.3 Early Data"),
        Flag.baseFeature(
                ContentFeatures.ENSURE_EXISTING_RENDERER_ALIVE,
                "Ensures the renderer is not dead when getting the process host for a site"
                        + " instance."),
        Flag.baseFeature(BlinkFeatures.EXPAND_COMPOSITED_CULL_RECT),
        Flag.baseFeature(
                MediaFeatures.EXTENDED_AUDIO_BITSTREAM_VALIDATION,
                "Enables extended audio bitstream validation (e.g., USAC/xHE-AAC) and disables"
                        + " encrypted xHE-AAC on Android."),
        Flag.baseFeature(
                GwpAsanFeatures.EXTREME_LIGHTWEIGHT_UAF_DETECTOR,
                "Enables the Extreme Lightweight UAF Detector."),
        Flag.baseFeature(BlinkFeatures.FENCED_FRAMES, "Enable Fenced Frames HTML Element."),
        Flag.baseFeature(
                BlinkFeatures.FENCED_FRAMES_API_CHANGES,
                "Enable Fenced Frames HTML Element extra APIs."),
        Flag.baseFeature(BlinkFeatures.FETCH_LATER_API, "Enables FetchLater API."),
        Flag.baseFeature(
                "FixDataPipeTrapBug",
                "Used to disable a specific bug fix for a long-standing bug that may"
                        + " have affected performance. Brief experiment for data collection"),
        Flag.baseFeature(
                MetricsFeatures.FLUSH_PERSISTENT_SYSTEM_PROFILE_ON_WRITE,
                "Controls whether to schedule a flush of persistent histogram memory "
                        + "immediately after writing a system profile to it."),
        Flag.baseFeature(
                "FontDataServiceAndroid",
                "Enables fetching system fonts from the browser's FontDataService in Android "
                        + "renderers."),
        Flag.baseFeature(
                BlinkFeatures.FONT_RESOURCE_DECODED_MEMORY_ACCOUNTING,
                "Counts decoded font data in MemoryCache size accounting."),
        Flag.baseFeature(
                BlinkFeatures.FORCE_WEB_CONTENTS_DARK_MODE,
                "Enables force dark mode to automatically darken page, it will be"
                        + " used when WebView is in dark mode, but website doesn't provide dark"
                        + " style."),
        Flag.baseFeature(ContentFeatures.FORWARD_MEMORY_PRESSURE_TO_BLINK_ISOLATES),
        Flag.baseFeature(
                NetFeatures.FURTHER_OPTIMIZE_PARSING_DATA_URLS,
                "Further optimize parsing data: URLs."),
        Flag.baseFeature(
                ContentFeatures.GIN_JAVA_BRIDGE_MOJO_SKIP_CLEAR_OBJECTS_ON_MAIN_DOCUMENT_READY,
                "Skips clearing objects on main document ready."),
        Flag.baseFeature(
                BlinkFeatures.GMS_CORE_EMOJI,
                "Enables retrieval of the emoji font through GMS Core "
                        + "improving emoji glyph coverage."),
        Flag.baseFeature(
                BlinkFeatures.GMS_CORE_EMOJI_COMPAT_NONE,
                "Appends compat=none to the GMS Core emoji font query to allow serving the 3D"
                        + " system emoji font."),
        Flag.baseFeature(
                GpuFeatures.GPU_PERSISTENT_CACHE,
                "Use GpuPersistentCache for GPU blob caching in memory and on disk (if "
                        + "enabled separately by enabling GpuShaderDiskCache)"),
        Flag.baseFeature(GwpAsanFeatures.GWP_ASAN_MALLOC, "GWP-ASan for `malloc()`."),
        Flag.baseFeature(
                GwpAsanFeatures.GWP_ASAN_MALLOC_SMART_SAMPLING,
                "Enables GWP-ASan smart sampling, which prioritizes allocation types that have not"
                        + " been sampled recently."),
        Flag.baseFeature(GwpAsanFeatures.GWP_ASAN_PARTITION_ALLOC, "GWP-ASan for PartitionAlloc."),
        Flag.baseFeature(NetFeatures.HAPPY_EYEBALLS_V2, "Enables Happy Eyeballs V2"),
        Flag.baseFeature(NetFeatures.HAPPY_EYEBALLS_V3, "Enables Happy Eyeballs V3"),
        Flag.baseFeature(
                MediaFeatures.HARDEN_URL_PROVISION_FETCHER,
                "Hardens URLProvisionFetcher against SSRF and OOM by restricting requests and"
                        + " redirects to HTTPS POST and enforcing a maximum response size."),
        Flag.baseFeature(BlinkFeatures.HARF_RUST_SHAPING, "Use HarfRust for text shaping."),
        Flag.baseFeature(
                SafeBrowsingFeatures.HASH_PREFIX_REAL_TIME_LOOKUPS,
                "When enabled, Safe Browsing checks will happen in real time"),
        Flag.baseFeature(
                BlinkFeatures.HEAP_VECTOR_PROMPTLY_FREE,
                "Whether blink::HeapVector promptly frees its backing store via"
                        + " Allocator::FreeVectorBacking()."),
        Flag.baseFeature(
                "HighPriorityInternalMediaTaskType",
                "Runs TaskType::kInternalMedia and TaskType::kInternalMediaRealTime at high"
                        + " priority for visible non-ad frames."),
        Flag.baseFeature(
                "HistogramDenylist",
                "Disables or overrides the denylist for UMA histogram uploads "
                        + "(e.g. Variations.FeatureAccess)."),
        Flag.baseFeature(
                BlinkFeatures.HIT_TEST_BORDER_RADIUS_FOR_STACKING_CONTEXT,
                "Hit testing should respect border-radius clips when creating a stacking context."),
        Flag.baseFeature(
                BlinkFeatures.HTML_TOKENIZER_SIMD_SCAN,
                "If enabled, HTMLTokenizer uses SIMD to bulk-scan script and style text."),
        Flag.baseFeature(
                "HttpCacheInitializeDiskCacheBackendEarly",
                "If true, Initialize disk cache backend early for HTTP cache."),
        Flag.baseFeature(
                NetFeatures.HTTP_CACHE_NO_VARY_SEARCH,
                "Enables support for the No-Vary-Search response header in the HTTP disk cache"),
        Flag.baseFeature(
                BlinkFeatures.IDB_DATABASE_EXTERNAL_MEMORY_ACCOUNTING,
                "Report external memory held by IndexedDB connections, so it's taken into account"
                        + " in GC heuristics."),
        Flag.baseFeature(
                "IdbInhibitCompactRange",
                "Inhibits CompactRange() calls within IndexedDB cleanup tasks."),
        Flag.baseFeature(
                ContentFeatures.IDB_SQLITE_ON_DISK_ROLLOUT,
                "Enables the SQLite backing store rollout for on-disk IndexedDB."),
        Flag.baseFeature(
                NetFeatures.IGNORE_QUIC_CRYPTO_CONFIG_MEMORY_PRESSURE,
                "If true, ignore memory pressure for all network isolation partitions in the Quic"
                        + " session cache."),
        Flag.baseFeature(
                NetworkServiceFeatures.INCREASE_COOKIE_ACCESS_CACHE_SIZE,
                "When enabled, keep more cookies in the cache to be able to skip redundant access"
                        + " notifications."),
        Flag.baseFeature(
                GpuFeatures.INCREASED_CMD_BUFFER_PARSE_SLICE,
                "Enable the use of an increased parse slice size per command buffer before"
                        + " each forced context switch."),
        Flag.baseFeature(
                BlinkFeatures.INDEXED_DB_CONNECTION_DEDUPLICATION,
                "Enables connection deduplication for IndexedDB."),
        Flag.baseFeature(
                NetFeatures.INITIAL_DELAY_FOR_BROKEN_ALTERNATIVE_SERVICE,
                "Controls initial delay for broken alternative services."),
        Flag.baseFeature("InProcessGpuUseIOThread"),
        Flag.baseFeature(
                BlinkFeatures.INPUT_CURSOR_ANCHOR_INFO_MIGRATION,
                "Enable Android IME CursorAnchorInfo updates via compositor frame metadata."),
        Flag.baseFeature(
                "InputStreamOptimizations", "Enables optimizations to input stream handling."),
        Flag.baseFeature(
                ContentFeatures.IO_THREAD_INTERACTIVE_THREAD_TYPE,
                "Enables use of audio processing priority for IO threads."),
        Flag.baseFeature(
                NetFeatures.I_PV6_FALLBACK_BASED_ON_RTT,
                "Enables the Happy Eyeballs slow timer to be based on the network RTT"),
        Flag.baseFeature(ContentFeatures.ISOLATES_PRIORITY_USE_PROCESS_PRIORITY),
        Flag.baseFeature(
                ContentFeatures.ISOLATES_PRIORITY_USER_VISIBLE_AS_BEST_EFFORT,
                "Maps user-visible process priority to best-effort V8 isolate priority when"
                        + " IsolatesPriorityUseProcessPriority is enabled."),
        Flag.baseFeature(
                "KeepChildProcessAfterIPCReset",
                "When enabled, child process will not terminate itself when IPC is reset."),
        Flag.baseFeature(
                FeatureConstants.KEYBOARD_ACCESSORY_PAYMENT_VIRTUAL_CARD_FEATURE,
                "When enabled, merchant bound virtual cards will be offered in the keyboard "
                        + "accessory."),
        Flag.baseFeature("LazyBindJsInjection"),
        Flag.baseFeature(
                BlinkFeatures.LAZY_PARSE_INLINE_STYLE_SHEETS,
                "Defers declaration block parsing in inline stylesheets until rules match or"
                        + " are queried."),
        Flag.baseFeature(
                BlinkFeatures.LCP_TIMING_PREDICTOR_PRERENDER2,
                "When enabled, Prerender2 by Speculation Rules API is delayed until LCP is"
                        + " finished."),
        Flag.baseFeature(
                "LevelDBCacheSize",
                "Reduces the size of the LevelDB cache to reduce memory usage at no expected speed"
                        + " cost"),
        Flag.baseFeature(
                "LevelDBProtoAsyncWrite",
                "Makes writes to leveldb_proto databases asynchronous. This should reduce disk"
                    + " contention at the cost of potential lost writes on OS or power failure."),
        Flag.baseFeature(
                BaseFeatures.LIBRARY_PREFETCHER_MADVISE,
                "Use madvise MADV_WILLNEED to prefetch the native library. This replaces the "
                        + "default mechanism of pre-reading the memory from a forked process."),
        Flag.baseFeature(
                BaseFeatures.LIBRARY_PREFETCHER_ONLY_ORDERED_TEXT,
                "Only prefetch the ordered text section of the native library."),
        Flag.baseFeature(
                GpuFeatures.LIMIT_A_IMAGE_READER_MAX_SIZE_TO_ONE,
                "If disabled allows acquiring more than one image from the AImageReader"),
        Flag.baseFeature(
                BlinkFeatures.LOWER_HIGH_RESOLUTION_TIMER_THRESHOLD,
                "Schedule DOM Timers with high precision only if their deadline is <4ms."),
        Flag.baseFeature(
                NetFeatures.MAX_DELAY_FOR_BROKEN_ALTERNATIVE_SERVICE,
                "Controls maximum delay for broken alternative services."),
        Flag.baseFeature(
                MediaFeatures.MEDIA_CODEC_BLOCK_MODEL,
                "Controls use of MediaCodec's LinearBlock mode."),
        Flag.baseFeature(
                MediaFeatures.MEDIA_CODEC_BLOCK_MODEL_ENCRYPTED,
                "Controls use of MediaCodec's LinearBlock mode for encrypted playback."),
        Flag.baseFeature(
                "MemoryCoordinatorLastResortGC",
                "Clears strong references in the MemoryCache in last resort GC."),
        Flag.baseFeature(
                BlinkFeatures.MEMORY_SAVER_MODE_RENDER_TUNING,
                "Enables v8 memory saver mode on low memory thresholds."),
        Flag.baseFeature(
                MetricsFeatures.METRICS_LOG_TRIMMING, "Controls trimming for metrics logs."),
        Flag.baseFeature(
                "MojoBindingsInlineSLS",
                "Enable small value optimization for current Mojo dispatch context storage"),
        Flag.baseFeature(
                "MojoChannelAssociatedSendUsesRunOrPostTask",
                "Enables optimization for sending messages on channel-associated interfaces"),
        Flag.baseFeature("MojoFixGeometricBufferGrowth"),
        Flag.baseFeature("MojoFixGeometricBufferGrowth2"),
        Flag.baseFeature(
                "MojoIpczParcelCapacityPolicy",
                "Adds a feature to allow ipcz to request more shared memory based on various"
                        + " policies on parcel allocation failures. This means that more Mojo"
                        + " messages will utilize shared memory rather than falling back to"
                        + " potentially slow OS transports (e.g. sockets)."),
        Flag.baseFeature(
                ContentFeatures.NAVIGATION_NETWORK_RESPONSE_QUEUE,
                "Schedules tasks related to the navigation network responses on a higher "
                        + "priority task queue."),
        Flag.baseFeature(NetFeatures.NET_TASK_SCHEDULER),
        Flag.baseFeature(NetFeatures.NET_TASK_SCHEDULER_HOST_RESOLVER),
        Flag.baseFeature(NetFeatures.NET_TASK_SCHEDULER_HTTP_CACHE),
        Flag.baseFeature(NetFeatures.NET_TASK_SCHEDULER_QUIC),
        Flag.baseFeature(NetFeatures.NET_TASK_SCHEDULER_SIMPLE_DISK_CACHE),
        Flag.baseFeature(
                NetworkServiceFeatures.NETWORK_CONTEXT_DIRECT_RECEIVER,
                "Bind NetworkContext as a DirectReceiver, allowing NetworkContext and all mojoms"
                        + " passed through it to receive IPCs directly."),
        Flag.baseFeature(
                "NetworkQualityEstimatorAsyncNotifyHeadersReceived",
                "If true, call NQE::NotifyHeadersReceived asynchronously or"
                        + " defer it until the next step like"
                        + " NotifyBytesRead, based on the parameter values."),
        Flag.baseFeature(
                "NetworkQualityEstimatorAsyncNotifyStartTransaction",
                "If true, don't call NQE::NotifyStartTransaction asynchronously"
                        + " as a task but defers it until the next step like "
                        + "NotifyHeadersReceived."),
        Flag.baseFeature(NetFeatures.NETWORK_QUALITY_ESTIMATOR_IS_PRIVATE_HOST_CACHE),
        Flag.baseFeature("NetworkServiceDedicatedThread"),
        Flag.baseFeature(NetFeatures.NETWORK_SERVICE_PER_PRIORITY_TASK_QUEUES),
        Flag.baseFeature(NetworkServiceFeatures.NETWORK_SERVICE_TASK_SCHEDULER),
        Flag.baseFeature(CcFeatures.NEW_CONTENT_FOR_CHECKERBOARDED_SCROLLS),
        Flag.baseFeature(
                ContentFeatures.NO_SELECTION_MENU_CACHING,
                "When this flag is enabled, the menu which is shown when selecting text will not be"
                        + " cached. Instead, it is recomputed each time it is shown."),
        Flag.baseFeature(
                "NoSequenceForLevelDBCleanupTasks",
                "When enabled, LevelDB cleanup tasks are run concurrently instead of in sequence."),
        Flag.baseFeature(
                BlinkFeatures.NO_THROTTLING_VISIBLE_AGENT,
                "Do not throttle Javascript timers to 1Hz on hidden cross-origin frames that are"
                        + " same-agent with a visible frame."),
        Flag.baseFeature(
                NetFeatures.NO_VARY_SEARCH_CACHE_LOAD_ON_SEPARATE_TASK_RUNNER,
                "Enable loading the No Vary Search cache on a separate task runner."),
        Flag.baseFeature(
                VizFeatures.ON_BEGIN_FRAME_THROTTLE_VIDEO,
                "Enables throttling OnBeginFrame for video frame sinks"
                        + " with a preferred framerate defined."),
        Flag.baseFeature(NetFeatures.OPTIMISTIC_DNS_FOR_QUIC, "Enables optimistic DNS for QUIC"),
        Flag.baseFeature(NetFeatures.OPTIMISTIC_DNS_FOR_TCP, "Enables optimistic DNS for TCP"),
        Flag.baseFeature(BlinkFeatures.OPTIMIZE_HTML_ELEMENT_URLS, "Optimize HTML Element URLs"),
        Flag.baseFeature(
                NetworkServiceFeatures.ORB_SNIFFERS_IN_RUST,
                "Enables the Rust-based ORB content sniffers instead of C++."),
        Flag.baseFeature("OverrideAPIKeyFeature"),
        Flag.baseFeature(
                CcFeatures.OVERSCROLL_EFFECT_ON_NON_ROOT_SCROLLERS,
                "Enables elastic overscroll effect on scrollers other than the root "
                        + "document (e.g. iframes and overflow areas)."),
        Flag.baseFeature(
                BlinkFeatures.PAINT_HOLDING_FOR_IFRAMES,
                "Show stale paint from old Document until new Document is ready for subframe"
                        + " navigations."),
        Flag.baseFeature(
                BaseFeatures.PARTITION_ALLOC_ADJUST_SIZE_WHEN_IN_FOREGROUND,
                "Tuning memory allocator for speed - adjustments for foreground vs. background"
                        + " use"),
        Flag.baseFeature(
                BaseFeatures.PARTITION_ALLOC_LARGE_EMPTY_SLOT_SPAN_RING,
                "Tuning memory allocator for speed - large empty slot span ring"),
        Flag.baseFeature(
                BaseFeatures.PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE,
                "Enables PartitionAlloc's FreeFlags::kSchedulerLoopQuarantine"),
        Flag.baseFeature(
                BaseFeatures.PARTITION_ALLOC_SORT_ACTIVE_SLOT_SPANS,
                "Sorts the active slot spans in PartitionRoot::PurgeMemory()."),
        Flag.baseFeature(
                BaseFeatures.PARTITION_ALLOC_WITH_ADVANCED_CHECKS,
                "Enables PartitionAlloc with advanced safety checks"),
        Flag.baseFeature("PassHistogramSharedMemoryOnLaunch"),
        Flag.baseFeature(
                MediaFeatures.PAUSE_MUTED_BACKGROUND_AUDIO,
                "Prevents inaudble audio from decoding in background tabs (experimental)."),
        Flag.baseFeature(
                PaymentFeatureList.PAYMENT_REQUEST_ENFORCE_LNA_WITH_CLIENT_SECURITY_STATE,
                "When enabled, the PaymentRequest will enforce LNA with ClientSecurityState."),
        Flag.baseFeature(
                NetFeatures.PERSIST_BROKEN_ALTERNATIVE_SERVICES,
                "Controls whether broken alternative services should be persisted to disk"
                        + " cache."),
        Flag.baseFeature(
                "PMProcessPriorityPolicy",
                "Controls whether the priority of renderers is controlled by the performance "
                        + "manager."),
        Flag.commandLine(
                AwSwitches.POST_CHROMIUM_STARTUP_IN_WEBVIEW_CONSTRUCTOR,
                "When enabled, post Chromium startup in the WebView constructor. Only has any"
                        + " effect when "
                        + AwSwitches.STARTUP_NON_BLOCKING_WEBVIEW_CONSTRUCTOR
                        + " is enabled."),
        Flag.baseFeature(
                NetFeatures.POST_HANDSHAKE_IP_POOLING_ALL_ENDPOINTS,
                "Enables post-handshake IP pooling against all resolved endpoints."),
        Flag.baseFeature(
                BlinkFeatures.PRECOMPILE_INLINE_SCRIPTS,
                "If enabled, inline scripts will be stream compiled using a background HTML"
                        + " scanner."),
        Flag.baseFeature(
                ContentFeatures.PRECONNECT_MANAGER_DIRECT_FAST_PATH,
                "When enabled, PreconnectManager bypasses intermediate proxy and host lookups"
                        + " for direct StartPreconnectUrl calls and immediately issues"
                        + " NetworkContext::PreconnectSockets."),
        Flag.baseFeature(
                NetFeatures.PRECONNECT_PRIORITY_BOOST,
                "Allows configuring initial preconnect priority for Profile#preconnect and"
                        + " promotes active QUIC job priority when a higher-priority request"
                        + " attaches."),
        Flag.baseFeature(
                BlinkFeatures.PREFERS_BOLD_TEXT,
                "Enables the CSS prefers-bold-text media feature."),
        Flag.baseFeature(
                "PrefetchCancelUnrelatedPrefetch",
                "Cancels unrelated prefetch when a navigation is started."),
        Flag.baseFeature(
                BlinkFeatures.PREFETCH_FONT_LOOKUP_TABLES,
                "If enabled, font lookup tables will be prefetched on renderer startup."),
        Flag.baseFeature(
                "PrefetchMatchResolverUnblockAsync",
                "Making PrefetchMatchResolver::UnblockInternal() async."),
        Flag.baseFeature(
                ContentFeatureList.PREFETCH_OFF_THE_MAIN_THREAD,
                "Allow chromium navigational prefetch infrastructure to starting prefetch requests"
                        + " from off the main thread."),
        Flag.baseFeature(
                ContentFeatures.PREFETCH_REQUEST_STATUS_LISTENER_ASYNC,
                "Make PrefetchRequestStatusListener notifications async."),
        Flag.baseFeature(
                "PrefetchSchedulerBurstLimitPerPriority",
                "Calculates active set size limit for burst per PrefetchSchedulerPriority."),
        Flag.baseFeature(
                "PrefetchServiceWorker",
                "Enables SpeculationRules prefetch to ServiceWorker-controlled URLs."),
        Flag.baseFeature(ContentFeatures.PREFETCH_USE_CONTENT_REFACTOR),
        Flag.baseFeature("PreloadingNoSamePageFragmentAnchorTracking"),
        Flag.baseFeature(
                BlinkFeatures.PRELOAD_LINK_REL_DATA_URLS,
                "Allow preloading data: URLs with link rel=preload"),
        Flag.baseFeature(
                ContentFeatures.PRERENDER2_FALLBACK_PREFETCH_SPEC_RULES,
                "Triggers prefetch ahead of prerender for Speculation Rules."),
        Flag.baseFeature(
                BlinkFeatures.PRERENDER2_MEMORY_CONTROLS, "Controls memory limits for Prerender2."),
        Flag.baseFeature(
                AwFeatures.PRERENDER2_WARM_UP_COMPOSITOR_FOR_WEBVIEW,
                "Requests the compositor warm-up for the WebView prerender triggers."),
        Flag.baseFeature(CcFeatures.PRESERVE_DISCARDABLE_IMAGE_MAP_QUALITY),
        Flag.baseFeature(
                CcFeatures.PREVENT_DUPLICATE_IMAGE_DECODES,
                "De-duplicate and share image decode requests between raster tasks "
                        + "and javascript image decode requests."),
        Flag.baseFeature(
                ContentFeatures.PREVIEW_HANDWRITING_GESTURE,
                "When enabled, it allows users to see a preview of their handwriting gestures"),
        Flag.baseFeature(
                "PrioritizeCompositorDuringEarlyLoading",
                "Prioritize compositor tasks during early page loading before First Contentful"
                        + " Paint."),
        Flag.baseFeature(
                ContentFeatures.PRIORITIZE_MAIN_FRAME_NAVIGATION_NETWORK_RESPONSE,
                "Schedules tasks related to the primary main frame navigation network responses"
                        + " on a highest priority task queue."),
        Flag.baseFeature(
                SafeBrowsingFeatures.PRIORITIZE_SAFE_BROWSING_NAVIGATION_CALLBACKS,
                "Prioritizes Safe Browsing database lookup callbacks for navigation requests."),
        Flag.baseFeature(
                NetFeatures.PROACTIVE_IP_POOLING_FOR_IN_FLIGHT_JOBS,
                "Enables proactive IP pooling for in-flight HTTP/2 and QUIC jobs."),
        Flag.baseFeature(
                BlinkFeatures.PROCESS_HTML_DATA_IMMEDIATELY,
                "Parses HTML data as soon as it arrives instead of posting a task. Has no"
                        + " effect unless the feature params are set."),
        Flag.baseFeature(
                "PropagateStrictEchMode",
                "Enables propagating strict ECH (Encrypted Client Hello) mode on Android."),
        Flag.baseFeature(
                GpuFeatures.PRUNE_OLD_TRANSFER_CACHE_ENTRIES,
                "Prune old transfer cache entries and disable pruning from client"),
        Flag.baseFeature(
                NetFeatures.QUIC_ENABLE_PORT_MIGRATION,
                "Controls whether QUIC sessions are allowed to migrate to a different port when"
                        + " the current path is degrading."),
        Flag.baseFeature(
                NetFeatures.QUIC_IGNORE_REDUNDANT_ON_NETWORK_MADE_DEFAULT,
                "When enabled, Quic will ignore redundant OnNetworkMadeDefault calls."),
        Flag.baseFeature(
                NetFeatures.QUIC_PRECONNECT_INITIAL_RTT,
                "When enabled, Profile#preconnect configures the client-side initial RTT on"
                        + " uncached QUIC sessions to reduce the initial handshake Probe Timeout"
                        + " (PTO) delay."),
        Flag.baseFeature(NetFeatures.QUIC_SET_PRIORITY_TO_INTERNAL_STREAM),
        Flag.baseFeature(
                NetFeatures.QUIC_SLOW_TIMER_BASED_ON_RTT,
                "Enables the QUIC slow timer to be based on the network RTT"),
        Flag.baseFeature(
                NetFeatures.QUIC_USE_READ_MULTIPLE,
                "Utilizes recvmmsg over recvmsg for Quic UDP sockets."),
        Flag.baseFeature(BlinkFeatures.RASTER_INDUCING_SCROLL),
        Flag.baseFeature(
                BaseFeatures.REBINDING_CHILD_SERVICE_CONNECTION_CONTROLLER,
                "Use a single connection and rebindService() to manage the binding to a child"
                        + " process service."),
        Flag.baseFeature(
                BaseFeatures.REBIND_SERVICE_BATCH_API,
                "Use a batch API to rebind service connections."),
        Flag.baseFeature(
                "ReduceMojoURLLoaderFactoryCloning",
                "Minimizes Mojo URLLoaderFactory cloning overhead during navigation and worker"
                        + " startup."),
        Flag.baseFeature(
                ContentFeatures.REDUCE_SUBRESOURCE_RESPONSE_STARTED_IPC,
                "When enabled, reduces SubresourceResponseStarted IPC by sending"
                        + " subresource notifications only if the user has allowed"
                        + " HTTPS-related exceptions."),
        Flag.baseFeature(
                BlinkFeatures.REDUCE_USER_AGENT_MINOR_VERSION,
                "Enables reduce webview user-agent minor version."),
        Flag.baseFeature(
                GpuFeatures.RELAX_LIMIT_A_IMAGE_READER_MAX_SIZE_TO_ONE,
                "Allow more than 1 buffer from AImageReader on the specific set of devices. "
                        + "Only supported on TV."),
        Flag.baseFeature(
                NetworkServiceFeatures.RENDERER_SIDE_CONTENT_DECODING,
                "Enable renderer-side content decoding (decompression)."),
        Flag.baseFeature(
                MetricsFeatures.REPORTING_SERVICE_ALWAYS_FLUSH,
                "Determines whether to always flush Local State immediately after an UMA/UKM "
                        + "log upload."),
        Flag.baseFeature(
                BlinkFeatures.RESAMPLING_SCROLL_EVENTS,
                "Enables resampling GestureScrollUpdate events at VSync time."),
        Flag.baseFeature(
                BlinkFeatures.RESOURCE_ENCODED_MEMORY_ACCOUNTING,
                "Stops counting released encoded resource data in MemoryCache size"
                        + " accounting."),
        Flag.baseFeature(
                NetFeatures.RESTRICT_ABUSE_PORTS_ON_LOCALHOST,
                "Used to restrict connections to specified ports on localhost."),
        Flag.baseFeature(
                "ReuseShardProcessAtLimit",
                "Reuses an existing renderer process for the destination shard at the process"
                        + " limit instead of turning an unused process into another one for that"
                        + " shard."),
        Flag.baseFeature(
                BaseFeatures.RUN_TASKS_BY_BATCHES,
                "Run tasks in queue for 8ms before before sending a system message."),
        Flag.baseFeature(
                NetFeatures.RUST_BROTLI_IN_NET,
                "Decodes brotli with the Rust brotli-decompressor crate instead of the C brotli"
                        + " library. This covers the br content encoding (also with a shared"
                        + " dictionary) and TLS certificate compression."),
        Flag.baseFeature(
                BlinkFeatures.RUSTY_ICO_FEATURE,
                "When enabled, uses Rust `image` crate to decode ICO images."),
        Flag.baseFeature("RustyJpegFeature", "Enables Rust-based JPEG image decoding."),
        Flag.baseFeature(
                NetFeatures.RUST_ZLIB_IN_NET,
                "Decodes zlib with the Rust zlib-rs crate instead of the C zlib library. This"
                        + " covers the gzip and deflate content encodings."),
        Flag.baseFeature(
                NetFeatures.RUST_ZLIB_IN_WEB_SOCKETS,
                "Compresses and decompresses the permessage-deflate WebSocket extension with"
                        + " the Rust zlib-rs crate instead of the C zlib library."),
        Flag.baseFeature(BlinkFeatures.SCROLLBAR_COLOR),
        Flag.baseFeature(
                BlinkFeatures.SCROLL_PREDICTOR_REFINED_HAS_PREDICTION,
                "Refines ScrollPredictor::HasPrediction() to check prediction availability before"
                        + " generating synthetic scroll updates."),
        Flag.baseFeature(
                UiBaseFeatures.SEND_EMPTY_GESTURE_SCROLL_UPDATE,
                "Send GestureScrollUpdates together with TouchMoves, including empty GSUs for 0"
                        + " delta moves."),
        Flag.baseFeature(
                CcFeatures.SEND_EXPLICIT_DECODE_REQUESTS_IMMEDIATELY,
                "Forward javascript image decode requests to cc right away, "
                        + "rather than bundling them into the next compositor commit."),
        Flag.baseFeature(
                SensitiveContentFeatures.SENSITIVE_CONTENT,
                "Redact sensitive content during screen sharing, screen recording, and similar"
                        + " actions"),
        Flag.baseFeature(
                BlinkFeatures.SEPARATE_DEFER_MODULE_SCRIPT_TASKS,
                "Enables yielding to the event loop between executing deferred module scripts to"
                        + " improve responsiveness."),
        Flag.baseFeature(ContentFeatures.SERVICE_WORKER_AUTO_PRELOAD),
        Flag.baseFeature("ServiceWorkerAvoidMainThreadForInitialization"),
        Flag.baseFeature("ServiceWorkerBackgroundUpdateForFindRegistrationForClientUrl"),
        Flag.baseFeature(
                ContentFeatures.SERVICE_WORKER_BACKGROUND_UPDATE_FOR_REGISTERED_STORAGE_KEYS,
                "If enabled, UI thread tasks can check ServiceWorker registration information from"
                        + " the thread pool without waiting for running the receiving task."),
        Flag.baseFeature("ServiceWorkerBackgroundUpdateForServiceWorkerScopeCache"),
        Flag.baseFeature(
                BlinkFeatures.SET_INTERVAL_WITHOUT_CLAMP,
                "Enables faster setInterval(,0) by removing the 1 ms clamping."),
        Flag.baseFeature(
                NetworkServiceFeatures.SHARED_DICTIONARY_CACHE,
                "When enabled, keep recently-used compression dictionaries in a memory cache."),
        Flag.baseFeature(
                BaseFeatures.SHUTDOWN_PRE_NATIVE_THREAD_POOL_AFTER_STARTUP,
                "When enabled, after start up the thread pool in PostTask.java"
                        + " will be shutdown so it doesn't consume resources when not needed."),
        Flag.baseFeature(
                NetFeatures.SIMDUTF_BASE64_SUPPORT,
                "Use the simdutf library to base64 decode data: URLs."),
        Flag.baseFeature(
                BlinkFeatures.SIMDUTF_TEXT_CODEC_UTF8_DECODE,
                "When enabled, parses the HTML UTF-8 text with simdutf"),
        Flag.baseFeature(
                "SimpleCachePrefetchExperiment2",
                "Enables fixed-size prefetching of simple cache entry data during open."),
        Flag.baseFeature(
                NetFeatures.SIMPLE_CACHE_PRIORITIZED_CACHING,
                "When enabled, main frame navigation resources will be prioritized in Simple"
                        + " Cache."),
        Flag.baseFeature(
                ContentFeatures.SITE_INSTANCE_GROUPS_FOR_DATA_URLS,
                "If enabled, puts data: URL subframes in a separate SiteInstance in the same"
                        + " SiteInstanceGroup and process as its initiator"),
        Flag.baseFeature(
                VizFeatures.SKIP_DISABLED_GL_CONTEXT_FOR_ANGLE_VULKAN,
                "Skip unused GL context on render thread when ANGLE uses Vulkan."),
        Flag.baseFeature(
                VizFeatures.SKIP_DISABLED_GL_CONTEXT_ON_DR_DC,
                "Skip GL context on render thread when using vulkan"),
        Flag.baseFeature(
                MediaFeatures.SKIP_MEDIA_CODEC_REALLOCATION,
                "Enables skipping MediaCodec reallocation if input buffer requirements "
                        + "are already met."),
        Flag.baseFeature(
                NetFeatures.SPDY_HEADERS_TO_HTTP_RESPONSE_USE_BUILDER,
                "Enables new optimized implementation of SpdyHeadersToHttpResponse. No behavior"
                        + " change."),
        Flag.baseFeature(
                BlinkFeatures.SPECULATIVE_IMAGE_DECODES,
                "Start decoding in-viewport images as soon as they have loaded, "
                        + "rather than waiting for them to appear in a raster task."),
        Flag.baseFeature(
                NetFeatures.SQ_LITE_PERSISTENT_COOKIE_STORE_EARLY_INIT,
                "When enabled, the cookie dababase is initialized immediately upon creation, rather"
                        + " than waiting for the first load request."),
        Flag.baseFeature(
                "SqlWALModeOnWebDatabase",
                "Enables Write-Ahead Logging (WAL) mode for the SQLite database used by the"
                        + " Chromium components that WebView relies on"),
        Flag.baseFeature(
                BlinkFeatures.STANDARDIZED_BROWSER_ZOOM,
                "Enable conformance to the new HTML specification for CSS zoom."),
        Flag.commandLine(
                AwSwitches.STARTUP_NON_BLOCKING_WEBVIEW_CONSTRUCTOR,
                "When enabled, WebView constructor will not block on WebView process global"
                        + " startup"),
        Flag.baseFeature(
                "StatefulMemoryPressure",
                "When enabled, some caches will change their max size for the duration of memory"
                    + " pressure. When disabled, those caches will periodically evict all entries"
                    + " instead."),
        Flag.baseFeature(
                BlinkFeatures.STICKY_USER_ACTIVATION_ACROSS_SAME_ORIGIN_NAVIGATION,
                "When enabled, sticky user activations are preserved for same-origin top frame"
                        + " navigations."),
        Flag.baseFeature(BlinkFeatures.STREAMLINE_RENDERER_INIT),
        Flag.baseFeature(
                "SynchronousPipeReadyFetchLookahead",
                "Synchronously reports pipe-ready bytes in DelegatingBytesConsumer for drained"
                        + " streaming responses."),
        Flag.baseFeature(
                GpuFeatures.SYNC_POINT_GRAPH_VALIDATION,
                "If enabled, replaces synchronous GPU sync point validation with graph based"
                        + " validation"),
        Flag.baseFeature(
                ContentFeatureList.TEXT_CLASSIFIER_TIMEOUT,
                "Enable timeout for TextClassifier calls. The timeout is configurable with a"
                        + " default of 200ms."),
        Flag.baseFeature(
                BlinkFeatures.TEXT_SCALE_META_TAG,
                "When enabled, <meta name=\"text-scale\" content=\"scale\"> takes effect"),
        Flag.baseFeature(
                NetFeatures.THIRD_PARTY_STORAGE_PARTITIONING,
                "Enables partitioning of third-party storage by top-level site. Note: this is under"
                    + " active development and may result in unexpected behavior. Please file bugs"
                    + " at https://bugs.chromium.org/p/chromium/issues/"
                    + "entry?labels=StoragePartitioning-trial-bugs&components=Blink%3EStorage."),
        Flag.baseFeature(
                BlinkFeatures.THREADED_BODY_LOADER,
                "If enabled, reads and decodes navigation body data off the main thread."),
        Flag.baseFeature(
                BlinkFeatures.THREADED_PRELOAD_SCANNER,
                "If enabled, the HTMLPreloadScanner will run on a worker thread."),
        Flag.baseFeature(
                PaymentFeatureList.THREE_D_SECURE_TELEMETRY,
                "When enabled, collect telemetry for 3D Secure challenge flow."),
        Flag.baseFeature(
                CcFeatures.THROTTLE_MAIN_FRAME_TO60_HZ_WEBVIEW,
                "When enabled, requestAnimationFrame() and related main-thread effects are capped"
                        + " at 60Hz on 120Hz devices."),
        Flag.baseFeature(
                "ThrottleSendingCustomUserTimings",
                "Throttle sending custom user timing events via performance.mark() from the"
                        + " renderer to the browser process, to reduce the number of IPCs to record"
                        + " page load metrics."),
        Flag.baseFeature(
                BlinkFeatures.THROTTLE_UNIMPORTANT_FRAME_TIMERS,
                "Throttles Javascript timer wake ups of unimportant frames."),
        Flag.baseFeature(
                NetFeatures.TLS_KEY_EXCHANGE_ECC_PREFER_P384,
                "Prefer P-384 over smaller ECC groups and send a P-384 key share in TLS/QUIC."),
        Flag.baseFeature("TransportSecurityFileWriterSchedule"),
        Flag.baseFeature(NetFeatures.TRY_QUIC_BY_DEFAULT, "Allow sending QUIC connection options."),
        Flag.baseFeature(
                BlinkFeatures.UACH_OVERRIDE_BLANK,
                "Changes behavior of User-Agent Client Hints to send blank headers "
                        + "when the User-Agent string is overriden"),
        Flag.baseFeature(
                CcFeatures.UNLOCK_DURING_GPU_IMAGE_OPERATIONS,
                "Releases the GpuImageDecodeCache lock during expensive operations."),
        Flag.baseFeature(
                BlinkFeatures.UNTHROTTLE_ASYNC_TOUCH_MOVES,
                "When enabled, touch move events to javascript handlers are unthrottled if "
                        + "they are sent as async to Renderer."),
        Flag.baseFeature(
                "UpdateScrollPredictorInputMapping",
                "Updates the scroll predictor's input mapping and behavior. When enabled: 1. It"
                    + " uses `sample_time` (VSync time - 5ms) as the boundary for a frame's events"
                    + " and `looks ahead` at the next event to improve prediction. 2. It generates"
                    + " a synthetic scroll event if the queue is empty, keeping scrolling smooth"
                    + " even if input events are missed."),
        Flag.baseFeature("UseAAudioInput", "Enables the use of AAudio for capturing audio input."),
        Flag.baseFeature(
                GpuFeatures.USE_AUTOMATIC_SYNC_TOKEN_MANAGEMENT,
                "Lets ClientSharedImage handle all SyncToken management internally."),
        Flag.baseFeature(
                ContentFeatures.USE_CONTEXT_SNAPSHOT,
                "If enabled, blink's context snapshot is used rather than the v8 snapshot."),
        Flag.baseFeature(
                NetFeatures.USE_DNS_HTTPS_SVCB_ADDRESS_HINTS,
                "Enables using address hints (ipv4hint and ipv6hint) in HTTPS DNS records."),
        Flag.baseFeature(
                "UseIcu4xNormalizer", "Enables using the ICU4X normalizer instead of ICU4C."),
        Flag.baseFeature(
                "UseIcu4xTransliterator", "Migration ICU4C transliterator to use ICU4X's one"),
        Flag.baseFeature(
                MediaFeatures.USE_MEDIA_FORMAT_CODED_SIZE,
                "Use MediaFormat provided size instead of guessing the correct alignment"),
        Flag.baseFeature(
                NetFeatures.USE_NEW_ALPS_CODEPOINT_HTTP2,
                "Enables using the new ALPS codepoint to negotiate application settings for"
                        + " HTTP2."),
        Flag.baseFeature(
                NetFeatures.USE_NEW_ALPS_CODEPOINT_QUIC,
                "Enables using the new ALPS codepoint to negotiate application settings for QUIC."),
        Flag.baseFeature(
                ContentFeatures.USER_MEDIA_CAPTURE_ON_FOCUS,
                "Enables GetUserMedia API will only resolve when the document calling it has"
                        + " focus"),
        Flag.baseFeature("UseRustCborParser", "Enables the Rust-based CBOR parser instead of C++."),
        Flag.baseFeature("UseRustCborWriter", "Enables the Rust-based CBOR writer instead of C++."),
        Flag.baseFeature(
                BaseFeatures.USE_SHARED_REBIND_SERVICE_CONNECTION,
                "Use a shared service connection to apply service group importance changes."),
        Flag.baseFeature(
                GfxSwitches.USE_SMART_REF_FOR_GPU_FENCE_HANDLE,
                "Avoids cloning of gpu fences when possible"),
        Flag.baseFeature(
                GpuFeatures.USE_STRONG_REF_TO_SHARED_IMAGE_INTERFACE,
                "Allows ClientSharedImage to store a strong reference to SharedImageInterface."),
        Flag.baseFeature(
                BaseFeatures.USE_UTILITY_THREAD_GROUP,
                "Runs USER_VISIBLE ThreadPool tasks on a separate utility thread group."),
        Flag.baseFeature("V8BaselineBatchCompilation"),
        Flag.baseFeature("V8ConcurrentSparkplug"),
        Flag.baseFeature(
                "V8Flag_always_specialize_for_script_context",
                "Auto-generated flag for V8Flag_always_specialize_for_script_context."),
        Flag.baseFeature(
                "V8Flag_code_cache_source_hash_sha256",
                "Auto-generated flag for V8Flag_code_cache_source_hash_sha256."),
        Flag.baseFeature("V8Flag_concurrent_maglev_high_priority_threads"),
        Flag.baseFeature("V8Flag_concurrent_marking_high_priority_threads"),
        Flag.baseFeature("V8Flag_concurrent_sparkplug_high_priority_threads"),
        Flag.baseFeature("V8Flag_enforce_global_heap_limit"),
        Flag.baseFeature("V8Flag_freeze_forces_marking_finalization"),
        Flag.baseFeature("V8Flag_homomorphic_ic"),
        Flag.baseFeature("V8Flag_intl_date_time_pattern_generator_cache_eviction"),
        Flag.baseFeature("V8Flag_large_page_pool"),
        Flag.baseFeature("V8Flag_maglev"),
        Flag.baseFeature("V8Flag_managed_zone_memory"),
        Flag.baseFeature("V8Flag_memory_reducer"),
        Flag.baseFeature("V8Flag_memory_reducer_limit_based"),
        Flag.baseFeature("V8Flag_minor_gc_task_with_lower_priority"),
        Flag.baseFeature("V8Flag_scavenger_updates_allocation_limit"),
        Flag.baseFeature("V8Flag_shrink_string_table"),
        Flag.baseFeature("V8Flag_sparkplug_plus"),
        Flag.baseFeature("V8Flag_sqrt_allocation_limits"),
        Flag.baseFeature("V8Flag_turbofan"),
        Flag.baseFeature("V8Flag_turbolev"),
        Flag.baseFeature(
                "V8Flag_use_icu4x_normalizer",
                "Enables using the ICU4X normalizer in V8 instead of ICU4C."),
        Flag.baseFeature("V8Flag_verify_bytecode_light"),
        Flag.baseFeature("V8FlushBaselineCode"),
        Flag.baseFeature("V8FlushCodeBasedOnTabVisibility"),
        Flag.baseFeature("V8FlushCodeBasedOnTime"),
        Flag.baseFeature("V8HighEndAndroid"),
        Flag.baseFeature("V8MemoryPoolReleaseOnMallocFailures"),
        Flag.baseFeature("V8MemoryReducerDelay"),
        Flag.baseFeature("V8ScavengerHigherCapacity"),
        Flag.baseFeature(
                "VariationsStickyNoopTest", "No-op flag for testing sticky study activation."),
        Flag.baseFeature(
                ContentFeatures.VERIFY_DID_COMMIT_PARAMS,
                "Enables reporting of browser and renderer navigation inconsistencies on"
                        + " navigations"),
        Flag.baseFeature(
                BlinkFeatures.VIEWPORT_HEIGHT_CLIENT_HINT_HEADER,
                "Enables the use of sec-ch-viewport-height client hint."),
        Flag.baseFeature(
                BlinkFeatures.V_SYNC_DECODING, "Runs the WebRTC metronome off the VSync signal."),
        Flag.baseFeature(
                GpuFeatures.VULKAN_IMAGINATION_MSAA,
                "Enables Ganesh/Vulkan MSAA support on Imagination (PowerVR) GPUs."),
        Flag.baseFeature(
                CcFeatures.WAIT_FOR_LATE_SCROLL_EVENTS,
                "While scrolling, attempts to wait for late arriving input events before"
                        + " rendering."),
        Flag.baseFeature(
                GpuFeatures.WEB_GPU_ENABLE_RANGE_ANALYSIS_FOR_ROBUSTNESS,
                "Use range analysis to remove unnecessary bounds checks"),
        Flag.baseFeature(GpuFeatures.WEB_GPU_USE_SPIRV14, "Use WebGPU's SPIR-V 1.4"),
        Flag.baseFeature(
                "WebMessageListenerRemoveEvictsBfCache",
                "Controls whether to flush BFCache on WebMessage listener removal."),
        Flag.baseFeature(
                ContentFeatures.WEB_PAYMENTS,
                "Enable the JavaScript PaymentRequest API for launching payment apps through"
                        + " Android intents."),
        Flag.baseFeature(
                BlinkFeatures.WEB_RTC_PQC_FOR_DTLS, "Enable Post-Quantum Cryptography in WebRTC"),
        Flag.baseFeature(
                NetFeatures.WEB_SOCKET_EXTENSION_PARSER_IN_RUST,
                "Enables the Rust-based WebSocket extension parser instead of C++."),
        Flag.baseFeature(
                BlinkFeatures.WEBVIEW_ACCELERATE_SMALL_CANVASES,
                "Accelerate all canvases in webview."),
        Flag.baseFeature(
                ContentFeatures.WEBVIEW_ASYNC_DRAW_ONLY,
                "Disable synchronous draw. Experiment to reduce ANRs."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_ASYNC_SCROLLING,
                "Allows eligible surfaces to scroll asynchronously without blocking the UI thread"
                        + " after VSync."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_AVOID_UNNECESSARY_BEFORE_UNLOAD_CHECK_SYNC,
                "If enabled, allows AvoidUnnecessaryBeforeUnloadCheckSync to synchronously"
                        + " continue navigations in WebView when no beforeunload handlers are"
                        + " registered."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_AW_CLASS_PRELOADER,
                "When enabled, WebView will preload a certain list of classes for performance."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_BACK_FORWARD_CACHE,
                "Controls if back/forward cache is enabled. Note that it's also possible"
                        + " to enable BFCache through AwSettings as well. If either of"
                        + " the flag / setting is enabled, BFCache will be enabled"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_BACKGROUND_CLASS_PRELOADING,
                "Enables preloading WebView classes on a background thread during early startup."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_BACKGROUND_TRACING_INIT,
                "Initializes tracing on a background thread once native library has been loaded. "
                        + "This flag is ignored if "
                        + AwFeatures.WEBVIEW_EARLY_TRACING_INIT
                        + " is enabled."
                        + "After enabling this flag, applications must be started and then "
                        + "restarted for changes to apply."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_BLOCK_NETWORK_LOADS_FOR_WEB_SOCKETS,
                "Refuses WebSocket connections while the BlockNetworkLoads setting is enabled."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_BOOST_RENDERER_PRIORITY_ON_NAVIGATION,
                "Enables boosting the renderer main thread priority during navigation."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_CACHE_SIZE_LIMIT_DERIVED_FROM_APP_CACHE_QUOTA,
                "When enabled, instead of using the 20MiB as the HTTP cache limit, derive the value"
                        + " from the cache quota allocated to the app by the Android framework."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_CONTENT_RESTRICTION_REQUEST_BODY_SUPPORT,
                "Enables access to request body for content restriction in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT,
                "Enables content restriction support in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_COOKIE_MANAGER_SIMPLER_URL_FIXUPS,
                "Enables a simpler URL fixup implementation for URLs passed to CookieManager."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_CROSS_ORIGIN_ALLOWLIST_API,
                "Enables the Cross Origin Allowlist API, which permits opting out of origin"
                        + " isolation security checks."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_DEFER_PENDING_POPUP_REQUESTS,
                "Defers URL loader requests on pending popup WebContents until the embedder"
                        + " supplies a target WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_DOWNLOAD_FAVICONS,
                "Determines whether a Favicon will be downloaded upon navigation."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_EARLY_STARTUP_TRACING,
                "Enables early startup tracing. This flag takes effect on subsequent application"
                    + " startups: After enabling this flag, applications must be started and then"
                    + " restarted for changes to apply."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_EARLY_TRACING_INIT,
                "Initializes tracing as early as possible, right after native library load. "
                        + "After enabling this flag, applications must be started and then "
                        + "restarted for changes to apply."),
        Flag.baseFeature(
                VizFeatures.WEBVIEW_ENABLE_ADPF, "Pass WebView threads to HWUI ADPF session"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_ENABLE_API_CALL_USER_ACTIONS,
                "Enables recording user actions for API calls."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_ENABLE_DNS_PLATFORM,
                "Enables the resolution of hostnames via platform DNS APIs in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_FASTER_GET_DEFAULT_USER_AGENT,
                "When enabled, the default user agent string is fetched more quickly without"
                        + " waiting for chromium startup to complete."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_FILE_SYSTEM_ACCESS, "Enables JS File System Access API"),
        Flag.commandLine(
                AwSwitches.WEBVIEW_FORCE_DISABLE3PCS,
                "Force disables 3rd party cookies for all apps."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_FORCE_WEB_AUTHN,
                "Force all WebView instances to enable WebAuthn by default in APP mode. This has"
                        + " no effect for apps which explicitly choose a WebAuthn mode."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_GATE_TEXT_SIZE_ADJUST_ON_TEXT_AUTOSIZING,
                "When enabled, text-size-adjust CSS property only affects WebViews with"
                        + " TEXT_AUTOSIZING layout algorithm."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
                "Limits access to content:// URLs to renderers that have already loaded local"
                        + " content."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_HTTP_CACHE_QUOTA_API,
                "When enabled, HTTP cache quota can be managed via support library APIs."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_HYPERLINK_CONTEXT_MENU,
                "Enables hyperlink context menu in WebView"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_IGNORE_DEFAULT_VIDEO_POSTER,
                "Use Chromium's usual video poster logic instead of"
                        + " WebChromeClient.getDefaultVideoPoster()"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_IGNORE_DUPLICATE_NAVS,
                "Ignore duplicate navigations, keeping the older navigations instead."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_INIT_IN_CONSTRUCTOR,
                "When enabled, WebView initialization runs during the WebViewChromium constructor"
                        + " instead of waiting for init() to be called."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_INIT_RENDERER_DURING_WEB_CONTENTS_CREATION,
                "Initialize the renderer process during WebContents creation."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_LATCHED_COOKIE_POLICY,
                "When enabled, cookie policy settings are captured at RestrictedCookieManager "
                        + "creation time and used throughout its lifetime. This enables shared "
                        + "memory cookie versioning to reduce IPC overhead."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_LIMIT_CROSS_ORIGIN_NON_ACTIVATED_PAINT_HOLDING,
                "When enabled, WebView disallows cross-origin paint holding without user"
                        + " activation."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_LOWER_WARM_UP_PROCESS_PRIORITY,
                "Lowers the priority of the renderer process warmed up during startup if it is"
                        + " still unused after a delay (10 seconds by default)."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MEDIA_ACCESS_ENFORCE_PERMISSIONS_POLICY,
                "Enforces camera and microphone Permissions-Policy checks before prompting for"
                        + " media access in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MEDIA_ACCESS_REQUIRES_SECURE_ORIGIN,
                "Requires potentially trustworthy origins for media capture permission requests"
                        + " in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MEMORY_PROFILING_CLIENT, "Enables Heap Profiler support"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MIGRATE_VISITED_LINKS,
                "Migrate WebView's visited links database to the new partitioned database structure"
                        + " without performing actual partitioning."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MIXED_CONTENT_AUTOUPGRADES,
                "Enables autoupgrades for audio/video/image mixed content when mixed content "
                        + "mode is set to MIXED_CONTENT_COMPATIBILITY_MODE"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MOVE_WORK_TO_PROVIDER_INIT,
                " Moves some of the work that is being run during `startChromium` to be done"
                    + " beforehand during WebView provider initialization. This is expected to"
                    + " improve startup performance especially when async startup takes place."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MOVE_WORK_TO_PROVIDER_INIT_THREAD_POOL,
                "Runs WebViewMoveWorkToProviderInit tasks on a posted task instead of synchronously"
                        + " during WebView provider initialization. Only has any effect if"
                        + " `WEBVIEW_MOVE_WORK_TO_PROVIDER_INIT` is enabled."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_MULTI_PROFILE_SKIP_DEFAULT_PROFILE,
                "When enabled, accessing multi-profile APIs skips automatic initialization of the"
                        + " Default profile during startup."),
        Flag.baseFeature(AwFeatures.WEBVIEW_NAVIGATE, "Enables the WebView navigate method"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_NAVIGATE_DRAIN_PREFETCH,
                "Enables draining the prefetch queue before loading the URL in the WebView"
                        + " navigate method"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_NON_BLOCKING_COOKIE_STORE_HANDOFF,
                "When enabled, the provisional cookie store is properly closed before the "
                        + "Network Service opens the database, fixing race conditions that can "
                        + "cause cookie loss when cookies are set before WebView is fully "
                        + "initialized."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_NONEMBEDDED_LOW_ENTROPY_SOURCE_KILL_SWITCH,
                "Kill switch for using the low entropy source provided by the "
                        + "nonembedded WebView service."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_OBSERVE_ACCESSIBILITY_STATE,
                "When enabled, WebView starts observing for Android OS accessibility changes on"
                        + " startup."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_OPT_IN_TO_GMS_BIND_SERVICE_OPTIMIZATION,
                "Opt-in WebView to GMSCore's bindService optimizations"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PERSIST_HTTP_SERVER_PROPERTIES,
                "When enabled, WebView will save Alt-Svc information across sessions."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PERSIST_TRANSPORT_SECURITY,
                "When enabled, WebView will persist dynamic HSTS state across sessions."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PREFETCH_AHEAD_OF_PRERENDER,
                "Enables automatic triggering of prefetch ahead of prerender in WebView."),
        Flag.baseFeature(ContentFeatures.WEBVIEW_PREFETCH_HIGHEST_PREFETCH_PRIORITY),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PREFETCH_NATIVE_LIBRARY,
                "Prefetches the native WebView code to memory during startup."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PREFETCH_OFF_THE_MAIN_THREAD,
                "Allow the WebView Prefetch API to start main resource prefetch requests from off"
                        + " the main thread. Only takes effect if PREFETCH_OFF_THE_MAIN_THREAD is"
                        + " enabled as well."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PRESERVE_BACK_FORWARD_CACHE_ON_DETACH,
                "When enabled, detaching and re-attaching a WebView does not flush"
                        + " BackForwardCache."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PRESERVE_GOOGLE_ACCOUNT_MIRRORING,
                "When enabled, preserves Google Account mirroring configuration when WebView"
                        + " adopts a new native WebContents (e.g., for popup windows)."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PREWARM_DICTIONARY_ON_PRECONNECT,
                "When enabled, preconnect requests trigger compression dictionary prewarming."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PROFILE_STORE_NOT_TRIGGER_STARTUP,
                "When enabled, accessing the ProfileStore does not trigger WebView startup."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_PROFILE_STORE_NOT_TRIGGER_STARTUP,
                "When enabled, profile store methods do not trigger startup."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PROPAGATE_NETWORK_CHANGE_SIGNALS,
                "This flag will allow webView to propagate networking change signals to the"
                    + " networking stack. Only"
                    + " onNetwork(Connected|Disconnected|SoonToDisconnect|MadeDefault) signals are"
                    + " propagated."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_PURGE_MEMORY_IN_BACKGROUND,
                "Aggressively purge memory when WebView apps go to the background."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RECORD_APP_CACHE_HISTOGRAMS,
                "When enabled, records histograms relating to app's cache size."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_REDUCE_UA_ANDROID_VERSION_DEVICE_MODEL,
                "Enables reduce webview user-agent android version and device model."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RELAX_DATA_DIR_LOCKING,
                "Allow WebView initialization to continue in the case where an old instance of"
                        + " the same app process is stuck holding the lock."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_REMOVE_INSTANT_APP_SUPPORT,
                "When enabled, WebView support for Instant Apps is removed."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RENDER_DOCUMENT,
                "If enabled, same-site navigations will change RenderFrameHosts"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RENDERER_PROCESS_LIMIT_PER_SHARD,
                "Enforces WebView's renderer process limit per shard in each profile rather than"
                        + " globally."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RESTRICT_CLIPBOARD_PASTE,
                "Restricts clipboard paste to focused frames."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES,
                "Only lets renderers permitted by ChildProcessSecurityPolicy load content://"
                        + " subresources."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_RUN_STARTUP_TASKS_SYNC,
                "Forces WebView startup tasks to run synchronously on the UI thread instead of "
                        + "asynchronously."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SAVE_STATE_INCLUDE_HEADERS,
                "When enabled, navigation headers will be saved and restored as part of saved state"
                        + " for WebView"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SCREEN_ORIENTATION_LOCK,
                "When enabled, registers AwScreenOrientationDelegate to forward screen orientation"
                        + " lock requests to the embedder."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SET_DOWNLOAD_FAVICONS_ENABLED,
                "Enables the WebSettings setDownloadFaviconsEnabled method"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SINGLE_SHARED_CONTEXT_STATE,
                "Allows Webview to allocate and share a single shared context for all the"
                        + " webview instances."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SKIP_CACHED_FLAGS_EARLY_ACCESS_LOGGING,
                "When enabled, reads of WebView cached flags are not logged to"
                        + " Variations.FeatureAccessEarly."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SKIP_INTERCEPTS_FOR_PREFETCH,
                "Skip shouldInterceptRequest and other checks for prefetch requests."),
        Flag.commandLine(
                AwSwitches.WEBVIEW_STATIC_METHODS_NOT_TRIGGER_STARTUP,
                "When enabled, static methods in SharedStatics do not trigger startup."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SUB_FRAME_CREATED_DO_NOT_UPDATE_CLIENT_MAP,
                "When enabled, the browser ignores SubFrameCreated IPC and does not update"
                        + " RfhToIoThreadClientMap."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SUBFRAME_IMPORTANCE,
                "When enabled, out of process subframes receive the same process importance as the"
                        + " main frame instead of NORMAL priority."),
        Flag.baseFeature(
                GpuFeatures.WEBVIEW_SURFACE_CONTROL,
                "Use SurfaceControl. Requires WebViewThreadSafeMedia and Android device and OS "
                        + "support. Is not supported for TV, see WebViewSurfaceControlForTV."),
        Flag.baseFeature(
                GpuFeatures.WEBVIEW_SURFACE_CONTROL_FOR_TV,
                "Use SurfaceControl. Requires WebViewThreadSafeMedia and Android device and OS "
                        + "support. Only supported on TV."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SURFACE_CONTROL_PRESENTATION_TIMESTAMPS,
                "When enabled, changes the way that presentation timestamps are recorded"
                        + " in WebView for more accurate ScrollJank metrics."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SYNCHRONOUSLY_DELETE_REJECTED_POPUPS,
                "Synchronously deletes rejected and colliding popup WebContents in"
                        + " AddNewContents() instead of posting DeleteSoon()."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_SYNTHETIC_TRIALS_API,
                "Enables the WebView Synthetic Trials API. While enabled, pre-startup Variations"
                        + " IDs are consumed from AndroidX, though they are only applied if the"
                        + " apply_at_startup parameter is also enabled."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_TEST_NONEMBEDDED_LOW_ENTROPY_SOURCE,
                "No-op experiment to verify WebView uses low entropy source provided by the"
                        + " nonembedded WebView services work."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_UPDATE_DISPLAY_OBSERVER_ON_DISPLAY_CHANGES,
                "Updates the DisplayAndroid observer when the display changes."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_USE_WVLES_FOR_LAYERED_STUDY,
                "When enabled, WebView uses the nonembedded low entropy source for layered studies."
                        + " This requires 2 restarts of the WebView-based app to take effect."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_VIZ_DIRECT_COMPOSITOR_THREAD_IPC_FRAME_SINK_MANAGER,
                "Binds FrameSinkManager as a DirectReceiver, allowing FSM and all mojoms passed"
                        + " through it to receive IPCs directly."),
        Flag.baseFeature(VizFeatures.WEBVIEW_VULKAN_INTERMEDIATE_BUFFER, "For debugging vulkan"),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_WARMUP_NETWORK_SERVICE,
                "When enabled, eagerly warms up the Network Service during early native browser"
                        + " process startup in WebView."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_WEB_GRAPHICS_SWITCH_ENABLED,
                "Enables the WebSettings setWebGraphicsEnabled method."),
        Flag.baseFeature(
                AwFeatures.WEBVIEW_WEB_PERFORMANCE_METRICS_REPORTING,
                "Enables Web Performance Metrics to be reported using"
                        + " AwWebPerformanceMetricsObserver"),
        Flag.baseFeature(
                BlinkFeatures.XML_PARSING_RUST,
                "Enables the Rust based XML parser for all XML parsing."),
        Flag.baseFeature(
                BlinkFeatures.XML_RUST_FOR_NON_XSLT,
                "Enables the Rust based XML parser in situations where the XML document is"
                        + " guaranteed to not trigger XSLT processing."),
        Flag.baseFeature(
                BlinkFeatures.XSLT,
                "Controls whether XSLT is supported by the browser. Disabling this flag disables"
                        + " all XSLT processing."),
        Flag.baseFeature(
                "YieldToLooperPeriodically",
                "When enabled, periodically yield to Android Looper in MessagePumpAndroid."),
        // go/keep-sorted end
        // Add new commandline switches and features above, sorted alphabetically on *feature name*.
        // The final entry should have a trailing comma for cleaner diffs.
    };
}
