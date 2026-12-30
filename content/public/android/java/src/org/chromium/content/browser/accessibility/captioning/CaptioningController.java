// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility.captioning;

import static org.chromium.build.NullUtil.assertNonNull;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.UserData;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

/** Sends notification when platform closed caption settings have changed. */
@JNINamespace("content")
@NullMarked
public class CaptioningController
        implements SystemCaptioningBridge.SystemCaptioningBridgeListener, UserData {
    private static final Class<CaptioningController> USER_DATA_KEY = CaptioningController.class;

    private final SystemCaptioningBridge mSystemCaptioningBridge;
    private @Nullable WebContents mWebContents;

    /** Returns the CaptioningController for the given WebContents. */
    public static CaptioningController fromWebContents(WebContents webContents) {
        return assertNonNull(
                webContents.getOrSetUserData(USER_DATA_KEY, CaptioningController::new));
    }

    @CalledByNative
    private static @Nullable CaptioningController getFromWebContents(
            @JniType("content::WebContents*") WebContents webContents) {
        if (webContents == null) return null;
        return webContents.getOrSetUserData(USER_DATA_KEY, /* userDataFactory= */ null);
    }

    private CaptioningController(WebContents webContents) {
        mWebContents = webContents;
        mSystemCaptioningBridge = CaptioningBridge.getInstance();
        CaptioningControllerJni.get().init(webContents);
    }

    @Override
    public void destroy() {
        mWebContents = null;
        stopListening();
    }

    @CalledByNative
    private void onRenderProcessChange() {
        // Immediately sync closed caption settings to the new render process.
        mSystemCaptioningBridge.syncToListener(this);
    }

    @Override
    public void onSystemCaptioningChanged(TextTrackSettings settings) {
        if (mWebContents == null || mWebContents.isDestroyed()) return;
        CaptioningControllerJni.get()
                .setTextTrackSettings(
                        mWebContents,
                        settings.getTextTracksEnabled(),
                        settings.getTextTrackBackgroundColor(),
                        settings.getTextTrackFontFamily(),
                        settings.getTextTrackFontStyle(),
                        settings.getTextTrackFontVariant(),
                        settings.getTextTrackTextColor(),
                        settings.getTextTrackTextShadow(),
                        settings.getTextTrackTextSize());
    }

    public void startListening() {
        mSystemCaptioningBridge.addListener(this);
    }

    public void stopListening() {
        mSystemCaptioningBridge.removeListener(this);
    }

    @NativeMethods
    interface Natives {
        void init(@JniType("content::WebContents*") WebContents webContents);

        void setTextTrackSettings(
                @JniType("content::WebContents*") WebContents webContents,
                boolean textTracksEnabled,
                @JniType("std::string") String textTrackBackgroundColor,
                @JniType("std::string") String textTrackFontFamily,
                @JniType("std::string") String textTrackFontStyle,
                @JniType("std::string") String textTrackFontVariant,
                @JniType("std::string") String textTrackTextColor,
                @JniType("std::string") String textTrackTextShadow,
                @JniType("std::string") String textTrackTextSize);
    }
}
