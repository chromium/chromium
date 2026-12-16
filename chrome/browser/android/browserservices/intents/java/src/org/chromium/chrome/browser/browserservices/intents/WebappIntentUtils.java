// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.intents;

import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Parcelable;
import android.provider.Browser;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.ui.util.ColorUtils;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.ArrayList;
import java.util.List;

/** Utility methods for extracting data from Homescreen-shortcut/WebAPK launch intent. */
@NullMarked
public class WebappIntentUtils {
    private static final String TAG = "WebappIntentUtils";

    // PWA homescreen shortcut intent extras grouped by expected runtime type.
    private static final String[] WEBAPP_STRING_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_ID,
                WebappConstants.EXTRA_URL,
                WebappConstants.EXTRA_SCOPE,
                WebappConstants.EXTRA_ICON,
                WebappConstants.EXTRA_NAME,
                WebappConstants.EXTRA_SHORT_NAME
            };

    private static final String[] WEBAPP_BOOLEAN_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_FORCE_NAVIGATION,
                WebappConstants.EXTRA_IS_ICON_GENERATED,
                WebappConstants.EXTRA_IS_ICON_ADAPTIVE
            };

    private static final String[] WEBAPP_INT_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_SOURCE,
                WebappConstants.EXTRA_VERSION,
                WebappConstants.EXTRA_DISPLAY_MODE,
                WebappConstants.EXTRA_ORIENTATION
            };

    private static final String[] WEBAPP_LONG_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_THEME_COLOR,
                WebappConstants.EXTRA_BACKGROUND_COLOR,
                WebappConstants.EXTRA_DARK_THEME_COLOR,
                WebappConstants.EXTRA_DARK_BACKGROUND_COLOR,
                BrowserIntentUtils.EXTRA_STARTUP_UPTIME_MS,
                BrowserIntentUtils.EXTRA_STARTUP_REALTIME_MS
            };

    // WebAPK intent extras grouped by expected runtime type (Intent.EXTRA_STREAM is validated
    // separately).
    private static final String[] WEBAPK_STRING_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_ID,
                WebappConstants.EXTRA_URL,
                WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME,
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                Intent.EXTRA_SUBJECT,
                Intent.EXTRA_TEXT,
                Browser.EXTRA_APPLICATION_ID
            };

    private static final String[] WEBAPK_BOOLEAN_EXTRAS =
            new String[] {
                WebappConstants.EXTRA_FORCE_NAVIGATION,
                WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK
            };

    private static final String[] WEBAPK_INT_EXTRAS = new String[] {WebappConstants.EXTRA_SOURCE};

    private static final String[] WEBAPK_LONG_EXTRAS =
            new String[] {
                WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME,
                WebApkConstants.EXTRA_NEW_STYLE_SPLASH_SHOWN_TIME,
                BrowserIntentUtils.EXTRA_STARTUP_UPTIME_MS,
                BrowserIntentUtils.EXTRA_STARTUP_REALTIME_MS
            };

    /**
     * Converts color from signed Integer where an unspecified color is represented as null to to
     * unsigned long where an unspecified color is represented as {@link ColorUtils.INVALID_COLOR}.
     */
    public static long colorFromIntegerColor(@Nullable Integer color) {
        if (color != null) {
            return color.intValue();
        }
        return ColorUtils.INVALID_COLOR;
    }

    public static boolean isLongColorValid(long longColor) {
        return (longColor != ColorUtils.INVALID_COLOR);
    }

    /**
     * Converts color from unsigned long where an unspecified color is represented as
     * {@link ColorUtils.INVALID_COLOR} to a signed Integer where an
     * unspecified color is represented as null.
     */
    public static @Nullable Integer colorFromLongColor(long longColor) {
        return isLongColorValid(longColor) ? Integer.valueOf((int) longColor) : null;
    }

    /** Extracts id from homescreen shortcut intent. */
    public static @Nullable String getIdForHomescreenShortcut(Intent intent) {
        return IntentUtils.safeGetStringExtra(intent, WebappConstants.EXTRA_ID);
    }

    /** Generates id for the passed-in WebAPK package name. */
    public static String getIdForWebApkPackage(String packageName) {
        return WebApkConstants.WEBAPK_ID_PREFIX + packageName;
    }

    public static @Nullable String getUrl(Intent intent) {
        return IntentUtils.safeGetStringExtra(intent, WebApkConstants.EXTRA_URL);
    }

    public static @Nullable String getWebApkPackageName(Intent intent) {
        return IntentUtils.safeGetStringExtra(intent, WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME);
    }

    /** Returns the WebAPK's shell launch timestamp associated with the passed-in intent, or -1. */
    public static long getWebApkShellLaunchTime(Intent intent) {
        return IntentUtils.safeGetLongExtra(intent, WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, -1L);
    }

    /**
     * Returns the timestamp when the WebAPK shell showed the splash screen. Returns -1 if the
     * WebAPK shell did not show the splash screen.
     */
    public static long getNewStyleWebApkSplashShownTime(Intent intent) {
        return IntentUtils.safeGetLongExtra(
                intent, WebApkConstants.EXTRA_NEW_STYLE_SPLASH_SHOWN_TIME, -1L);
    }

    /**
     * Safely extracts {@link Intent#EXTRA_STREAM} as a validated list of {@link Uri}s, supporting
     * both single-{@link Uri} and {@link ArrayList} forms. Any {@code null} entries inside a list
     * are filtered out, an empty {@link ArrayList} is returned as empty, and a non-empty list
     * containing exclusively {@code null} entries returns {@code null}. Also returns {@code null}
     * if the extra is missing, malformed, or contains any non-{@link Uri} element.
     */
    public static @Nullable ArrayList<Uri> safeGetStreamUris(Intent intent) {
        if (!IntentUtils.safeHasExtra(intent, Intent.EXTRA_STREAM)) {
            return null;
        }
        Uri singleUri = safeGetUriExtra(intent, Intent.EXTRA_STREAM);
        if (singleUri != null) {
            ArrayList<Uri> uris = new ArrayList<>(1);
            uris.add(singleUri);
            return uris;
        }
        return extractValidatedUriList(intent, Intent.EXTRA_STREAM);
    }

    /**
     * Copies allowlisted homescreen-shortcut extras from {@code fromIntent} to {@code toIntent},
     * validating each extra's runtime type and dropping missing or mismatched entries. {@code
     * toIntent} must be a fresh intent distinct from {@code fromIntent}, as unmatched extras are
     * omitted rather than removed from {@code toIntent}.
     */
    public static void copyWebappLaunchIntentExtras(Intent fromIntent, Intent toIntent) {
        assert fromIntent != toIntent;
        copyStringExtras(fromIntent, toIntent, WEBAPP_STRING_EXTRAS);
        copyBooleanExtras(fromIntent, toIntent, WEBAPP_BOOLEAN_EXTRAS);
        copyIntExtras(fromIntent, toIntent, WEBAPP_INT_EXTRAS);
        copyLongExtras(fromIntent, toIntent, WEBAPP_LONG_EXTRAS);
    }

    /**
     * Copies allowlisted WebAPK extras from {@code fromIntent} to {@code toIntent}, validating each
     * extra's runtime type and dropping missing or mismatched entries. {@code toIntent} must be a
     * fresh intent distinct from {@code fromIntent}, as unmatched extras are omitted rather than
     * removed from {@code toIntent}.
     */
    public static void copyWebApkLaunchIntentExtras(Intent fromIntent, Intent toIntent) {
        assert fromIntent != toIntent;
        copyStringExtras(fromIntent, toIntent, WEBAPK_STRING_EXTRAS);
        copyBooleanExtras(fromIntent, toIntent, WEBAPK_BOOLEAN_EXTRAS);
        copyIntExtras(fromIntent, toIntent, WEBAPK_INT_EXTRAS);
        copyLongExtras(fromIntent, toIntent, WEBAPK_LONG_EXTRAS);
        copyStreamExtra(fromIntent, toIntent, Intent.EXTRA_STREAM);
    }

    private static void copyStringExtras(Intent fromIntent, Intent toIntent, String[] keys) {
        for (String key : keys) {
            String value = IntentUtils.safeGetStringExtra(fromIntent, key);
            if (value != null) {
                toIntent.putExtra(key, value);
            }
        }
    }

    private static void copyBooleanExtras(Intent fromIntent, Intent toIntent, String[] keys) {
        for (String key : keys) {
            if (!IntentUtils.safeHasExtra(fromIntent, key)) continue;
            // Probe with opposite defaults so valid false values are copied while mismatched types
            // (which return the default on both reads) are omitted.
            boolean value = IntentUtils.safeGetBooleanExtra(fromIntent, key, false);
            if (value || !IntentUtils.safeGetBooleanExtra(fromIntent, key, true)) {
                toIntent.putExtra(key, value);
            }
        }
    }

    private static void copyIntExtras(Intent fromIntent, Intent toIntent, String[] keys) {
        for (String key : keys) {
            if (!IntentUtils.safeHasExtra(fromIntent, key)) continue;
            int value = IntentUtils.safeGetIntExtra(fromIntent, key, 0);
            if (value != 0 || IntentUtils.safeGetIntExtra(fromIntent, key, 1) == 0) {
                toIntent.putExtra(key, value);
            }
        }
    }

    private static void copyLongExtras(Intent fromIntent, Intent toIntent, String[] keys) {
        for (String key : keys) {
            if (!IntentUtils.safeHasExtra(fromIntent, key)) continue;
            long value = IntentUtils.safeGetLongExtra(fromIntent, key, 0L);
            if (value != 0L || IntentUtils.safeGetLongExtra(fromIntent, key, 1L) == 0L) {
                toIntent.putExtra(key, value);
            }
        }
    }

    private static void copyStreamExtra(Intent fromIntent, Intent toIntent, String key) {
        if (!IntentUtils.safeHasExtra(fromIntent, key)) return;
        Uri uri = safeGetUriExtra(fromIntent, key);
        if (uri != null) {
            toIntent.putExtra(key, uri);
            return;
        }
        ArrayList<Uri> uris = extractValidatedUriList(fromIntent, key);
        if (uris != null) {
            toIntent.putParcelableArrayListExtra(key, uris);
        }
    }

    // Gating on TIRAMISU (API 33) is safe specifically for Uri.class because Uri.CREATOR
    // (android.net.Uri$1) is enclosed by android.net.Uri (avoiding Android 13's top-level CREATOR
    // NPE), while retaining API 33 lazy-deserialization rejection.
    private static @Nullable Uri safeGetUriExtra(Intent intent, String key) {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                return intent.getParcelableExtra(key, Uri.class);
            }
            Parcelable value = getParcelableExtraLegacy(intent, key);
            return value instanceof Uri ? (Uri) value : null;
        } catch (Throwable t) {
            Log.e(TAG, "getParcelableExtra failed for key: %s", key);
            return null;
        }
    }

    @SuppressWarnings("deprecation")
    private static @Nullable Parcelable getParcelableExtraLegacy(Intent intent, String key) {
        return intent.getParcelableExtra(key);
    }

    // See safeGetUriExtra() for why gating on TIRAMISU is safe specifically for Uri.class.
    private static @Nullable List<?> safeGetUriArrayListExtra(Intent intent, String key) {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                return intent.getParcelableArrayListExtra(key, Uri.class);
            }
            return getParcelableArrayListExtraLegacy(intent, key);
        } catch (Throwable t) {
            Log.e(TAG, "getParcelableArrayListExtra failed for key: %s", key);
            return null;
        }
    }

    @SuppressWarnings("deprecation")
    private static @Nullable List<?> getParcelableArrayListExtraLegacy(Intent intent, String key) {
        return intent.getParcelableArrayListExtra(key);
    }

    private static @Nullable ArrayList<Uri> extractValidatedUriList(Intent intent, String key) {
        List<?> rawList = safeGetUriArrayListExtra(intent, key);
        if (rawList == null) {
            return null;
        }
        ArrayList<Uri> uris = new ArrayList<>(rawList.size());
        for (Object element : rawList) {
            if (element == null) {
                continue;
            }
            if (!(element instanceof Uri)) {
                return null;
            }
            uris.add((Uri) element);
        }
        if (!rawList.isEmpty() && uris.isEmpty()) {
            return null;
        }
        return uris;
    }
}
