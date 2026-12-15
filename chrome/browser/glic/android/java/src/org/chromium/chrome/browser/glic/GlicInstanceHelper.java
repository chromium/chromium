// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.chromium.build.NullUtil.assertNonNull;

import android.util.LongSparseArray;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tab.Tab;

/** Helper class for accessing GlicInstanceHelper from Java. */
@NullMarked
@JNINamespace("glic")
public class GlicInstanceHelper {
    /**
     * Interface for observing changes to the GlicInstanceHelper.
     *
     * <p>Observers are notified when the conversation ID or title changes, or when the instance is
     * bound or unbound from the tab.
     */
    @FunctionalInterface
    public interface Observer {
        void onInstanceChanged();
    }

    // UI-thread confined to ensure thread-safe access to LongSparseArray without synchronization.
    // Use LongSparseArray to store refs to Java objects without boxing. This avoids holding a
    // ScopedJavaGlobalRef per tab in C++.
    private static final LongSparseArray<GlicInstanceHelper> sHelperMap = new LongSparseArray<>();

    private final ObserverList<Observer> mObservers = new ObserverList<>();

    private String mConversationId;
    private String mConversationTitle;
    private int mTaskId;

    private GlicInstanceHelper(String conversationId, String conversationTitle, int taskId) {
        mConversationId = conversationId;
        mConversationTitle = conversationTitle;
        mTaskId = taskId;
    }

    @CalledByNative
    @VisibleForTesting
    static GlicInstanceHelper createJavaObject(
            long nativePtr,
            @JniType("std::string") String conversationId,
            @JniType("std::string") String conversationTitle,
            int taskId) {
        ThreadUtils.assertOnUiThread();
        assert nativePtr != 0;
        assert sHelperMap.indexOfKey(nativePtr) < 0;
        GlicInstanceHelper helper =
                new GlicInstanceHelper(conversationId, conversationTitle, taskId);
        sHelperMap.put(nativePtr, helper);
        return helper;
    }

    @CalledByNative
    private static GlicInstanceHelper getJavaObject(long nativePtr) {
        ThreadUtils.assertOnUiThread();
        return assertNonNull(sHelperMap.get(nativePtr));
    }

    @CalledByNative
    @VisibleForTesting
    static void destroy(long nativePtr) {
        ThreadUtils.assertOnUiThread();
        int index = sHelperMap.indexOfKey(nativePtr);
        assert index >= 0;
        GlicInstanceHelper helper = sHelperMap.valueAt(index);
        sHelperMap.removeAt(index);
        helper.mObservers.clear();
    }

    @CalledByNative
    @VisibleForTesting
    static void onInstanceChanged(
            long nativePtr,
            @JniType("std::string") String conversationId,
            @JniType("std::string") String conversationTitle,
            int taskId) {
        ThreadUtils.assertOnUiThread();
        GlicInstanceHelper helper = assertNonNull(sHelperMap.get(nativePtr));
        helper.mConversationId = conversationId;
        helper.mConversationTitle = conversationTitle;
        helper.mTaskId = taskId;
        for (Observer observer : helper.mObservers) {
            observer.onInstanceChanged();
        }
    }

    /**
     * Returns the {@link GlicInstanceHelper} for the given {@link Tab}.
     *
     * @param tab The {@link Tab} to get the {@link GlicInstanceHelper} for.
     * @return The {@link GlicInstanceHelper} for the given {@link Tab}.
     */
    public static GlicInstanceHelper from(Tab tab) {
        return GlicInstanceHelperJni.get().getForTab(tab);
    }

    /**
     * Returns the conversation ID for the current instance.
     *
     * @return The conversation ID for the current instance.
     */
    public String getConversationId() {
        return mConversationId;
    }

    /**
     * Returns the conversation title for the current instance.
     *
     * @return The conversation title for the current instance.
     */
    public String getConversationTitle() {
        return mConversationTitle;
    }

    /**
     * @return The ID of the active task associated with this instance, or 0 if none.
     */
    public int getTaskId() {
        return mTaskId;
    }

    /**
     * Adds an observer to the list of observers.
     *
     * @param observer The observer to add.
     */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Removes an observer from the list of observers.
     *
     * @param observer The observer to remove.
     */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /**
     * Interface containing the native methods for {@link GlicInstanceHelper} that are implemented
     * in C++.
     *
     * <p>This also allows mocking these methods in unit tests.
     */
    @NativeMethods
    public interface Natives {
        GlicInstanceHelper getForTab(@JniType("TabAndroid*") Tab tab);
    }
}
