// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.intents;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.IntDef;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Modularized Intent utilities for use by other feature modules and chrome_java. */
@NullMarked
public class BrowserIntentUtils {
    /** Key to associate a startup timestamp in the uptimeMillis timebase with an intent. */
    public static final String EXTRA_STARTUP_UPTIME_MS =
            "org.chromium.chrome.browser.startup.uptime";

    /** Key to associate a startup timestamp in the elapsedRealtime timebase with an intent. */
    public static final String EXTRA_STARTUP_REALTIME_MS =
            "org.chromium.chrome.browser.startup.realtime";

    /** Alias for the ChromeLauncherActivity. */
    public static final String CHROME_LAUNCHER_ACTIVITY_CLASS_NAME =
            "com.google.android.apps.chrome.IntentDispatcher";

    /** Class name for LauncherShortcutActivity. */
    public static final String LAUNCHER_SHORTCUT_ACTIVITY_CLASS_NAME =
            "org.chromium.chrome.browser.LauncherShortcutActivity";

    /** Alias for the main launcher activity in AndroidManifest.xml. */
    public static final String MAIN_LAUNCHER_ACTIVITY_NAME = "com.google.android.apps.chrome.Main";

    /** Class name for ChromeTabbedActivity. */
    public static final String CHROME_TABBED_ACTIVITY_CLASS_NAME =
            "org.chromium.chrome.browser.ChromeTabbedActivity";

    public static final String EXTRA_PREFER_NEW = "com.android.chrome.prefer_new";
    public static final String EXTRA_OPEN_NEW_INCOGNITO_TAB =
            "com.google.android.apps.chrome.EXTRA_OPEN_NEW_INCOGNITO_TAB";
    public static final String EXTRA_OPEN_NEW_INCOGNITO_WINDOW =
            "com.google.android.apps.chrome.EXTRA_OPEN_NEW_INCOGNITO_WINDOW";
    public static final String EXTRA_TAB_LAUNCH_TYPE =
            "org.chromium.chrome.browser.tab_launch_type";
    public static final String EXTRA_DISABLE_INITIALIZE_RENDERER =
            "org.chromium.chrome.browser.disable_initialize_renderer";

    /** The tab id of the parent tab, if any. */
    public static final String EXTRA_PARENT_TAB_ID = "com.android.chrome.parent_tab_id";

    /**
     * ComponentName of the parent Activity. Can be used by an Activity launched on top of another
     * Activity (e.g. BookmarkActivity) to intent back into the Activity it sits on top of.
     */
    public static final String EXTRA_PARENT_COMPONENT =
            "org.chromium.chrome.browser.parent_component";

    /** Transition type is only set internally by a first-party app and has to be signed. */
    public static final String EXTRA_PAGE_TRANSITION_TYPE = "com.google.chrome.transition_type";

    /** Transition bookmark id is only set internally by a first-party app and has to be signed. */
    public static final String EXTRA_PAGE_TRANSITION_BOOKMARK_ID =
            "com.google.chrome.transition_bookmark_id";

    /**
     * Extra specifying additional URLs that should each be opened in a new background tab
     * immediately following the primary URL from the intent data, ordered as they should appear in
     * the tab strip. If {@link #EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP} is present and true, these
     * will be opened in a tab group with the primary tab.
     */
    public static final String EXTRA_ADDITIONAL_URLS =
            "org.chromium.chrome.browser.additional_urls";

    /**
     * Extra specifying that additional urls opened should be part of a tab group parented to the
     * root url of the intent. Only valid if EXTRA_ADDITIONAL_URLS is present.
     */
    public static final String EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP =
            "org.chromium.chrome.browser.open_additional_urls_in_tab_group";

    /** Extra specifying the title of the tab group to be created. */
    public static final String EXTRA_TAB_GROUP_TITLE =
            "org.chromium.chrome.browser.tab_group_title";

    /**
     * For multi-window, passes the id of the window. On Android S, this is synonymous with the id
     * of 'activity instance' among multiple instances that can be chosen on instance switcher UI,
     * ranging from 0 ~ max_instances - 1. -1 for an invalid id.
     */
    public static final String EXTRA_WINDOW_ID = "org.chromium.chrome.browser.window_id";

    public static final String EXTRA_TAB_OPEN_TYPE =
            "com.google.android.apps.chrome.EXTRA_TAB_OPEN_TYPE";

    @IntDef({
        TabOpenType.OPEN_NEW_TAB,
        TabOpenType.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB,
        TabOpenType.REUSE_APP_ID_MATCHING_TAB_ELSE_NEW_TAB,
        TabOpenType.CLOBBER_CURRENT_TAB,
        TabOpenType.BRING_TAB_TO_FRONT,
        TabOpenType.OPEN_NEW_INCOGNITO_TAB,
        TabOpenType.REUSE_TAB_MATCHING_ID_ELSE_NEW_TAB,
        TabOpenType.BRING_TAB_GROUP_TO_FRONT,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabOpenType {
        int OPEN_NEW_TAB = 0;
        // Tab is reused only if the URLs perfectly match.
        int REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB = 1;
        // Tab is reused only if there's an existing tab opened by the same app ID.
        int REUSE_APP_ID_MATCHING_TAB_ELSE_NEW_TAB = 2;
        int CLOBBER_CURRENT_TAB = 3;
        int BRING_TAB_TO_FRONT = 4;
        // Opens a new incognito tab.
        int OPEN_NEW_INCOGNITO_TAB = 5;
        // Tab is reused only if the tab ID exists (tab ID is specified with the integer extra
        // REUSE_TAB_MATCHING_ID_STRING), and if the tab matches either the requested URL, or
        // the URL provided in the REUSE_TAB_ORIGINAL_URL_STRING extra.
        // Otherwise, the URL is opened in a new tab. REUSE_TAB_ORIGINAL_URL_STRING can be used if
        // the intent url is a result of a redirect, so that a tab pointing at the original URL can
        // be reused.
        int REUSE_TAB_MATCHING_ID_ELSE_NEW_TAB = 6;
        // Bring a tab group to the foreground and open the tab group dialog on suggestion click.
        int BRING_TAB_GROUP_TO_FRONT = 7;

        String REUSE_TAB_MATCHING_ID_STRING = "REUSE_TAB_MATCHING_ID";
        String REUSE_TAB_ORIGINAL_URL_STRING = "REUSE_TAB_ORIGINAL_URL";
    }

    /**
     * Start activity for the given trusted Intent.
     *
     * <p>To make sure the intent is not dropped by Chrome, we send along an authentication token to
     * identify ourselves as a trusted sender.
     *
     * @param context The {@link Context} used to start the activity, or null to use the application
     *     context.
     * @param intent The intent to launch. Must include {@link Intent#FLAG_ACTIVITY_NEW_TASK}.
     */
    public static void startActivityForTrustedIntent(@Nullable Context context, Intent intent) {
        startActivityForTrustedIntentInternal(context, intent, /* componentClassName= */ null);
    }

    /**
     * Start activity for the given trusted Intent, setting an explicit component class name in
     * Chrome's package.
     *
     * @param context The {@link Context} used to start the activity, or null to use the application
     *     context.
     * @param intent The intent to launch. Must include {@link Intent#FLAG_ACTIVITY_NEW_TASK}.
     * @param componentClassName Component class name in Chrome's package to set on the copied
     *     intent.
     */
    public static void startActivityForTrustedIntentWithComponent(
            @Nullable Context context, Intent intent, String componentClassName) {
        startActivityForTrustedIntentInternal(context, intent, componentClassName);
    }

    private static void startActivityForTrustedIntentInternal(
            @Nullable Context context, Intent intent, @Nullable String componentClassName) {
        Context appContext = context == null ? ContextUtils.getApplicationContext() : context;
        // The caller might want to reuse the Intent, so we'll use a copy.
        Intent copiedIntent = new Intent(intent);

        if (componentClassName != null) {
            assert copiedIntent.getComponent() == null;
            // Specify the exact component that will handle creating a new tab. This allows
            // specifying URLs that are not exposed in the intent filters (i.e. chrome://).
            copiedIntent.setComponent(
                    new ComponentName(appContext.getPackageName(), componentClassName));
        }

        // Because we are starting this activity from the application context, we need
        // FLAG_ACTIVITY_NEW_TASK on pre-N versions of Android. On N+ we can get away with
        // specifying a task ID or not specifying an options bundle.
        assert (copiedIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0;
        IntentUtils.addTrustedIntentExtras(copiedIntent);
        appContext.startActivity(copiedIntent);
    }

    /**
     * Specify the proper non-.Main-aliased Chrome Activity for the given component.
     *
     * @param intent The intent to set the component for.
     * @param component The client generated component to be validated.
     */
    public static void setNonAliasedComponentForMainBrowsingActivity(
            Intent intent, ComponentName component) {
        Context appContext = ContextUtils.getApplicationContext();
        if (!TextUtils.equals(component.getPackageName(), appContext.getPackageName())) {
            return;
        }
        if (TextUtils.equals(component.getClassName(), MAIN_LAUNCHER_ACTIVITY_NAME)) {
            // Keep in sync with the activities that the .Main alias points to in
            // AndroidManifest.xml.
            intent.setClassName(appContext, CHROME_TABBED_ACTIVITY_CLASS_NAME);
        } else {
            intent.setComponent(component);
        }
    }

    /**
     * Adds the current realtime and uptime timestamps to an intent.
     *
     * <p>To track page load time, this needs to be called as close as possible to the entry point
     * in a launcher Activity.
     *
     * <p>If these timestamps are not present, it means the intent was sent directly to the target
     * Activity. In this case, if measuring relative to Activity startup, consider using
     * AsyncInitializationActivity#getOnCreateTimestampMs().
     */
    public static void addLauncherTimestampsToIntent(Intent intent) {
        intent.putExtra(EXTRA_STARTUP_REALTIME_MS, SystemClock.elapsedRealtime());
        intent.putExtra(EXTRA_STARTUP_UPTIME_MS, SystemClock.uptimeMillis());
    }

    /**
     * @return the startup timestamp associated with an intent in the elapsedRealtime timebase, or
     *     -1.
     */
    public static long getLaunchedRealtimeMillis(Intent intent) {
        return intent.getLongExtra(EXTRA_STARTUP_REALTIME_MS, -1);
    }

    /**
     * @return the startup timestamp associated with an intent in the uptimeMillis timebase, or -1.
     */
    public static long getLaunchedUptimeMillis(Intent intent) {
        return intent.getLongExtra(EXTRA_STARTUP_UPTIME_MS, -1);
    }
}
