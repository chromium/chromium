// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.webapk.lib.common.WebApkConstants.WEBAPK_PACKAGE_PREFIX;
import static org.chromium.webapk.lib.common.WebApkConstants.EXTRA_RELAUNCH;
import static org.chromium.webapk.lib.common.WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK;
import static org.chromium.webapk.lib.common.WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME;

import android.app.Activity;
import android.app.assist.AssistContent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.text.TextUtils;
import android.util.Base64;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.intents.WebappIntentUtils;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabLocator;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunFlowSequencer;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapps.ShortcutSource;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.lang.ref.WeakReference;

/**
 * Launches web apps. This was separated from the ChromeLauncherActivity because the
 * ChromeLauncherActivity is not allowed to be excluded from Android's Recents: crbug.com/41192570.
 */
@NullMarked
public class WebappLauncherActivity extends Activity {
    /**
     * Action fired when an Intent is trying to launch a WebappActivity. Never change the package
     * name or the Intents will fail to launch.
     */
    public static final String ACTION_START_WEBAPP =
            "com.google.android.apps.chrome.webapps.WebappManager.ACTION_START_WEBAPP";

    public static final String SECURE_WEBAPP_LAUNCHER =
            "org.chromium.chrome.browser.webapps.SecureWebAppLauncher";
    public static final String ACTION_START_SECURE_WEBAPP =
            "org.chromium.chrome.browser.webapps.WebappManager.ACTION_START_SECURE_WEBAPP";

    /**
     * Delay in ms for relaunching WebAPK as a result of getting intent with extra
     * {@link WebApkConstants.EXTRA_RELAUNCH}. The delay was chosen arbirtarily and seems to
     * work.
     */
    private static final int WEBAPK_LAUNCH_DELAY_MS = 20;

    private static final String TAG = "webapps";

    /** Extracted parameters from the launch intent. */
    @VisibleForTesting
    public static class LaunchData {
        public final @Nullable String id;
        public final String url;
        public final boolean isForWebApk;
        public final @Nullable String webApkPackageName;
        public final boolean isSplashProvidedByWebApk;
        public boolean isIconTrusted;

        public LaunchData(
                @Nullable String id,
                String url,
                @Nullable String webApkPackageName,
                boolean isSplashProvidedByWebApk) {
            this.id = id;
            this.url = url;
            this.isForWebApk = !TextUtils.isEmpty(webApkPackageName);
            this.webApkPackageName = webApkPackageName;
            this.isSplashProvidedByWebApk = isSplashProvidedByWebApk;
        }
    }

    /** Creates intent to relaunch WebAPK. */
    public static Intent createRelaunchWebApkIntent(
            Intent sourceIntent, @Nullable String webApkPackageName, String url) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        intent.setPackage(webApkPackageName);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NEW_DOCUMENT);
        Bundle extras = sourceIntent.getExtras();
        if (extras != null) {
            intent.putExtras(extras);
        }
        return intent;
    }

    /**
     * Brings a live WebappActivity back to the foreground if one exists for the given tab ID.
     * @param tabId ID of the Tab to bring back to the foreground.
     * @return True if a live WebappActivity was found, false otherwise.
     */
    public static boolean bringWebappToFront(int tabId) {
        WeakReference<BaseCustomTabActivity> customTabActivity =
                CustomTabLocator.findCustomTabActivityWithTabId(tabId);
        if (customTabActivity == null || customTabActivity.get() == null) return false;
        customTabActivity.get().getWebContentsDelegate().activateContents();
        return true;
    }

    /**
     * Generates parameters for the WebAPK first run experience for the given intent. Returns null
     * if the intent does not launch either a WebappLauncherActivity or a WebAPK Activity. This
     * method is slow. It makes several PackageManager calls.
     */
    public static @Nullable
            BrowserServicesIntentDataProvider maybeSlowlyGenerateWebApkIntentDataProviderFromIntent(
                    Intent fromIntent) {
        // Check for intents targeted at WebappActivity, WebappActivity0-9,
        // SameTaskWebApkActivity and WebappLauncherActivity.
        ComponentName component = fromIntent.getComponent();
        assumeNonNull(component);
        String targetActivityClassName = component.getClassName();
        if (!targetActivityClassName.startsWith(WebappActivity.class.getName())
                && !targetActivityClassName.equals(SameTaskWebApkActivity.class.getName())
                && !targetActivityClassName.equals(WebappLauncherActivity.class.getName())) {
            return null;
        }

        return WebApkIntentDataProviderFactory.create(fromIntent);
    }

    @Override
    @SuppressWarnings("UnsafeIntentLaunch")
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // Triggers UnsafeIntentLaunch lint warning. https://crbug.com/40255207
        Intent intent = IntentUtils.sanitizeIntent(getIntent());
        if (intent == null) {
            finish();
            return;
        }
        setIntent(intent);
        BrowserIntentUtils.addLauncherTimestampsToIntent(intent);

        if (WebappActionsNotificationManager.handleNotificationAction(intent)) {
            finish();
            return;
        } else if (intent.getAction() != null
                && intent.getAction().startsWith(WebappActionsNotificationManager.ACTION_PREFIX)) {
            // Catch unhandled notification intents (e.g. if the activity was garbage collected)
            // so they do not fall through to WebAPK extraction which checks for EXTRA_URL.
            finish();
            return;
        }

        ChromeWebApkHost.init();

        LaunchData launchData = extractLaunchData(intent);
        if (launchData == null || !shouldLaunchWebapp(intent, launchData)) {
            launchData = null;

            // This is not a valid WebAPK. Modify the intent so that WebApkInfo#create() (in the
            // first run logic) returns null.
            IntentUtils.safeRemoveExtra(intent, EXTRA_WEBAPK_PACKAGE_NAME);
        }

        if (shouldRelaunchWebApk(intent, launchData)) {
            relaunchWebApk(this, intent, launchData);
            return;
        }

        if (FirstRunFlowSequencer.launch(this, intent, shouldPreferLightweightFre(launchData))) {
            // Do not remove the current task. The full FRE reuses the task due to
            // android:launchMode arguments, while the LWFRE does not. So removing the task would
            // break the full FRE. The LWFRE will still clean up the task since this is the only
            // activity in the current task. See https://crbug.com/40178652 for more details.
            finish();
            return;
        }

        if (launchData != null) {
            launchWebapp(this, intent, launchData);
            return;
        }

        launchInTab(this, intent);
    }

    @Override
    public void onProvideAssistContent(AssistContent outContent) {
        super.onProvideAssistContent(outContent);
        IntentUtils.sanitizeAssistContentIntent(outContent);
    }

    /**
     * Extracts {@link LaunchData} from the passed-in intent. Does not validate whether the intent
     * is a valid webapp or WebAPK launch intent.
     */
    private static @Nullable LaunchData extractLaunchData(Intent intent) {
        String url = WebappIntentUtils.getUrl(intent);
        if (url == null) {
            return null;
        }
        String webApkPackageName = WebappIntentUtils.getWebApkPackageName(intent);
        if (!TextUtils.isEmpty(webApkPackageName)) {
            boolean isSplashProvidedByWebApk =
                    IntentUtils.safeGetBooleanExtra(intent, EXTRA_SPLASH_PROVIDED_BY_WEBAPK, false);
            String id = WebappIntentUtils.getIdForWebApkPackage(webApkPackageName);
            return new LaunchData(id, url, webApkPackageName, isSplashProvidedByWebApk);
        } else {
            String id = WebappIntentUtils.getIdForHomescreenShortcut(intent);
            return new LaunchData(
                    id, url, webApkPackageName, /* isSplashProvidedByWebApk= */ false);
        }
    }

    /**
     * Returns whether to prefer the Lightweight First Run Experience instead of the non-Lightweight
     * First Run Experience when launching the given webapp.
     */
    private static boolean shouldPreferLightweightFre(@Nullable LaunchData launchData) {
        // Use lightweight FRE for unbound WebAPKs.
        return launchData != null
                && launchData.webApkPackageName != null
                && !launchData.webApkPackageName.startsWith(WEBAPK_PACKAGE_PREFIX);
    }

    private static boolean shouldLaunchWebapp(Intent intent, LaunchData launchData) {
        Context appContext = ContextUtils.getApplicationContext();

        if (launchData.isForWebApk) {
            // The LaunchData is valid if the WebAPK package is valid and the WebAPK has an intent
            // filter for the URL.
            if (!TextUtils.isEmpty(launchData.url)) {
                assert launchData.webApkPackageName != null;
                if (WebApkValidator.canWebApkHandleUrl(
                        appContext,
                        launchData.webApkPackageName,
                        launchData.url,
                        ChromeFeatures.WebApkMinShellApkVersionValue.getValue())) {
                    return true;
                }
            }

            Log.d(
                    TAG,
                    "%s is either not a WebAPK or %s is not within the WebAPK's scope",
                    launchData.webApkPackageName,
                    launchData.url);
            return false;
        }

        // The component is not exported and can only be launched by Chrome.
        ComponentName component = intent.getComponent();
        assumeNonNull(component);
        if (component.equals(new ComponentName(appContext, SECURE_WEBAPP_LAUNCHER))) {
            launchData.isIconTrusted = true;
            return true;
        }

        if (wasIntentFromChrome(intent)) {
            launchData.isIconTrusted = true;
            return true;
        }

        String webappMac = IntentUtils.safeGetStringExtra(intent, WebappConstants.EXTRA_MAC);
        if (webappMac == null) {
            return false;
        }
        byte[] macBytes;
        try {
            macBytes = Base64.decode(webappMac, Base64.DEFAULT);
        } catch (IllegalArgumentException e) {
            return false;
        }
        String encodedIcon = IntentUtils.safeGetStringExtra(intent, WebappConstants.EXTRA_ICON);

        int verificationResult =
                WebappAuthenticator.verifyMac(launchData.url, encodedIcon, macBytes);
        if (verificationResult == WebappAuthenticator.MAC_TRUSTED) {
            launchData.isIconTrusted = true;
            return true;
        } else if (verificationResult == WebappAuthenticator.MAC_LEGACY) {
            launchData.isIconTrusted = false;
            return true;
        }
        return false;
    }

    private static void launchWebapp(
            Activity launchingActivity, Intent intent, LaunchData launchData) {
        Intent launchIntent = createIntentToLaunchForWebapp(intent, launchData);

        // Strip internal verified-data tokens so external callers cannot supply or replay them.
        WebAppLaunchHandler.stripVerifiedDataTokens(launchIntent);

        // Stash verified share data from the sanitized launch intent if present.
        boolean attachedShareGrants = false;
        if (launchData.isForWebApk && isShareIntent(intent)) {
            attachedShareGrants =
                    WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                            launchingActivity,
                            launchIntent,
                            launchIntent,
                            launchData.webApkPackageName);
        }

        WarmupManager.getInstance()
                .maybePrefetchDnsForUrlInBackground(launchingActivity, launchData.url);

        int reparentTabId = IntentHandler.getTabId(launchIntent);
        boolean started;
        try {
            started = IntentUtils.safeStartActivity(launchingActivity, launchIntent);
        } catch (SecurityException e) {
            if (!attachedShareGrants) {
                throw e;
            }
            // Intentional degrade: retry without forwarded URI read grants if a grant was revoked
            // mid-flight or the provider disallows dynamic URI grant forwarding. Keep
            // EXTRA_VERIFIED_SHARE_DATA_TOKEN intact because caller authorization already succeeded
            // and the URI may still be readable without a forwarded grant.
            Log.w(TAG, "Unable to forward shared URI grants, launching without them.", e);
            WebAppLaunchHandler.detachShareUriReadGrants(launchIntent);
            started = IntentUtils.safeStartActivity(launchingActivity, launchIntent);
        }
        if (launchData.isForWebApk && reparentTabId != Tab.INVALID_TAB_ID) {
            // Only detach the tab once the WebappActivity that adopts it has been started, so the
            // tab stays in its window if the launch fails.
            if (started) {
                WebApkReparentingHandler.getInstance().detachAndRegisterTabAndClear(reparentTabId);
            } else {
                WebApkReparentingHandler.getInstance().clear();
            }
        }
        if (IntentUtils.isIntentForNewTaskOrNewDocument(launchIntent)) {
            launchingActivity.finishAndRemoveTask();
        } else {
            launchingActivity.finish();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                launchingActivity.overridePendingTransition(0, 0);
            } else {
                launchingActivity.overridePendingTransition(0, R.anim.no_anim);
            }
        }
    }

    /**
     * Returns whether {@link sourceIntent} was sent by a WebAPK to relaunch itself.
     *
     * <p>A WebAPK sends an intent to Chrome to get relaunched when it knows it is about to get
     * killed as result of a call to PackageManager#setComponentEnabledSetting().
     */
    @Contract("_, null -> false")
    private static boolean shouldRelaunchWebApk(
            Intent sourceIntent, @Nullable LaunchData launchData) {
        return launchData != null
                && launchData.isForWebApk
                && IntentUtils.safeHasExtra(sourceIntent, EXTRA_RELAUNCH);
    }

    /** Relaunches WebAPK. */
    private static void relaunchWebApk(
            Activity launchingActivity, Intent sourceIntent, LaunchData launchData) {
        Intent launchIntent =
                createRelaunchWebApkIntent(
                        sourceIntent, launchData.webApkPackageName, launchData.url);
        launchAfterDelay(
                launchingActivity.getApplicationContext(), launchIntent, WEBAPK_LAUNCH_DELAY_MS);
        launchingActivity.finishAndRemoveTask();
    }

    /** Extracts start URL from source intent and launches URL in Chrome tab. */
    private static void launchInTab(Activity launchingActivity, Intent sourceIntent) {
        Context appContext = ContextUtils.getApplicationContext();
        String webappUrl = IntentUtils.safeGetStringExtra(sourceIntent, WebappConstants.EXTRA_URL);
        int webappSource =
                IntentUtils.safeGetIntExtra(
                        sourceIntent, WebappConstants.EXTRA_SOURCE, ShortcutSource.UNKNOWN);

        if (!TextUtils.isEmpty(webappUrl)) {
            Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(webappUrl));
            launchIntent.setClassName(
                    appContext.getPackageName(), ChromeLauncherActivity.class.getName());
            launchIntent.putExtra(WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, true);
            launchIntent.putExtra(WebappConstants.EXTRA_SOURCE, webappSource);
            launchIntent.setFlags(
                    Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NEW_DOCUMENT);

            Log.e(TAG, "Shortcut (%s) opened in Chrome.", webappUrl);

            IntentUtils.safeStartActivity(appContext, launchIntent);
        }
        launchingActivity.finishAndRemoveTask();
    }

    /**
     * Checks whether or not the intent was sent by Chrome.
     *
     * <p>The intent verification is used to confirm that the request to launch Chrome into a full
     * screen Activity was initiated by Chrome.
     *
     * @param intent The intent to verify.
     * @return Whether the intent sender was Chrome.
     */
    private static boolean wasIntentFromChrome(Intent intent) {
        return IntentHandler.wasIntentSenderChrome(intent);
    }

    /** Returns the class name of the {@link WebappActivity} subclass to launch. */
    private static String selectWebappActivitySubclass(LaunchData launchData) {
        return launchData.isSplashProvidedByWebApk
                ? SameTaskWebApkActivity.class.getName()
                : WebappActivity.class.getName();
    }

    /** Returns intent to launch for the web app. */
    @VisibleForTesting
    public static Intent createIntentToLaunchForWebapp(Intent intent, LaunchData launchData) {
        String launchActivityClassName = selectWebappActivitySubclass(launchData);

        Intent launchIntent = new Intent();
        launchIntent.setClassName(ContextUtils.getApplicationContext(), launchActivityClassName);
        launchIntent.setAction(Intent.ACTION_VIEW);

        // Firing intents with the exact same data should relaunch a particular Activity.
        launchIntent.setData(Uri.parse(WebappActivity.WEBAPP_SCHEME + "://" + launchData.id));

        if (launchData.isForWebApk) {
            WebappIntentUtils.copyWebApkLaunchIntentExtras(intent, launchIntent);
            int reparentTabId =
                    WebApkReparentingHandler.getInstance().getTabIdForReparenting(intent);
            if (reparentTabId != Tab.INVALID_TAB_ID) {
                // WebAPK launches always have an ID, see extractLaunchData().
                assert launchData.id != null;
                if (CustomTabLocator.findRunningWebappActivityWithId(launchData.id) != null) {
                    // A running WebappActivity may receive this launch in onNewIntent(), which
                    // doesn't adopt reparented tabs, so launch it without reparenting instead.
                    WebApkReparentingHandler.getInstance().clear();
                } else {
                    IntentHandler.setTabId(launchIntent, reparentTabId);
                    launchIntent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);
                    IntentUtils.addTrustedIntentExtras(launchIntent);
                }
            }
        } else {
            WebappIntentUtils.copyWebappLaunchIntentExtras(intent, launchIntent);
            if (!launchData.isIconTrusted) {
                launchIntent.removeExtra(WebappConstants.EXTRA_ICON);
            }
            launchIntent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, launchData.isIconTrusted);
        }

        // Setting FLAG_ACTIVITY_CLEAR_TOP handles 2 edge cases:
        // - If a legacy PWA is launching from a notification, we want to ensure that the URL being
        // launched is the URL in the intent. If a paused WebappActivity exists for this id,
        // then by default it will be focused and we have no way of sending the desired URL to
        // it (the intent is swallowed). As a workaround, set the CLEAR_TOP flag to ensure that
        // the existing Activity handles an update via onNewIntent().
        // - If a WebAPK is having a CustomTabActivity on top of it in the same Task, and user
        // clicks a link to takes them back to the scope of a WebAPK, we want to destroy the
        // CustomTabActivity activity and go back to the WebAPK activity. It is intentional that
        // Custom Tab will not be reachable with a back button.
        if (launchData.isSplashProvidedByWebApk) {
            int flags = Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_FORWARD_RESULT;
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) {
                flags |= Intent.FLAG_ACTIVITY_NO_ANIMATION;
            }
            launchIntent.setFlags(flags);
        } else {
            launchIntent.setFlags(
                    Intent.FLAG_ACTIVITY_NEW_TASK
                            | Intent.FLAG_ACTIVITY_NEW_DOCUMENT
                            | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        }

        return launchIntent;
    }

    /** Launches intent after a delay. */
    private static void launchAfterDelay(Context appContext, Intent intent, int launchDelayMs) {
        new Handler()
                .postDelayed(
                        () -> IntentUtils.safeStartActivity(appContext, intent), launchDelayMs);
    }

    private static boolean isShareIntent(Intent intent) {
        return Intent.ACTION_SEND.equals(intent.getAction())
                || Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction())
                || !TextUtils.isEmpty(
                        IntentUtils.safeGetStringExtra(
                                intent,
                                WebApkConstants
                                        .EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
    }
}
