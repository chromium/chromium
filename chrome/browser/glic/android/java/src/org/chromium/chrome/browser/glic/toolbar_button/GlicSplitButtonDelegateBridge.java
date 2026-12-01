// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.glic.GlicNudgeActivity;
import org.chromium.chrome.browser.glic.SecondaryAction;
import org.chromium.chrome.browser.glic.SecondaryIcon;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature.InitInfo;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;

import java.util.List;

/** JNI Bridge to dispatch native C++ GlicSplitButtonDelegate requests and UI events. */
@JNINamespace("glic")
@NullMarked
public class GlicSplitButtonDelegateBridge implements ChromeAndroidTaskFeature {
    private final GlicSplitButtonDelegate mDelegate;
    private long mNativePtr;

    public GlicSplitButtonDelegateBridge(GlicSplitButtonDelegate delegate) {
        mDelegate = delegate;
    }

    public void destroy() {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get().destroy(mNativePtr);
            mNativePtr = 0;
        }
    }

    @Override
    public void onAddedToTask(InitInfo initInfo) {
        JniPtr<NativeBrowserWindowInterface> browserWindow = initInfo.nativeBrowserWindow;
        if (browserWindow == null) return;
        mNativePtr = GlicSplitButtonDelegateBridgeJni.get().create(browserWindow, this);
    }

    @Override
    public void onFeatureRemoved() {
        destroy();
    }

    @CalledByNative
    public void onTriggerGlicNudgeUi(
            @JniType("std::string") String label,
            @JniType("std::string") String anchoredMessageText,
            @JniType("std::string") String promptSuggestion) {
        mDelegate.onTriggerGlicNudgeUi(label, anchoredMessageText, promptSuggestion);
    }

    @CalledByNative
    public void onHideGlicNudgeUi() {
        mDelegate.onHideGlicNudgeUi();
    }

    @CalledByNative
    public boolean getIsShowingGlicNudge() {
        return mDelegate.getIsShowingGlicNudge();
    }

    @CalledByNative
    public void setGlicShowState(boolean show) {
        mDelegate.setGlicShowState(show);
    }

    @CalledByNative
    public void setGlicPanelIsOpen(boolean open) {
        mDelegate.setGlicPanelIsOpen(open);
    }

    @CalledByNative
    public void showGlicActorTaskIcon() {
        mDelegate.showGlicActorTaskIcon();
    }

    @CalledByNative
    public void hideGlicActorTaskIcon() {
        mDelegate.hideGlicActorTaskIcon();
    }

    @CalledByNative
    public boolean getIsShowingGlicActorTaskIconNudge() {
        return mDelegate.getIsShowingGlicActorTaskIconNudge();
    }

    @CalledByNative
    public void setGlicActorNudgeLabel(@JniType("std::u16string") String nudgeLabel) {
        mDelegate.setGlicActorNudgeLabel(nudgeLabel);
    }

    @CalledByNative
    public void triggerGlicActorNudge(@JniType("std::u16string") String nudgeLabel) {
        mDelegate.triggerGlicActorNudge(nudgeLabel);
    }

    @CalledByNative
    public void setGlicActorNudgePressedState(boolean pressed) {
        mDelegate.setGlicActorNudgePressedState(pressed);
    }

    @CalledByNative
    @VisibleForTesting
    void showActivityListBubble(@JniType("std::vector") List<GlicActivityRowData> rows) {
        mDelegate.showActivityListBubble(rows);
    }

    @CalledByNative
    public void closeActorTaskListBubble() {
        mDelegate.closeActorTaskListBubble();
    }

    @CalledByNative
    public boolean isActorTaskListBubbleShowing() {
        return mDelegate.isActorTaskListBubbleShowing();
    }

    @CalledByNative
    public void updateSplitButtonUi(
            @JniType("GlicSplitButtonUiState::SecondaryAction") @SecondaryAction
                    int secondaryAction,
            @JniType("GlicSplitButtonUiState::SecondaryIcon") @SecondaryIcon int secondaryIcon,
            @JniType("std::u16string") String secondaryLabel) {
        mDelegate.updateSplitButtonUi(secondaryAction, secondaryIcon, secondaryLabel);
    }

    /** Notifies native side of user nudge activity. */
    public void onNudgeActivity(@GlicNudgeActivity int event) {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get().onNudgeActivity(mNativePtr, event);
        }
    }

    /** Notifies native side that an actor task row was clicked. */
    public void onTaskRowClicked(int taskId) {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get().onTaskRowClicked(mNativePtr, taskId);
        }
    }

    /** Notifies native side that a conversation row was clicked. */
    void onConversationRowClicked(String conversationId) {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get()
                    .onConversationRowClicked(mNativePtr, conversationId);
        }
    }

    /** Notifies native side that the Glic actor button was clicked. */
    public void onGlicActorButtonClicked() {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get().onGlicActorButtonClicked(mNativePtr);
        }
    }

    /** Notifies native side that the activity list bubble / menu was dismissed. */
    public void onActorTaskListBubbleDismissed() {
        if (mNativePtr != 0) {
            GlicSplitButtonDelegateBridgeJni.get().onActorTaskListBubbleDismissed(mNativePtr);
        }
    }

    @NativeMethods
    public interface Natives {
        long create(
                JniPtr<NativeBrowserWindowInterface> browserWindow,
                GlicSplitButtonDelegateBridge delegate);

        void destroy(long nativeGlicSplitButtonDelegateAndroid);

        void onNudgeActivity(
                long nativeGlicSplitButtonDelegateAndroid, @JniType("GlicNudgeActivity") int event);

        void onTaskRowClicked(long nativeGlicSplitButtonDelegateAndroid, int taskId);

        void onConversationRowClicked(
                long nativeGlicSplitButtonDelegateAndroid,
                @JniType("std::string") String conversationId);

        void onGlicActorButtonClicked(long nativeGlicSplitButtonDelegateAndroid);

        void onActorTaskListBubbleDismissed(long nativeGlicSplitButtonDelegateAndroid);
    }
}
