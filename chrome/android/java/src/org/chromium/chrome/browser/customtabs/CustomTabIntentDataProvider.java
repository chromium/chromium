// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_HEIGHT_FIXED;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_POSITION_END;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_NONE;
import static androidx.browser.customtabs.CustomTabsIntent.ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP;
import static androidx.browser.customtabs.CustomTabsIntent.CLOSE_BUTTON_POSITION_DEFAULT;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_CLOSE_BUTTON_ENABLED;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_CLOSE_BUTTON_POSITION;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_INITIAL_ACTIVITY_WIDTH_PX;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE;
import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_TOOLBAR_CORNER_RADIUS_DP;
import static androidx.browser.trusted.LaunchHandlerClientMode.FOCUS_EXISTING;
import static androidx.browser.trusted.LaunchHandlerClientMode.NAVIGATE_EXISTING;
import static androidx.browser.trusted.LaunchHandlerClientMode.NAVIGATE_NEW;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.app.tab_activity_glue.PopupCreatorImpl.EXTRA_REQUESTED_WINDOW_FEATURES;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.sTabbedCctIfAllowedByEmbedder;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.sTabbedCctIfEnabledByEmbedder;

import android.app.Activity;
import android.app.ActivityOptions;
import android.app.PendingIntent;
import android.app.PendingIntent.CanceledException;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.net.Network;
import android.net.Uri;
import android.os.Bundle;
import android.text.TextUtils;
import android.util.Pair;
import android.widget.RemoteViews;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsIntent.ActivityHeightResizeBehavior;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetDecorationType;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetPosition;
import androidx.browser.customtabs.CustomTabsIntent.ActivitySideSheetRoundedCornersPosition;
import androidx.browser.customtabs.CustomTabsIntent.CloseButtonPosition;
import androidx.browser.customtabs.CustomTabsIntent.OpenInBrowserState;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.FileHandlingData;
import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.ScreenOrientation;
import androidx.browser.trusted.TrustedWebActivityDisplayMode;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.browser.trusted.sharing.ShareData;
import androidx.browser.trusted.sharing.ShareTarget;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.LocaleUtils;
import org.chromium.base.Log;
import org.chromium.base.MathUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.ColorProvider;
import org.chromium.chrome.browser.browserservices.intents.CustomButtonParams;
import org.chromium.chrome.browser.browserservices.intents.CustomTabIntentDataHolder;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.CustomTabsFeatureUsage.CustomTabsFeature;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.share.ShareUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.google_bottom_bar.GoogleBottomBarCoordinator;
import org.chromium.chrome.browser.ui.google_bottom_bar.proto.IntentParams.GoogleBottomBarIntentParams;
import org.chromium.chrome.browser.ui.web_app_header.WebAppHeaderUtils;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.TintedDrawable;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.device.mojom.ScreenOrientationLockType;
import org.chromium.net.NetId;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.function.Supplier;

/**
 * A model class that parses the incoming intent for Custom Tabs specific customization data.
 *
 * <p>Lifecycle: is activity-scoped, i.e. one instance per CustomTabActivity instance. Must be
 * re-created when color scheme changes, which happens automatically since color scheme change leads
 * to activity re-creation.
 */
@NullMarked
public class CustomTabIntentDataProvider extends BrowserServicesIntentDataProvider {
    private static final String TAG = "CustomTabIntentData";

    @IntDef({LaunchSourceType.OTHER, LaunchSourceType.MEDIA_LAUNCHER_ACTIVITY})
    @Retention(RetentionPolicy.SOURCE)
    public @interface LaunchSourceType {
        int OTHER = -1;
        int MEDIA_LAUNCHER_ACTIVITY = 3;
    }

    @IntDef({
        BackgroundInteractBehavior.DEFAULT,
        BackgroundInteractBehavior.ON,
        BackgroundInteractBehavior.OFF
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface BackgroundInteractBehavior {
        int DEFAULT = 0;
        int ON = 1;
        int OFF = 2;

        // Must be the last one.
        int NUM_ENTRIES = 3;
    }

    /** Extra used to keep the caller alive. Its value is an Intent. */
    public static final String EXTRA_KEEP_ALIVE = "android.support.customtabs.extra.KEEP_ALIVE";

    public static final String ANIMATION_BUNDLE_PREFIX = "android:activity.";
    public static final String BUNDLE_PACKAGE_NAME = ANIMATION_BUNDLE_PREFIX + "packageName";
    public static final String BUNDLE_ENTER_ANIMATION_RESOURCE =
            ANIMATION_BUNDLE_PREFIX + "animEnterRes";
    public static final String BUNDLE_EXIT_ANIMATION_RESOURCE =
            ANIMATION_BUNDLE_PREFIX + "animExitRes";

    /** URL that should be loaded in place of the URL passed along in the data. */
    public static final String EXTRA_MEDIA_VIEWER_URL =
            "org.chromium.chrome.browser.customtabs.MEDIA_VIEWER_URL";

    /** Extra that enables embedded media experience. */
    public static final String EXTRA_ENABLE_EMBEDDED_MEDIA_EXPERIENCE =
            "org.chromium.chrome.browser.customtabs.EXTRA_ENABLE_EMBEDDED_MEDIA_EXPERIENCE";

    /** Indicates the type of UI Custom Tab should use. */
    // TODO(crbug.com/591010337): Use CustomTabsIntentUtils.EXTRA_UI_TYPE directly.
    public static final String EXTRA_UI_TYPE = CustomTabsIntentUtils.EXTRA_UI_TYPE;

    public static final String EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER =
            "androidx.browser.customtabs.extra.EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER";
    public static final String EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER =
            "androidx.browser.customtabs.extra.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER";

    // TODO(crbug.com/583449770): Use the definition from AndroidX once it is ready.
    public static final String EXTRA_TABBED_CCT_ACCOUNT_ID =
            "androidx.browser.customtabs.extra.EXTRA_TABBED_CCT_ACCOUNT_ID";
    public static final String EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER =
            "androidx.browser.customtabs.extra.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER";
    public static final String EXTRA_DISABLE_APP_TAB_RETENTION =
            "androidx.browser.customtabs.extra.EXTRA_DISABLE_APP_TAB_RETENTION";

    /** Extra that defines the initial background color (RGB color stored as an integer). */
    public static final String EXTRA_INITIAL_BACKGROUND_COLOR =
            "org.chromium.chrome.browser.customtabs.EXTRA_INITIAL_BACKGROUND_COLOR";

    /**
     * Indicates the source where the Custom Tab is launched. The value is defined as
     * {@link LaunchSourceType}.
     */
    public static final String EXTRA_BROWSER_LAUNCH_SOURCE =
            "org.chromium.chrome.browser.customtabs.EXTRA_BROWSER_LAUNCH_SOURCE";

    // Deprecated. Use CustomTabsIntent#EXTRA_TRANSLATE_LANGUAGE_TAG
    /**
     * Extra that, if set, specifies Translate UI should be triggered with
     * specified target language.
     */
    @Deprecated @VisibleForTesting
    static final String EXTRA_TRANSLATE_LANGUAGE =
            "androidx.browser.customtabs.extra.TRANSLATE_LANGUAGE";

    /**
     * Extra that, if set, specifies that the loaded page should be automatically translated once it
     * loads with the specified target language. This overrides EXTRA_TRANSLATE_LANGUAGE.
     */
    @VisibleForTesting
    static final String EXTRA_AUTO_TRANSLATE_LANGUAGE =
            "androidx.browser.customtabs.extra.AUTO_TRANSLATE_LANGUAGE";

    public static final String EXTRA_OPEN_IN_BROWSER_STATE =
            "androidx.browser.customtabs.extra.OPEN_IN_BROWSER_STATE";

    @VisibleForTesting
    static final String EXTRA_OPEN_IN_BROWSER_BUTTON_ALLOWED =
            "androidx.browser.customtabs.extra.OPEN_IN_BROWSER_BUTTON_ALLOWED";

    static final String EXTRA_CUSTOM_CONTENT_ACTIONS =
            "androidx.browser.customtabs.extra.CUSTOM_CONTENT_ACTIONS";

    static final String EXTRA_TRANSLUCENT_BACKGROUND =
            "androidx.browser.customtabs.extra.TRANSLUCENT_BACKGROUND";

    @IntDef({
        CustomTabsButtonState.BUTTON_STATE_OFF,
        CustomTabsButtonState.BUTTON_STATE_ON,
        CustomTabsButtonState.BUTTON_STATE_DEFAULT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface CustomTabsButtonState {
        int BUTTON_STATE_OFF = CustomTabsIntent.SHARE_STATE_OFF;
        int BUTTON_STATE_ON = CustomTabsIntent.SHARE_STATE_ON;
        int BUTTON_STATE_DEFAULT = CustomTabsIntent.SHARE_STATE_DEFAULT;
    }

    static final String EXTRA_TWA_DISCLOSURE_UI =
            "androidx.browser.trusted.extra.DISCLOSURE_VERSION";

    private static final int DEFAULT_BREAKPOINT_DP = 840;

    private static final int MAX_CUSTOM_MENU_ITEMS = 7;

    private static final int MAX_CUSTOM_TOOLBAR_ITEMS = 2;

    private static final String FIRST_PARTY_PITFALL_MSG =
            "The intent contains a non-default UI type, but it is not from a first-party app. "
                    + "To make locally-built Chrome a first-party app, sign with release-test "
                    + "signing keys and run on userdebug devices. See use_signing_keys GN arg.";

    // Extra whose value is an array of ints that is supplied to
    // SyntheticTrialRegistry::RegisterExternalExperiments().
    public static final String EXPERIMENT_IDS =
            "org.chromium.chrome.browser.customtabs.AGA_EXPERIMENT_IDS";

    // These Extra Intent parameters allow an Intent to enable or disable a set of Features.
    // The set of Features that may be enabled or disabled is restricted by the code,
    // and initially only two Features may be enabled together, or disabled together.
    public static final String EXPERIMENTS_ENABLE =
            "org.chromium.chrome.browser.customtabs.EXPERIMENTS_ENABLE";
    public static final String EXPERIMENTS_DISABLE =
            "org.chromium.chrome.browser.customtabs.EXPERIMENTS_DISABLE";

    /**
     * Extra that, if set, makes the Custom Tab Activity's height to be x pixels, the Custom Tab
     * will behave as a bottom sheet. x will be clamped between 50% and 100% of screen height.
     * TODO(jinsukkim): Deprecate this.
     */
    public static final String EXTRA_INITIAL_ACTIVITY_HEIGHT_IN_PIXEL_LEGACY =
            "androidx.browser.customtabs.extra.INITIAL_ACTIVITY_HEIGHT_IN_PIXEL";

    /**
     * Extra that, if set, corresponds to the timestamp (in SystemClock.uptimeMillis()) when the TWA
     * launcher Activity was created. Used to measure the full startup duration.
     */
    public static final String EXTRA_TWA_STARTUP_UPTIME_MS =
            "org.chromium.chrome.browser.customtabs.trusted.STARTUP_UPTIME_MILLIS";

    /** Extra that, if set, corresponds to the integer version of android_browser_helper. */
    public static final String EXTRA_ANDROID_BROWSER_HELPER_VERSION =
            "org.chromium.chrome.browser.ANDROID_BROWSER_HELPER_VERSION";

    /**
     * Extra that, if set, allows you to interact with the background app when a PCCT is launched.
     * Note: Deprecated. Use {@link CustomTabsIntent#isBackgroundInteractionEnabled(Intent)}.
     */
    @Deprecated
    public static final String EXTRA_ENABLE_BACKGROUND_INTERACTION =
            "androidx.browser.customtabs.extra.ENABLE_BACKGROUND_INTERACTION";

    /**
     * Extra that, if set, makes the toolbar's top corner radii to be x pixels. This will only have
     * effect if the custom tab is behaving as a bottom sheet. Currently, this is capped at 16dp.
     * TODO(jinsukkim): Deprecate this.
     */
    public static final String EXTRA_TOOLBAR_CORNER_RADIUS_IN_PIXEL_LEGACY =
            "androidx.browser.customtabs.extra.TOOLBAR_CORNER_RADIUS_IN_PIXEL";

    private static final String DEFAULT_POLICY_USE_DENYLIST = "use-denylist";
    private static final String DEFAULT_POLICY_USE_ALLOWLIST = "use-allowlist";

    /**
     * Extra that specifies the {@link PendingIntent} to be sent when the user swipes up from the
     * secondary (bottom) toolbar.
     *
     * <p>Use {@link CustomTabsIntent.Builder#setSecondaryToolbarSwipeUpGesture(PendingIntent)} or
     * {@link CustomTabsIntent#EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_GESTURE} as this is deprecated.
     */
    @Deprecated
    public static final String EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION =
            "androidx.browser.customtabs.extra.SECONDARY_TOOLBAR_SWIPE_UP_ACTION";

    /**
     * Allow user gestures on content area to be used not only for scrolling contents but also for
     * resizing CCT. Used for Partial Custom Tab Bottom Sheet only.
     */
    public static final String EXTRA_ACTIVITY_SCROLL_CONTENT_RESIZE =
            "androidx.browser.customtabs.extra.ACTIVITY_SCROLL_CONTENT_RESIZE";

    @IntDef({
        OpenInBrowserButtonState.OPEN_IN_BROWSER_STATE_OFF,
        OpenInBrowserButtonState.OPEN_IN_BROWSER_STATE_ON,
        OpenInBrowserButtonState.OPEN_IN_BROWSER_STATE_DEFAULT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface OpenInBrowserButtonState {
        int OPEN_IN_BROWSER_STATE_OFF = CustomTabsIntent.OPEN_IN_BROWSER_STATE_OFF;
        int OPEN_IN_BROWSER_STATE_ON = CustomTabsIntent.OPEN_IN_BROWSER_STATE_ON;
        int OPEN_IN_BROWSER_STATE_DEFAULT = CustomTabsIntent.OPEN_IN_BROWSER_STATE_DEFAULT;
    }

    private final CustomTabIntentDataHolder mDataHolder;
    private final Intent mIntent;
    private final ColorProvider mColorProvider;

    private @Nullable Set<Origin> mAllTrustedWebActivityOrigins;

    private List<CustomButtonParams> mCustomButtonParams;
    private @Nullable Drawable mCloseButtonIcon;
    private boolean mShowShareItemInMenu;
    private final List<CustomButtonParams> mToolbarButtons = new ArrayList<>(1);
    private final List<CustomButtonParams> mBottombarButtons = new ArrayList<>(2);
    private final List<CustomButtonParams> mGoogleBottomBarButtons = new ArrayList<>();
    private PendingIntent.@Nullable OnFinished mOnFinishedForTesting;
    private @DisplayMode.EnumType int mResolvedDisplayMode = DisplayMode.UNDEFINED;

    /**
     * Evaluates whether the passed Intent and/or CustomTabsSessionToken are from a trusted source.
     * Trusted in this case means from the app itself or via a first-party application.
     *
     * @param intent The Intent used to start the custom tabs activity, or null.
     * @param session The connected session for the custom tabs activity, or null.
     * @return True if the intent or session are trusted.
     */
    public static boolean isTrustedCustomTab(Intent intent, @Nullable SessionHolder session) {
        if (IntentHandler.wasIntentSenderChrome(intent)) return true;
        String packageName = getClientPackageNameFromSessionOrCallingActivity(intent, session);
        return CustomTabsConnection.getInstance().isFirstParty(packageName);
    }

    static @Nullable String getClientPackageNameFromSessionOrCallingActivity(
            Intent intent, @Nullable SessionHolder session) {
        String packageNameFromSession =
                CustomTabsConnection.getInstance().getClientPackageNameForSession(session);
        if (!TextUtils.isEmpty(packageNameFromSession)) return packageNameFromSession;

        String packageNameFromIntent =
                IntentUtils.safeGetStringExtra(
                        intent, IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE);
        if (!TextUtils.isEmpty(packageNameFromIntent)) return packageNameFromIntent;

        return null;
    }

    public static void configureIntentForResizableCustomTab(Context context, Intent intent) {
        SessionHolder session = SessionHolder.getSessionHolderFromIntent(intent);
        boolean isTrustedCustomTab = isTrustedCustomTab(intent, session);
        String packageName = getClientPackageNameFromSessionOrCallingActivity(intent, session);
        @Px
        int initialActivityHeight =
                getInitialActivityHeight(
                        isTrustedCustomTab,
                        getInitialActivityHeightFromIntent(intent),
                        packageName);
        @Px
        int initialActivityWidth =
                getInitialActivityWidth(
                        isTrustedCustomTab, getInitialActivityWidthFromIntent(intent), packageName);

        // When scrolling up the web content, we don't want to hide the URL bar in pCCT.
        boolean isPcct = initialActivityHeight > 0 || initialActivityWidth > 0;
        if (isPcct) {
            intent.putExtra(CustomTabsIntent.EXTRA_ENABLE_URLBAR_HIDING, false);
        }
        if (isPcct || hasTranslucentBackgroundColor(intent)) {
            intent.setClassName(context, TranslucentCustomTabActivity.class.getName());
        }
    }

    private static @Px int getInitialActivityHeight(
            boolean isTrustedIntent, @Px int initialActivityHeight, @Nullable String packageName) {
        boolean enabledDueToThirdParty =
                ChromeFeatureList.sCctResizableForThirdParties.isEnabled()
                        && isAllowedThirdParty(packageName);
        return (isTrustedIntent || enabledDueToThirdParty) ? initialActivityHeight : 0;
    }

    private static @Px int getInitialActivityWidth(
            boolean isTrustedIntent, @Px int initialActivityWidth, @Nullable String packageName) {
        boolean enabledDueToThirdParty = isAllowedThirdParty(packageName);
        return (isTrustedIntent || enabledDueToThirdParty) ? initialActivityWidth : 0;
    }

    /** Returns the initial activity height in px. */
    private static int getInitialActivityHeightFromIntent(Intent intent) {
        int heightPx1 =
                IntentUtils.safeGetIntExtra(
                        intent,
                        CustomTabIntentDataProvider.EXTRA_INITIAL_ACTIVITY_HEIGHT_IN_PIXEL_LEGACY,
                        0);
        if (heightPx1 > 0) return heightPx1;
        int heightPx2 = IntentUtils.safeGetIntExtra(intent, EXTRA_INITIAL_ACTIVITY_HEIGHT_PX, 0);
        return heightPx2 > 0 ? heightPx2 : 0;
    }

    private static int getInitialActivityWidthFromIntent(Intent intent) {
        int widthPx = IntentUtils.safeGetIntExtra(intent, EXTRA_INITIAL_ACTIVITY_WIDTH_PX, 0);
        return widthPx > 0 ? widthPx : 0;
    }

    private static int getActivityBreakPointFromIntent(Intent intent) {
        int breakPointDp =
                IntentUtils.safeGetIntExtra(
                        intent, EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP, DEFAULT_BREAKPOINT_DP);
        return breakPointDp < 0 ? DEFAULT_BREAKPOINT_DP : breakPointDp;
    }

    private static int getActivitySideSheetDecorationTypeFromIntent(Intent intent) {
        int decorationType = CustomTabsIntent.getActivitySideSheetDecorationType(intent);
        return decorationType == ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DEFAULT
                        || decorationType < 0
                        || decorationType > ACTIVITY_SIDE_SHEET_DECORATION_TYPE_DIVIDER
                ? ACTIVITY_SIDE_SHEET_DECORATION_TYPE_SHADOW
                : decorationType;
    }

    private static int getActivitySideSheetRoundedCornersPositionFromIntent(Intent intent) {
        int roundedCornersPosition =
                CustomTabsIntent.getActivitySideSheetRoundedCornersPosition(intent);
        return roundedCornersPosition == ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_DEFAULT
                        || roundedCornersPosition < 0
                        || roundedCornersPosition > ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_TOP
                ? ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION_NONE
                : roundedCornersPosition;
    }

    static boolean hasTranslucentBackgroundColor(Intent intent) {
        try {
            return intent.hasExtra(EXTRA_TRANSLUCENT_BACKGROUND);
        } catch (Throwable t) {
            // Catches un-parceling exceptions.
            return false;
        }
    }

    private static @Nullable Integer getTranslucentBackgroundColorFromIntent(Intent intent) {
        try {
            Bundle extras = intent.getExtras();
            if (extras != null
                    && extras.get(EXTRA_TRANSLUCENT_BACKGROUND) instanceof Integer color) {
                return color;
            }
        } catch (Throwable t) {
            // Catches un-parceling exceptions.
        }
        return null;
    }

    @Override
    public boolean hasTranslucentBackgroundColor() {
        return mDataHolder.mTranslucentBackgroundColor != null;
    }

    @Override
    public @ColorInt int getTranslucentBackgroundColor(Context context) {
        int defValue = SemanticColorUtils.getDefaultBgColor(context);
        int bg =
                mDataHolder.mTranslucentBackgroundColor != null
                        ? mDataHolder.mTranslucentBackgroundColor
                        : defValue;
        if (bg == defValue) return defValue;

        // We limit the transparency to 30%-50% == 50%-70% (128-180) alpha
        int alpha = MathUtils.clamp(Color.alpha(bg), 128, 180);
        return Color.argb(alpha, Color.red(bg), Color.green(bg), Color.blue(bg));
    }

    private static boolean getIsCloseButtonEnabled(Intent intent) {
        return IntentUtils.safeGetBooleanExtra(intent, EXTRA_CLOSE_BUTTON_ENABLED, true);
    }

    /**
     * Extracts the name that identifies the embedding app from the referrer.
     *
     * @return Host name as an id if the referrer is of a well-formed URI with app intent scheme. If
     *     not, just the whole referrer string. TODO(crbug.com/40234088): Move this to
     *     IntentHandler.
     */
    static String getAppIdFromReferrer(Activity activity) {
        String referrer =
                assumeNonNull(CustomTabActivityLifecycleUmaTracker.getReferrerUriString(activity))
                        .toLowerCase(Locale.US);
        if (TextUtils.isEmpty(referrer)) return "";

        Uri uri = Uri.parse(referrer);
        boolean isUrl = TextUtils.equals(UrlConstants.APP_INTENT_SCHEME, uri.getScheme());
        if (isUrl) {
            String host = uri.getHost();
            if (!TextUtils.isEmpty(host)) return host;
        }
        return referrer;
    }

    public static boolean isValidEphemeralTabIntent(Intent intent) {
        return IntentUtils.safeGetBooleanExtra(
                intent, CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING, false);
    }

    public CustomTabIntentDataProvider(Intent intent, Context context, int colorScheme) {
        this(intent, context, colorScheme, /* dataHolder= */ null);
    }

    /**
     * Constructs a {@link CustomTabIntentDataProvider}.
     *
     * @param intent The intent to launch the CCT.
     * @param context The {@link Context}.
     * @param colorScheme The colorScheme parameter specifies which color scheme the Custom Tab
     *     should use. It can currently be either {@link CustomTabsIntent#COLOR_SCHEME_LIGHT} or
     *     {@link CustomTabsIntent#COLOR_SCHEME_DARK}. If Custom Tab was launched with {@link
     *     CustomTabsIntent#COLOR_SCHEME_SYSTEM}, colorScheme must reflect the current system
     *     setting. When the system setting changes, a new CustomTabIntentDataProvider object must
     *     be created.
     * @param dataHolder Data holder used to recover intent data from the saved instance state. A
     *     null value should be passed if there is no saved instance state.
     */
    public CustomTabIntentDataProvider(
            Intent intent,
            Context context,
            int colorScheme,
            @Nullable CustomTabIntentDataHolder dataHolder) {
        assert intent != null;
        mIntent = intent;

        if (dataHolder != null) {
            mDataHolder = dataHolder;
        } else {
            var builder = new CustomTabIntentDataHolder.Builder();

            var session = SessionHolder.getSessionHolderFromIntent(intent);

            builder.setSessionHolder(session);
            builder.setClientPackageName(
                    getClientPackageNameFromSessionOrCallingActivity(intent, session));
            @CustomTabProfileType
            int customTabMode =
                    isValidEphemeralTabIntent(intent)
                            ? CustomTabProfileType.EPHEMERAL
                            : CustomTabProfileType.REGULAR;
            builder.setCustomTabMode(customTabMode);
            boolean isTrustedIntent = isTrustedCustomTab(intent, session);
            builder.setIsTrustedIntent(isTrustedIntent);

            builder.setAnimationBundle(
                    IntentUtils.safeGetBundleExtra(
                            intent, CustomTabsIntent.EXTRA_EXIT_ANIMATION_BUNDLE));

            builder.setKeepAliveServiceIntent(
                    IntentUtils.safeGetParcelableExtra(intent, EXTRA_KEEP_ALIVE));

            Network network =
                    CustomTabsConnection.getInstance().extractTargetNetwork(intent, session);
            builder.setNetwork(network);

            boolean isOpenedByChrome = IntentHandler.wasIntentSenderChrome(intent);
            builder.setIsOpenedByChrome(isOpenedByChrome);

            boolean isTwa =
                    session != null
                            && IntentUtils.safeGetBooleanExtra(
                                    intent,
                                    TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY,
                                    false);

            @ActivityType
            int activityType =
                    isTwa
                            ? ActivityType.TRUSTED_WEB_ACTIVITY
                            : isAuthTab() ? ActivityType.AUTH_TAB : ActivityType.CUSTOM_TAB;
            builder.setActivityType(activityType);

            List<String> twaAdditionalOrigins =
                    IntentUtils.safeGetStringArrayListExtra(
                            intent,
                            TrustedWebActivityIntentBuilder.EXTRA_ADDITIONAL_TRUSTED_ORIGINS);
            builder.setTwaAdditionalOrigins(twaAdditionalOrigins);

            builder.setTwaDisplayMode(resolveTwaDisplayMode());
            builder.setTwaDisplayOverrideMode(resolveTwaDisplayOverrideMode());

            final int requestedUiType =
                    IntentUtils.safeGetIntExtra(intent, EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT);
            @CustomTabsUiType
            int uiType =
                    getCustomTabsUiType(requestedUiType, network != null, isTrustedIntent, isTwa);
            builder.setUiType(uiType);

            boolean enableUrlBarHiding =
                    IntentUtils.safeGetBooleanExtra(
                            intent, CustomTabsIntent.EXTRA_ENABLE_URLBAR_HIDING, true);
            builder.setEnableUrlBarHiding(enableUrlBarHiding);

            boolean contentScrollMayResizeTab =
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_ACTIVITY_SCROLL_CONTENT_RESIZE, false);
            builder.setContentScrollMayResizeTab(contentScrollMayResizeTab);

            boolean isCloseButtonEnabled = getIsCloseButtonEnabled(intent);
            builder.setIsCloseButtonEnabled(isCloseButtonEnabled);
            if (isCloseButtonEnabled) {
                // TODO(crbug.com/393437143): Potentially reuse the close button code from Auth Tab.
                Bitmap bitmap =
                        IntentUtils.safeGetParcelableExtra(
                                intent, CustomTabsIntent.EXTRA_CLOSE_BUTTON_ICON);
                if (bitmap != null && !checkCloseButtonSize(context, bitmap)) {
                    IntentUtils.safeRemoveExtra(intent, CustomTabsIntent.EXTRA_CLOSE_BUTTON_ICON);
                    bitmap.recycle();
                    bitmap = null;
                }
                builder.setCloseButtonIcon(bitmap);
            }

            int intentVisibilityState =
                    IntentUtils.safeGetIntExtra(
                            intent,
                            CustomTabsIntent.EXTRA_TITLE_VISIBILITY_STATE,
                            CustomTabsIntent.NO_TITLE);
            int titleVisibilityState =
                    BrowserServicesIntentDataProvider.customTabIntentTitleBarVisibility(
                            intentVisibilityState, isTwa);
            builder.setTitleVisibilityState(titleVisibilityState);

            builder.setRemoteViews(
                    IntentUtils.safeGetParcelableExtra(intent, CustomTabsIntent.EXTRA_REMOTEVIEWS));
            builder.setClickableViewIds(
                    IntentUtils.safeGetIntArrayExtra(
                            intent, CustomTabsIntent.EXTRA_REMOTEVIEWS_VIEW_IDS));
            builder.setRemoteViewsPendingIntent(
                    IntentUtils.safeGetParcelableExtra(
                            intent, CustomTabsIntent.EXTRA_REMOTEVIEWS_PENDINGINTENT));
            builder.setSecondaryToolbarSwipeUpPendingIntent(
                    getSecondaryToolbarSwipeUpGesture(intent));

            String mediaViewerUrl =
                    uiType == CustomTabsUiType.MEDIA_VIEWER
                            ? IntentUtils.safeGetStringExtra(intent, EXTRA_MEDIA_VIEWER_URL)
                            : null;
            builder.setMediaViewerUrl(mediaViewerUrl);

            boolean enableEmbeddedMediaExperience =
                    isTrustedIntent
                            && IntentUtils.safeGetBooleanExtra(
                                    intent, EXTRA_ENABLE_EMBEDDED_MEDIA_EXPERIENCE, false);
            builder.setEnableEmbeddedMediaExperience(enableEmbeddedMediaExperience);

            boolean isFromMediaLauncherActivity =
                    isTrustedIntent
                            && (IntentUtils.safeGetIntExtra(
                                            intent,
                                            EXTRA_BROWSER_LAUNCH_SOURCE,
                                            LaunchSourceType.OTHER)
                                    == LaunchSourceType.MEDIA_LAUNCHER_ACTIVITY);
            builder.setIsFromMediaLauncherActivity(isFromMediaLauncherActivity);

            builder.setDisableStar(!CustomTabsIntent.isBookmarksButtonEnabled(intent));
            builder.setDisableDownload(
                    !CustomTabsIntent.isDownloadButtonEnabled(intent)
                            || customTabMode == CustomTabProfileType.EPHEMERAL);

            builder.setTranslateLanguage(getTranslateLanguage(intent));
            builder.setAutoTranslateLanguage(
                    IntentUtils.safeGetStringExtra(intent, EXTRA_AUTO_TRANSLATE_LANGUAGE));

            // Import the {@link ScreenOrientation}.
            builder.setDefaultOrientation(
                    convertOrientationType(
                            IntentUtils.safeGetIntExtra(
                                    intent,
                                    TrustedWebActivityIntentBuilder.EXTRA_SCREEN_ORIENTATION,
                                    ScreenOrientation.DEFAULT)));

            int @Nullable [] gsaExperimentIds =
                    isTrustedIntent && customTabMode == CustomTabProfileType.REGULAR
                            ? IntentUtils.safeGetIntArrayExtra(intent, EXPERIMENT_IDS)
                            : null;
            builder.setGsaExperimentIds(gsaExperimentIds);

            builder.setBreakPointDp(getActivityBreakPointFromIntent(intent));
            builder.setInitialActivityHeight(getInitialActivityHeightFromIntent(intent));
            builder.setInitialActivityWidth(getInitialActivityWidthFromIntent(intent));
            builder.setPartialTabToolbarCornerRadius(
                    getToolbarCornerRadiusFromIntent(context, intent));

            builder.setTabbedCctAllowedByEmbedder(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, false));
            builder.setTabbedCctEnabledByEmbedder(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, false));
            builder.setTabbedCctAccountId(
                    IntentUtils.safeGetStringExtra(intent, EXTRA_TABBED_CCT_ACCOUNT_ID));
            builder.setTabbedCctOpenTabSwitcher(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, false));
            builder.setDisableAppTabRetention(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_DISABLE_APP_TAB_RETENTION, false));
            // The default behavior is that the PCCT's height is resizable.
            @ActivityHeightResizeBehavior
            int activityHeightResizeBehavior =
                    IntentUtils.safeGetIntExtra(
                            intent, EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR, ACTIVITY_HEIGHT_DEFAULT);
            builder.setIsPartialCustomTabFixedHeight(
                    activityHeightResizeBehavior == ACTIVITY_HEIGHT_FIXED);

            boolean interactWithBackground =
                    CustomTabsIntent.isBackgroundInteractionEnabled(intent);
            if (IntentUtils.safeHasExtra(intent, EXTRA_ENABLE_BACKGROUND_INTERACTION)) {
                @BackgroundInteractBehavior
                int backgroundInteractBehavior =
                        IntentUtils.safeGetIntExtra(
                                intent,
                                EXTRA_ENABLE_BACKGROUND_INTERACTION,
                                BackgroundInteractBehavior.DEFAULT);
                interactWithBackground =
                        backgroundInteractBehavior != BackgroundInteractBehavior.OFF;
            }
            builder.setInteractWithBackground(interactWithBackground);

            builder.setSideSheetDecorationType(
                    getActivitySideSheetDecorationTypeFromIntent(intent));
            builder.setSideSheetRoundedCornersPosition(
                    getActivitySideSheetRoundedCornersPositionFromIntent(intent));

            int openInBrowserState =
                    IntentUtils.safeGetIntExtra(
                            intent,
                            EXTRA_OPEN_IN_BROWSER_STATE,
                            OpenInBrowserButtonState.OPEN_IN_BROWSER_STATE_DEFAULT);
            if (isOpenInBrowserDisallowed(
                    uiType, customTabMode == CustomTabProfileType.INCOGNITO)) {
                openInBrowserState = CustomTabsButtonState.BUTTON_STATE_OFF;
            }
            builder.setOpenInBrowserState(openInBrowserState);
            builder.setLightColorSchemeParams(
                    CustomTabColorProviderImpl.getColorSchemeParams(
                            intent, CustomTabsIntent.COLOR_SCHEME_LIGHT));
            builder.setDarkColorSchemeParams(
                    CustomTabColorProviderImpl.getColorSchemeParams(
                            intent, CustomTabsIntent.COLOR_SCHEME_DARK));
            builder.setInitialBackgroundColor(
                    CustomTabColorProviderImpl.retrieveInitialBackgroundColor(intent));
            builder.setCustomButtonParams(CustomButtonParamsImpl.fromIntent(context, intent));
            builder.setShareState(
                    uiType == CustomTabsUiType.POPUP
                            ? CustomTabsIntent.SHARE_STATE_OFF
                            : IntentUtils.safeGetIntExtra(
                                    intent,
                                    CustomTabsIntent.EXTRA_SHARE_STATE,
                                    CustomTabsIntent.SHARE_STATE_DEFAULT));
            builder.setDefaultShareMenuItem(
                    IntentUtils.safeGetBooleanExtra(
                            intent,
                            CustomTabsIntent.EXTRA_DEFAULT_SHARE_MENU_ITEM,
                            isOpenedByChrome && uiType == CustomTabsUiType.DEFAULT));
            builder.setOpenInBrowserButtonAllowed(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_OPEN_IN_BROWSER_BUTTON_ALLOWED, false));
            builder.setMenuEntries(extractMenuEntries(intent));
            builder.setUrlToLoad(resolveUrlToLoad(intent, uiType, mediaViewerUrl));
            builder.setTranslucentBackgroundColor(getTranslucentBackgroundColorFromIntent(intent));
            builder.setClientPackageNameIdentitySharing(
                    IntentUtils.safeGetStringExtra(
                            intent, IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE));
            builder.setTwaDisclosureUi(getTwaDisclosureUiFromIntent(intent));
            builder.setCloseButtonPosition(
                    isCloseButtonEnabled
                            ? IntentUtils.safeGetIntExtra(
                                    intent,
                                    EXTRA_CLOSE_BUTTON_POSITION,
                                    CLOSE_BUTTON_POSITION_DEFAULT)
                            : CLOSE_BUTTON_POSITION_DEFAULT);
            builder.setShowSideSheetMaximizeButton(
                    IntentUtils.safeGetBooleanExtra(
                            intent, EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION, false));
            builder.setSideSheetPosition(getActivitySideSheetPositionFromIntent(intent));
            builder.setCustomContentActions(extractCustomContentActions(intent));
            builder.setAndroidBrowserHelperVersion(
                    IntentUtils.safeGetIntExtra(intent, EXTRA_ANDROID_BROWSER_HELPER_VERSION, 0));
            builder.setRequestedWindowFeatures(extractRequestedWindowFeatures(intent, uiType));
            populateColorSchemeAndTimeoutExtras(builder, intent);
            int fedCmId = IntentUtils.safeGetIntExtra(intent, IntentHandler.EXTRA_FEDCM_ID, -1);
            if (fedCmId != -1) {
                builder.setFedCmId(fedCmId);
            }
            if (customTabMode == CustomTabProfileType.REGULAR) {
                builder.setEmbedderTabId(
                        IntentUtils.safeGetStringExtra(
                                intent, CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID));
                builder.setRestoreTab(
                        IntentUtils.safeGetBooleanExtra(
                                intent, CustomTabResumeManager.EXTRA_RESTORE_TAB, false));
                if (IntentUtils.safeHasExtra(
                        intent, CustomTabResumeManager.EXTRA_MAX_RESUMPTION_TABS)) {
                    builder.setMaxResumptionTabs(
                            IntentUtils.safeGetIntExtra(
                                    intent,
                                    CustomTabResumeManager.EXTRA_MAX_RESUMPTION_TABS,
                                    CustomTabResumeManager.DEFAULT_MAX_RESUMPTION_TABS));
                }
                if (IntentUtils.safeHasExtra(
                        intent, CustomTabResumeManager.EXTRA_RESUMPTION_TAB_TTL_MS)) {
                    builder.setResumptionTabTtlMs(
                            IntentUtils.safeGetLongExtra(
                                    intent,
                                    CustomTabResumeManager.EXTRA_RESUMPTION_TAB_TTL_MS,
                                    CustomTabResumeManager.DEFAULT_RESUMPTION_TAB_TTL_MS));
                }
            }

            builder.setInternalExtras(
                    CustomTabsConnection.getInstance().extractInternalExtras(intent));

            mDataHolder = builder.build();
        }

        // Color scheme params for both schemes live in the holder; the ColorProvider is re-derived
        // for the colorScheme in use because it can change on Activity recreation.
        mColorProvider =
                new CustomTabColorProviderImpl(
                        mDataHolder.getColorSchemeParams(colorScheme),
                        context,
                        mDataHolder.mInitialBackgroundColor);

        if (isCloseButtonEnabled()) {
            if (mDataHolder.mCloseButtonIcon == null) {
                mCloseButtonIcon =
                        TintedDrawable.constructTintedDrawable(context, R.drawable.btn_close);
            } else {
                mCloseButtonIcon = new TintedDrawable(context, mDataHolder.mCloseButtonIcon);
            }
        }

        retrieveCustomButtons(context);

        maybeAddTabSwitcherOption(context);

        int oibState = adjustOpenInBrowserOption();
        maybeAddOpenInBrowserOption(context, oibState);
        maybeAddShareOption(context);

        if (dataHolder == null) {
            logCustomTabFeatures(intent, colorScheme);
        }
    }

    static void populateColorSchemeAndTimeoutExtras(
            CustomTabIntentDataHolder.Builder builder, Intent intent) {
        builder.setColorScheme(
                IntentUtils.safeGetIntExtra(
                        intent,
                        CustomTabsIntent.EXTRA_COLOR_SCHEME,
                        CustomTabsIntent.COLOR_SCHEME_SYSTEM));
        if (IntentUtils.safeHasExtra(
                intent, CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_MINUTES)) {
            builder.setTimeoutMinutes(
                    IntentUtils.safeGetIntExtra(
                            intent, CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_MINUTES, 0));
        }
        if (IntentUtils.safeGetParcelableExtra(
                        intent, CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_PENDING_INTENT)
                instanceof PendingIntent pi) {
            builder.setTimeoutPendingIntent(pi);
        }
    }

    /** Returns the toolbar corner radius in px. */
    private static int getToolbarCornerRadiusFromIntent(Context context, Intent intent) {
        int defaultRadius =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.custom_tabs_default_corner_radius);
        int radiusPx =
                IntentUtils.safeGetIntExtra(
                        intent, EXTRA_TOOLBAR_CORNER_RADIUS_IN_PIXEL_LEGACY, -1);
        if (radiusPx >= 0) return radiusPx;

        int radiusDp = IntentUtils.safeGetIntExtra(intent, EXTRA_TOOLBAR_CORNER_RADIUS_DP, -1);
        if (radiusDp >= 0) {
            return Math.round(radiusDp * context.getResources().getDisplayMetrics().density);
        }

        return defaultRadius;
    }

    private static @Nullable PendingIntent getSecondaryToolbarSwipeUpGesture(Intent intent) {
        PendingIntent pendingIntent = CustomTabsIntent.getSecondaryToolbarSwipeUpGesture(intent);
        if (pendingIntent == null) {
            pendingIntent =
                    IntentUtils.safeGetParcelableExtra(
                            intent,
                            CustomTabIntentDataProvider.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION);
        }
        return pendingIntent;
    }

    private static @Nullable String getTranslateLanguage(Intent intent) {
        String translateLanguage = null;
        Locale locale = CustomTabsIntent.getTranslateLocale(intent);
        if (locale != null) translateLanguage = LocaleUtils.toLanguageTag(locale);
        if (TextUtils.isEmpty(translateLanguage)) {
            translateLanguage = IntentUtils.safeGetStringExtra(intent, EXTRA_TRANSLATE_LANGUAGE);
        }
        return translateLanguage;
    }

    private static List<Pair<String, PendingIntent>> extractMenuEntries(Intent intent) {
        List<Bundle> menuItems =
                IntentUtils.getParcelableArrayListExtra(intent, CustomTabsIntent.EXTRA_MENU_ITEMS);
        List<Pair<String, PendingIntent>> entries = new ArrayList<>();
        if (menuItems == null) return entries;
        for (int i = 0; i < Math.min(MAX_CUSTOM_MENU_ITEMS, menuItems.size()); i++) {
            Bundle bundle = menuItems.get(i);
            String title = IntentUtils.safeGetString(bundle, CustomTabsIntent.KEY_MENU_ITEM_TITLE);
            PendingIntent pendingIntent =
                    IntentUtils.safeGetParcelable(bundle, CustomTabsIntent.KEY_PENDING_INTENT);
            if (TextUtils.isEmpty(title) || pendingIntent == null) {
                continue;
            }
            entries.add(new Pair<>(title, pendingIntent));
        }
        return entries;
    }

    /**
     * Triggers the client-defined action when the user clicks a custom menu item.
     *
     * @param activity The {@link Activity} to use for sending the {@link PendingIntent}.
     * @param menuIndex The index that the menu item is shown in the result of {@link
     *     #getMenuTitles()}.
     * @param url The URL to attach as additional data to the {@link PendingIntent}.
     * @param title The title to attach as additional data to the {@link PendingIntent}.
     */
    public void clickMenuItemWithUrlAndTitle(
            Activity activity, int menuIndex, String url, String title) {
        Intent addedIntent = new Intent();
        addedIntent.setData(Uri.parse(url));
        addedIntent.putExtra(Intent.EXTRA_SUBJECT, title);
        try {
            String menuTitle = mDataHolder.mMenuEntries.get(menuIndex).first;
            PendingIntent pendingIntent = mDataHolder.mMenuEntries.get(menuIndex).second;
            ActivityOptions options = ActivityOptions.makeBasic();
            ApiCompatibilityUtils.setActivityOptionsBackgroundActivityStartAllowAlways(options);
            // Media viewers pass in PendingIntents that contain CHOOSER Intents. Setting the data
            // in these cases prevents the Intent from firing correctly.
            pendingIntent.send(
                    activity,
                    0,
                    isMediaViewer() ? null : addedIntent,
                    mOnFinishedForTesting,
                    null,
                    null,
                    options.toBundle());
            if (shouldEnableEmbeddedMediaExperience()
                    && TextUtils.equals(
                            menuTitle, activity.getString(R.string.download_manager_open_with))) {
                RecordUserAction.record("CustomTabsMenuCustomMenuItem.DownloadsUI.OpenWith");
            }
        } catch (CanceledException e) {
            Log.e(TAG, "Custom tab in Chrome failed to send pending intent.");
        }
    }

    private boolean checkCloseButtonSize(Context context, Bitmap bitmap) {
        int size = context.getResources().getDimensionPixelSize(R.dimen.toolbar_icon_height);
        if (bitmap.getHeight() == size && bitmap.getWidth() == size) return true;
        return false;
    }

    /**
     * Get the verified custom tabs UI type, according to the intent extras, and whether the intent
     * is trusted.
     *
     * <p>If the intent extras include a valid EXTRA_NETWORK, consider that the custom tab is used
     * for captive portal scenarios especially and the UI hides the "Open in Chrome browser" menu
     * item accordingly.
     *
     * @param requestedUiType requested UI type in the intent, unqualified
     * @param hasTargetNetwork whether the intent specifies a target network
     * @param isTrustedIntent whether the custom tab intent is trusted
     * @param isTrustedWebActivity whether the custom tab is a trusted web activity
     * @return verified UI type
     */
    @BrowserServicesIntentDataProvider.CustomTabsUiType
    private static int getCustomTabsUiType(
            int requestedUiType,
            boolean hasTargetNetwork,
            boolean isTrustedIntent,
            boolean isTrustedWebActivity) {
        if (hasTargetNetwork) return CustomTabsUiType.NETWORK_BOUND_TAB;
        if (isTrustedIntent && requestedUiType == CustomTabsUiType.POPUP) {
            return CustomTabsUiType.POPUP;
        }
        if (isTrustedWebActivity) {
            return CustomTabsUiType.TRUSTED_WEB_ACTIVITY;
        }
        if (!isTrustedIntent) {
            if (VersionInfo.isLocalBuild()) Log.w(TAG, FIRST_PARTY_PITFALL_MSG);
            return CustomTabsUiType.DEFAULT;
        }

        return requestedUiType;
    }

    /**
     * Gets custom buttons from {@link #mDataHolder} and updates {@link #mCustomButtonParams},
     * {@link #mBottombarButtons} and {@link #mToolbarButtons}. If a toolbar button's icon no longer
     * fits the toolbar (e.g. after an in-place {@link CustomButtonParams#update} call or a density
     * configuration change), it is demoted to the bottom bar and {@link
     * CustomButtonParams#updateShowOnToolbar(boolean)} is updated to match.
     */
    private void retrieveCustomButtons(Context context) {
        assert mCustomButtonParams == null;
        mCustomButtonParams = new ArrayList<>(mDataHolder.mCustomButtonParams);
        Set<Integer> googleBottomBarSupportedCustomButtonParamIds =
                getGoogleBottomBarSupportedCustomButtonParamIds();
        for (CustomButtonParams params : mCustomButtonParams) {
            if (googleBottomBarSupportedCustomButtonParamIds.contains(params.getId())) {
                mGoogleBottomBarButtons.add(params);
                params.updateShowOnToolbar(false);
            } else if (!params.showOnToolbar() || !params.doesIconFitToolbar(context)) {
                // Keep mIsOnToolbar in sync if the button was demoted due to icon size.
                params.updateShowOnToolbar(false);
                mBottombarButtons.add(params);
            } else if (canAddMoreToolbarItems()) {
                mToolbarButtons.add(params);
            } else {
                Log.w(TAG, "Only %d items are allowed in the toolbar", getMaxCustomToolbarItems());
            }
        }

        for (CustomButtonParams params :
                getAdditionalSupportedGoogleBottomBarCustomButtonParams(context)) {
            params.updateShowOnToolbar(false);
            mCustomButtonParams.add(params);
            mGoogleBottomBarButtons.add(params);
        }
    }

    private boolean canAddMoreToolbarItems() {
        return mToolbarButtons.size() < getMaxCustomToolbarItems();
    }

    /**
     * Determines which buttons should be displayed in the Google Bottom Bar.
     *
     * @return A set of integers representing the customButtonParamIds of the buttons that should be
     *     displayed in the Google Bottom Bar. If the Google Bottom Bar is not enabled, an empty set
     *     is returned.
     */
    private Set<Integer> getGoogleBottomBarSupportedCustomButtonParamIds() {
        if (!isGoogleBottomBarEnabled(this)) {
            return Set.of();
        }
        GoogleBottomBarIntentParams intentParams =
                CustomTabsConnection.getInstance().getGoogleBottomBarIntentParams(this);
        return GoogleBottomBarCoordinator.getSupportedCustomButtonParamIds(intentParams);
    }

    /**
     * Retrieves a list of additional CustomButtonParams that are only supported for the Google
     * Bottom Bar and should never be shown on the CCT toolbar.
     *
     * @param context Current context.
     * @return A list of {@link CustomButtonParams}. If the Google Bottom Bar is not enabled, or no
     *     supported buttons are found, an empty list is returned.
     */
    private List<CustomButtonParams> getAdditionalSupportedGoogleBottomBarCustomButtonParams(
            Context context) {
        List<CustomButtonParams> supportedGoogleBottomBarCustomButtonParams = new ArrayList<>();
        if (!isGoogleBottomBarEnabled(this)) {
            return supportedGoogleBottomBarCustomButtonParams;
        }
        List<Bundle> googleBottomBarButtonBundles =
                CustomTabsConnection.getInstance().getGoogleBottomBarButtons(this);
        List<CustomButtonParams> googleBottomBarButtons =
                CustomButtonParamsImpl.fromBundleList(
                        context, googleBottomBarButtonBundles, /* tinted= */ false);
        for (CustomButtonParams params : googleBottomBarButtons) {
            if (GoogleBottomBarCoordinator.isSupported(params.getId())) {
                supportedGoogleBottomBarCustomButtonParams.add(params);
            } else {
                Log.w(TAG, "Unused GoogleBottomBarButton id: %s", params.getId());
            }
        }
        return supportedGoogleBottomBarCustomButtonParams;
    }

    private static boolean isGoogleBottomBarEnabled(BrowserServicesIntentDataProvider provider) {
        return GoogleBottomBarCoordinator.isFeatureEnabled()
                && CustomTabsConnection.getInstance()
                        .shouldEnableGoogleBottomBarForIntent(provider);
    }

    private int getMaxCustomToolbarItems() {
        return MAX_CUSTOM_TOOLBAR_ITEMS;
    }

    /**
     * Adds a share option to the custom tab according to the {@link
     * CustomTabsIntent#EXTRA_SHARE_STATE} stored in the intent.
     *
     * <p>Shows share options according to the following rules:
     *
     * <ul>
     *   <li>If {@link CustomTabsIntent#SHARE_STATE_ON} or {@link
     *       CustomTabsIntent#SHARE_STATE_DEFAULT}, add to the top toolbar if empty (or only
     *       containing the Tab Switcher button), otherwise add to the overflow menu if it is not
     *       customized.
     *   <li>If {@link CustomTabsIntent#SHARE_STATE_OFF}, add to the overflow menu depending on
     *       {@code mDataHolder.mDefaultShareMenuItem} (from {@link
     *       CustomTabsIntent#EXTRA_DEFAULT_SHARE_MENU_ITEM}).
     * </ul>
     */
    private void maybeAddShareOption(Context context) {
        // Disable CCT share options for automotive. See crbug.com/300292495.
        if (!ShareUtils.enableShareForAutomotive(true)) return;

        int shareState = getShareButtonState();
        if (shareState == CustomTabsIntent.SHARE_STATE_DEFAULT) {
            if (canAddShareAction()) {
                mToolbarButtons.add(
                        CustomButtonParamsImpl.createShareButton(
                                context, getColorProvider().getToolbarColor()));
            } else if (mDataHolder.mMenuEntries.isEmpty()) {
                mShowShareItemInMenu = true;
            }
        } else if (shareState == CustomTabsIntent.SHARE_STATE_ON) {
            if (canAddShareAction()) {
                mToolbarButtons.add(
                        CustomButtonParamsImpl.createShareButton(
                                context, getColorProvider().getToolbarColor()));
            } else {
                mShowShareItemInMenu = true;
            }
        } else {
            mShowShareItemInMenu = mDataHolder.mDefaultShareMenuItem;
        }
    }

    private boolean canAddShareAction() {
        if (!canAddMoreToolbarItems()) return false;

        int shareState = getShareButtonState();
        if (shareState == CustomTabsIntent.SHARE_STATE_OFF) {
            return false;
        } else if (shareState == CustomTabsIntent.SHARE_STATE_ON) {
            return true;
        } else { // shareState == CustomTabsIntent.SHARE_STATE_DEFAULT
            return mToolbarButtons.isEmpty()
                    || (mToolbarButtons.size() == 1
                            && mToolbarButtons.get(0).getType()
                                    == CustomButtonParams.ButtonType.CCT_TAB_SWITCHER_BUTTON);
        }
    }

    private int adjustOpenInBrowserOption() {
        int openInBrowserState = getOpenInBrowserButtonState();

        if (openInBrowserState == CustomTabsButtonState.BUTTON_STATE_ON
                && !ChromeFeatureList.sCctOpenInBrowserButtonIfEnabledByEmbedder.isEnabled()) {
            openInBrowserState = CustomTabsButtonState.BUTTON_STATE_DEFAULT;
        }

        if (openInBrowserState == CustomTabsButtonState.BUTTON_STATE_DEFAULT) {
            if (ChromeFeatureList.sCctOpenInBrowserButtonIfAllowedByEmbedder.isEnabled()
                    && mDataHolder.mOpenInBrowserButtonAllowed) {
                openInBrowserState = CustomTabsButtonState.BUTTON_STATE_ON;
            } else {
                openInBrowserState = CustomTabsButtonState.BUTTON_STATE_OFF;
            }
        }

        return openInBrowserState;
    }

    private void maybeAddTabSwitcherOption(Context context) {
        if (isTabbedCctEnabled() && canAddMoreToolbarItems()) {
            mToolbarButtons.add(CustomButtonParamsImpl.createTabSwitcherButton(context));
        }
    }

    private void maybeAddOpenInBrowserOption(Context context, int oibState) {
        if (canAddOpenInBrowserAction(oibState)) {
            mToolbarButtons.add(
                    CustomButtonParamsImpl.createOpenInBrowserButton(
                            context, getColorProvider().getToolbarColor()));
        }
    }

    private boolean canAddOpenInBrowserAction(int oibState) {
        if (!canAddMoreToolbarItems()) return false;

        if (oibState == CustomTabsButtonState.BUTTON_STATE_ON) {
            return mToolbarButtons.isEmpty()
                    || getShareButtonState() != CustomTabsIntent.SHARE_STATE_ON;
        }
        return false;
    }

    /**
     * Returns {@code true} if open-in-browser (action button/menu item) should not be presented on
     * the UI surface.
     *
     * @param type {@link CustomTabsUiType} value.
     * @param incognito Whether the {@link CustomTabProfileType} is incognito.
     */
    public static boolean isOpenInBrowserDisallowed(int type, boolean incognito) {
        return !isOpenInBrowserAllowedForType(type)
                || incognito
                || !FirstRunStatus.getFirstRunFlowComplete();
    }

    private static boolean isOpenInBrowserAllowedForType(int type) {
        switch (type) {
            case CustomTabsUiType.MEDIA_VIEWER:
            case CustomTabsUiType.OFFLINE_PAGE:
            case CustomTabsUiType.AUTH_TAB:
            case CustomTabsUiType.NETWORK_BOUND_TAB:
            case CustomTabsUiType.TRUSTED_WEB_ACTIVITY:
            case CustomTabsUiType.POPUP:
                return false;
            case CustomTabsUiType.MINIMAL_UI_WEBAPP:
            case CustomTabsUiType.DEFAULT:
            default:
                return true;
        }
    }

    private static @Nullable String resolveUrlToLoad(
            Intent intent, @CustomTabsUiType int uiType, @Nullable String mediaViewerUrl) {
        String url = IntentHandler.getUrlFromIntent(intent);

        // Intents fired for media viewers have an additional file:// URI passed along so that the
        // tab can display the actual filename to the user when it is loaded.
        if (uiType == CustomTabsUiType.MEDIA_VIEWER && !TextUtils.isEmpty(mediaViewerUrl)) {
            Uri mediaViewerUri = Uri.parse(mediaViewerUrl);
            if (UrlConstants.FILE_SCHEME.equals(mediaViewerUri.getScheme())) {
                url = mediaViewerUrl;
            }
        }
        return url;
    }

    private @Nullable TrustedWebActivityDisplayMode resolveTwaDisplayMode() {
        Bundle bundle =
                IntentUtils.safeGetBundleExtra(
                        mIntent, TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_MODE);
        if (bundle == null) {
            return null;
        }
        try {
            return TrustedWebActivityDisplayMode.fromBundle(bundle);
        } catch (Throwable e) {
            return null;
        }
    }

    private List<TrustedWebActivityDisplayMode> resolveTwaDisplayOverrideMode() {
        // display-override, if present and containing a supported mode, takes precedence over
        // display-mode.
        List<Bundle> displayOverrideBundle =
                IntentUtils.getParcelableArrayListExtra(
                        mIntent, TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_OVERRIDE);
        List<TrustedWebActivityDisplayMode> displayOverride = new ArrayList<>();
        if (displayOverrideBundle != null) {
            for (Bundle b : displayOverrideBundle) {
                try {
                    displayOverride.add(TrustedWebActivityDisplayMode.fromBundle(b));
                } catch (Throwable e) {
                    // If the given value isn't a valid display mode, skip it.
                }
            }
        }
        return displayOverride;
    }

    /**
     * Returns the {@link ScreenOrientationLockType} which matches {@link ScreenOrientation}.
     *
     * @param orientation {@link ScreenOrientation}
     * @return The matching ScreenOrientationLockType. {@link ScreenOrientationLockType#DEFAULT} if
     *     there is no match.
     */
    private static int convertOrientationType(@ScreenOrientation.LockType int orientation) {
        switch (orientation) {
            case ScreenOrientation.DEFAULT:
                return ScreenOrientationLockType.DEFAULT;
            case ScreenOrientation.PORTRAIT_PRIMARY:
                return ScreenOrientationLockType.PORTRAIT_PRIMARY;
            case ScreenOrientation.PORTRAIT_SECONDARY:
                return ScreenOrientationLockType.PORTRAIT_SECONDARY;
            case ScreenOrientation.LANDSCAPE_PRIMARY:
                return ScreenOrientationLockType.LANDSCAPE_PRIMARY;
            case ScreenOrientation.LANDSCAPE_SECONDARY:
                return ScreenOrientationLockType.LANDSCAPE_SECONDARY;
            case ScreenOrientation.ANY:
                return ScreenOrientationLockType.ANY;
            case ScreenOrientation.LANDSCAPE:
                return ScreenOrientationLockType.LANDSCAPE;
            case ScreenOrientation.PORTRAIT:
                return ScreenOrientationLockType.PORTRAIT;
            case ScreenOrientation.NATURAL:
                return ScreenOrientationLockType.NATURAL;
            default:
                Log.w(
                        TAG,
                        "The provided orientaton is not supported, orientation = %d",
                        orientation);
                return ScreenOrientationLockType.DEFAULT;
        }
    }

    /**
     * Logs the usage of intents of all CCT features to a large enum histogram in order to track
     * usage by apps.
     *
     * @param intent The intent used to launch the CCT.
     * @param colorScheme The requested color scheme to use with the CCT.
     */
    private void logCustomTabFeatures(Intent intent, int colorScheme) {
        CustomTabsFeatureUsage featureUsage = new CustomTabsFeatureUsage();

        // Ordering: Log all the features ordered by CustomTabsFeature enum, when they apply.
        if (mDataHolder.mAnimationBundle != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_EXIT_ANIMATION_BUNDLE);
        }
        if (IntentUtils.safeHasExtra(intent, CustomTabsIntent.EXTRA_TINT_ACTION_BUTTON)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TINT_ACTION_BUTTON);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_INITIAL_BACKGROUND_COLOR)) {
            featureUsage.log(CustomTabsFeature.EXTRA_INITIAL_BACKGROUND_COLOR);
        }
        if (mDataHolder.mInteractWithBackground) {
            featureUsage.log(CustomTabsFeature.EXTRA_ENABLE_BACKGROUND_INTERACTION);
        }
        if (IntentUtils.safeHasExtra(intent, CustomTabsIntent.EXTRA_CLOSE_BUTTON_ICON)) {
            featureUsage.log(CustomTabsFeature.EXTRA_CLOSE_BUTTON_ICON);
        }
        if (getCloseButtonPosition() != CLOSE_BUTTON_POSITION_DEFAULT) {
            featureUsage.log(CustomTabsFeature.EXTRA_CLOSE_BUTTON_POSITION);
        }
        if (colorScheme == CustomTabsIntent.COLOR_SCHEME_DARK) {
            featureUsage.log(CustomTabsFeature.CTF_DARK);
        }
        if (colorScheme == CustomTabsIntent.COLOR_SCHEME_LIGHT) {
            featureUsage.log(CustomTabsFeature.CTF_LIGHT);
        }
        if (IntentUtils.safeHasExtra(intent, CustomTabsIntent.EXTRA_COLOR_SCHEME)) {
            featureUsage.log(CustomTabsFeature.EXTRA_COLOR_SCHEME);
        }
        if (colorScheme == CustomTabsIntent.COLOR_SCHEME_SYSTEM) {
            featureUsage.log(CustomTabsFeature.CTF_SYSTEM);
        }
        if (!CustomTabsIntent.isDownloadButtonEnabled(intent)) {
            featureUsage.log(CustomTabsFeature.EXTRA_DISABLE_DOWNLOAD_BUTTON);
        }
        if (mDataHolder.mDisableStar) {
            featureUsage.log(CustomTabsFeature.EXTRA_DISABLE_STAR_BUTTON);
        }
        if (mDataHolder.mGsaExperimentIds != null) {
            featureUsage.log(CustomTabsFeature.EXPERIMENT_IDS);
        }
        if (IntentUtils.safeHasExtra(
                        intent,
                        CustomTabIntentDataProvider.EXTRA_INITIAL_ACTIVITY_HEIGHT_IN_PIXEL_LEGACY)
                || IntentUtils.safeHasExtra(intent, EXTRA_INITIAL_ACTIVITY_HEIGHT_PX)) {
            featureUsage.log(CustomTabsFeature.EXTRA_INITIAL_ACTIVITY_HEIGHT_PX);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_INITIAL_ACTIVITY_WIDTH_PX)) {
            featureUsage.log(CustomTabsFeature.EXTRA_INITIAL_ACTIVITY_WIDTH_PX);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP)) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_SIDE_SHEET_BREAKPOINT_DP);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_SIDE_SHEET_DECORATION_TYPE);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION)) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_SIDE_SHEET_ROUNDED_CORNERS_POSITION);
        }
        if (mDataHolder.mEnableEmbeddedMediaExperience) {
            featureUsage.log(CustomTabsFeature.EXTRA_ENABLE_EMBEDDED_MEDIA_EXPERIENCE);
        }
        if (mDataHolder.mIsFromMediaLauncherActivity) {
            featureUsage.log(CustomTabsFeature.EXTRA_BROWSER_LAUNCH_SOURCE);
        }
        if (mDataHolder.mMediaViewerUrl != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_MEDIA_VIEWER_URL);
        }
        if (!mDataHolder.mMenuEntries.isEmpty()) {
            featureUsage.log(CustomTabsFeature.EXTRA_MENU_ITEMS);
        }
        if (IntentUtils.safeHasExtra(intent, IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_CALLING_ACTIVITY_PACKAGE);
        }
        if (getClientPackageName() != null) featureUsage.log(CustomTabsFeature.CTF_PACKAGE_NAME);
        if (IntentUtils.safeHasExtra(intent, EXTRA_TOOLBAR_CORNER_RADIUS_IN_PIXEL_LEGACY)
                || IntentUtils.safeHasExtra(intent, EXTRA_TOOLBAR_CORNER_RADIUS_DP)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TOOLBAR_CORNER_RADIUS_DP);
        }
        if (isPartialHeightCustomTab()) {
            featureUsage.log(CustomTabsFeature.CTF_PARTIAL);
        }
        if (isPartialWidthCustomTab()) {
            featureUsage.log(CustomTabsFeature.CTF_PARTIAL_SIDE_SHEET);
        }
        if (mDataHolder.mRemoteViewsPendingIntent != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_REMOTEVIEWS_PENDINGINTENT);
        }
        if (mDataHolder.mClickableViewIds != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_REMOTEVIEWS_VIEW_IDS);
        }
        if (mDataHolder.mRemoteViews != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_REMOTEVIEWS);
        }
        if (!mDataHolder.mIsPartialCustomTabFixedHeight) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_HEIGHT_RESIZE_BEHAVIOR);
        }
        if (mDataHolder.mDefaultOrientation != ScreenOrientation.DEFAULT) {
            featureUsage.log(CustomTabsFeature.EXTRA_SCREEN_ORIENTATION);
        }
        if (mDataHolder.mIsOpenedByChrome) featureUsage.log(CustomTabsFeature.CTF_SENT_BY_CHROME);
        if (mDataHolder.mKeepAliveServiceIntent != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_KEEP_ALIVE);
        }
        if (mShowShareItemInMenu) {
            featureUsage.log(CustomTabsFeature.EXTRA_DEFAULT_SHARE_MENU_ITEM);
        }
        if (IntentUtils.safeHasExtra(intent, CustomTabsIntent.EXTRA_SHARE_STATE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_SHARE_STATE);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_TITLE_VISIBILITY_STATE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TITLE_VISIBILITY_STATE);
        }
        if (IntentUtils.safeHasExtra(intent, CustomTabsIntent.EXTRA_TOOLBAR_ITEMS)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TOOLBAR_ITEMS);
        }
        if (mDataHolder.mTranslateLanguage != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_TRANSLATE_LANGUAGE);
        }
        if (mDataHolder.mAutoTranslateLanguage != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_AUTO_TRANSLATE_LANGUAGE);
        }
        if (IntentUtils.safeHasExtra(intent, TrustedWebActivityIntentBuilder.EXTRA_DISPLAY_MODE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_DISPLAY_MODE);
        }
        if (mDataHolder.mActivityType == ActivityType.TRUSTED_WEB_ACTIVITY) {
            featureUsage.log(CustomTabsFeature.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY);
        }
        if (mDataHolder.mTwaAdditionalOrigins != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_ADDITIONAL_TRUSTED_ORIGINS);
        }
        if (mDataHolder.mEnableUrlBarHiding) {
            featureUsage.log(CustomTabsFeature.EXTRA_ENABLE_URLBAR_HIDING);
        }
        if (showSideSheetMaximizeButton()) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_SIDE_SHEET_ENABLE_MAXIMIZATION);
        }
        if (mDataHolder.mSecondaryToolbarSwipeUpPendingIntent != null) {
            featureUsage.log(CustomTabsFeature.EXTRA_SECONDARY_TOOLBAR_SWIPE_UP_ACTION);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_ACTIVITY_SIDE_SHEET_POSITION)) {
            featureUsage.log(CustomTabsFeature.EXTRA_ACTIVITY_SIDE_SHEET_POSITION);
        }
        if (mDataHolder.mCustomTabMode == CustomTabProfileType.EPHEMERAL) {
            featureUsage.log(CustomTabsFeature.EXTRA_ENABLE_EPHEMERAL_BROWSING);
        }
        if (CustomTabsConnection.getInstance().shouldEnableGoogleBottomBarForIntent(this)) {
            featureUsage.log(CustomTabsFeature.EXTRA_ENABLE_GOOGLE_BOTTOM_BAR);
        }
        if (CustomTabsConnection.getInstance().hasExtraGoogleBottomBarButtons(this)) {
            featureUsage.log(CustomTabsFeature.EXTRA_GOOGLE_BOTTOM_BAR_BUTTONS);
        }
        if (mDataHolder.mNetwork != null) featureUsage.log(CustomTabsFeature.EXTRA_NETWORK);
        if (IntentUtils.safeHasExtra(intent, EXTRA_OPEN_IN_BROWSER_STATE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_OPEN_IN_BROWSER_STATE);
        }
        if (IntentUtils.safeHasExtra(
                intent, TrustedWebActivityIntentBuilder.EXTRA_LAUNCH_HANDLER_CLIENT_MODE)) {
            featureUsage.log(CustomTabsFeature.EXTRA_LAUNCH_HANDLER);
        }
        if (IntentUtils.safeHasExtra(
                intent, TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA)) {
            featureUsage.log(CustomTabsFeature.EXTRA_FILE_HANDLERS);
        }
        if (IntentUtils.safeHasExtra(intent, EXTRA_CUSTOM_CONTENT_ACTIONS)) {
            featureUsage.log(CustomTabsFeature.EXTRA_CUSTOM_CONTENT_ACTIONS);
        }
        if (IntentUtils.safeHasExtra(
                intent, CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_MINUTES)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TIMEOUT_MINUTES);
        }
        if (IntentUtils.safeHasExtra(
                intent, CustomTabActivityTimeoutHandler.EXTRA_TIMEOUT_PENDING_INTENT)) {
            featureUsage.log(CustomTabsFeature.EXTRA_TIMEOUT_PENDING_INTENT);
        }
    }

    @Override
    public int getDefaultOrientation() {
        return mDataHolder.mDefaultOrientation;
    }

    @Override
    public @ActivityType int getActivityType() {
        return mDataHolder.mActivityType;
    }

    @Override
    public Intent getIntent() {
        return mIntent;
    }

    @Override
    public @Nullable SessionHolder getSession() {
        return mDataHolder.mSessionHolder;
    }

    @Override
    public @Nullable Intent getKeepAliveServiceIntent() {
        return mDataHolder.mKeepAliveServiceIntent;
    }

    @Override
    public boolean isPartialHeightCustomTab() {
        if (DeviceInfo.isAutomotive()) return false;
        return getInitialActivityHeight() > 0;
    }

    @Override
    public boolean isPartialWidthCustomTab() {
        if (DeviceInfo.isAutomotive()) return false;
        return getInitialActivityWidth() > 0;
    }

    @Override
    public boolean isPartialCustomTab() {
        return isPartialHeightCustomTab() || isPartialWidthCustomTab();
    }

    @Override
    public boolean shouldAnimateOnFinish() {
        return getInsecureClientPackageNameForOnFinishAnimation() != null;
    }

    /** Returns client package name for finishing animation. */
    public @Nullable String getInsecureClientPackageNameForOnFinishAnimation() {
        // The package name may come from the insecure info contained in the animation
        // bundle which won't do any harm in the operation.
        if (mDataHolder.mAnimationBundle == null) return null;
        return mDataHolder.mAnimationBundle.getString(BUNDLE_PACKAGE_NAME);
    }

    @Override
    public @Nullable String getClientPackageName() {
        return mDataHolder.mClientPackageName;
    }

    @Override
    public @Nullable String getClientPackageNameIdentitySharing() {
        if (isOffTheRecord()) return null;
        return mDataHolder.mClientPackageNameIdentitySharing;
    }

    @Override
    public int getAnimationEnterRes() {
        return shouldAnimateOnFinish()
                ? assumeNonNull(mDataHolder.mAnimationBundle)
                        .getInt(BUNDLE_ENTER_ANIMATION_RESOURCE)
                : 0;
    }

    @Override
    public int getAnimationExitRes() {
        return shouldAnimateOnFinish() && !isPartialCustomTab()
                ? assumeNonNull(mDataHolder.mAnimationBundle).getInt(BUNDLE_EXIT_ANIMATION_RESOURCE)
                : 0;
    }

    @Override
    public boolean isTrustedIntent() {
        return mDataHolder.mIsTrustedIntent;
    }

    @Override
    public @Nullable String getUrlToLoad() {
        return mDataHolder.mUrlToLoad;
    }

    @Override
    public boolean shouldEnableUrlBarHiding() {
        return mDataHolder.mEnableUrlBarHiding;
    }

    @Override
    public boolean contentScrollMayResizeTab() {
        return mDataHolder.mContentScrollMayResizeTab;
    }

    @Override
    public ColorProvider getColorProvider() {
        return mColorProvider;
    }

    @Override
    public @Nullable Drawable getCloseButtonDrawable() {
        return mCloseButtonIcon;
    }

    @Override
    public @TitleVisibility int getTitleVisibilityState() {
        return mDataHolder.mTitleVisibilityState;
    }

    @Override
    public boolean shouldShowShareMenuItem() {
        return mShowShareItemInMenu;
    }

    @Override
    public List<CustomButtonParams> getCustomButtonsOnToolbar() {
        return mToolbarButtons;
    }

    @Override
    public List<CustomButtonParams> getCustomButtonsOnBottombar() {
        return mBottombarButtons;
    }

    @Override
    public List<CustomButtonParams> getCustomButtonsOnGoogleBottomBar() {
        return isOffTheRecord() ? Collections.emptyList() : mGoogleBottomBarButtons;
    }

    @Override
    public @Nullable RemoteViews getBottomBarRemoteViews() {
        return mDataHolder.mRemoteViews;
    }

    @Override
    public int @Nullable [] getClickableViewIDs() {
        if (mDataHolder.mClickableViewIds == null) return null;
        return mDataHolder.mClickableViewIds.clone();
    }

    @Override
    public @Nullable PendingIntent getRemoteViewsPendingIntent() {
        return mDataHolder.mRemoteViewsPendingIntent;
    }

    @Override
    public @Nullable PendingIntent getSecondaryToolbarSwipeUpPendingIntent() {
        return mDataHolder.mSecondaryToolbarSwipeUpPendingIntent;
    }

    @Override
    public List<CustomButtonParams> getAllCustomButtons() {
        return mCustomButtonParams;
    }

    @Override
    public List<String> getMenuTitles() {
        ArrayList<String> list = new ArrayList<>();
        for (Pair<String, PendingIntent> pair : mDataHolder.mMenuEntries) {
            list.add(pair.first);
        }
        return list;
    }

    /**
     * Set the callback object for {@link PendingIntent}s that are sent in this class. For testing
     * purpose only.
     */
    void setPendingIntentOnFinishedForTesting(PendingIntent.OnFinished onFinished) {
        mOnFinishedForTesting = onFinished;
        ResettersForTesting.register(() -> mOnFinishedForTesting = null);
    }

    @Override
    public boolean isOpenedByChrome() {
        return mDataHolder.mIsOpenedByChrome;
    }

    @Override
    @BrowserServicesIntentDataProvider.CustomTabsUiType
    public int getUiType() {
        return mDataHolder.mUiType;
    }

    /**
     * @return See {@link #EXTRA_MEDIA_VIEWER_URL}.
     */
    @Override
    public @Nullable String getMediaViewerUrl() {
        return mDataHolder.mMediaViewerUrl;
    }

    @Override
    public boolean shouldEnableEmbeddedMediaExperience() {
        return mDataHolder.mEnableEmbeddedMediaExperience;
    }

    @Override
    public boolean isFromMediaLauncherActivity() {
        return mDataHolder.mIsFromMediaLauncherActivity;
    }

    @Override
    public boolean shouldShowStarButton() {
        return !mDataHolder.mDisableStar;
    }

    @Override
    public boolean shouldShowDownloadButton() {
        return !mDataHolder.mDisableDownload;
    }

    @Override
    public @Nullable TrustedWebActivityDisplayMode getProvidedTwaDisplayMode() {
        return mDataHolder.mTwaDisplayMode;
    }

    public List<TrustedWebActivityDisplayMode> getProvidedTwaDisplayOverrideMode() {
        return mDataHolder.mTwaDisplayOverrideMode;
    }

    @Override
    public @Nullable List<String> getTrustedWebActivityAdditionalOrigins() {
        return mDataHolder.mTwaAdditionalOrigins;
    }

    @Override
    public @Nullable Set<Origin> getAllTrustedWebActivityOrigins() {
        if (mAllTrustedWebActivityOrigins != null) {
            return mAllTrustedWebActivityOrigins;
        }

        mAllTrustedWebActivityOrigins = new HashSet<>();
        String url = getUrlToLoad();
        Origin initialOrigin = Origin.create(url == null ? "" : url);
        if (initialOrigin != null) mAllTrustedWebActivityOrigins.add(initialOrigin);
        List<String> twaAdditionalOrigins = getTrustedWebActivityAdditionalOrigins();
        if (twaAdditionalOrigins != null) {
            for (String originAsString : twaAdditionalOrigins) {
                Origin origin = Origin.create(originAsString);
                if (origin == null) continue;

                mAllTrustedWebActivityOrigins.add(origin);
            }
        }

        return mAllTrustedWebActivityOrigins;
    }

    @Override
    public @Nullable String getTranslateLanguage() {
        return shouldAutoTranslate()
                ? mDataHolder.mAutoTranslateLanguage
                : mDataHolder.mTranslateLanguage;
    }

    @Override
    public boolean shouldAutoTranslate() {
        return mDataHolder.mAutoTranslateLanguage != null && isAllowedToAutoTranslate();
    }

    private static boolean isPackageNameInList(
            @Nullable String packageName, String pipeDelimitedList) {
        if (packageName == null || TextUtils.isEmpty(pipeDelimitedList)) return false;
        for (String p : pipeDelimitedList.split("\\|")) {
            if (packageName.equals(p)) return true;
        }
        return false;
    }

    private boolean isAllowedToAutoTranslate() {
        if (!ChromeFeatures.CctAutoTranslate.isEnabled()) {
            return false;
        }
        if (mDataHolder.mIsTrustedIntent
                && ChromeFeatures.CctAutoTranslateAllowAllFirstParties.getValue()) {
            return true;
        }
        return isPackageNameInList(
                getClientPackageName(),
                ChromeFeatures.CctAutoTranslatePackageNamesAllowlist.getValue());
    }

    @Override
    public @Nullable ShareTarget getShareTarget() {
        Bundle bundle =
                IntentUtils.safeGetBundleExtra(
                        getIntent(), TrustedWebActivityIntentBuilder.EXTRA_SHARE_TARGET);
        if (bundle == null) return null;
        try {
            return ShareTarget.fromBundle(bundle);
        } catch (Throwable e) {
            // Catch unparcelling errors.
            return null;
        }
    }

    @Override
    public @Nullable ShareData getShareData() {
        Bundle bundle =
                IntentUtils.safeGetBundleExtra(
                        getIntent(), TrustedWebActivityIntentBuilder.EXTRA_SHARE_DATA);
        if (bundle == null) return null;
        try {
            return ShareData.fromBundle(bundle);
        } catch (Throwable e) {
            // Catch unparcelling errors.
            return null;
        }
    }

    private static @TwaDisclosureUi int getTwaDisclosureUiFromIntent(Intent intent) {
        int version =
                IntentUtils.safeGetIntExtra(
                        intent, EXTRA_TWA_DISCLOSURE_UI, TwaDisclosureUi.DEFAULT);

        if (version != TwaDisclosureUi.V1_INFOBAR
                && version != TwaDisclosureUi.V2_NOTIFICATION_OR_SNACKBAR) {
            return TwaDisclosureUi.DEFAULT;
        }

        return version;
    }

    @TwaDisclosureUi
    @Override
    public int getTwaDisclosureUi() {
        return mDataHolder.mTwaDisclosureUi;
    }

    @ActivitySideSheetDecorationType
    @Override
    public int getActivitySideSheetDecorationType() {
        return mDataHolder.mSideSheetDecorationType;
    }

    @ActivitySideSheetRoundedCornersPosition
    @Override
    public int getActivitySideSheetRoundedCornersPosition() {
        return mDataHolder.mSideSheetRoundedCornersPosition;
    }

    @Override
    public int @Nullable [] getGsaExperimentIds() {
        return mDataHolder.mGsaExperimentIds;
    }

    @Override
    public @Px int getInitialActivityHeight() {
        return getInitialActivityHeight(
                mDataHolder.mIsTrustedIntent,
                mDataHolder.mInitialActivityHeight,
                getClientPackageName());
    }

    @Override
    public @Px int getInitialActivityWidth() {
        return getInitialActivityWidth(
                mDataHolder.mIsTrustedIntent,
                mDataHolder.mInitialActivityWidth,
                getClientPackageName());
    }

    @Override
    public int getActivityBreakPoint() {
        return mDataHolder.mBreakPointDp;
    }

    static boolean isAllowedThirdParty(@Nullable String packageName) {
        if (packageName == null) return false;
        String defaultPolicy =
                ChromeFeatureList.sCctResizableForThirdPartiesDefaultPolicy.getValue();
        if (defaultPolicy.equals(DEFAULT_POLICY_USE_ALLOWLIST)) {
            return isPackageNameInList(
                    packageName,
                    ChromeFeatureList.sCctResizableForThirdPartiesAllowlistEntries.getValue());
        } else if (defaultPolicy.equals(DEFAULT_POLICY_USE_DENYLIST)) {
            return !isPackageNameInList(
                    packageName,
                    ChromeFeatureList.sCctResizableForThirdPartiesDenylistEntries.getValue());
        }
        assert false : "We can't get here since the default policy is use denylist.";
        return false;
    }

    @Override
    public @CloseButtonPosition int getCloseButtonPosition() {
        if (!isCloseButtonEnabled()) return CLOSE_BUTTON_POSITION_DEFAULT;
        return mDataHolder.mCloseButtonPosition;
    }

    @Override
    public boolean shouldSuppressAppMenu() {
        // The media viewer has no default menu items, so if there are also no custom items, we
        // should disable the menu altogether.
        return isMediaViewer() && getMenuTitles().isEmpty();
    }

    @Override
    public int getPartialTabToolbarCornerRadius() {
        return mDataHolder.mPartialTabToolbarCornerRadius;
    }

    @Override
    public boolean isPartialCustomTabFixedHeight() {
        return mDataHolder.mIsPartialCustomTabFixedHeight;
    }

    @Override
    public boolean canInteractWithBackground() {
        return mDataHolder.mInteractWithBackground;
    }

    @Override
    public boolean showSideSheetMaximizeButton() {
        return mDataHolder.mShowSideSheetMaximizeButton;
    }

    @Override
    public int getSideSheetSlideInBehavior() {
        return ACTIVITY_SIDE_SHEET_SLIDE_IN_FROM_SIDE;
    }

    private static @ActivitySideSheetPosition int getActivitySideSheetPositionFromIntent(
            Intent intent) {
        int position = CustomTabsIntent.getActivitySideSheetPosition(intent);
        return position == ACTIVITY_SIDE_SHEET_POSITION_DEFAULT
                ? ACTIVITY_SIDE_SHEET_POSITION_END
                : position;
    }

    @Override
    public int getSideSheetPosition() {
        return mDataHolder.mSideSheetPosition;
    }

    @Override
    public long getTargetNetwork() {
        return mDataHolder.mNetwork != null
                ? mDataHolder.mNetwork.getNetworkHandle()
                : NetId.INVALID;
    }

    @Override
    public boolean isCloseButtonEnabled() {
        return mDataHolder.mIsCloseButtonEnabled;
    }

    @Override
    public @LaunchHandlerClientMode.ClientMode int getLaunchHandlerClientMode() {
        @LaunchHandlerClientMode.ClientMode
        int clientMode =
                IntentUtils.safeGetIntExtra(
                        mIntent,
                        TrustedWebActivityIntentBuilder.EXTRA_LAUNCH_HANDLER_CLIENT_MODE,
                        LaunchHandlerClientMode.AUTO);

        if (Arrays.asList(NAVIGATE_EXISTING, FOCUS_EXISTING, NAVIGATE_NEW).contains(clientMode)) {
            return clientMode;
        } else {
            return LaunchHandlerClientMode.AUTO;
        }
    }

    @Override
    public @Nullable FileHandlingData getFileHandlingData() {
        Bundle bundle =
                IntentUtils.safeGetBundleExtra(
                        getIntent(), TrustedWebActivityIntentBuilder.EXTRA_FILE_HANDLING_DATA);
        if (bundle == null) return null;
        try {
            return FileHandlingData.fromBundle(bundle);
        } catch (Throwable e) {
            // Catch unparcelling errors potentially thrown by AndroidX bundle parsing code
            return null;
        }
    }

    @Override
    public int getResolvedDisplayMode() {
        if (!isTrustedWebActivity()) {
            return DisplayMode.UNDEFINED;
        }

        if (mResolvedDisplayMode != DisplayMode.UNDEFINED) {
            return mResolvedDisplayMode;
        }

        mResolvedDisplayMode = resolveDisplayMode();
        return mResolvedDisplayMode;
    }

    @Override
    public @OpenInBrowserState int getOpenInBrowserButtonState() {
        return mDataHolder.mOpenInBrowserState;
    }

    @Override
    public int getShareButtonState() {
        return mDataHolder.mShareState;
    }

    private static List<CustomContentAction> extractCustomContentActions(Intent intent) {
        try {
            return CustomTabsIntent.getCustomContentActions(intent);
        } catch (Throwable t) {
            return List.of();
        }
    }

    @Override
    public List<CustomContentAction> getCustomContentActions() {
        return mDataHolder.mCustomContentActions;
    }

    @Override
    public boolean isOptionalButtonSupported() {
        return !isTrustedWebActivity()
                && !isOffTheRecord()
                && getUiType() == CustomTabsUiType.DEFAULT;
    }

    private static boolean isDisplayModeSupported(
            @Nullable TrustedWebActivityDisplayMode displayMode, boolean isDisplayOverride) {
        if (displayMode == null) {
            return false;
        }
        if (displayMode instanceof TrustedWebActivityDisplayMode.ImmersiveMode) {
            return true;
        }
        if (displayMode instanceof TrustedWebActivityDisplayMode.BrowserMode) {
            return !isDisplayOverride;
        }
        if (WebAppHeaderUtils.isMinimalUiEnabled()
                && displayMode instanceof TrustedWebActivityDisplayMode.MinimalUiMode) {
            return true;
        }

        if (WebAppHeaderUtils.isWindowControlsOverlayEnabled()
                && displayMode instanceof TrustedWebActivityDisplayMode.WindowControlsOverlayMode) {
            return isDisplayOverride;
        }

        return false;
    }

    private @DisplayMode.EnumType int resolveDisplayMode() {
        TrustedWebActivityDisplayMode displayMode = null;

        List<TrustedWebActivityDisplayMode> displayOverride = getProvidedTwaDisplayOverrideMode();
        for (TrustedWebActivityDisplayMode override : displayOverride) {
            if (isDisplayModeSupported(override, /* isDisplayOverride= */ true)) {
                displayMode = override;
                break;
            }
        }

        if (displayMode == null
                && isDisplayModeSupported(
                        getProvidedTwaDisplayMode(), /* isDisplayOverride= */ false)) {
            displayMode = getProvidedTwaDisplayMode();
        }

        if (displayMode == null) {
            return DisplayMode.STANDALONE;
        }

        if (displayMode instanceof TrustedWebActivityDisplayMode.ImmersiveMode) {
            return DisplayMode.FULLSCREEN;
        }

        // `browser` display mode web apps are not installable by default, because by the spec they
        // should be opened in a new tab or browser window, but in Chrome they can be forcefully
        // installed via app menu. In this case display mode should resolve to the first supported
        // display mode in the "fullscreen -> standalone -> minimal-ui -> browser" fallback chain.
        boolean shouldUseMinimalUi =
                displayMode instanceof TrustedWebActivityDisplayMode.MinimalUiMode
                        || displayMode instanceof TrustedWebActivityDisplayMode.BrowserMode;
        if (WebAppHeaderUtils.isMinimalUiEnabled() && shouldUseMinimalUi) {
            return DisplayMode.MINIMAL_UI;
        }

        if (WebAppHeaderUtils.isWindowControlsOverlayEnabled()
                && displayMode instanceof TrustedWebActivityDisplayMode.WindowControlsOverlayMode) {
            return DisplayMode.WINDOW_CONTROLS_OVERLAY;
        }

        return DisplayMode.STANDALONE;
    }

    @Override
    public long getTwaStartupUptimeMillis() {
        if (!isTrustedWebActivity()) return 0;
        return IntentUtils.safeGetLongExtra(getIntent(), EXTRA_TWA_STARTUP_UPTIME_MS, 0);
    }

    @Override
    public int getAndroidBrowserHelperVersion() {
        return mDataHolder.mAndroidBrowserHelperVersion;
    }

    static @Nullable WindowFeatures extractRequestedWindowFeatures(
            Intent intent, @CustomTabsUiType int uiType) {
        if (uiType != CustomTabsUiType.POPUP) {
            return null;
        }
        final Bundle bundle =
                IntentUtils.safeGetBundleExtra(intent, EXTRA_REQUESTED_WINDOW_FEATURES);
        if (bundle == null) {
            return new WindowFeatures();
        }
        return new WindowFeatures(bundle);
    }

    @Override
    public @Nullable WindowFeatures getRequestedWindowFeatures() {
        if (getUiType() != CustomTabsUiType.POPUP) {
            return null;
        }
        return mDataHolder.mRequestedWindowFeatures != null
                ? mDataHolder.mRequestedWindowFeatures
                : new WindowFeatures();
    }

    @Override
    public void maybeAddAdditionalContentExtrasToOutboundIntent(
            Supplier<@Nullable Tab> tabProvider, Intent outboundIntent, int viewId) {
        CustomTabsConnection.getInstance()
                .maybeAddAdditionalContentExtrasToOutboundIntent(
                        tabProvider, this, outboundIntent, viewId);
    }

    @Override
    public boolean isTabbedCctEnabled() {
        if (isOffTheRecord()
                || getActivityType() != ActivityType.CUSTOM_TAB
                || isAuthTab()
                || isPartialCustomTab()
                || mDataHolder.mDisableAppTabRetention
                || (TextUtils.isEmpty(getClientPackageName())
                        && TextUtils.isEmpty(getClientPackageNameIdentitySharing()))) {
            return false;
        }

        return isTabbedCctFeatureEnabled(
                mDataHolder.mTabbedCctEnabledByEmbedder, mDataHolder.mTabbedCctAllowedByEmbedder);
    }

    private static boolean isTabbedCctFeatureEnabled(
            boolean enabledByEmbedder, boolean allowedByEmbedder) {
        boolean isEnabledForEmbedderExperiment =
                sTabbedCctIfEnabledByEmbedder.isEnabled() && enabledByEmbedder;
        boolean isEnabledForChromeExperiment =
                sTabbedCctIfAllowedByEmbedder.isEnabled() && allowedByEmbedder;
        return isEnabledForEmbedderExperiment || isEnabledForChromeExperiment;
    }

    /**
     * Returns whether {@code intent} will launch Tabbed CCT directly into the tab switcher, using
     * the same feature and eligibility checks as {@link #shouldOpenTabSwitcherOnLaunch()}.
     */
    static boolean shouldOpenTabSwitcherOnLaunch(Intent intent, @Nullable SessionHolder session) {
        if (!IntentUtils.safeGetBooleanExtra(intent, EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, false)) {
            return false;
        }
        if (!isTabbedCctFeatureEnabled(
                IntentUtils.safeGetBooleanExtra(
                        intent, EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, false),
                IntentUtils.safeGetBooleanExtra(
                        intent, EXTRA_TABBED_CCT_ALLOWED_BY_EMBEDDER, false))) {
            return false;
        }
        if (IntentHandler.willLaunchIncognitoCustomTab(intent)
                || AuthTabIntentDataProvider.isAuthTabIntent(intent)
                || (session != null
                        && IntentUtils.safeGetBooleanExtra(
                                intent,
                                TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY,
                                false))
                || IntentUtils.safeGetBooleanExtra(
                        intent, EXTRA_DISABLE_APP_TAB_RETENTION, false)) {
            return false;
        }

        String packageName = getClientPackageNameFromSessionOrCallingActivity(intent, session);
        String identitySharingPackage =
                IntentUtils.safeGetStringExtra(intent, IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE);
        if (TextUtils.isEmpty(packageName) && TextUtils.isEmpty(identitySharingPackage)) {
            return false;
        }

        if (!DeviceInfo.isAutomotive()) {
            int rawHeight = getInitialActivityHeightFromIntent(intent);
            int rawWidth = getInitialActivityWidthFromIntent(intent);
            if (rawHeight > 0 || rawWidth > 0) {
                boolean isTrustedIntent = isTrustedCustomTab(intent, session);
                if (getInitialActivityHeight(isTrustedIntent, rawHeight, packageName) > 0
                        || getInitialActivityWidth(isTrustedIntent, rawWidth, packageName) > 0) {
                    return false;
                }
            }
        }

        return true;
    }

    @Override
    public @Nullable String getTabbedCctAccountId() {
        return mDataHolder.mTabbedCctAccountId;
    }

    @Override
    public boolean shouldOpenTabSwitcherOnLaunch() {
        return isTabbedCctEnabled() && mDataHolder.mTabbedCctOpenTabSwitcher;
    }

    @Override
    public @IncognitoCctCallerId int getFeatureIdForMetricsCollection() {
        if (mDataHolder.mCustomTabMode == CustomTabProfileType.EPHEMERAL) {
            return IncognitoCctCallerId.EPHEMERAL_TAB;
        }
        return super.getFeatureIdForMetricsCollection();
    }

    @Override
    public @CustomTabProfileType int getCustomTabMode() {
        return mDataHolder.mCustomTabMode;
    }

    @Override
    public CustomTabIntentDataHolder getCustomTabIntentDataHolder() {
        return mDataHolder;
    }

    @Override
    public @Nullable Integer getTimeoutMinutes() {
        return mDataHolder.mTimeoutMinutes;
    }

    @Override
    public @Nullable PendingIntent getTimeoutPendingIntent() {
        return mDataHolder.mTimeoutPendingIntent;
    }

    @Override
    public @Nullable String getEmbedderTabId() {
        return mDataHolder.mEmbedderTabId;
    }

    @Override
    public boolean isRestoreTabRequested() {
        return mDataHolder.mRestoreTab;
    }

    @Override
    public void clearResumptionExtras() {
        mDataHolder.clearResumptionExtras();
    }

    @Override
    public @Nullable Integer getMaxResumptionTabs() {
        return mDataHolder.mMaxResumptionTabs;
    }

    @Override
    public @Nullable Long getResumptionTabTtlMs() {
        return mDataHolder.mResumptionTabTtlMs;
    }

    @Override
    public @Nullable Integer getFedCmId() {
        return mDataHolder.mFedCmId;
    }

    @Override
    public @Nullable Bundle getInternalExtras() {
        return mDataHolder.mInternalExtras;
    }
}
