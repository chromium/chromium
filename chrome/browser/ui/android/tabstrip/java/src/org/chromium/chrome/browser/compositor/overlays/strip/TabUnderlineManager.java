// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksBridge;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.ui.base.WindowAndroid;

import java.util.HashSet;
import java.util.Set;

/** Manages the native C++ TabUnderlineController objects across Android tab UI surfaces. */
@JNINamespace("android")
@NullMarked
public class TabUnderlineManager {
    @JniType("::android::TabUnderlineManager")
    interface NativeTabUnderlineManager extends JniTypeToken {}

    /** An observer for tab underline state changes across Android UI surfaces. */
    public interface Observer {
        /**
         * Called when the tab underline state changes for a tab.
         *
         * @param tabId The ID of the tab whose indicator state changed.
         * @param isActive Whether the indicator should be active/visible.
         */
        void onIndicatorStateChanged(int tabId, boolean isActive);

        /**
         * Called when the tab underline animation cycle should be reset for a tab.
         *
         * @param tabId The ID of the tab whose animation cycle should be reset.
         */
        void onResetAnimationCycle(int tabId);
    }

    private final WindowAndroid mWindowAndroid;
    private final Set<Tab> mTabsPendingContextualTasksBridge = new HashSet<>();
    private final Callback<ContextualTasksBridge> mContextualTasksBridgeObserver;
    private final ObserverList<Observer> mObservers = new ObserverList<>();

    private @Nullable JniUniquePtr<NativeTabUnderlineManager> mNativePtr;
    private boolean mContextualTasksBridgeInitialized;

    public TabUnderlineManager(WindowAndroid windowAndroid) {
        mWindowAndroid = windowAndroid;
        mContextualTasksBridgeObserver = this::onContextualTasksBridgeReady;
        mNativePtr = TabUnderlineManagerJni.get().init(this);

        if (ContextualTasksUtils.isContextualTasksUiEnabled()) {
            ContextualTasksBridge.getSupplier(mWindowAndroid)
                    .addSyncObserverAndCallIfNonNull(mContextualTasksBridgeObserver);
        } else {
            mContextualTasksBridgeInitialized = true;
        }
    }

    /**
     * Adds an observer to be notified of tab indicator state changes.
     *
     * @param observer The observer to add.
     */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Removes a previously registered observer.
     *
     * @param observer The observer to remove.
     */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    public void destroy() {
        mObservers.clear();
        mTabsPendingContextualTasksBridge.clear();
        if (ContextualTasksUtils.isContextualTasksUiEnabled()) {
            ContextualTasksBridge.getSupplier(mWindowAndroid)
                    .removeObserver(mContextualTasksBridgeObserver);
        }
        if (mNativePtr != null) {
            mNativePtr.destroy();
            mNativePtr = null;
        }
    }

    private void onContextualTasksBridgeReady(ContextualTasksBridge bridge) {
        mContextualTasksBridgeInitialized = true;
        for (Tab tab : mTabsPendingContextualTasksBridge) {
            registerTab(tab);
        }
        mTabsPendingContextualTasksBridge.clear();
        ContextualTasksBridge.getSupplier(mWindowAndroid)
                .removeObserver(mContextualTasksBridgeObserver);
    }

    /** Track a tab in the native manager. */
    public void registerTab(Tab tab) {
        if (mNativePtr == null) return;
        if (!mContextualTasksBridgeInitialized) {
            mTabsPendingContextualTasksBridge.add(tab);
            return;
        }
        TabUnderlineManagerJni.get().registerTab(mNativePtr, tab);
    }

    /** Stop tracking a tab. */
    public void unregisterTab(int tabId) {
        if (mNativePtr == null) return;
        mTabsPendingContextualTasksBridge.removeIf(tab -> tab.getId() == tabId);
        if (mContextualTasksBridgeInitialized) {
            TabUnderlineManagerJni.get().unregisterTab(mNativePtr, tabId);
        }
    }

    @CalledByNative
    void setUnderlineState(int tabId, boolean isUnderlined) {
        for (Observer observer : mObservers) {
            observer.onIndicatorStateChanged(tabId, isUnderlined);
        }
    }

    @CalledByNative
    void resetAnimationCycle(int tabId) {
        for (Observer observer : mObservers) {
            observer.onResetAnimationCycle(tabId);
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeTabUnderlineManager> init(TabUnderlineManager caller);

        void registerTab(JniPtr<NativeTabUnderlineManager> self, @JniType("TabAndroid*") Tab tab);

        void unregisterTab(JniPtr<NativeTabUnderlineManager> self, int tabId);
    }
}
