// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.toolbar_button;

import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.graphics.Rect;

import org.jni_zero.JniPtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.glic.GlicNudgeActivity;
import org.chromium.chrome.browser.glic.SecondaryAction;
import org.chromium.chrome.browser.glic.SecondaryIcon;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature.InitInfo;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;

import java.util.Arrays;
import java.util.List;

/** Unit tests for {@link GlicSplitButtonDelegateBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicSplitButtonDelegateBridgeUnitTest {
    private static final long NATIVE_BRIDGE_PTR = 200L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private GlicSplitButtonDelegate mDelegateMock;
    @Mock private GlicSplitButtonDelegateBridge.Natives mNativesMock;
    @Mock private JniPtr<NativeBrowserWindowInterface> mBrowserWindowMock;

    private GlicSplitButtonDelegateBridge mBridge;

    @Before
    public void setUp() {
        GlicSplitButtonDelegateBridgeJni.setInstanceForTesting(mNativesMock);
        mBridge = new GlicSplitButtonDelegateBridge(mDelegateMock);
    }

    private static InitInfo createInitInfo(
            @Nullable JniPtr<NativeBrowserWindowInterface> browserWindow) {
        return new InitInfo(
                /* nativeBrowserWindowPtr= */ 0,
                browserWindow,
                /* isVisible= */ true,
                /* boundsInPx= */ new Rect(),
                /* boundsInDp= */ new Rect(),
                /* displayId= */ 0);
    }

    @Test
    public void testLifecycleAndJavaToNativeForwarding() {
        when(mNativesMock.create(mBrowserWindowMock, mBridge)).thenReturn(NATIVE_BRIDGE_PTR);
        // Null browser window pointer should be a no-op.
        mBridge.onAddedToTask(createInitInfo(null));
        mBridge.onGlicActorButtonClicked();
        verify(mNativesMock, never()).onGlicActorButtonClicked(anyLong());

        // Valid browser window pointer initializes native bridge and forwards events.
        mBridge.onAddedToTask(createInitInfo(mBrowserWindowMock));
        verify(mNativesMock).create(mBrowserWindowMock, mBridge);

        mBridge.onNudgeActivity(GlicNudgeActivity.NUDGE_SHOWN);
        verify(mNativesMock).onNudgeActivity(NATIVE_BRIDGE_PTR, GlicNudgeActivity.NUDGE_SHOWN);

        mBridge.onTaskRowClicked(/* taskId= */ 42);
        verify(mNativesMock).onTaskRowClicked(NATIVE_BRIDGE_PTR, 42);

        mBridge.onConversationRowClicked("conv-123");
        verify(mNativesMock).onConversationRowClicked(NATIVE_BRIDGE_PTR, "conv-123");

        mBridge.onGlicActorButtonClicked();
        verify(mNativesMock).onGlicActorButtonClicked(NATIVE_BRIDGE_PTR);

        mBridge.onActorTaskListBubbleDismissed();
        verify(mNativesMock).onActorTaskListBubbleDismissed(NATIVE_BRIDGE_PTR);

        mBridge.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CURSOR_SPARK, "Acting on 1 tab");
        verify(mDelegateMock)
                .updateSplitButtonUi(
                        SecondaryAction.TEXT, SecondaryIcon.CURSOR_SPARK, "Acting on 1 tab");

        mBridge.updateSplitButtonUi(SecondaryAction.TEXT, SecondaryIcon.TASK_SPARK, "Task done");
        verify(mDelegateMock)
                .updateSplitButtonUi(SecondaryAction.TEXT, SecondaryIcon.TASK_SPARK, "Task done");

        mBridge.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");
        verify(mDelegateMock)
                .updateSplitButtonUi(
                        SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");

        mBridge.updateSplitButtonUi(SecondaryAction.CHEVRON, SecondaryIcon.NONE, "");
        verify(mDelegateMock).updateSplitButtonUi(SecondaryAction.CHEVRON, SecondaryIcon.NONE, "");

        List<GlicActivityRowData> rows =
                Arrays.asList(
                        GlicActivityRowData.forConversation(
                                "conv-123",
                                "Research chat",
                                "Response ready",
                                GlicActivityIcon.TASK_SPARK,
                                /* isHighlighted= */ true),
                        GlicActivityRowData.forTask(
                                /* taskId= */ 42,
                                "Booking task",
                                "Waiting for your help",
                                GlicActivityIcon.HOURGLASS,
                                /* isEnabled= */ true,
                                /* hasTab= */ true,
                                /* needsReview= */ true,
                                /* isHighlighted= */ true,
                                Tab.INVALID_TAB_ID));
        mBridge.showActivityListBubble(rows);
        verify(mDelegateMock).showActivityListBubble(rows);

        // Removing the feature destroys the native bridge and stops forwarding.
        mBridge.onFeatureRemoved();
        verify(mNativesMock).destroy(NATIVE_BRIDGE_PTR);

        mBridge.onTaskRowClicked(99);
        verify(mNativesMock, never()).onTaskRowClicked(anyLong(), eq(99));

        mBridge.onConversationRowClicked("conv-ignored");
        verify(mNativesMock, never()).onConversationRowClicked(anyLong(), eq("conv-ignored"));
    }
}
