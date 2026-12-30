// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chromecast.shell;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.content_public.browser.WebContents;

/**
 * The Java component of CastContentWindowAndroid. This class is responsible for starting, stopping
 * and monitoring CastWebContentsActivity.
 *
 * <p>See chromecast/browser/cast_content_window_android.* for the native half.
 */
@JNINamespace("chromecast")
public class CastContentWindowAndroid
        implements CastWebContentsComponent.OnComponentClosedHandler,
                CastWebContentsComponent.SurfaceEventHandler {
    @JniType("::chromecast::CastContentWindowAndroid")
    interface NativeCastContentWindowAndroid extends JniTypeToken {}

    private static final String TAG = "CastContentWindow";

    // Note: CastContentWindowAndroid may outlive the native object. The native
    // ref should be checked that it is not null before it is used.
    private JniRawPtr<NativeCastContentWindowAndroid> mNativeCastContentWindowAndroid;
    private final String mSessionId;
    private final CastWebContentsComponent mComponent;

    private boolean mScreenAccess;
    private CastWebContentsComponent.StartParams mStartParams;

    private static int sInstanceId = 1;

    @SuppressWarnings("unused")
    @CalledByNative
    static CastContentWindowAndroid create(
            JniRawPtr<NativeCastContentWindowAndroid> nativeCastContentWindowAndroid,
            boolean enableTouchInput,
            boolean turnOnScreen,
            boolean keepScreenOn,
            @JniType("std::string") String sessionId) {
        return new CastContentWindowAndroid(
                nativeCastContentWindowAndroid,
                enableTouchInput,
                turnOnScreen,
                keepScreenOn,
                sessionId);
    }

    private CastContentWindowAndroid(
            JniRawPtr<NativeCastContentWindowAndroid> nativeCastContentWindowAndroid,
            boolean enableTouchInput,
            boolean turnOnScreen,
            boolean keepScreenOn,
            String sessionId) {
        mNativeCastContentWindowAndroid = nativeCastContentWindowAndroid;
        mSessionId = sessionId;
        Log.i(
                TAG,
                "Cast content window created: instanceId=%d, sessionId=%s",
                sInstanceId++,
                mSessionId);
        mComponent =
                new CastWebContentsComponent(
                        sessionId, this, this, enableTouchInput, turnOnScreen, keepScreenOn);
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void createWindowForWebContents(
            @JniType("content::WebContents*") WebContents webContents,
            boolean shouldRequestAudioFocus) {
        Log.d(
                TAG,
                "Creating window for WebContents: sessionId=%s, audioFocus=%b",
                mSessionId,
                shouldRequestAudioFocus);
        mStartParams =
                new CastWebContentsComponent.StartParams(webContents, shouldRequestAudioFocus);
        maybeStartComponent();
    }

    private void maybeStartComponent() {
        if (mStartParams == null || !mScreenAccess) return;
        mComponent.start(mStartParams);
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void grantScreenAccess() {
        Log.d(TAG, "Granting screen access: sessionId=%s", mSessionId);
        mScreenAccess = true;
        maybeStartComponent();
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void revokeScreenAccess() {
        Log.d(TAG, "Revoking screen access: sessionId=%s", mSessionId);
        mComponent.stop();
        mScreenAccess = false;
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void enableTouchInput(boolean enabled) {
        mComponent.enableTouchInput(enabled);
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void onNativeDestroyed() {
        assert mNativeCastContentWindowAndroid != null;
        mNativeCastContentWindowAndroid.release();
        mNativeCastContentWindowAndroid = null;

        // Note: there is a potential race condition when this function is called after
        // createWindowForWebContents. If the stop intent is received after the start intent but
        // before onCreate, the activity won't shutdown.
        // TODO(derekjchow): Add a unittest to check this behaviour. Also consider using
        // Instrumentation.startActivitySync to guarentee onCreate is run.

        Log.d(TAG, "Native window destroyed: sessionId=%s", mSessionId);
        mComponent.stop();
        mComponent.destroy();
    }

    @Override
    public void onComponentClosed() {
        Log.d(TAG, "Component closed: sessionId=%s", mSessionId);
        if (mNativeCastContentWindowAndroid != null) {
            CastContentWindowAndroidJni.get().onActivityStopped(mNativeCastContentWindowAndroid);
        }
    }

    @Override
    public void onVisibilityChange(int visibilityType) {
        Log.d(TAG, "Visiblity changed: sessionId=%s, visibility=%d", mSessionId, visibilityType);
        if (mNativeCastContentWindowAndroid != null) {
            CastContentWindowAndroidJni.get()
                    .onVisibilityChange(mNativeCastContentWindowAndroid, visibilityType);
        }
    }

    @NativeMethods
    interface Natives {
        void onActivityStopped(JniPtr<NativeCastContentWindowAndroid> self);

        void onVisibilityChange(JniPtr<NativeCastContentWindowAndroid> self, int visibilityType);
    }
}
