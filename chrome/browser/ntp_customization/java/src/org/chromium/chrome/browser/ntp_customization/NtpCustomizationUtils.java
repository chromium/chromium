// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.CHROME_COLORS;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.FEED;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.MAIN;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.MVT;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.NTP_CARDS;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.SINGLE_THEME_COLLECTION;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME_COLLECTIONS;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator.BottomSheetType.THEME_TIP;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_APPLY_THEME_TIMESTAMP_MS;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR;
import static org.chromium.chrome.browser.url_constants.UrlOverrideUtils.isWebUiNtpOverrideEnabled;
import static org.chromium.components.browser_ui.styles.SemanticColorUtils.getDefaultIconColor;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Point;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.provider.Browser;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageButton;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.core.content.ContextCompat;
import androidx.core.view.ViewCompat;
import androidx.core.widget.ImageViewCompat;

import com.google.android.material.color.DynamicColors;
import com.google.android.material.color.DynamicColorsOptions;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;
import org.json.JSONException;
import org.json.JSONObject;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.BackgroundOnlyAsyncTask;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.composeplate.ComposeplateUtils;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.ntp.NewTabPageUtils;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils;
import org.chromium.chrome.browser.ntp_customization.theme.daily_refresh.NtpThemeDailyRefreshManager;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo.CustomBackgroundInfoVersion;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.CropImageUtils;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataImageBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUtils;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.util.HashUtil;
import org.chromium.components.browser_ui.util.GlobalDiscardableReferencePool;
import org.chromium.components.browser_ui.widget.displaystyle.HorizontalDisplayStyle;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.nio.file.Paths;
import java.util.Objects;
import java.util.concurrent.Executor;

/** Utility class of the NTP customization. */
@NullMarked
@JNINamespace("ntp_customization")
public class NtpCustomizationUtils {
    private static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "ntp_theme_android_images",
                    """
                    semantics {
                        sender: "New Tab page themes"
                        description:
                            "Downloads previews and background images from theme collections "
                            "for the Android New Tab page."
                        trigger:
                            "A theme collection is displayed, a background is selected or "
                            "refreshed, or a theme is restored through synchronization or "
                            "cross-device setup."
                        data:
                            "The selected or previewed background image URL, including any "
                            "path and query parameters."
                        destination: GOOGLE_OWNED_SERVICE
                        static_content: true
                        user_data { type: NONE }
                        internal { contacts { owners: "chrome/browser/ntp_customization/OWNERS" } }
                        last_reviewed: "2026-11-17"
                    }
                    policy {
                        cookies_allowed: NO
                        setting:
                            "Users can select the default New Tab page background. Browsing "
                            "theme collections still downloads previews. The "
                            "custom-background policy takes effect after restarting Chrome on "
                            "Android."
                        chrome_policy { NTPCustomBackgroundEnabled { NTPCustomBackgroundEnabled: false } }
                    }
                    """);

    // LINT.IfChange(NtpBackgroundType)
    @IntDef({
        NtpBackgroundType.DEFAULT,
        NtpBackgroundType.IMAGE_FROM_DISK,
        NtpBackgroundType.CHROME_COLOR,
        NtpBackgroundType.THEME_COLLECTION,
        NtpBackgroundType.COLOR_FROM_HEX
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface NtpBackgroundType {
        int DEFAULT = 0;
        int IMAGE_FROM_DISK = 1;
        int CHROME_COLOR = 2;
        int THEME_COLLECTION = 3;
        int COLOR_FROM_HEX = 4;
        int NUM_ENTRIES = 5;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NtpBackgroundType,
    // //chrome/browser/themes/theme_service_android_unittest.cc:NtpBackgroundType)

    /** An interface to get the current NTP's theme color. */
    interface PrimaryColorProvider {
        // Returns the current primary theme color if exists.
        @Nullable
        @ColorInt
        Integer getPrimaryColor();
    }

    /** Callback interface for when an image is loaded from a URI. */
    public interface OnImageLoadedCallback {
        /**
         * Called when the image is loaded.
         *
         * @param bitmap The loaded bitmap, or null if loading failed.
         * @param fileIdHash The hash of the image file metadata.
         */
        void onImageLoaded(@Nullable Bitmap bitmap, @Nullable String fileIdHash);
    }

    private static class ImageLoadResult {
        public final byte @Nullable [] data;
        public final @Nullable String fileIdHash;

        ImageLoadResult(byte @Nullable [] data, @Nullable String fileIdHash) {
            this.data = data;
            this.fileIdHash = fileIdHash;
        }
    }

    // Maximum allowed byte size for user-uploaded custom background images (25 MiB) to prevent
    // memory exhaustion.
    private static final int MAX_IMAGE_BYTES = 25 * 1024 * 1024;
    // Initial in-memory buffer capacity when reading background image stream (1 MiB).
    private static final int INITIAL_BUFFER_CAPACITY_BYTES = 1024 * 1024;
    // Chunk size used to read the background image stream (8 KiB).
    private static final int READ_BUFFER_SIZE_BYTES = 8192;

    public static final String NTP_UPLOAD_IMAGES_DIR = "upload_images";
    public static final String NTP_THEME_COLLECTION_IMAGES_DIR = "theme_collection_images";

    @VisibleForTesting static final String NTP_BACKGROUND_IMAGE_FILE = "ntp_background_image";

    @VisibleForTesting
    static final String NTP_BACKGROUND_IMAGE_FILE_FOR_DAILY_REFRESH =
            "ntp_background_image_for_daily_refresh";

    // Theme collection wallpapers are photos without transparency. JPEG at quality 90 cuts file
    // size from ~8-10 MB (PNG) to ~0.5-1.5 MB without noticeable quality loss. User-uploaded images
    // still use PNG to preserve transparency.
    private static final int THEME_COLLECTION_IMAGE_JPEG_QUALITY = 90;
    private static final int IMAGE_SIZE_FOR_EXTRACTING_COLOR = 100;
    private static final String TAG = "NtpCustomization";
    private static final String DELIMITER = "|";
    private static final int LEGACY_CUSTOM_BACKGROUND_INFO_NUM_FIELDS = 4;
    private static @Nullable ImageFetcher sImageFetcherForTesting;
    private static @Nullable ImageFetcher sNetworkImageFetcherForTesting;

    /**
     * Every list in NTP customization bottom sheets should use this function to get the background
     * for its list items.
     *
     * @param size The number of the list items to be displayed in a container view.
     * @param index The index of the currently iterated list item.
     * @return The background of the list item view at the given index.
     */
    public static int getBackground(int size, int index) {
        if (size == 1) {
            return R.drawable.ntp_customization_bottom_sheet_list_item_background_single;
        }

        if (index == 0) {
            return R.drawable.ntp_customization_bottom_sheet_list_item_background_top;
        }

        if (index == size - 1) {
            return R.drawable.ntp_customization_bottom_sheet_list_item_background_bottom;
        }

        return R.drawable.ntp_customization_bottom_sheet_list_item_background_middle;
    }

    /**
     * Returns the resource ID of the content description for the bottom sheet. The main bottom
     * sheet's content description requires special handling beyond this function.
     */
    public static int getSheetContentDescription(
            @Nullable @NtpCustomizationCoordinator.BottomSheetType Integer type) {
        if (type == null) {
            return R.string.ntp_customization_main_bottom_sheet;
        }

        switch (type) {
            case MAIN:
                return R.string.ntp_customization_main_bottom_sheet;
            case MVT:
                return R.string.ntp_customization_mvt_bottom_sheet;
            case NTP_CARDS:
                return R.string.ntp_customization_ntp_cards_bottom_sheet;
            case FEED:
                return R.string.ntp_customization_feed_bottom_sheet;
            case THEME, THEME_TIP:
                return R.string.ntp_customization_theme_bottom_sheet;
            case THEME_COLLECTIONS:
            case SINGLE_THEME_COLLECTION:
                return R.string.ntp_customization_theme_collections_bottom_sheet;
            case CHROME_COLORS:
                return R.string.ntp_customization_chrome_colors_bottom_sheet;
            default:
                assert false : "Bottom sheet type not supported!";
                return -1;
        }
    }

    /**
     * Returns the resource ID for the accessibility string announced when the bottom sheet is fully
     * expanded.
     */
    public static int getSheetFullHeightAccessibilityStringId(
            @Nullable @NtpCustomizationCoordinator.BottomSheetType Integer type) {
        if (type == null) {
            return R.string.ntp_customization_main_bottom_sheet_opened_full;
        }

        switch (type) {
            case MAIN:
                return R.string.ntp_customization_main_bottom_sheet_opened_full;
            case MVT:
                return R.string.ntp_customization_mvt_bottom_sheet_opened_full;
            case NTP_CARDS:
                return R.string.ntp_customization_ntp_cards_bottom_sheet_opened_full;
            case FEED:
                return R.string.ntp_customization_feed_bottom_sheet_opened_full;
            case THEME:
                return R.string.ntp_customization_theme_bottom_sheet_opened_full;
            case THEME_TIP:
                return R.string.ntp_customization_theme_tip_bottom_sheet_opened_full;
            case THEME_COLLECTIONS:
            case SINGLE_THEME_COLLECTION:
                return R.string.ntp_customization_theme_collections_bottom_sheet_opened_full;
            case CHROME_COLORS:
                return R.string.ntp_customization_chrome_colors_bottom_sheet_opened_full;
            default:
                assert false : "Bottom sheet type not supported!";
                return -1;
        }
    }

    /**
     * Returns the resource ID for the accessibility string announced when the bottom sheet is half
     * expanded.
     */
    public static int getSheetHalfHeightAccessibilityStringId(
            @Nullable @NtpCustomizationCoordinator.BottomSheetType Integer type) {
        if (type == null) {
            return R.string.ntp_customization_main_bottom_sheet_opened_half;
        }

        switch (type) {
            case MAIN:
                return R.string.ntp_customization_main_bottom_sheet_opened_half;
            case MVT:
                return R.string.ntp_customization_mvt_bottom_sheet_opened_half;
            case NTP_CARDS:
                return R.string.ntp_customization_ntp_cards_bottom_sheet_opened_half;
            case FEED:
                return R.string.ntp_customization_feed_bottom_sheet_opened_half;
            case THEME:
                return R.string.ntp_customization_theme_bottom_sheet_opened_half;
            case THEME_TIP:
                return R.string.ntp_customization_theme_tip_bottom_sheet_opened_half;
            case THEME_COLLECTIONS:
            case SINGLE_THEME_COLLECTION:
                return R.string.ntp_customization_theme_collections_bottom_sheet_opened_half;
            case CHROME_COLORS:
                return R.string.ntp_customization_chrome_colors_bottom_sheet_opened_half;
            default:
                assert false : "Bottom sheet type not supported!";
                return -1;
        }
    }

    /** Returns whether custom Ntp's background theme is enabled by policy. */
    public static boolean isNtpThemeCustomizationEnabledByPolicy() {
        return NtpCustomizationPolicyManager.getInstance().isNtpCustomBackgroundEnabled();
    }

    /**
     * Returns whether the user is allowed to edit the NTP background theme (custom background
     * policy enabled, WebUI NTP override not active, and no enterprise BrowserThemeColor policy
     * set).
     */
    public static boolean isNtpThemeEditableByUser() {
        return isNtpThemeCustomizationEnabledByPolicy()
                && !isWebUiNtpOverrideEnabled()
                && NtpCustomizationPolicyManager.getInstance().getPolicyThemeColor() == null;
    }

    /**
     * Returns whether the given window and form factor support NTP theme customization (either a
     * tablet/LFF device or a phone on Android R+ with edge-to-edge enabled), independent of WebUI
     * NTP override or enterprise policy.
     */
    public static boolean isNtpThemeSupportedForDevice(WindowAndroid windowAndroid, boolean isLff) {
        if (isLff) return true;

        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                && EdgeToEdgeStateProvider.isEdgeToEdgeEnabledForWindow(windowAndroid);
    }

    /**
     * Returns whether the user can edit the NTP background theme on the given window/form factor.
     *
     * @param windowAndroid The instance of {@link WindowAndroid}
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public static boolean isNtpThemeEditableByUser(WindowAndroid windowAndroid, boolean isLff) {
        return isNtpThemeEditableByUser() && isNtpThemeSupportedForDevice(windowAndroid, isLff);
    }

    /**
     * Returns the managed BrowserThemeColor if it applies to the Java NTP (i.e. not overridden by
     * WebUI NTP), or null otherwise.
     */
    public static @Nullable @ColorInt Integer getEffectivePolicyThemeColor() {
        if (isWebUiNtpOverrideEnabled()) {
            return null;
        }
        return NtpCustomizationPolicyManager.getInstance().getPolicyThemeColor();
    }

    /**
     * Returns the customized primary color if set, null otherwise.
     *
     * @param context The application context to get themed colors.
     * @param checkDailyRefresh Whether to check daily update when getting the primiary color.
     */
    public @Nullable static @ColorInt Integer getPrimaryColorFromCustomizedThemeColor(
            Context context, boolean checkDailyRefresh) {
        @NtpBackgroundType int imageType = getNtpBackgroundType();
        if (imageType == NtpBackgroundType.DEFAULT) {
            return null;
        }

        @Nullable
        @ColorInt
        Integer policyColor = getEffectivePolicyThemeColor();
        if (policyColor != null) {
            return NtpCustomizationPolicyManager.getPolicyPrimaryColor(context, policyColor);
        }

        NtpThemeDailyRefreshManager ntpThemeDailyRefreshManager =
                NtpThemeDailyRefreshManager.getInstance();
        @Nullable
        @ColorInt
        Integer color;
        if (imageType == NtpBackgroundType.CHROME_COLOR) {
            @NtpThemeColorId
            int colorId = ntpThemeDailyRefreshManager.getNtpThemeColorIdForChromeColorTheme();
            if (colorId <= NtpThemeColorId.DEFAULT || colorId >= NtpThemeColorId.NUM_ENTRIES) {
                return null;
            }
            if (checkDailyRefresh) {
                colorId = ntpThemeDailyRefreshManager.maybeApplyDailyRefreshForChromeColor(colorId);
            }
            return context.getColor(NtpThemeColorUtils.getNtpThemePrimaryColorResId(colorId));
        } else if (imageType == NtpBackgroundType.COLOR_FROM_HEX) {
            boolean isNightMode = ColorUtils.inNightMode(context);
            color =
                    isNightMode
                            ? getCustomizedPrimaryColorDarkFromSharedPreference()
                            : getCustomizedPrimaryColorFromSharedPreference();
        } else if (imageType == NtpBackgroundType.THEME_COLLECTION) {
            if (checkDailyRefresh) {
                ntpThemeDailyRefreshManager.maybeApplyDailyRefreshForThemeCollection();
            }
            color = ntpThemeDailyRefreshManager.getNtpThemeColorForThemeCollection();
        } else {
            color = getCustomizedPrimaryColorFromSharedPreference();
        }

        return color;
    }

    /**
     * Applies the primary color to the given activity using DynamicColors API.
     *
     * @param activity The Activity instance to apply the new primary theme color.
     * @param primaryColor The primary theme color to apply.
     */
    public static void applyDynamicColorToActivity(Activity activity, @ColorInt int primaryColor) {
        DynamicColorsOptions.Builder builder = new DynamicColorsOptions.Builder();
        builder.setContentBasedSource(primaryColor);
        DynamicColorsOptions dynamicColorsOptions = builder.build();
        DynamicColors.applyToActivityIfAvailable(activity, dynamicColorsOptions);
    }

    // Gets the content based primary color for a bitmap.
    public @Nullable static @ColorInt Integer getContentBasedSeedColor(Bitmap bitmap) {
        // Resize the bitmap to a smaller size to avoid OOM errors and improve performance
        // when extracting the color. A 100x100 image is sufficient for color extraction.
        // This matches the behavior in
        // NtpCustomBackgroundService::UpdateCustomLocalBackgroundColorAsync.
        Bitmap scaledBitmap = bitmap;
        if (bitmap.getWidth() > IMAGE_SIZE_FOR_EXTRACTING_COLOR
                || bitmap.getHeight() > IMAGE_SIZE_FOR_EXTRACTING_COLOR) {
            scaledBitmap =
                    Bitmap.createScaledBitmap(
                            bitmap,
                            IMAGE_SIZE_FOR_EXTRACTING_COLOR,
                            IMAGE_SIZE_FOR_EXTRACTING_COLOR,
                            /* filter= */ true);
        }

        DynamicColorsOptions.Builder builder = new DynamicColorsOptions.Builder();
        builder.setContentBasedSource(scaledBitmap);
        DynamicColorsOptions dynamicColorsOptions = builder.build();
        return dynamicColorsOptions.getContentBasedSeedColor();
    }

    // Launch a new activity in the same task with the given uri as a CCT.
    public static void launchUriActivity(Context context, String uri) {
        CustomTabsIntent.Builder builder = new CustomTabsIntent.Builder();
        builder.setShowTitle(true);
        builder.setShareState(CustomTabsIntent.SHARE_STATE_ON);
        Intent intent = builder.build().intent;
        intent.setPackage(context.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        intent.setData(Uri.parse(uri));
        intent.setAction(Intent.ACTION_VIEW);
        intent.setClassName(context, "org.chromium.chrome.browser.customtabs.CustomTabActivity");
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        context.startActivity(intent);
    }

    /**
     * Sets the NTP's background image type to the SharedPreference.
     *
     * @param imageType The new image type.
     */
    public static void setNtpBackgroundTypeToSharedPreference(@NtpBackgroundType int imageType) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE, imageType);
    }

    /** Gets the current NTP's background type from the SharedPreference. */
    public static @NtpBackgroundType int getNtpBackgroundTypeFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE, NtpBackgroundType.DEFAULT);
    }

    /**
     * Gets the current NTP's background type from the SharedPreference. Returns
     * NtpBackgroundType.DEFAULT if NTP theme customization is disabled by policy, or
     * NtpBackgroundType.COLOR_FROM_HEX if BrowserThemeColor policy is active and not overridden by
     * WebUI NTP.
     */
    public static @NtpBackgroundType int getNtpBackgroundType() {
        if (!isNtpThemeCustomizationEnabledByPolicy()) {
            return NtpBackgroundType.DEFAULT;
        }

        if (getEffectivePolicyThemeColor() != null) {
            return NtpBackgroundType.COLOR_FROM_HEX;
        }

        return getNtpBackgroundTypeFromSharedPreference();
    }

    /**
     * Sets whether the browser UI should skip OS dynamic theme colors when the NTP background type
     * is {@link NtpBackgroundType#DEFAULT}.
     *
     * @param skip Whether to skip applying OS dynamic theme colors.
     */
    public static void setShouldSkipOsThemeColor(boolean skip) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        if (skip) {
            prefsManager.writeBoolean(NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR, true);
        } else {
            prefsManager.removeKey(NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR);
        }
    }

    /**
     * Returns whether the browser UI should skip OS dynamic theme colors when no custom NTP theme
     * is active. Defaults to false, and returns false if NTP theme customization is disabled by
     * policy.
     */
    public static boolean shouldSkipOsThemeColor() {
        if (!isNtpThemeCustomizationEnabledByPolicy()) {
            return false;
        }

        return ChromeSharedPreferences.getInstance()
                .readBoolean(NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR, false);
    }

    /**
     * Saves the background image.
     *
     * @param imageData The instance of the {@link NtpBackgroundDataImageBase}.
     * @param backgroundImageBitmap The bitmap of the theme collection or uploaded image.
     */
    public static void saveBackgroundImageFile(
            NtpBackgroundDataImageBase imageData, @Nullable Bitmap backgroundImageBitmap) {
        String filePath = imageData.getLastUploadImageFilePath();
        File file = getBackgroundImageFileFromPath(filePath, imageData.getProfileBaseName());
        boolean useJpeg = imageData.getBackgroundType() == NtpBackgroundType.THEME_COLLECTION;
        saveBitmapImageToFile(backgroundImageBitmap, file, useJpeg);
        imageData.setIsBitmapSaved(backgroundImageBitmap != null);
    }

    /**
     * Saves the background image to disk, or deletes the file if the bitmap is null.
     *
     * @param backgroundImageBitmap The bitmap to save.
     * @param file The file to save the image to.
     * @param useJpeg Whether to compress as JPEG instead of PNG.
     */
    @VisibleForTesting
    public static void saveBitmapImageToFile(
            @Nullable Bitmap backgroundImageBitmap, File file, boolean useJpeg) {
        if (backgroundImageBitmap == null) {
            deleteBackgroundImageFile(file);
            return;
        }

        new BackgroundOnlyAsyncTask<Void>() {
            @Override
            protected Void doInBackground() {
                saveBitmapImageToFileImpl(backgroundImageBitmap, file, useJpeg);
                return null;
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Saves the background transformation matrices to SharedPreferences.
     *
     * @param backgroundImageInfo The {@link BackgroundImageInfo} object containing the portrait and
     *     landscape matrices.
     */
    @VisibleForTesting
    public static void updateBackgroundImageInfo(BackgroundImageInfo backgroundImageInfo) {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();

        prefs.writeString(
                NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, backgroundImageInfo.getPortraitInfoString());
        prefs.writeString(
                NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, backgroundImageInfo.getLandscapeInfoString());
    }

    /**
     * Saves the background transformation matrices to SharedPreferences for daily refresh.
     *
     * @param backgroundImageInfo The {@link BackgroundImageInfo} object containing the portrait and
     *     landscape matrices.
     */
    @VisibleForTesting
    public static void updateDailyRefreshBackgroundImageInfo(
            BackgroundImageInfo backgroundImageInfo) {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();

        prefs.writeString(
                NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH,
                backgroundImageInfo.getPortraitInfoString());
        prefs.writeString(
                NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH,
                backgroundImageInfo.getLandscapeInfoString());
    }

    /** Returns whether a white background should be applied on fake search box. */
    public static boolean shouldApplyWhiteBackgroundOnSearchBox() {
        return shouldApplyWhiteBackgroundOnComposeplate();
    }

    /** Returns whether a white background should be applied on the composeplate. */
    public static boolean shouldApplyWhiteBackgroundOnComposeplate() {
        if (!isNtpThemeCustomizationEnabledByPolicy()) {
            return false;
        }

        return shouldApplyWhiteBackgroundForNtpBackgroundType(
                NtpCustomizationConfigManager.getInstance().getBackgroundType());
    }

    /**
     * Returns whether a white background should be applied based on the provided background image
     * type.
     */
    @VisibleForTesting
    static boolean shouldApplyWhiteBackgroundForNtpBackgroundType(@NtpBackgroundType int type) {
        return type == NtpBackgroundType.IMAGE_FROM_DISK
                || type == NtpBackgroundType.THEME_COLLECTION;
    }

    /**
     * Returns whether the edit icon should use a grey background on LFF devices. This is true if
     * the current background image type is theme collection or uploaded image.
     */
    @VisibleForTesting
    static boolean shouldUseEditIconWithGreyBackground() {
        return shouldApplyWhiteBackgroundOnSearchBox();
    }

    /**
     * Saves the background image bitmap to the specified file.
     *
     * @param backgroundImageBitmap The bitmap to save.
     * @param file The file to save the image to.
     * @param useJpeg Whether to compress as JPEG instead of lossless PNG.
     * @return Whether the image is saved.
     */
    private static boolean saveBitmapImageToFileImpl(
            Bitmap backgroundImageBitmap, File file, boolean useJpeg) {
        Bitmap.CompressFormat format =
                useJpeg ? Bitmap.CompressFormat.JPEG : Bitmap.CompressFormat.PNG;
        int quality = useJpeg ? THEME_COLLECTION_IMAGE_JPEG_QUALITY : 100;
        try (FileOutputStream fileOutputStream = new FileOutputStream(file)) {
            return backgroundImageBitmap.compress(format, quality, fileOutputStream);
        } catch (IOException e) {
            Log.i(TAG, "Failed to save background image to: " + file.getAbsolutePath());
            return false;
        }
    }

    /**
     * Returns the base name of the profile whose NTP background images are saved, for callers which
     * don't have a {@link Profile}, e.g. before native is initialized. This is the profile that
     * Chrome is expected to start with, or the initial profile if native hasn't recorded one yet.
     */
    // TODO(crbug.com/595240120): Pass in the profile which owns the images instead.
    public static String getProfileBaseNameForThemeImages() {
        String profileBaseName = ProfileManager.getLastUsedProfileBaseName();
        return profileBaseName != null ? profileBaseName : ProfileManager.DEFAULT_PROFILE_BASE_NAME;
    }

    /**
     * Returns the directory where the NTP background images of the given profile are saved.
     *
     * @param profileBaseName The base name of the profile which owns the images.
     */
    static File getThemeImagesDir(String profileBaseName) {
        // TODO(crbug.com/595240120): Move the images to a directory of the profile.
        return ContextUtils.getApplicationContext().getFilesDir();
    }

    /**
     * Returns the file to save the NTP's background image.
     *
     * @param profileBaseName The base name of the profile which owns the image.
     */
    @VisibleForTesting
    public static File createBackgroundImageFile(String profileBaseName) {
        return new File(getThemeImagesDir(profileBaseName), NTP_BACKGROUND_IMAGE_FILE);
    }

    /**
     * Creates a file for the background theme image with provided file name. The file will be in
     * the sub directory of dirName.
     *
     * @param fileName The file name of the upload image file to create.
     * @param dirName The sub directory name of the image.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static File createThemeImageFileInDir(
            String fileName, String dirName, String profileBaseName) {
        File file = getThemeImageFileWithoutCreatingDir(fileName, dirName, profileBaseName);
        File themeImageDir = file.getParentFile();
        // Check if the directory already exists; if not, create it.
        if (themeImageDir != null && !themeImageDir.exists()) {
            themeImageDir.mkdirs();
        }

        return file;
    }

    /**
     * Returns the {@link File} for a theme image in {@code dirName} without creating directories on
     * disk.
     *
     * @param fileName The file name of the image.
     * @param dirName The subdirectory name under the theme images directory.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    private static File getThemeImageFileWithoutCreatingDir(
            String fileName, String dirName, String profileBaseName) {
        return new File(new File(getThemeImagesDir(profileBaseName), dirName), fileName);
    }

    /**
     * Returns a SHA-256 hash of {@code url} to use as the local image file name. Returns null if
     * {@code url} is empty or invalid.
     */
    public static @Nullable String getFileIdHashFromUrl(@Nullable GURL url) {
        if (GURL.isEmptyOrInvalid(url)) return null;

        return HashUtil.getSha256Hash(new HashUtil.Params(url.getSpec()));
    }

    /**
     * Gets the original file ID hash from the path of the image file.
     *
     * @param filePath The absolute file path of the image file.
     */
    public static @Nullable String getFileIdHashFromFilePath(@Nullable String filePath) {
        if (filePath == null
                || filePath.isEmpty()
                || filePath.endsWith(NTP_BACKGROUND_IMAGE_FILE)) {
            return null;
        }

        return Paths.get(filePath).getFileName().toString();
    }

    /**
     * Returns the file to save the NTP's daily refresh background image.
     *
     * @param profileBaseName The base name of the profile which owns the image.
     */
    @VisibleForTesting
    public static File createDailyRefreshBackgroundImageFile(String profileBaseName) {
        return new File(
                getThemeImagesDir(profileBaseName), NTP_BACKGROUND_IMAGE_FILE_FOR_DAILY_REFRESH);
    }

    /** Deletes the background image file from disk. */
    @VisibleForTesting
    static void deleteBackgroundImageFile(File file) {
        new BackgroundOnlyAsyncTask<Void>() {
            @Override
            protected Void doInBackground() {
                maybeDeleteFile(file);
                return null;
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Deletes the given file from disk if exists.
     *
     * @param file The file to be deleted.
     */
    public static void maybeDeleteFile(File file) {
        if (file.exists()) {
            file.delete();
        }
    }

    /**
     * Deletes the entire image file directory.
     *
     * @param dirName The sub directory name of the images.
     * @param profileBaseName The base name of the profile which owns the images.
     */
    public static void deleteThemeImageFileDir(String dirName, String profileBaseName) {
        File themeImageDir = new File(getThemeImagesDir(profileBaseName), dirName);
        if (themeImageDir.exists()) {
            deleteDirectory(themeImageDir);
        }
    }

    private static boolean deleteDirectory(File dirToBeDeleted) {
        File[] listFiles = dirToBeDeleted.listFiles();
        if (listFiles != null) {
            for (File file : listFiles) {
                // Recursively delete if it contains sub-folders, or just deletes the file if it's
                // a normal file.
                deleteDirectory(file);
            }
        }

        // Deletes the empty folder itself (or individual file) and returns true if successful.
        return dirToBeDeleted.delete();
    }

    /**
     * Loads the NTP's background bitmap image from disk.
     *
     * @param callback The callback to notice when the image is loaded.
     * @param executor The executor for the loading task.
     * @param filePath The absolute file path for the selected image file.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static void readNtpBackgroundImage(
            Callback<@Nullable Bitmap> callback,
            Executor executor,
            @Nullable String filePath,
            String profileBaseName) {
        File file = getBackgroundImageFileFromPath(filePath, profileBaseName);
        readNtpBackgroundImageFromFile(callback, executor, file);
    }

    /**
     * If the filePath isn't null, returns the file created from this path. Otherwise, returns the
     * default background image file.
     *
     * @param filePath The absolute file path of the image file.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static File getBackgroundImageFileFromPath(
            @Nullable String filePath, String profileBaseName) {
        File file;
        if (filePath == null || filePath.isEmpty()) {
            file = createBackgroundImageFile(profileBaseName);
        } else {
            file = new File(filePath);
        }
        return file;
    }

    /**
     * Loads the NTP's daily refresh background bitmap image from disk.
     *
     * @param callback The callback to notice when the image is loaded.
     * @param executor The executor for the loading task.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static void readDailyRefreshNtpBackgroundImage(
            Callback<@Nullable Bitmap> callback, Executor executor, String profileBaseName) {
        readNtpBackgroundImageFromFile(
                callback, executor, createDailyRefreshBackgroundImageFile(profileBaseName));
    }

    /**
     * Loads a background bitmap image from a given file.
     *
     * @param callback The callback to notice when the image is loaded.
     * @param executor The executor for the loading task.
     * @param file The file to read the image from.
     */
    private static void readNtpBackgroundImageFromFile(
            Callback<@Nullable Bitmap> callback, Executor executor, File file) {
        new AsyncTask<Bitmap>() {
            @Override
            // The return value of the super class doesn't have @Nullable annotation.
            @SuppressWarnings("NullAway")
            protected Bitmap doInBackground() {
                return readNtpBackgroundImageImpl(file);
            }

            @Override
            protected void onPostExecute(Bitmap bitmap) {
                if (bitmap == null) {
                    callback.onResult(null);
                    return;
                }
                callback.onResult(bitmap);
            }
        }.executeOnExecutor(executor);
    }

    /**
     * Reads and decodes a bitmap from the specified file.
     *
     * @param file The file to read from.
     */
    @VisibleForTesting
    static @Nullable Bitmap readNtpBackgroundImageImpl(File file) {
        if (!file.exists()) {
            return null;
        }

        return BitmapFactory.decodeFile(file.getPath(), null);
    }

    /** Loads the NTP's background transformation matrices from SharedPreferences. */
    public static @Nullable BackgroundImageInfo readNtpBackgroundImageInfo() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();

        String portraitInfoString = prefs.readString(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, null);
        String landscapeInfoString = prefs.readString(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, null);

        return BackgroundImageInfo.createFromStrings(portraitInfoString, landscapeInfoString);
    }

    /**
     * Loads the background transformation matrices for the daily refresh image from
     * SharedPreferences.
     */
    public static @Nullable BackgroundImageInfo readDailyRefreshNtpBackgroundImageInfo() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();

        String portraitInfoString =
                prefs.readString(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH, null);
        String landscapeInfoString =
                prefs.readString(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH, null);

        return BackgroundImageInfo.createFromStrings(portraitInfoString, landscapeInfoString);
    }

    /**
     * Removes the background transformation matrices for the daily refresh image from
     * SharedPreferences.
     */
    public static void removeDailyRefreshNtpBackgroundImageInfo() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.removeKey(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH);
        prefs.removeKey(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH);
    }

    /** Saves the colors of the given NtpThemeColorFromHexInfo to the SharedPreference. */
    public static void saveThemeColorFromHexInfoToSharedPreference(
            NtpThemeColorFromHexInfo colorInfo) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        // Background colors can be null if a theme loaded without saved background prefs is
        // re-applied (e.g. via CrossDeviceSettingImporter undo or theme history); clear stale keys.
        if (colorInfo.backgroundColorLight != null) {
            prefsManager.writeInt(
                    ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR,
                    colorInfo.backgroundColorLight);
        } else {
            prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR);
        }
        if (colorInfo.backgroundColorDark != null) {
            prefsManager.writeInt(
                    ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK,
                    colorInfo.backgroundColorDark);
        } else {
            prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK);
        }
        prefsManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR, colorInfo.primaryColorLight);
        prefsManager.writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK, colorInfo.primaryColorDark);
    }

    /**
     * Sets the NTP's background color to the SharedPreference.
     *
     * @param color The new background color.
     */
    public static void setBackgroundColorToSharedPreference(@ColorInt int color) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR, color);
    }

    /** Gets the NTP's background color from the SharedPreference, or null if not set. */
    public static @ColorInt @Nullable Integer getBackgroundColorFromSharedPreference() {
        return readNullableColorInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR);
    }

    /**
     * Gets the NTP's background color in dark mode from the SharedPreference, or null if not set.
     */
    public static @ColorInt @Nullable Integer getBackgroundColorDarkFromSharedPreference() {
        return readNullableColorInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK);
    }

    /**
     * Sets the NTP's color theme id to the SharedPreference.
     *
     * @param themeColorId The new color theme id.
     */
    public static void setNtpThemeColorIdToSharedPreference(@NtpThemeColorId int themeColorId) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID, themeColorId);
    }

    /** Gets the NTP's color theme id from the SharedPreference. */
    public static @NtpThemeColorId int getNtpThemeColorIdFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID, NtpThemeColorId.DEFAULT);
    }

    /**
     * Picks the primary color for the bitmap and saves it to the SharedPreference.
     *
     * @param bitmap The bitmap from which to extract and save the primary color.
     */
    public static @Nullable @ColorInt Integer pickAndSavePrimaryColor(Bitmap bitmap) {
        @ColorInt Integer primaryColor = getContentBasedSeedColor(bitmap);
        if (primaryColor != null) {
            setCustomizedPrimaryColorToSharedPreference(primaryColor.intValue());
        } else {
            removeCustomizedPrimaryColorFromSharedPreference();
        }
        return primaryColor;
    }

    /**
     * Sets the customized primary color to the SharedPreference.
     *
     * @param color The new primary theme color.
     */
    public static void setCustomizedPrimaryColorToSharedPreference(@ColorInt int color) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR, color);
    }

    private static @Nullable @ColorInt Integer readNullableColorInt(String key) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.contains(key) ? prefsManager.readInt(key) : null;
    }

    /** Gets the customized primary color from the SharedPreference, or null if not set. */
    public static @Nullable @ColorInt Integer getCustomizedPrimaryColorFromSharedPreference() {
        return readNullableColorInt(NTP_CUSTOMIZATION_PRIMARY_COLOR);
    }

    /**
     * Gets the customized primary color in dark mode from the SharedPreference, or null if not set.
     */
    public static @Nullable @ColorInt Integer getCustomizedPrimaryColorDarkFromSharedPreference() {
        return readNullableColorInt(NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK);
    }

    /**
     * Sets the customized primary color for daily refresh to SharedPreferences.
     *
     * @param color The new primary theme color for daily refresh.
     */
    public static void setDailyRefreshCustomizedPrimaryColorToSharedPreference(
            @ColorInt int color) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH, color);
    }

    /**
     * Gets the customized primary color for daily refresh from SharedPreferences, or null if not
     * set.
     */
    public static @Nullable @ColorInt Integer
            getDailyRefreshCustomizedPrimaryColorFromSharedPreference() {
        return readNullableColorInt(NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH);
    }

    /** Removes the customized primary color from the SharedPreference. */
    public static void removeCustomizedPrimaryColorFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR);
    }

    /** Removes the customized primary color for daily refresh from SharedPreferences. */
    public static void removeDailyRefreshCustomizedPrimaryColorFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH);
    }

    /**
     * Updates the daily refresh timestamp if enabled.
     *
     * @param timestamp The new timestamp.
     */
    public static void maybeUpdateDailyRefreshTimestamp(
            long timestamp,
            @NtpBackgroundType int backgroundType,
            @Nullable CustomBackgroundInfo customBackgroundInfo) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();

        if (backgroundType == NtpBackgroundType.CHROME_COLOR) {
            if (!prefsManager.readBoolean(
                    NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED, false)) {
                return;
            }
        }

        if (backgroundType == NtpBackgroundType.THEME_COLLECTION) {
            if (customBackgroundInfo == null || !customBackgroundInfo.isDailyRefreshEnabled) {
                return;
            }
        }

        prefsManager.writeLong(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP, timestamp);
    }

    /**
     * Sets whether daily refresh for Chrome Color is enabled to the SharedPreference.
     *
     * @param enabled Whether daily refresh should be enabled.
     */
    public static void setIsChromeColorDailyRefreshEnabledToSharedPreference(boolean enabled) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeBoolean(NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED, enabled);
    }

    /** Gets whether daily refresh for Chrome Color is enabled from the SharedPreference. */
    public static boolean getIsChromeColorDailyRefreshEnabledFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readBoolean(
                NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED, false);
    }

    /** Sets the timestamp when a customized theme is last applied to the SharedPreference. */
    public static void setLastApplyThemeTimestampToSharedPreference(long timestamp) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeLong(NTP_CUSTOMIZATION_LAST_APPLY_THEME_TIMESTAMP_MS, timestamp);
    }

    /** Gets the timestamp when a customized theme is last applied from the SharedPreference. */
    public static long getLastApplyThemeTimestampFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readLong(NTP_CUSTOMIZATION_LAST_APPLY_THEME_TIMESTAMP_MS, 0);
    }

    /**
     * Sets the timestamp when the theme tip bottom sheet has been shown. Off-the-record profiles
     * share the value of their original profile.
     *
     * @param profile The profile showing the bottom sheet.
     * @param timestamp The time in milliseconds since the Unix epoch.
     */
    public static void setThemeTipBottomSheetShownTimestamp(Profile profile, long timestamp) {
        UserPrefs.get(profile.getOriginalProfile())
                .setLong(Pref.NTP_CUSTOMIZATION_THEME_TIP_BOTTOM_SHEET_SHOWN_TIMESTAMP, timestamp);
    }

    /**
     * Gets the timestamp when the theme tip bottom sheet has been shown, or 0 if it hasn't.
     *
     * @param profile The profile whose value is read.
     */
    public static long getThemeTipBottomSheetShownTimestamp(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getLong(Pref.NTP_CUSTOMIZATION_THEME_TIP_BOTTOM_SHEET_SHOWN_TIMESTAMP);
    }

    /**
     * Returns whether the theme tip bottom sheet has been shown before.
     *
     * @param profile The profile whose value is read.
     */
    public static boolean isThemeTipBottomSheetShown(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .hasPrefPath(Pref.NTP_CUSTOMIZATION_THEME_TIP_BOTTOM_SHEET_SHOWN_TIMESTAMP);
    }

    /** Sets the background image file path to SharedPreference. */
    public static void setBackgroundImageFilePathToSharedPreference(String filePath) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeString(NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH, filePath);
    }

    /** Gets the background image file path from SharedPreference. */
    public static @Nullable String getBackgroundImageFilePathFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readString(NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH, null);
    }

    /**
     * Sets whether the customized NTP theme snackbar has been shown. Off-the-record profiles share
     * the value of their original profile.
     *
     * @param profile The profile showing the snackbar.
     * @param shown Whether the snackbar has been shown.
     */
    public static void setThemeSnackbarShown(Profile profile, boolean shown) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.NTP_CUSTOMIZATION_THEME_SNACKBAR_SHOWN, shown);
    }

    /**
     * Gets whether the customized NTP theme snackbar has been shown.
     *
     * @param profile The profile whose value is read.
     */
    public static boolean isThemeSnackbarShown(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getBoolean(Pref.NTP_CUSTOMIZATION_THEME_SNACKBAR_SHOWN);
    }

    /**
     * Sets the timestamp of the last time when a daily refreshed theme color or background image
     * was set.
     */
    @VisibleForTesting
    public static void setDailyRefreshTimestampToSharedPreference(long timestamp) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeLong(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP, timestamp);
    }

    /**
     * Gets the timestamp of the last time when a daily refreshed theme color or background image
     * was set.
     */
    @VisibleForTesting
    public static long getDailyRefreshTimestampToSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return prefsManager.readLong(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP, 0);
    }

    /**
     * Deletes all the NTP background image files, including the legacy background image file, the
     * daily refresh background image file and all the files in the upload image and theme
     * collection image directories.
     *
     * @param profileBaseName The base name of the profile which owns the images.
     */
    static void deleteAllNtpBackgroundImageFiles(String profileBaseName) {
        deleteBackgroundImageFile(createBackgroundImageFile(profileBaseName));
        deleteBackgroundImageFile(createDailyRefreshBackgroundImageFile(profileBaseName));
        deleteThemeImageFileDir(NTP_UPLOAD_IMAGES_DIR, profileBaseName);
        deleteThemeImageFileDir(NTP_THEME_COLLECTION_IMAGES_DIR, profileBaseName);
    }

    /**
     * Removes all the NTP background related keys from the SharedPreference regardless of the
     * background type, including the background type, colors, image file path, image info and daily
     * refresh data. This doesn't delete any image file.
     */
    static void removeAllNtpBackgroundDataFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_TYPE);
        prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR);
        prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK);
        prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID);
        prefsManager.removeKey(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED);
        prefsManager.removeKey(NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR);
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH);
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR);
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK);
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH);
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_INFO);
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH);
        prefsManager.removeKey(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP);
        prefsManager.removeKey(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO);
        prefsManager.removeKey(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH);
        prefsManager.removeKey(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO);
        prefsManager.removeKey(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH);
    }

    /**
     * Removes all NTP custom background related data when the NTP background customization is
     * disabled by policy.
     *
     * @param profileBaseName The base name of the profile which owns the images.
     */
    public static void resetNtpCustomBackgroundDataForPolicy(String profileBaseName) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        if (!prefsManager.contains(NTP_CUSTOMIZATION_BACKGROUND_TYPE)
                && !prefsManager.contains(NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR)
                && prefsManager
                        .readStringsWithPrefix(
                                ChromePreferenceKeys.NTP_CUSTOMIZATION_SYNC_HISTORY_DATA)
                        .isEmpty()) {
            // If no data has been cached or it has been cleaned up before, exits here to avoid
            // repeated disk and SharedPreferences operations on every startup.
            return;
        }

        removeAllNtpBackgroundDataFromSharedPreference();
        NtpBackgroundDataManager.resetSharedPreference();
        deleteAllNtpBackgroundImageFiles(profileBaseName);
    }

    /**
     * Returns whether truly edge-to-edge for customized theme on top is supported for the current
     * form factor, SDK version, enterprise policy, and window state.
     */
    public static boolean supportsEnableEdgeToEdgeOnTop(
            WindowAndroid windowAndroid, boolean isLff) {
        return !isLff
                && isNtpThemeCustomizationEnabledByPolicy()
                && isNtpThemeSupportedForDevice(windowAndroid, isLff);
    }

    /**
     * Returns whether the given Tab supports to remove the top Status bar to make it truly edge to
     * edge.
     */
    public static boolean supportsEnableEdgeToEdgeOnTop(@Nullable Tab tab) {
        if (tab == null || !tab.isNativePage()) {
            return false;
        }

        return assumeNonNull(tab.getNativePage()).supportsEdgeToEdgeOnTop();
    }

    /**
     * Returns whether to skip a layout change from the given systemTopInset and consumeTopInset
     * status.
     *
     * @param appliedTopPadding The value of currently applied top padding.
     * @param systemTopInset The system's top inset, i.e., the height of Status bar.
     * @param consumeTopInset Whether should consume the system's top inset.
     */
    public static boolean shouldSkipTopInsetsChange(
            int appliedTopPadding, int systemTopInset, boolean consumeTopInset) {
        // We skip a layout change if the top padding doesn't need adjusting. This occurs in two
        // scenarios:
        // 1) Top padding was already added and should remain.
        // 2) No top padding was added and none is needed now.
        return ((appliedTopPadding == systemTopInset) && consumeTopInset)
                || ((appliedTopPadding == 0) && !consumeTopInset);
    }

    /**
     * Sets tint color for the default Google logo.
     *
     * @param context Used to look up current day/night mode status.
     * @param defaultGoogleLogoDrawable The drawable instance for default Google Logo.
     */
    public static @Nullable Integer setTintForDefaultGoogleLogo(
            Context context, @Nullable Drawable defaultGoogleLogoDrawable) {
        if (defaultGoogleLogoDrawable == null) {
            return null;
        }

        @NtpBackgroundType
        int backgroundType = NtpCustomizationConfigManager.getInstance().getBackgroundType();
        Integer primaryColor =
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        context, /* checkDailyRefresh= */ false);

        getTintedGoogleLogoDrawableImpl(
                context, defaultGoogleLogoDrawable, backgroundType, () -> primaryColor);
        return primaryColor;
    }

    /**
     * Returns the default Google logo with tint.
     *
     * @param context Used to look up current day/night mode status.
     * @param defaultGoogleLogoDrawable The drawable instance for default Google Logo.
     * @param backgroundType backgroundType The NTP's background theme type.
     * @param primaryColor The primary theme color.
     */
    public static Drawable getTintedGoogleLogoDrawableImpl(
            Context context,
            Drawable defaultGoogleLogoDrawable,
            @NtpBackgroundType int backgroundType,
            @Nullable @ColorInt Integer primaryColor) {
        return getTintedGoogleLogoDrawableImpl(
                context, defaultGoogleLogoDrawable, backgroundType, () -> primaryColor);
    }

    /**
     * Returns the default Google logo with tint.
     *
     * @param context Used to look up current day/night mode status.
     * @param defaultGoogleLogoDrawable The drawable instance for default Google Logo.
     * @param backgroundType backgroundType The NTP's background theme type.
     * @param primaryColorProvider The interface to get primary theme color.
     */
    private static Drawable getTintedGoogleLogoDrawableImpl(
            Context context,
            Drawable defaultGoogleLogoDrawable,
            @NtpBackgroundType int backgroundType,
            PrimaryColorProvider primaryColorProvider) {
        // Check the mode before applying a tinted color. A transparent tint in light mode will
        // cause the logo's color to disappear.
        boolean isNightMode = ColorUtils.inNightMode(context);
        // The colorful Google logo is shown for default theme in light mode.
        if (!isNightMode && backgroundType == NtpBackgroundType.DEFAULT) {
            return defaultGoogleLogoDrawable;
        }

        @ColorInt int tintColor;
        if (backgroundType == NtpBackgroundType.CHROME_COLOR
                || backgroundType == NtpBackgroundType.COLOR_FROM_HEX) {
            @Nullable
            @ColorInt
            Integer primaryColor = primaryColorProvider.getPrimaryColor();
            if (primaryColor != null) {
                tintColor = primaryColor.intValue();
            } else if (!isNightMode) {
                // When primary color is missing, falls back to colorful Google logo in light mode.
                return defaultGoogleLogoDrawable;
            } else {
                // When primary color is missing, falls back to white Google logo in light mode.
                tintColor = Color.WHITE;
            }
        } else {
            // For all other cases, white color is used. This includes: Ntps with a customized
            // background image in either light or dark mode; or Ntps without any theme in dark
            // mode.
            tintColor = Color.WHITE;
        }

        Drawable tintedDrawable = defaultGoogleLogoDrawable.mutate();
        tintedDrawable.setTint(tintColor);
        return tintedDrawable;
    }

    /**
     * Creates an {@link ImageFetcher} with in-memory and disk caches, for preview thumbnails.
     *
     * @param profile The profile to create the image fetcher for.
     */
    public static ImageFetcher createImageFetcher(Profile profile) {
        if (sImageFetcherForTesting != null) {
            return sImageFetcherForTesting;
        }

        return ImageFetcherFactory.createImageFetcher(
                ImageFetcherConfig.IN_MEMORY_WITH_DISK_CACHE,
                profile.getProfileKey(),
                GlobalDiscardableReferencePool.getReferencePool());
    }

    /**
     * Creates a network-only {@link ImageFetcher} without in-memory or disk caches, for full-size
     * theme collection images. NTP saves those images to its own files on disk.
     *
     * @param profile The profile to create the image fetcher for.
     */
    public static ImageFetcher createNetworkImageFetcher(Profile profile) {
        if (sNetworkImageFetcherForTesting != null) {
            return sNetworkImageFetcherForTesting;
        }

        return ImageFetcherFactory.createImageFetcher(
                ImageFetcherConfig.NETWORK_ONLY, profile.getProfileKey());
    }

    /**
     * Fetches an image for the theme collection.
     *
     * @param imageFetcher The {@link ImageFetcher} to use.
     * @param imageUrl The URL of the image to fetch.
     * @param callback The callback to be invoked with the bitmap.
     */
    public static void fetchThemeCollectionImage(
            ImageFetcher imageFetcher, GURL imageUrl, Callback<@Nullable Bitmap> callback) {
        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        imageUrl,
                        ImageFetcher.NTP_CUSTOMIZATION_THEME_COLLECTION_NAME,
                        TRAFFIC_ANNOTATION);
        imageFetcher.fetchImage(params, callback);
    }

    /**
     * Returns whether it is necessary to apply an adjusted icon tint for NTPs. Returns true if the
     * device is a phone, edge-to-edge is enabled and NTP has a customized background image.
     *
     * @param windowAndroid The instance of {@link WindowAndroid}.
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public static boolean shouldAdjustIconTintForNtp(WindowAndroid windowAndroid, boolean isLff) {
        if (!supportsEnableEdgeToEdgeOnTop(windowAndroid, isLff)) return false;

        @NtpBackgroundType
        int backgroundType = NtpCustomizationConfigManager.getInstance().getBackgroundType();
        return backgroundType == NtpBackgroundType.IMAGE_FROM_DISK
                || backgroundType == NtpBackgroundType.THEME_COLLECTION;
    }

    /**
     * Sets the NTP's {@link CustomBackgroundInfo} to the SharedPreference.
     *
     * @param customBackgroundInfo The new {@link CustomBackgroundInfo} which contains the theme
     *     collection info.
     */
    @VisibleForTesting
    public static void setCustomBackgroundInfoToSharedPreference(
            CustomBackgroundInfo customBackgroundInfo) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeString(
                NTP_CUSTOMIZATION_BACKGROUND_INFO,
                customBackgroundInfoToString(customBackgroundInfo));
    }

    /**
     * Sets the NTP's daily refresh {@link CustomBackgroundInfo} to SharedPreferences.
     *
     * @param customBackgroundInfo The new {@link CustomBackgroundInfo} for daily refresh.
     */
    @VisibleForTesting
    public static void setDailyRefreshCustomBackgroundInfoToSharedPreference(
            CustomBackgroundInfo customBackgroundInfo) {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeString(
                NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH,
                customBackgroundInfoToString(customBackgroundInfo));
    }

    /** Gets the current NTP's {@link CustomBackgroundInfo} from the SharedPreference. */
    public static @Nullable CustomBackgroundInfo getCustomBackgroundInfoFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return stringToCustomBackgroundInfo(
                prefsManager.readString(NTP_CUSTOMIZATION_BACKGROUND_INFO, null));
    }

    /** Gets the current NTP's daily refresh {@link CustomBackgroundInfo} from SharedPreferences. */
    public static @Nullable CustomBackgroundInfo
            getDailyRefreshCustomBackgroundInfoFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        return stringToCustomBackgroundInfo(
                prefsManager.readString(NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH, null));
    }

    /** Removes the {@link CustomBackgroundInfo} from the SharedPreference. */
    @VisibleForTesting
    static void removeCustomBackgroundInfoFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_INFO);
    }

    /** Removes the daily refresh {@link CustomBackgroundInfo} from SharedPreferences. */
    @VisibleForTesting
    static void removeDailyRefreshCustomBackgroundInfoFromSharedPreference() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH);
    }

    /**
     * Converts a {@link CustomBackgroundInfo} object into a string representation for storage. The
     * string has the version {@link CustomBackgroundInfoVersion#JSON_V1}.
     *
     * @param info The {@link CustomBackgroundInfo} object to convert.
     */
    private static @Nullable String customBackgroundInfoToString(
            @Nullable CustomBackgroundInfo info) {
        if (info == null || info.backgroundUrl == null || info.collectionId == null) {
            return null;
        }

        try {
            return info.toJson().toString();
        } catch (JSONException e) {
            Log.i(TAG, "Error converting CustomBackgroundInfo to string: " + e.getMessage(), e);
            return null;
        }
    }

    /**
     * Converts a stored string back into a {@link CustomBackgroundInfo} object. Returns null if the
     * string can't be parsed, its version is unknown or the background URL isn't valid.
     *
     * @param infoString The string written by {@link #customBackgroundInfoToString}.
     */
    private static @Nullable CustomBackgroundInfo stringToCustomBackgroundInfo(
            @Nullable String infoString) {
        if (TextUtils.isEmpty(infoString)) {
            return null;
        }

        // A string of the legacy version isn't JSON and has no version field. It starts with the
        // background URL.
        // TODO(crbug.com/488439751): Remove the legacy version once no stored string uses it.
        if (!infoString.startsWith("{")) return legacyStringToCustomBackgroundInfo(infoString);

        try {
            JSONObject json = new JSONObject(infoString);
            // A string of a version which this build doesn't know can't be read.
            if (json.getInt(CustomBackgroundInfo.VERSION_KEY)
                    != CustomBackgroundInfoVersion.JSON_V1) {
                return null;
            }

            CustomBackgroundInfo info = CustomBackgroundInfo.fromJson(json);
            return info.backgroundUrl.isValid() ? info : null;
        } catch (JSONException e) {
            Log.i(TAG, "Error parsing CustomBackgroundInfo from string: " + e.getMessage(), e);
            return null;
        }
    }

    /**
     * Converts a string of the version {@link CustomBackgroundInfoVersion#LEGACY} back into a
     * {@link CustomBackgroundInfo} object, which has no attributions.
     *
     * @param infoString The string to convert.
     */
    private static @Nullable CustomBackgroundInfo legacyStringToCustomBackgroundInfo(
            String infoString) {
        String[] parts =
                infoString.split(
                        "\\" + DELIMITER, -1); // Limit -1 to include trailing empty strings
        if (parts.length != LEGACY_CUSTOM_BACKGROUND_INFO_NUM_FIELDS || parts[0].isEmpty()) {
            return null;
        }

        try {
            GURL backgroundUrl = new GURL(parts[0]);
            if (!backgroundUrl.isValid()) {
                return null;
            }

            String collectionId = parts[1];
            boolean isUploadedImage = Boolean.parseBoolean(parts[2]);
            boolean isDailyRefreshEnabled = Boolean.parseBoolean(parts[3]);

            return new CustomBackgroundInfo(
                    backgroundUrl, collectionId, isUploadedImage, isDailyRefreshEnabled);

        } catch (Exception e) {
            Log.i(TAG, "Error parsing CustomBackgroundInfo from string: " + e.getMessage(), e);
            return null;
        }
    }

    /**
     * Generates the default background image information, including center-crop matrices and screen
     * dimensions for both device orientations. The dimensions for the alternate orientation are
     * estimated by swapping the current width and height.
     *
     * @param context The application context to access resources like display metrics.
     * @param bitmap The source bitmap for which the matrices are to be calculated.
     */
    public static BackgroundImageInfo getDefaultBackgroundImageInfo(
            Context context, Bitmap bitmap) {
        Resources resources = context.getResources();
        Point windowSize = CropImageUtils.getCurrentWindowDimensions(context);

        // If the device is portrait, use the current width/height; otherwise, swap them.
        boolean isPortrait =
                resources.getConfiguration().orientation == Configuration.ORIENTATION_PORTRAIT;
        int portraitWidth = isPortrait ? windowSize.x : windowSize.y;
        int portraitHeight = isPortrait ? windowSize.y : windowSize.x;

        Matrix portraitMatrix = new Matrix();
        CropImageUtils.calculateInitialCenterCropMatrix(
                portraitMatrix, portraitWidth, portraitHeight, bitmap);

        // The landscape dimensions are the inverse of the portrait dimensions.
        // Calculate the landscape matrix using these swapped values.
        Matrix landscapeMatrix = new Matrix();
        CropImageUtils.calculateInitialCenterCropMatrix(
                landscapeMatrix, portraitHeight, portraitWidth, bitmap);

        return new BackgroundImageInfo(
                portraitMatrix,
                landscapeMatrix,
                new Point(portraitWidth, portraitHeight),
                new Point(portraitHeight, portraitWidth));
    }

    /**
     * Updates the necessary preferences and files for theme collection image or user uploaded
     * image.
     *
     * @param imageData The instance of the {@link NtpBackgroundDataImageBase}.
     * @param bitmap The bitmap of the theme collection or uploaded image.
     * @param backgroundImageInfo The {@link BackgroundImageInfo} containing the portrait and
     *     landscape transformation matrices of the image.
     */
    public static void saveBackgroundInfo(
            NtpBackgroundDataImageBase imageData,
            @Nullable Bitmap bitmap,
            BackgroundImageInfo backgroundImageInfo) {
        if (bitmap != null) {
            saveBackgroundImageFile(imageData, bitmap);
        }

        CustomBackgroundInfo customBackgroundInfo = imageData.getCustomBackgroundInfo();
        if (customBackgroundInfo != null) {
            setCustomBackgroundInfoToSharedPreference(customBackgroundInfo);
        } else {
            removeCustomBackgroundInfoFromSharedPreference();
        }

        @ColorInt Integer primaryColor = imageData.getPrimaryColor();
        if (primaryColor != null) {
            setCustomizedPrimaryColorToSharedPreference(primaryColor);
        } else if (bitmap != null) {
            // Keeps the extracted color on the data object: the outbound sync payload is built
            // from it, so discarding it here would re-sync this background without a color.
            imageData.setPrimaryColor(pickAndSavePrimaryColor(bitmap));
        } else {
            // There is no color and no bitmap to extract one from, so the preference must stop
            // describing the previous background.
            removeCustomizedPrimaryColorFromSharedPreference();
        }

        updateBackgroundImageInfo(backgroundImageInfo);
    }

    /**
     * Updates the necessary preferences and files for daily refresh of theme collection image. The
     * daily refresh info is saved only after the image file has been written, so that the daily
     * refresh is only applied with a complete image.
     *
     * @param customBackgroundInfo The {@link CustomBackgroundInfo} containing the theme collection
     *     info.
     * @param bitmap The bitmap of the theme collection or uploaded image.
     * @param backgroundImageInfo The {@link BackgroundImageInfo} containing the portrait and
     *     landscape transformation matrices of the image.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static void saveDailyRefreshBackgroundInfo(
            CustomBackgroundInfo customBackgroundInfo,
            Bitmap bitmap,
            BackgroundImageInfo backgroundImageInfo,
            String profileBaseName) {
        new AsyncTask<@Nullable Integer>() {
            private boolean mIsImageSaved;

            @Override
            protected @Nullable Integer doInBackground() {
                mIsImageSaved =
                        saveBitmapImageToFileImpl(
                                bitmap,
                                createDailyRefreshBackgroundImageFile(profileBaseName),
                                /* useJpeg= */ true);
                return mIsImageSaved ? getContentBasedSeedColor(bitmap) : null;
            }

            @Override
            protected void onPostExecute(@Nullable Integer primaryColor) {
                // Drops the image if it wasn't saved, or if the background has been changed while
                // it was being saved. The image file isn't deleted, since it's only used after the
                // daily refresh info below is saved, and the next prefetch overwrites the same
                // file. Deleting it here might also delete the image of a newer prefetch.
                if (!mIsImageSaved
                        || !isActiveDailyRefreshThemeCollection(
                                customBackgroundInfo.collectionId)) {
                    return;
                }

                updateDailyRefreshBackgroundImageInfo(backgroundImageInfo);
                if (primaryColor != null) {
                    setDailyRefreshCustomizedPrimaryColorToSharedPreference(primaryColor);
                } else {
                    removeDailyRefreshCustomizedPrimaryColorFromSharedPreference();
                }
                // Saved last, since the daily refresh is only applied if the info exists.
                setDailyRefreshCustomBackgroundInfoToSharedPreference(customBackgroundInfo);
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Returns whether the synced background is the one persisted on this device.
     *
     * <p>Used to ignore synced themes that don't change anything, e.g. the synced state replayed
     * when the native bridge attaches on startup, or a duplicate delivery of the current theme.
     * Skipping these keeps the local state intact instead of clearing SharedPreferences and
     * re-staging the same theme.
     *
     * <p>The comparison is with SharedPreferences rather than with the in-memory state, which may
     * not be initialized yet or may be stale between a synced update and the NTP applying it. A
     * pending daily refresh isn't considered either: a synced copy of the persisted theme keeps it.
     *
     * <p>A Chrome color with daily refresh rotates on each device on its own schedule, so two such
     * colors are the same theme whichever color each device currently shows, e.g. the color this
     * device started from, replayed on startup after it rotated.
     *
     * <p>A custom color matches if all four of its colors equal the persisted ones.
     *
     * <p>Theme collections are compared with {@link
     * NtpBackgroundDataBase#isSameThemeAcrossDevices}, so an image synced without a primary color
     * (e.g. from iOS) still matches the locally applied copy whose color was extracted from the
     * bitmap.
     *
     * @param syncedBackgroundData The background data received from Chrome Sync, or null for the
     *     default background.
     */
    public static boolean isSyncedBackgroundPersisted(
            @Nullable NtpBackgroundDataBase syncedBackgroundData) {
        @NtpBackgroundType int persistedType = getNtpBackgroundTypeFromSharedPreference();
        if (syncedBackgroundData == null) {
            return persistedType == NtpBackgroundType.DEFAULT;
        }

        if (persistedType != syncedBackgroundData.getBackgroundType()) {
            return false;
        }

        return syncedBackgroundData.isSameThemeAcrossDevices(
                readPersistedBackground(persistedType));
    }

    /**
     * Returns the background persisted on this device, or null for default, uploaded image, or
     * incomplete data. Only the data compared by {@link
     * NtpBackgroundDataBase#isSameThemeAcrossDevices} is read.
     *
     * @param persistedType The persisted background type.
     */
    private static @Nullable NtpBackgroundDataBase readPersistedBackground(
            @NtpBackgroundType int persistedType) {
        switch (persistedType) {
            case NtpBackgroundType.CHROME_COLOR:
                NtpThemeColorInfo colorInfo =
                        NtpThemeColorUtils.createNtpThemeColorInfo(
                                getNtpThemeColorIdFromSharedPreference());
                if (colorInfo == null) return null;

                return new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        getIsChromeColorDailyRefreshEnabledFromSharedPreference(),
                        colorInfo);
            case NtpBackgroundType.COLOR_FROM_HEX:
                @ColorInt
                Integer primaryLight = readNullableColorInt(NTP_CUSTOMIZATION_PRIMARY_COLOR);
                @ColorInt
                Integer primaryDark = readNullableColorInt(NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK);
                @ColorInt
                Integer backgroundLight =
                        readNullableColorInt(
                                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR);
                @ColorInt
                Integer backgroundDark =
                        readNullableColorInt(
                                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK);
                if (primaryLight == null
                        || primaryDark == null
                        || backgroundLight == null
                        || backgroundDark == null) {
                    return null;
                }

                return new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        primaryLight,
                        primaryDark,
                        backgroundLight,
                        backgroundDark);
            case NtpBackgroundType.THEME_COLLECTION:
                CustomBackgroundInfo info = getCustomBackgroundInfoFromSharedPreference();
                if (info == null) return null;

                return new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        info,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        getCustomizedPrimaryColorFromSharedPreference(),
                        /* fileIdHash= */ null,
                        getProfileBaseNameForThemeImages());
            default:
                return null;
        }
    }

    /**
     * Returns whether the background is the theme collection with the given ID with daily refresh
     * enabled.
     *
     * @param collectionId The ID of the theme collection.
     */
    public static boolean isActiveDailyRefreshThemeCollection(@Nullable String collectionId) {
        CustomBackgroundInfo current = getCustomBackgroundInfoFromSharedPreference();
        return current != null
                && current.isDailyRefreshEnabled
                && Objects.equals(current.collectionId, collectionId);
    }

    /**
     * Makes the pre-fetched daily refresh image the current background. Copies its info, matrices,
     * and primary color in SharedPreferences, clears the daily refresh keys, and moves the image
     * file on a background thread.
     *
     * <p>When NTP theme sync is enabled, the image is moved into {@code theme_collection_images/}
     * under the hash of its URL. Once the move succeeds, {@code onImageMoved} runs on the
     * background thread. When sync is disabled, the image is moved to {@code ntp_background_image}
     * and {@code onImageMoved} is not called.
     *
     * @param onImageMoved Called on a background thread with the rotated background data after the
     *     image file is moved when NTP theme sync is enabled.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static void commitThemeCollectionDailyRefresh(
            Callback<NtpBackgroundDataThemeCollection> onImageMoved, String profileBaseName) {
        @Nullable CustomBackgroundInfo dailyRefreshInfo =
                getDailyRefreshCustomBackgroundInfoFromSharedPreference();
        if (dailyRefreshInfo == null) return;

        @Nullable String fileIdHash =
                isNTPCustomizationSyncEnabled()
                        ? getFileIdHashFromUrl(dailyRefreshInfo.backgroundUrl)
                        : null;
        // Build the path without touching disk on the UI thread. The directory is created on the
        // background thread.
        File targetFile =
                fileIdHash != null
                        ? getThemeImageFileWithoutCreatingDir(
                                fileIdHash, NTP_THEME_COLLECTION_IMAGES_DIR, profileBaseName)
                        : createBackgroundImageFile(profileBaseName);

        // 1. Overwrite current theme collection image info with daily refresh image info in
        // SharedPreferences.
        setBackgroundImageFilePathToSharedPreference(targetFile.getAbsolutePath());
        BackgroundImageInfo dailyRefreshNtpBackgroundImageInfo =
                readDailyRefreshNtpBackgroundImageInfo();
        if (dailyRefreshNtpBackgroundImageInfo != null) {
            updateBackgroundImageInfo(dailyRefreshNtpBackgroundImageInfo);
        }
        @Nullable
        @ColorInt
        Integer dailyRefreshPrimaryColor =
                getDailyRefreshCustomizedPrimaryColorFromSharedPreference();
        if (dailyRefreshPrimaryColor != null) {
            setCustomizedPrimaryColorToSharedPreference(dailyRefreshPrimaryColor);
        } else {
            removeCustomizedPrimaryColorFromSharedPreference();
        }
        setCustomBackgroundInfoToSharedPreference(dailyRefreshInfo);

        // 2. Remove the daily refresh info from SharedPreferences.
        removeDailyRefreshNtpBackgroundImageInfo();
        removeDailyRefreshCustomizedPrimaryColorFromSharedPreference();
        removeDailyRefreshCustomBackgroundInfoFromSharedPreference();

        // 3. Move the image file on a background thread.
        new BackgroundOnlyAsyncTask<Void>() {
            @Override
            protected Void doInBackground() {
                if (!moveDailyRefreshImageFile(targetFile, profileBaseName) || fileIdHash == null) {
                    return null;
                }

                // Build this on the background thread because its constructor checks and creates
                // the image directory on disk.
                NtpBackgroundDataThemeCollection rotatedData =
                        new NtpBackgroundDataThemeCollection(
                                PlatformType.ANDROID,
                                dailyRefreshInfo,
                                dailyRefreshNtpBackgroundImageInfo,
                                /* bitmap= */ null,
                                dailyRefreshPrimaryColor,
                                fileIdHash,
                                profileBaseName);
                // The image file was moved into place above, so mark it as saved on disk.
                rotatedData.setIsBitmapSaved(/* isBitmapSaved= */ true);
                onImageMoved.onResult(rotatedData);
                return null;
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Moves the daily refresh image file to {@code targetFile}, replacing any existing file. If the
     * move fails, the daily refresh file is deleted to clean up. Runs on a background thread.
     *
     * @param targetFile The destination file for the rotated background image.
     * @param profileBaseName The base name of the profile which owns the image.
     * @return Whether the file was moved.
     */
    private static boolean moveDailyRefreshImageFile(File targetFile, String profileBaseName) {
        File dailyRefreshBackgroundImageFile =
                createDailyRefreshBackgroundImageFile(profileBaseName);
        if (!dailyRefreshBackgroundImageFile.exists()) return false;

        File parentDir = targetFile.getParentFile();
        if (parentDir != null && !parentDir.exists() && !parentDir.mkdirs()) {
            Log.i(TAG, "Failed to create directory for daily refresh background image file.");
            return false;
        }

        // On Android, renameTo replaces an existing file directly. Do not delete targetFile first,
        // so a shared image file is kept if the rename fails.
        if (dailyRefreshBackgroundImageFile.renameTo(targetFile)) return true;

        Log.i(TAG, "Failed to rename daily refresh background image file.");
        // As a fallback, try to delete the daily refresh file to clean up.
        dailyRefreshBackgroundImageFile.delete();
        return false;
    }

    /**
     * Checks if the current default search engine has a logo.
     *
     * <p>If the {@code profile} is available, this queries the {@link TemplateUrlService}.
     * Otherwise, it falls back to the cached state stored in shared preferences from the last app
     * launch.
     *
     * @param profile The current profile, or null if not yet initialized.
     * @return True if the default search engine supports showing a logo, false otherwise.
     */
    public static boolean doesDefaultSearchEngineHaveLogo(@Nullable Profile profile) {
        return profile != null
                ? TemplateUrlServiceFactory.getForProfile(profile).doesDefaultSearchEngineHaveLogo()
                : ChromeSharedPreferences.getInstance()
                        .readBoolean(APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO, true);
    }

    /**
     * Determines if the app is running in a narrow layout (e.g., split-screen) on a large form
     * factor (LFF) device.
     *
     * <p>An LFF device is considered to be in a narrow window if its horizontal display style is
     * less than {@link HorizontalDisplayStyle#WIDE}.
     *
     * @param isLff Whether the device is a large form factor (LFF) device.
     * @param uiConfig The {@link UiConfig} providing the current display style.
     * @return True if the device is an LFF device but the current window width is restricted.
     */
    public static boolean isInNarrowWindowOnLff(boolean isLff, UiConfig uiConfig) {
        return isLff && uiConfig.getCurrentDisplayStyle().horizontal < HorizontalDisplayStyle.WIDE;
    }

    /**
     * Calculates the total horizontal margin (sum of start and end margins) for the search box.
     *
     * <p>The margin scales based on the device type and available window width:
     *
     * <ul>
     *   <li>LFF devices in narrow/split-screen: Uses narrow-window specific margins.
     *   <li>LFF devices in medium-width windows: No extra margin. The NTP is already inset by the
     *       Feed's lateral paddings on wide windows, so the search box matches the width of the
     *       Most Visited Tiles (MVT) container and the Feed below it, capped by its max width.
     *   <li>LFF devices in expanded windows: Uses wide-window specific margins.
     *   <li>Phones: Uses the standard Most Visited Tiles (MVT) container margin.
     * </ul>
     *
     * @param resource The {@link Resources} to retrieve dimension pixel sizes.
     * @param uiConfig The {@link UiConfig} to check the current display style.
     * @param isLff Whether the device is a large form factor (LFF) device.
     * @return The combined left and right margins in pixels.
     */
    public static int getSearchBoxTwoSideMargin(
            Resources resource, UiConfig uiConfig, boolean isLff) {
        if (isInNarrowWindowOnLff(isLff, uiConfig)) {
            return resource.getDimensionPixelSize(
                            R.dimen.ntp_search_box_lateral_margin_narrow_window_tablet)
                    * 2;
        } else if (isLff) {
            return isInExpandedWindow(resource, uiConfig)
                    ? resource.getDimensionPixelSize(R.dimen.ntp_search_box_lateral_margin_tablet)
                            * 2
                    : 0;
        } else {
            return resource.getDimensionPixelSize(R.dimen.mvt_container_lateral_margin) * 2;
        }
    }

    /**
     * Returns whether the window is at least {@code
     * R.dimen.ntp_search_box_expanded_window_min_width} wide. The window width excludes the
     * horizontal inset, the same as the width that {@link UiConfig} uses to compute the display
     * style.
     */
    private static boolean isInExpandedWindow(Resources resource, UiConfig uiConfig) {
        int windowWidthDp =
                resource.getConfiguration().screenWidthDp - uiConfig.getHorizontalInset();
        // Round to avoid float precision issues when comparing with the integer window width.
        int minWidthDp =
                Math.round(
                        resource.getDimension(R.dimen.ntp_search_box_expanded_window_min_width)
                                / resource.getDisplayMetrics().density);
        return windowWidthDp >= minWidthDp;
    }

    /**
     * Returns the adjusted height of the search box on NTP.
     *
     * @param resources The resources to get dimens.
     * @param showSearchBoxTall Whether to show a tall search box.
     */
    public static int getSearchBoxHeight(Resources resources, boolean showSearchBoxTall) {
        // TODO(https://crbug.com/534357676): sets the height in the layout file after the feature
        // flag is fully launched.
        int searchBoxHeight =
                showSearchBoxTall || ChromeFeatures.NtpAurora.isEnabled()
                        ? resources.getDimensionPixelSize(R.dimen.ntp_search_box_height_tall)
                        : resources.getDimensionPixelSize(R.dimen.ntp_search_box_height);
        return searchBoxHeight;
    }

    /**
     * Calculates the adjusted bottom margin for the Logo view in pixels. Offsets the standard logo
     * margin against the vertical shadow padding to prevent visual layout shifts regardless of
     * whether the shadow is visible or not. In the NTP Aurora V2 layouts without the composeplate
     * row, this includes extra space that keeps the feed aligned, see {@link
     * NewTabPageUtils#getLogoBottomMarginDeltaPx(Resources)}.
     *
     * @param resources Android resources.
     * @return The final adjusted bottom margin in pixels.
     */
    public static int getLogoViewBottomMarginPx(Resources resources) {
        return resources.getDimensionPixelSize(R.dimen.ntp_logo_margin_bottom)
                + NewTabPageUtils.getLogoBottomMarginDeltaPx(resources);
    }

    /**
     * Creates and configures an NTP customization button.
     *
     * @param context The current Context.
     * @param onClickListener The listener to be attached to the button.
     * @return The created and configured ImageButton.
     */
    public static ImageButton createNtpCustomizationButton(
            Context context, View.OnClickListener onClickListener) {
        ImageButton ntpCustomizationButton = new ImageButton(context);
        Resources resources = context.getResources();
        ntpCustomizationButton.setImageResource(R.drawable.ic_edit_24dp);
        ntpCustomizationButton.setBackgroundResource(R.drawable.edit_icon_circle_background);

        if (shouldUseEditIconWithGreyBackground()) {
            ImageViewCompat.setImageTintList(
                    ntpCustomizationButton, ColorStateList.valueOf(Color.WHITE));
            ViewCompat.setBackgroundTintList(
                    ntpCustomizationButton,
                    ColorStateList.valueOf(
                            ContextCompat.getColor(
                                    context,
                                    R.color.ntp_customization_edit_icon_color_in_grey_background)));
        } else {
            ImageViewCompat.setImageTintList(
                    ntpCustomizationButton, ColorStateList.valueOf(getDefaultIconColor(context)));
        }

        int size =
                resources.getDimensionPixelSize(
                        R.dimen.ntp_customization_edit_icon_background_size);
        FrameLayout.LayoutParams layoutParams = new FrameLayout.LayoutParams(size, size);
        layoutParams.gravity = Gravity.BOTTOM | Gravity.END;
        int margin = resources.getDimensionPixelSize(R.dimen.ntp_customization_button_margin);
        layoutParams.setMargins(0, 0, margin, margin);
        ntpCustomizationButton.setLayoutParams(layoutParams);

        ntpCustomizationButton.setOnClickListener(onClickListener);
        String contentDescription = context.getString(R.string.ntp_customization_title);
        ntpCustomizationButton.setContentDescription(contentDescription);
        ntpCustomizationButton.setTooltipText(contentDescription);

        return ntpCustomizationButton;
    }

    public static void resetSharedPreferenceForTesting() {
        removeAllNtpBackgroundDataFromSharedPreference();
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_LAST_APPLY_THEME_TIMESTAMP_MS);
        NtpBackgroundDataManager.resetSharedPreference();
        NtpCustomizationPolicyManager.resetSharedPreferenceForTesting();
    }

    public static void setImageFetcherForTesting(ImageFetcher imageFetcher) {
        sImageFetcherForTesting = imageFetcher;
        ResettersForTesting.register(() -> sImageFetcherForTesting = null);
    }

    /** Sets the {@link ImageFetcher} returned by {@link #createNetworkImageFetcher} in tests. */
    public static void setNetworkImageFetcherForTesting(ImageFetcher imageFetcher) {
        sNetworkImageFetcherForTesting = imageFetcher;
        ResettersForTesting.register(() -> sNetworkImageFetcherForTesting = null);
    }

    /**
     * Reads a bitmap from a URI, downsampling with the same height and width ratio if it is too
     * large.
     *
     * @param context The context to use.
     * @param uri The URI of the image.
     * @param callback The callback to invoke with the bitmap.
     */
    public static void getBitmapFromUriAsync(
            Context context, Uri uri, OnImageLoadedCallback callback) {
        new AsyncTask<ImageLoadResult>() {
            @Override
            protected ImageLoadResult doInBackground() {
                @Nullable String fileIdHash =
                        NtpBackgroundDataUtils.getMetadataFingerprint(context, uri);
                try (AssetFileDescriptor afd =
                        context.getContentResolver().openAssetFileDescriptor(uri, "r")) {
                    if (afd != null) {
                        long fileLength = afd.getLength();
                        if (fileLength != AssetFileDescriptor.UNKNOWN_LENGTH
                                && fileLength > MAX_IMAGE_BYTES) {
                            Log.w(TAG, "Image exceeds maximum allowed size cap of 25 MiB.");
                            return new ImageLoadResult(null, fileIdHash);
                        }
                    }
                } catch (Exception e) {
                    // Ignore and proceed to stream read, as some content providers might not
                    // support openAssetFileDescriptor.
                }

                try (var inputStream = context.getContentResolver().openInputStream(uri)) {
                    if (inputStream == null) {
                        return new ImageLoadResult(null, fileIdHash);
                    }

                    ByteArrayOutputStream buffer =
                            new ByteArrayOutputStream(INITIAL_BUFFER_CAPACITY_BYTES);
                    byte[] data = new byte[READ_BUFFER_SIZE_BYTES];
                    int nRead;
                    int totalRead = 0;
                    while ((nRead = inputStream.read(data, 0, data.length)) != -1) {
                        totalRead += nRead;
                        if (totalRead > MAX_IMAGE_BYTES) {
                            Log.w(TAG, "Image exceeds maximum allowed size cap of 25 MiB.");
                            return new ImageLoadResult(null, fileIdHash);
                        }
                        buffer.write(data, 0, nRead);
                    }
                    return new ImageLoadResult(buffer.toByteArray(), fileIdHash);
                } catch (Exception | OutOfMemoryError e) {
                    Log.e(TAG, "Error reading bitmap from URI", e);
                    return new ImageLoadResult(null, fileIdHash);
                }
            }

            @Override
            protected void onPostExecute(ImageLoadResult result) {
                byte @Nullable [] data = result.data;
                if (data == null) {
                    callback.onImageLoaded(null, result.fileIdHash);
                    return;
                }

                NtpCustomizationUtilsJni.get()
                        .decodeImage(
                                data, bitmap -> callback.onImageLoaded(bitmap, result.fileIdHash));
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /** Clears the timestamp when the theme tip bottom sheet has been shown. */
    public static void resetThemeTipBottomSheetShownTimestampForTesting(Profile profile) {
        UserPrefs.get(profile.getOriginalProfile())
                .clearPref(Pref.NTP_CUSTOMIZATION_THEME_TIP_BOTTOM_SHEET_SHOWN_TIMESTAMP);
    }

    /**
     * Returns whether the NTP theme customization sync feature flag is enabled. Callers that have a
     * {@link WindowAndroid} should prefer {@link #isNTPCustomizationSyncEnabled(WindowAndroid,
     * boolean)} so policy, form factor, and window eligibility are also checked.
     */
    public static boolean isNTPCustomizationSyncEnabled() {
        return ChromeFeatures.NewTabPageCustomizationThemeSync.isEnabled();
    }

    /**
     * Returns whether NTP theme customization sync is enabled for the given window and form factor.
     *
     * @param windowAndroid The instance of {@link WindowAndroid}.
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public static boolean isNTPCustomizationSyncEnabled(
            WindowAndroid windowAndroid, boolean isLff) {
        return isNTPCustomizationSyncEnabled() && isNtpThemeEditableByUser(windowAndroid, isLff);
    }

    /**
     * Creates a file for the upload image with provided file name. The file will be in the sub
     * directory NTP_UPLOAD_IMAGES_DIR.
     *
     * @param fileName The file name of the upload image file to create.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static File createUploadImageFileInDirForTesting(
            String fileName, String profileBaseName) {
        return createThemeImageFileInDir(fileName, NTP_UPLOAD_IMAGES_DIR, profileBaseName);
    }

    /**
     * Creates a file for the theme collection image with provided file name. The file will be in
     * the sub directory NTP_THEME_COLLECTION_IMAGES_DIR.
     *
     * @param fileName The file name of the upload image file to create.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public static File createThemeCollectionImageFileInDirForTesting(
            String fileName, String profileBaseName) {
        return createThemeImageFileInDir(
                fileName, NTP_THEME_COLLECTION_IMAGES_DIR, profileBaseName);
    }

    @NativeMethods
    public interface Natives {
        void decodeImage(@JniType("std::vector<uint8_t>") byte[] data, Callback<Bitmap> callback);
    }

    /**
     * Applies the drop shadow to the search box view if Aurora is enabled, and configures container
     * clipping.
     *
     * @param context Context used to retrieve color and dimension resources.
     * @param container The outer search box container view group.
     * @param searchBox The inner search box view.
     * @param isNtpAuroraEnabled Whether the drop shadow should be applied.
     */
    @VisibleForTesting
    static void applyShadow(
            Context context, ViewGroup container, View searchBox, boolean isNtpAuroraEnabled) {
        if (isNtpAuroraEnabled) {
            applyShadowImpl(context, searchBox);
        }

        container.setClipToPadding(!isNtpAuroraEnabled);
        container.setClipChildren(!isNtpAuroraEnabled);
    }

    /**
     * Applies a drop shadow on the given view by setting elevation and tinting the shadow with the
     * primary theme color at 30% opacity.
     *
     * @param context Context used to retrieve color and dimension resources.
     * @param view The target view to apply the shadow to.
     */
    @VisibleForTesting
    static void applyShadowImpl(Context context, View view) {
        float elevation =
                context.getResources().getDimensionPixelSize(R.dimen.fake_search_box_elevation);
        view.setElevation(elevation);
        int shadowColor = context.getColor(R.color.search_box_shadow_color);
        view.setOutlineAmbientShadowColor(shadowColor);
        view.setOutlineSpotShadowColor(shadowColor);
    }

    /**
     * Updates the lateral padding on the search box container view to accommodate the drop shadow.
     *
     * @param context Context used to retrieve dimension resources.
     * @param container The search box container view group to update.
     * @param applyShadow Whether the drop shadow is applied.
     */
    @VisibleForTesting
    static void updateSearchBoxPaddingAndMarginForShadow(
            Context context, ViewGroup container, boolean applyShadow) {
        ViewGroup.MarginLayoutParams layoutParams =
                (ViewGroup.MarginLayoutParams) container.getLayoutParams();
        if (layoutParams == null) return;

        if (applyShadow) {
            int lateralPadding =
                    context.getResources()
                            .getDimensionPixelSize(R.dimen.search_box_padding_for_shadow_lateral);
            container.setPadding(
                    lateralPadding,
                    container.getPaddingTop(),
                    lateralPadding,
                    container.getPaddingBottom());
        } else {
            container.setPadding(0, container.getPaddingTop(), 0, container.getPaddingBottom());
        }

        container.setLayoutParams(layoutParams);
    }

    /**
     * Applies or cleans up the white background, elevation shadow, and lateral buffer padding for
     * the fake search box.
     *
     * @param context Context used to retrieve color and dimension resources.
     * @param container The outer search box container view group.
     * @param searchBox The inner search box view.
     * @param applyWhiteBackground Whether to apply the white background.
     */
    public static void applyWhiteBackgroundAndShadow(
            Context context, ViewGroup container, View searchBox, boolean applyWhiteBackground) {
        boolean isNtpAuroraEnabled = NewTabPageUtils.isNtpAuroraEnabled();
        ComposeplateUtils.applySearchBoxBackground(context, searchBox, applyWhiteBackground);
        applyShadow(context, container, searchBox, isNtpAuroraEnabled);
        updateSearchBoxPaddingAndMarginForShadow(context, container, isNtpAuroraEnabled);
    }
}
