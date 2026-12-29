// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chromecast.shell;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import androidx.localbroadcastmanager.content.LocalBroadcastManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.content_public.browser.WebContents;

/**
 * Utils for creating and handling intents used by {@link CastWebContentsComponent} and classes
 * communicate with it.
 */
public class CastWebContentsIntentUtils {
    private static final String TAG = "CastWebUtil";

    static final String ACTION_DATA_SCHEME = "cast";
    static final String ACTION_DATA_AUTHORITY = "webcontents";

    /**
     * Action type of intent from Android to cast app to notify the stop event of
     * CastWebContentsActivity.
     */
    static final String ACTION_ACTIVITY_STOPPED =
            "com.google.android.apps.castshell.intent.action.ACTIVITY_STOPPED";

    /**
     * Action type of intent from Android to cast app to notify the visibility change of cast app in
     * an Android app.
     */
    public static final String ACTION_ON_VISIBILITY_CHANGE =
            "com.google.android.apps.castshell.intent.action.ON_VISIBILITY_CHANGE";

    /**
     * Action type of intent from CastWebContentsComponent to notify CastWebContentsActivity that
     * touch should be enabled.
     */
    public static final String ACTION_ENABLE_TOUCH_INPUT =
            "com.google.android.apps.castshell.intent.action.ENABLE_TOUCH_INPUT";

    /**
     * Action type of inten from CastWebContentsActivity to notify CastWebContentsComponent whether
     * the activity is created.
     */
    public static final String ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE =
            "com.google.android.apps.castshell.intent.action.ON_ACTIVITY_STARTED_BY_CAST_CORE";

    /** Key of extra value in an intent, the value is a URI of cast://webcontents/<instanceId> */
    static final String INTENT_EXTRA_URI = "content_uri";

    /** Key of extra value of the intent to start a web content, value is app ID of cast app */
    static final String INTENT_EXTRA_APP_ID = "content_app_id";

    /** Key of extra value of the intent to start a web content, value is session ID of cast app */
    static final String INTENT_EXTRA_SESSION_ID = "content_session_id";

    /**
     * Key of extra value of the intent to start a web content, value is true if cast app supports
     * touch input.
     */
    static final String INTENT_EXTRA_TOUCH_INPUT_ENABLED =
            "com.google.android.apps.castshell.intent.extra.ENABLE_TOUCH";

    /** Key of extra indicating whether PiP is allowed. */
    static final String INTENT_EXTRA_ALLOW_PICTURE_IN_PICTURE =
            "com.google.android.apps.castshell.intent.extra.ALLOW_PICTURE_IN_PICTURE";

    /** Key of extra indicating whether media is playing. */
    static final String INTENT_EXTRA_MEDIA_PLAYING =
            "com.google.android.apps.castshell.intent.extra.MEDIA_PLAYING";

    /**
     * Key of extra value of the intent to start a web content, value is true is if cast app is a
     * remote control app.
     */
    static final String INTENT_EXTRA_SHOULD_REQUEST_AUDIO_FOCUS =
            "com.google.android.apps.castshell.intent.extra.SHOULD_REQUEST_AUDIO_FOCUS";

    /**
     * Key for extra value for intent to start web contents. true if the app should turn on the
     * display.
     */
    static final String INTENT_EXTRA_TURN_ON_SCREEN =
            "com.google.android.apps.castshell.intent.extra.TURN_ON_SCREEN";

    /**
     * Key for extra value fot intent to start web contents. true if the app should keep the screen
     * on.
     */
    static final String INTENT_EXTRA_KEEP_SCREEN_ON =
            "com.google.android.apps.castshell.intent.extra.KEEP_SCREEN_ON";

    /**
     * Key of extra value of the intent ACTION_REQUEST_VISIBILITY, value is visibility priority
     * (int).
     */
    static final String INTENT_EXTRA_VISIBILITY_PRIORITY =
            "com.google.android.apps.castshell.intent.extra.content_visibility_priority";

    /**
     * Key of extra value of the intent ACTION_ON_VISIBILITY_CHANGE, value is visibility type (int).
     */
    private static final String INTENT_EXTRA_VISIBILITY_TYPE =
            "com.google.android.apps.castshell.intent.extra.VISIBILITY_TYPE";

    /**
     * Key for extra value for intent to start web contents. true if the start call is from cast
     * core.
     */
    static final String INTENT_EXTRA_FROM_CAST_CORE =
            "com.google.android.apps.castshell.intent.extra.FROM_CAST_CORE";

    @VisibilityType static final int VISIBITY_TYPE_UNKNOWN = VisibilityType.UNKNOWN;
    @VisibilityType static final int VISIBITY_TYPE_FULL_SCREEN = VisibilityType.FULL_SCREEN;
    @VisibilityType static final int VISIBITY_TYPE_PARTIAL_OUT = VisibilityType.PARTIAL_OUT;
    @VisibilityType static final int VISIBITY_TYPE_HIDDEN = VisibilityType.HIDDEN;

    @VisibilityType
    static final int VISIBITY_TYPE_TRANSIENTLY_HIDDEN = VisibilityType.TRANSIENTLY_HIDDEN;

    // CastWebContentsSurfaceHelper -> CastWebContentsComponent.Receiver
    // -> CastContentWindowAndroid
    public static Intent onActivityStopped(String instanceId) {
        Intent intent = new Intent(ACTION_ACTIVITY_STOPPED, getInstanceUri(instanceId));
        return intent;
    }

    // CastWebContentsActivity -> CastWebContentsComponent.Receiver -> CastContentWindowAndroid
    public static Intent onVisibilityChange(String instanceId, @VisibilityType int visibilityType) {
        return onVisibilityChange(getInstanceUri(instanceId), visibilityType);
    }

    private static Intent onVisibilityChange(Uri uri, @VisibilityType int visibilityType) {
        Log.d(TAG, "onVisibilityChange with uri:%s type:%d", uri, visibilityType);

        Intent intent = new Intent(ACTION_ON_VISIBILITY_CHANGE, uri);
        intent.putExtra(INTENT_EXTRA_VISIBILITY_TYPE, visibilityType);
        return intent;
    }

    // Used by intent of ACTION_ON_VISIBILITY_CHANGE
    @VisibilityType
    public static int getVisibilityType(Intent in) {
        return in.getIntExtra(INTENT_EXTRA_VISIBILITY_TYPE, 0);
    }

    public static boolean isIntentOfActivityStopped(Intent in) {
        return in.getAction().equals(ACTION_ACTIVITY_STOPPED);
    }

    public static boolean isIntentOfVisibilityChange(Intent in) {
        return in.getAction().equals(ACTION_ON_VISIBILITY_CHANGE);
    }

    // CastWebContentsComponent.Receiver -> CastWebContentsActivity
    public static Intent requestStartCastActivity(
            WebContents webContents,
            boolean enableTouch,
            boolean shouldRequestAudioFocus,
            boolean turnOnScreen,
            boolean keepScreenOn,
            String instanceId) {
        WebContentsRegistry.addWebContents(instanceId, webContents);
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        null,
                        ContextUtils.getApplicationContext(),
                        CastWebContentsActivity.class);
        intent.putExtra(INTENT_EXTRA_URI, getInstanceUri(instanceId).toString());
        intent.putExtra(INTENT_EXTRA_SESSION_ID, instanceId);
        intent.putExtra(INTENT_EXTRA_TOUCH_INPUT_ENABLED, enableTouch);
        intent.putExtra(INTENT_EXTRA_TURN_ON_SCREEN, turnOnScreen);
        intent.putExtra(INTENT_EXTRA_KEEP_SCREEN_ON, keepScreenOn);
        intent.putExtra(INTENT_EXTRA_SHOULD_REQUEST_AUDIO_FOCUS, shouldRequestAudioFocus);
        intent.addFlags(
                Intent.FLAG_ACTIVITY_NEW_TASK
                        | Intent.FLAG_ACTIVITY_SINGLE_TOP
                        | Intent.FLAG_ACTIVITY_NO_ANIMATION
                        | Intent.FLAG_ACTIVITY_TASK_ON_HOME
                        | Intent.FLAG_ACTIVITY_NO_USER_ACTION);
        return intent;
    }

    // CastWebContentsComponent.Delegate -> CastWebContentsSurfaceHelper
    public static Intent requestStopWebContents(String instanceId) {
        WebContentsRegistry.removeWebContents(instanceId);
        Intent intent = new Intent(CastIntents.ACTION_STOP_WEB_CONTENT);
        intent.putExtra(INTENT_EXTRA_URI, getInstanceUri(instanceId).toString());
        return intent;
    }

    // Used by ACTION_VIEW
    public static String getSessionId(Bundle bundle) {
        if (bundle == null) return null;
        return bundle.getString(INTENT_EXTRA_SESSION_ID);
    }

    // Used by ACTION_VIEW
    public static String getSessionId(Intent in) {
        if (in == null || in.getExtras() == null) return null;
        return getSessionId(in.getExtras());
    }

    // Used by ACTION_VIEW
    public static WebContents getWebContents(Bundle bundle) {
        if (bundle == null) return null;
        String sessionId = bundle.getString(INTENT_EXTRA_SESSION_ID);
        return WebContentsRegistry.getWebContents(sessionId);
    }

    // Used by ACTION_VIEW
    public static WebContents getWebContents(Intent in) {
        if (in == null || in.getExtras() == null) return null;
        return getWebContents(in.getExtras());
    }

    // Used by ACTION_VIEW
    public static String getUriString(Bundle bundle) {
        if (bundle == null) return null;
        return bundle.getString(INTENT_EXTRA_URI);
    }

    // Used by ACTION_VIEW
    public static String getUriString(Intent in) {
        if (in == null || in.getExtras() == null) return null;
        return getUriString(in.getExtras());
    }

    // Used by ACTION_VIEW
    public static boolean isTouchable(Bundle bundle) {
        if (bundle == null) return false;
        return bundle.getBoolean(INTENT_EXTRA_TOUCH_INPUT_ENABLED);
    }

    // Used by ACTION_VIEW
    public static boolean isTouchable(Intent in) {
        if (in == null || in.getExtras() == null) return false;
        return isTouchable(in.getExtras());
    }

    // Used by ACTION_VIEW
    public static boolean shouldRequestAudioFocus(Bundle bundle) {
        if (bundle == null) return false;
        return bundle.getBoolean(INTENT_EXTRA_SHOULD_REQUEST_AUDIO_FOCUS);
    }

    // Used by ACTION_VIEW
    public static boolean shouldRequestAudioFocus(Intent in) {
        if (in == null || in.getExtras() == null) return false;
        return shouldRequestAudioFocus(in.getExtras());
    }

    // Used by ACTION_VIEW
    public static boolean shouldTurnOnScreen(Intent intent) {
        return intent.getBooleanExtra(INTENT_EXTRA_TURN_ON_SCREEN, true);
    }

    // Used by ACTION_VIEW and ACTION_SHOW_WEB_CONTENT
    public static boolean shouldKeepScreenOn(Intent intent) {
        return intent.getBooleanExtra(INTENT_EXTRA_KEEP_SCREEN_ON, false);
    }

    // CastWebContentsComponent -> CastWebContentsSurfaceHelper
    public static Intent enableTouchInput(String instanceId, boolean enabled) {
        Intent intent = new Intent(ACTION_ENABLE_TOUCH_INPUT);
        intent.putExtra(INTENT_EXTRA_URI, getInstanceUri(instanceId).toString());
        intent.putExtra(INTENT_EXTRA_TOUCH_INPUT_ENABLED, enabled);
        return intent;
    }

    // CastWebContentsActivity -> CastWebContentsComponent
    public static Intent onActivityStartedByCastCore() {
        return new Intent(ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE);
    }

    public static boolean isIntentOfActivityStartedByCastCore(Intent in) {
        return in.getAction().equals(ACTION_ON_ACTIVITY_STARTED_BY_CAST_CORE);
    }

    public static boolean isIntentFromCastCore(Intent intent) {
        return intent.getBooleanExtra(INTENT_EXTRA_FROM_CAST_CORE, false);
    }

    public static Uri getInstanceUri(String instanceId) {
        Uri instanceUri =
                new Uri.Builder()
                        .scheme(ACTION_DATA_SCHEME)
                        .authority(ACTION_DATA_AUTHORITY)
                        .path(instanceId)
                        .build();
        return instanceUri;
    }

    static LocalBroadcastManager getLocalBroadcastManager() {
        return LocalBroadcastManager.getInstance(ContextUtils.getApplicationContext());
    }
}
