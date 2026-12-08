// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.RestrictionsManager;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.provider.Browser;
import android.text.TextUtils;

import androidx.annotation.GuardedBy;
import androidx.annotation.IntDef;
import androidx.annotation.OptIn;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.core.os.BuildCompat;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.SysUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.ui.util.ColorUtils;

import java.util.Locale;

/** A class containing some utility static methods. */
@NullMarked
public class MediaViewerUtils {
    private static final String DEFAULT_MIME_TYPE = "*/*";
    private static final String MIMETYPE_AUDIO = "audio";
    private static final String MIMETYPE_IMAGE = "image";
    private static final String MIMETYPE_VIDEO = "video";

    // Held across the flag read and the PackageManager writes that depend on it, so a
    // background update can't write a state computed from a stale flag.
    private static final Object sMediaLauncherLock = new Object();

    @GuardedBy("sMediaLauncherLock")
    private static boolean sIsMediaLauncherActivityForceEnabledForTest;

    /**
     * Creates an Intent that allows viewing the given file in an internal media viewer.
     *
     * @param displayUri URI to display to the user, ideally in file:// form.
     * @param contentUri content:// URI pointing at the file.
     * @param mimeType MIME type of the file.
     * @param allowExternalAppHandlers Whether the viewer should allow the user to open with another
     *     app.
     * @param allowShareAction Whether the view should allow the share action.
     * @param isIncognito Whether the file belongs to an incognito profile. When the file opens in a
     *     new tab, that tab is then incognito. The Custom Tab path deliberately stays regular: an
     *     incognito Custom Tab drops the media viewer UI, and the content:// URL is never recorded
     *     in history either way.
     * @return Intent that can be fired to open the file.
     */
    public static Intent getMediaViewerIntent(
            @Nullable Uri displayUri,
            @Nullable Uri contentUri,
            @Nullable String mimeType,
            boolean allowExternalAppHandlers,
            boolean allowShareAction,
            boolean isIncognito,
            Context context) {
        // TODO(crbug.com/521890621): Update to LFF check
        // (DeviceFormFactor.isNonMultiDisplayContextOnTablet(context)) once rollout is complete.
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
                || DeviceInfo.isDesktop()) {
            Intent intent = createViewIntentForUri(contentUri, mimeType, null, null);
            intent.removeFlags(
                    Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            intent.setClass(context, ChromeLauncherActivity.class);
            intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, isIncognito);
            intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
            // TODO(crbug.com/531944280): Choose the right window to open the new tab. The latest
            // used activity window will be used by default.
            IntentUtils.addTrustedIntentExtras(intent);
            return intent;
        }

        Bitmap closeIcon =
                BitmapFactory.decodeResource(
                        context.getResources(), R.drawable.ic_arrow_back_white_24dp);

        CustomTabsIntent.Builder builder = new CustomTabsIntent.Builder();
        builder.setToolbarColor(Color.BLACK);
        builder.setCloseButtonIcon(closeIcon);
        builder.setShowTitle(true);
        builder.setColorScheme(
                ColorUtils.inNightMode(context)
                        ? CustomTabsIntent.COLOR_SCHEME_DARK
                        : CustomTabsIntent.COLOR_SCHEME_LIGHT);

        if (allowExternalAppHandlers && !willExposeFileUri(contentUri)) {
            // Create a PendingIntent that can be used to view the file externally.
            Intent viewIntent = createViewIntentForUri(contentUri, mimeType, null, null);
            Intent chooserIntent = Intent.createChooser(viewIntent, null);
            chooserIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            String openWithStr = context.getString(R.string.download_manager_open_with);

            // TODO(crbug.com/40262179): PendingIntents are no longer allowed to be both
            // mutable and implicit. Since this must be mutable, we need to set a component and then
            // remove the FLAG_ALLOW_UNSAFE_IMPLICIT_INTENT flag.
            PendingIntent pendingViewIntent =
                    PendingIntent.getActivity(
                            context,
                            0,
                            chooserIntent,
                            PendingIntent.FLAG_CANCEL_CURRENT
                                    | IntentUtils.getPendingIntentMutabilityFlag(true)
                                    | getAllowUnsafeImplicitIntentFlag());
            builder.addMenuItem(openWithStr, pendingViewIntent);
        }

        // Create a PendingIntent that shares the file with external apps.
        // If the URI is a file URI and the Android version is N or later, this will throw a
        // FileUriExposedException. In this case, we just don't add the share button.
        if (allowShareAction && !willExposeFileUri(contentUri)) {
            Bitmap shareIcon =
                    BitmapFactory.decodeResource(
                            context.getResources(), R.drawable.ic_share_white_24dp);

            // TODO(crbug.com/40262179): PendingIntents are no longer allowed to be both
            // mutable and implicit. Since this must be mutable, we need to set a component and then
            // remove the FLAG_ALLOW_UNSAFE_IMPLICIT_INTENT flag.
            PendingIntent pendingShareIntent =
                    PendingIntent.getActivity(
                            context,
                            0,
                            createShareIntent(contentUri, mimeType),
                            PendingIntent.FLAG_CANCEL_CURRENT
                                    | IntentUtils.getPendingIntentMutabilityFlag(true)
                                    | getAllowUnsafeImplicitIntentFlag());
            builder.setActionButton(
                    shareIcon, context.getString(R.string.share), pendingShareIntent, true);
        }
        // Disables Chrome share action as share is added as a custom action button.
        builder.setShareState(CustomTabsIntent.SHARE_STATE_OFF);

        // The color of the media viewer is dependent on the file type.
        int backgroundRes;
        if (isImageType(mimeType)) {
            backgroundRes = R.color.image_viewer_bg;
        } else {
            backgroundRes = R.color.media_viewer_bg;
        }
        int mediaColor = context.getColor(backgroundRes);

        // Build up the Intent further.
        Intent intent = builder.build().intent;
        intent.setPackage(context.getPackageName());
        intent.setData(contentUri);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.MEDIA_VIEWER);
        intent.putExtra(
                CustomTabIntentDataProvider.EXTRA_MEDIA_VIEWER_URL, String.valueOf(displayUri));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_ENABLE_EMBEDDED_MEDIA_EXPERIENCE, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_INITIAL_BACKGROUND_COLOR, mediaColor);
        intent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_COLOR, mediaColor);
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setClass(context, ChromeLauncherActivity.class);
        return intent;
    }

    /**
     * Creates an Intent to open the file in another app by firing an Intent to Android.
     *
     * @param fileUri Uri pointing to the file.
     * @param mimeType MIME type for the file.
     * @param originalUrl The original url of the downloaded file.
     * @param referrer Referrer of the downloaded file.
     * @return Intent that can be used to start an Activity for the file.
     */
    public static Intent createViewIntentForUri(
            @Nullable Uri fileUri,
            @Nullable String mimeType,
            @Nullable String originalUrl,
            @Nullable String referrer) {
        Intent fileIntent = new Intent(Intent.ACTION_VIEW);
        String normalizedMimeType = Intent.normalizeMimeType(mimeType);
        if (TextUtils.isEmpty(normalizedMimeType)) {
            fileIntent.setData(fileUri);
        } else {
            fileIntent.setDataAndType(fileUri, normalizedMimeType);
        }
        fileIntent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        fileIntent.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        fileIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        setOriginalUrlAndReferralExtraToIntent(fileIntent, originalUrl, referrer);
        return fileIntent;
    }

    /**
     * Adds the originating Uri and referrer extras to an intent if they are not null.
     *
     * @param intent Intent for adding extras.
     * @param originalUrl The original url of the downloaded file.
     * @param referrer Referrer of the downloaded file.
     */
    public static void setOriginalUrlAndReferralExtraToIntent(
            Intent intent, @Nullable String originalUrl, @Nullable String referrer) {
        if (originalUrl != null) {
            intent.putExtra(Intent.EXTRA_ORIGINATING_URI, Uri.parse(originalUrl));
        }
        if (referrer != null) intent.putExtra(Intent.EXTRA_REFERRER, Uri.parse(referrer));
    }

    /**
     * Determines the media type from the given MIME type.
     *
     * @param mimeType The MIME type to check.
     * @return MediaLauncherActivity.MediaType enum value for determined media type.
     */
    static boolean isMediaMIMEType(@Nullable String mimeType) {
        if (TextUtils.isEmpty(mimeType)) return false;

        String[] pieces = mimeType.toLowerCase(Locale.getDefault()).split("/");
        if (pieces.length != 2) return false;

        switch (pieces[0]) {
            case MIMETYPE_AUDIO:
            case MIMETYPE_IMAGE:
            case MIMETYPE_VIDEO:
                return true;
            default:
                return false;
        }
    }

    /** Selectively enables or disables the MediaLauncherActivity. */
    public static void updateMediaLauncherActivityEnabled() {
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK,
                MediaViewerUtils::synchronousUpdateMediaLauncherActivityEnabled);
    }

    static void synchronousUpdateMediaLauncherActivityEnabled() {
        synchronized (sMediaLauncherLock) {
            synchronousUpdateMediaLauncherActivityEnabledLocked();
        }
    }

    @GuardedBy("sMediaLauncherLock")
    private static void synchronousUpdateMediaLauncherActivityEnabledLocked() {
        Context context = ContextUtils.getApplicationContext();
        PackageManager packageManager = context.getPackageManager();
        ComponentName mediaComponentName = new ComponentName(context, MediaLauncherActivity.class);
        ComponentName audioComponentName =
                new ComponentName(
                        context, "org.chromium.chrome.browser.media.AudioLauncherActivity");

        boolean enableMedia = shouldEnableMediaLauncherActivityLocked();
        boolean enableAudio = enableMedia && !SysUtils.isLowEndDevice();
        int newMediaState =
                enableMedia
                        ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                        : PackageManager.COMPONENT_ENABLED_STATE_DISABLED;
        int newAudioState =
                enableAudio
                        ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                        : PackageManager.COMPONENT_ENABLED_STATE_DISABLED;
        // This indicates that we don't want to kill Chrome when changing component enabled
        // state.
        int flags = PackageManager.DONT_KILL_APP;

        if (packageManager.getComponentEnabledSetting(mediaComponentName) != newMediaState) {
            packageManager.setComponentEnabledSetting(mediaComponentName, newMediaState, flags);
        }
        if (packageManager.getComponentEnabledSetting(audioComponentName) != newAudioState) {
            packageManager.setComponentEnabledSetting(audioComponentName, newAudioState, flags);
        }
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        MediaLauncherActivityEnabledReason.LOW_END_DEVICE,
                MediaLauncherActivityEnabledReason.ENTERPRISE,
        MediaLauncherActivityEnabledReason.BOTH, MediaLauncherActivityEnabledReason.NEITHER
    })
    private @interface MediaLauncherActivityEnabledReason {
        int LOW_END_DEVICE = 0;
        int ENTERPRISE = 1;
        int BOTH = 2;
        int NEITHER = 3;
        int COUNT = 4;
    }

    /** Records a histogram for MediaLauncherActivity metrics. */
    public static void recordMediaLauncherActivityStarted() {
        @MediaLauncherActivityEnabledReason int reason;
        if (SysUtils.isLowEndDevice() && isEnterpriseManaged()) {
            reason = MediaLauncherActivityEnabledReason.BOTH;
        } else if (SysUtils.isLowEndDevice()) {
            reason = MediaLauncherActivityEnabledReason.LOW_END_DEVICE;
        } else if (isEnterpriseManaged()) {
            reason = MediaLauncherActivityEnabledReason.ENTERPRISE;
        } else {
            reason = MediaLauncherActivityEnabledReason.NEITHER;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "MediaLauncherActivityStarted", reason, MediaLauncherActivityEnabledReason.COUNT);
    }

    /** Force MediaLauncherActivity to be enabled for testing. */
    public static void forceEnableMediaLauncherActivityForTest() {
        synchronized (sMediaLauncherLock) {
            sIsMediaLauncherActivityForceEnabledForTest = true;
            // Synchronously update to avoid race conditions in tests.
            synchronousUpdateMediaLauncherActivityEnabledLocked();
        }
        // Register outside sMediaLauncherLock to avoid lock-order inversion with
        // ResettersForTesting, which holds its own lock while running resetters.
        ResettersForTesting.register(
                () -> {
                    synchronized (sMediaLauncherLock) {
                        sIsMediaLauncherActivityForceEnabledForTest = false;
                        synchronousUpdateMediaLauncherActivityEnabledLocked();
                    }
                });
    }

    @GuardedBy("sMediaLauncherLock")
    private static boolean shouldEnableMediaLauncherActivityLocked() {
        return sIsMediaLauncherActivityForceEnabledForTest
                || SysUtils.isLowEndDevice()
                || isEnterpriseManaged();
    }

    private static boolean isEnterpriseManaged() {

        RestrictionsManager restrictionsManager =
                (RestrictionsManager)
                        ContextUtils.getApplicationContext()
                                .getSystemService(Context.RESTRICTIONS_SERVICE);
        return restrictionsManager.hasRestrictionsProvider()
                || !restrictionsManager.getApplicationRestrictions().isEmpty();
    }

    private static Intent createShareIntent(@Nullable Uri fileUri, @Nullable String mimeType) {
        if (TextUtils.isEmpty(mimeType)) mimeType = DEFAULT_MIME_TYPE;

        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        intent.putExtra(Intent.EXTRA_STREAM, fileUri);
        intent.setType(mimeType);
        return intent;
    }

    private static boolean isImageType(@Nullable String mimeType) {
        if (TextUtils.isEmpty(mimeType)) return false;

        String[] pieces = mimeType.toLowerCase(Locale.getDefault()).split("/");
        if (pieces.length != 2) return false;

        return MIMETYPE_IMAGE.equals(pieces[0]);
    }

    private static boolean willExposeFileUri(@Nullable Uri uri) {
        assert uri != null && !uri.equals(Uri.EMPTY) : "URI is not successfully generated.";
        return ContentResolver.SCHEME_FILE.equals(uri.getScheme());
    }

    @OptIn(markerClass = BuildCompat.PrereleaseSdkCheck.class)
    private static int getAllowUnsafeImplicitIntentFlag() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            try {
                return PendingIntent.class
                        .getDeclaredField("FLAG_ALLOW_UNSAFE_IMPLICIT_INTENT")
                        .getInt(null);
            } catch (IllegalAccessException | NoSuchFieldException e) {
                assert false : "Unsafe implicit PendingIntent may fail to run.";
            }
        }
        return 0;
    }
}
