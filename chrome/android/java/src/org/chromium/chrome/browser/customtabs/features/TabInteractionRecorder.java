// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features;

import android.os.SystemClock;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Locale;

/**
 * Class used to monitor interactions for the current custom tab. This class is created in native
 * and owned by C++ object. This class has the ability to record whether the current web content has
 * seen interaction when the tab is closing, as well as the timestamp when this happens.
 *
 * <p>Note that this object's lifecycle is bounded to a {@link WebContents} but not a {@link Tab}.
 * To observe the first frame of tab load, this recorder has to attach to the web content before the
 * first navigation for the visible frame finishes, or a pre-rendered frame become active.
 */
@JNINamespace("customtabs")
@NullMarked
public class TabInteractionRecorder {
    @JniType("customtabs::TabInteractionRecorderAndroid")
    interface NativeTabInteractionRecorderAndroid extends JniTypeToken {}

    private static final String TAG = "CctInteraction";
    private static @Nullable TabInteractionRecorder sInstanceForTesting;
    private @Nullable JniRawPtr<NativeTabInteractionRecorderAndroid> mNativeTabInteractionRecorder;

    // Do not instantiate in Java.
    private TabInteractionRecorder(JniRawPtr<NativeTabInteractionRecorderAndroid> nativePtr) {
        mNativeTabInteractionRecorder = nativePtr;
    }

    @VisibleForTesting
    TabInteractionRecorder() {
        this(JniRawPtr.createForTesting(1L)); // IN-TEST
    }

    @CalledByNative
    static TabInteractionRecorder create(JniRawPtr<NativeTabInteractionRecorderAndroid> nativePtr) {
        return new TabInteractionRecorder(nativePtr);
    }

    @CalledByNative
    void onNativeDestroyed() {
        if (mNativeTabInteractionRecorder != null) {
            mNativeTabInteractionRecorder.release();
            mNativeTabInteractionRecorder = null;
        }
    }

    /**
     * Get the TabInteractionRecorder that lives in the main web contents of the given tab. Note
     * that the object might be come stale if the web contents of the given tab is swapped after
     * this function is called.
     */
    public static @Nullable TabInteractionRecorder getFromTab(Tab tab) {
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        return TabInteractionRecorderJni.get().getFromTab(tab);
    }

    /**
     * Create a TabInteractionRecorder and start observing the web contents in the given tab. If an
     * observer already exists for the tab, do nothing.
     */
    public static void createForTab(Tab tab) {
        TabInteractionRecorderJni.get().createForTab(tab);
    }

    /**
     * Notify this recorder tab is being closed. Record whether this instance has seen any
     * interaction, and the timestamp when the tab is closed, into the profile prefs. Nothing is
     * persisted for off-the-record profiles.
     *
     * <p>This class works correctly assuming there will be only one tab opened throughout the
     * lifetime of a given CCT session. If CCT ever changed into serving multiple tabs, this
     * recorder will only works for the last tab being closed.
     *
     * @param profile The profile of the closing tab.
     */
    public void onTabClosing(Profile profile) {
        long timestamp = SystemClock.uptimeMillis();
        boolean hadInteraction = hadInteraction();
        boolean hadFormInteractionInSession = hadFormInteractionInSession();
        boolean hadFormInteractionInActivePage = hadFormInteractionInActivePage();
        boolean hadNavigationInteraction = hadNavigationInteraction();

        Log.d(
                TAG,
                String.format(
                        Locale.US,
                        "timestamp=%d, TabInteractionRecorder.recordInteractions=%b",
                        timestamp,
                        hadInteraction));

        if (!profile.isOffTheRecord()) {
            PrefService prefs = UserPrefs.get(profile);
            prefs.setLong(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP, timestamp);
            prefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, hadInteraction);
        }
        RecordHistogram.recordBooleanHistogram(
                "CustomTabs.HadInteractionOnClose.Form", hadFormInteractionInSession);
        RecordHistogram.recordBooleanHistogram(
                "CustomTabs.HadInteractionOnClose.FormStillActive", hadFormInteractionInActivePage);
        RecordHistogram.recordBooleanHistogram(
                "CustomTabs.HadInteractionOnClose.Navigation", hadNavigationInteraction);
    }

    /**
     * Whether this instance has seen interactions in associated tab. Different than
     * {@link #didGetUserInteraction()}, this function returns whether user had interactions with
     * form entries, or had navigation entries by the time the method is called.
     *
     * More details see chrome/browser/android/customtabs/tab_interaction_recorder_android.h
     */
    public boolean hadInteraction() {
        return hadFormInteractionInSession() || hadNavigationInteraction();
    }

    private boolean hadFormInteractionInActivePage() {
        if (mNativeTabInteractionRecorder == null) return false;
        return TabInteractionRecorderJni.get()
                .hadFormInteractionInActivePage(mNativeTabInteractionRecorder);
    }

    private boolean hadFormInteractionInSession() {
        if (mNativeTabInteractionRecorder == null) return false;
        return TabInteractionRecorderJni.get()
                .hadFormInteractionInSession(mNativeTabInteractionRecorder);
    }

    private boolean hadNavigationInteraction() {
        if (mNativeTabInteractionRecorder == null) return false;
        return TabInteractionRecorderJni.get()
                .hadNavigationInteraction(mNativeTabInteractionRecorder);
    }

    /** Reset the interaction recorded. */
    public void reset() {
        if (mNativeTabInteractionRecorder == null) return;
        TabInteractionRecorderJni.get().reset(mNativeTabInteractionRecorder);
    }

    /**
     * Whether there has been direct user interaction with the WebContents in the tab. For more
     * detail see content/public/browser/web_contents_observer.h
     *
     * @return Whether there has been direct user interaction.
     */
    public boolean didGetUserInteraction() {
        // TODO(crbug.com/40237418): Expose WebContentsObserver#didGetUserInteraction
        if (mNativeTabInteractionRecorder == null) return false;
        return TabInteractionRecorderJni.get().didGetUserInteraction(mNativeTabInteractionRecorder);
    }

    /**
     * Remove all the profile prefs related to tab interactions.
     *
     * @param profile The regular profile whose prefs are reset.
     */
    public static void resetTabInteractionRecords(Profile profile) {
        if (profile.isOffTheRecord()) return;
        PrefService prefs = UserPrefs.get(profile);
        prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP);
        prefs.clearPref(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION);
    }

    public static void setInstanceForTesting(TabInteractionRecorder instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    @NativeMethods
    interface Natives {
        @Nullable TabInteractionRecorder getFromTab(@JniType("TabAndroid*") Tab tab);

        @Nullable TabInteractionRecorder createForTab(@JniType("TabAndroid*") Tab tab);

        boolean didGetUserInteraction(JniPtr<NativeTabInteractionRecorderAndroid> self);

        boolean hadFormInteractionInActivePage(JniPtr<NativeTabInteractionRecorderAndroid> self);

        boolean hadFormInteractionInSession(JniPtr<NativeTabInteractionRecorderAndroid> self);

        boolean hadNavigationInteraction(JniPtr<NativeTabInteractionRecorderAndroid> self);

        void reset(JniPtr<NativeTabInteractionRecorderAndroid> self);
    }
}
