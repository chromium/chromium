// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import android.app.Activity;
import android.content.pm.ActivityInfo;
import android.view.View;
import android.view.ViewGroup;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;

/** Java wrapper for C++ GlicTestEnvironment. */
@JNINamespace("glic")
@NullMarked
public class GlicTestEnvironmentAndroid {
    private static final String EXTERNAL_FOCUS_PROBE_TAG = "glic_external_focus_probe";

    private final JniRawPtr<NativeGlicTestEnvironmentAndroid> mNativeGlicTestEnvironmentAndroid;

    public GlicTestEnvironmentAndroid() {
        mNativeGlicTestEnvironmentAndroid = GlicTestEnvironmentAndroidJni.get().init();
    }

    @CalledByNative
    public static void setActivityOrientation(
            @JniType("content::WebContents*") @Nullable WebContents webContents, int orientation) {
        if (webContents == null) return;
        WindowAndroid window = webContents.getTopLevelNativeWindow();
        if (window == null) return;
        var weakActivity = window.getActivity();
        if (weakActivity == null) return;
        Activity activity = weakActivity.get();
        if (activity == null) return;
        activity.setRequestedOrientation(
                orientation == 0
                        ? ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                        : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
    }

    @CalledByNative
    public static boolean focusExternalAndroidView(
            @JniType("content::WebContents*") @Nullable WebContents webContents) {
        if (webContents == null) return false;
        WindowAndroid window = webContents.getTopLevelNativeWindow();
        if (window == null) return false;
        var weakActivity = window.getActivity();
        if (weakActivity == null) return false;
        Activity activity = weakActivity.get();
        if (activity == null) return false;
        ViewGroup content = activity.findViewById(android.R.id.content);
        if (content == null) return false;
        View probe = content.findViewWithTag(EXTERNAL_FOCUS_PROBE_TAG);
        if (probe == null) {
            probe = new View(activity);
            probe.setTag(EXTERNAL_FOCUS_PROBE_TAG);
            probe.setFocusable(true);
            probe.setFocusableInTouchMode(true);
            content.addView(probe, new ViewGroup.LayoutParams(1, 1));
        }
        return probe.requestFocus() && probe.hasFocus();
    }

    public void destroy() {
        GlicTestEnvironmentAndroidJni.get().destroy(mNativeGlicTestEnvironmentAndroid);
        mNativeGlicTestEnvironmentAndroid.release();
    }

    public String getURL(String path) {
        return GlicTestEnvironmentAndroidJni.get().getURL(mNativeGlicTestEnvironmentAndroid, path);
    }

    public boolean isWebClientConnected() {
        return GlicTestEnvironmentAndroidJni.get()
                .isWebClientConnected(mNativeGlicTestEnvironmentAndroid);
    }

    public @Nullable WebContents getGuestWebContents() {
        return GlicTestEnvironmentAndroidJni.get()
                .getGuestWebContents(mNativeGlicTestEnvironmentAndroid);
    }

    /**
     * Sets whether newly created profiles have completed the Glic FRE. Must be called before
     * initializing the profile.
     */
    public void setFreCompletedForNewProfiles(boolean completed) {
        GlicTestEnvironmentAndroidJni.get()
                .setFreCompletedForNewProfiles(mNativeGlicTestEnvironmentAndroid, completed);
    }

    /** Returns whether the given profile has completed the Glic FRE. */
    public boolean isProfileFreCompleted(Profile profile) {
        return GlicTestEnvironmentAndroidJni.get()
                .isProfileFreCompleted(mNativeGlicTestEnvironmentAndroid, profile);
    }

    @JniType("::glic::GlicTestEnvironmentAndroid")
    interface NativeGlicTestEnvironmentAndroid extends JniTypeToken {}

    @NativeMethods
    interface Natives {
        JniRawPtr<NativeGlicTestEnvironmentAndroid> init();

        void destroy(JniPtr<NativeGlicTestEnvironmentAndroid> self);

        @JniType("std::string")
        String getURL(
                JniPtr<NativeGlicTestEnvironmentAndroid> self, @JniType("std::string") String path);

        boolean isWebClientConnected(JniPtr<NativeGlicTestEnvironmentAndroid> self);

        @JniType("content::WebContents*")
        @Nullable WebContents getGuestWebContents(JniPtr<NativeGlicTestEnvironmentAndroid> self);

        void setFreCompletedForNewProfiles(
                JniPtr<NativeGlicTestEnvironmentAndroid> self, boolean completed);

        boolean isProfileFreCompleted(
                JniPtr<NativeGlicTestEnvironmentAndroid> self,
                @JniType("Profile*") Profile profile);
    }
}
