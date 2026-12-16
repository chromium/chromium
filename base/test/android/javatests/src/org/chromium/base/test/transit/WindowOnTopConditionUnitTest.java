// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static com.google.common.truth.Truth.assertThat;

import android.graphics.Rect;
import android.view.accessibility.AccessibilityWindowInfo;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.WindowOnTopCondition.WindowInfo;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link WindowOnTopCondition}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WindowOnTopConditionUnitTest {
    private static final Rect WINDOW_1 = new Rect(538, 214, 3302, 1769);
    private static final Rect WINDOW_2 = new Rect(658, 334, 3422, 1889);
    private static final Rect NO_INSETS = new Rect();

    @Test
    public void testOverlappingHigherLayerAppWindow_awaiting() {
        List<WindowInfo> windows =
                List.of(
                        appWindow(10, /* layer= */ 2, WINDOW_1),
                        appWindow(11, /* layer= */ 3, WINDOW_2));

        ConditionStatus status = WindowOnTopCondition.checkWindows(windows, 10, NO_INSETS);

        assertThat(status.isAwaiting()).isTrue();
        assertThat(status.getMessage()).contains("Occluded by app window id=11");
    }

    @Test
    public void testTopmostAndAbuttingSplitScreenWindows_fulfilled() {
        assertThat(
                        WindowOnTopCondition.checkWindows(
                                        List.of(
                                                appWindow(10, /* layer= */ 3, WINDOW_1),
                                                appWindow(11, /* layer= */ 2, WINDOW_2)),
                                        10,
                                        NO_INSETS)
                                .isFulfilled())
                .isTrue();

        Rect leftHalf = new Rect(0, 0, 960, 1080);
        Rect rightHalf = new Rect(960, 0, 1920, 1080);
        assertThat(
                        WindowOnTopCondition.checkWindows(
                                        List.of(
                                                appWindow(10, /* layer= */ 2, leftHalf),
                                                appWindow(11, /* layer= */ 3, rightHalf)),
                                        10,
                                        NO_INSETS)
                                .isFulfilled())
                .isTrue();
    }

    @Test
    public void testSystemBarOverlayIgnored_contentOcclusionStillDetected() {
        Rect carScreen = new Rect(0, 0, 1536, 1152);
        Rect topCaptionBar = new Rect(0, 0, 1536, 144);
        Rect topBarInsets = new Rect(0, 144, 0, 0);

        // Persistent AAOS caption/status bar confined to systemBars() insets does not occlude.
        assertThat(
                        WindowOnTopCondition.checkWindows(
                                        List.of(
                                                appWindow(10, /* layer= */ 0, carScreen),
                                                appWindow(18, /* layer= */ 1, topCaptionBar)),
                                        10,
                                        topBarInsets)
                                .isFulfilled())
                .isTrue();

        // A higher-layer app window extending into the inset-adjusted content area still occludes.
        Rect occludingWindow = new Rect(0, 0, 1536, 500);
        ConditionStatus occluded =
                WindowOnTopCondition.checkWindows(
                        List.of(
                                appWindow(10, /* layer= */ 0, carScreen),
                                appWindow(19, /* layer= */ 1, occludingWindow)),
                        10,
                        topBarInsets);
        assertThat(occluded.isAwaiting()).isTrue();
        assertThat(occluded.getMessage()).contains("Occluded by app window id=19");

        // Insets that would collapse bounds to empty fall back to full window bounds.
        Rect excessiveInsets = new Rect(0, 1200, 0, 0);
        assertThat(
                        WindowOnTopCondition.checkWindows(
                                        List.of(
                                                appWindow(10, /* layer= */ 0, carScreen),
                                                appWindow(18, /* layer= */ 1, topCaptionBar)),
                                        10,
                                        excessiveInsets)
                                .isAwaiting())
                .isTrue();
    }

    @Test
    public void testImePipAndChildSubWindowsIgnored_fulfilled() {
        List<WindowInfo> windows =
                List.of(
                        appWindow(10, /* layer= */ 2, WINDOW_1),
                        new WindowInfo(
                                11,
                                AccessibilityWindowInfo.TYPE_INPUT_METHOD,
                                /* layer= */ 5,
                                WindowOnTopCondition.UNDEFINED_WINDOW_ID,
                                /* isInPictureInPictureMode= */ false,
                                WINDOW_1),
                        new WindowInfo(
                                12,
                                AccessibilityWindowInfo.TYPE_APPLICATION,
                                /* layer= */ 5,
                                WindowOnTopCondition.UNDEFINED_WINDOW_ID,
                                /* isInPictureInPictureMode= */ true,
                                WINDOW_1),
                        new WindowInfo(
                                13,
                                AccessibilityWindowInfo.TYPE_APPLICATION,
                                /* layer= */ 4,
                                /* parentId= */ 10,
                                /* isInPictureInPictureMode= */ false,
                                WINDOW_1));

        assertThat(WindowOnTopCondition.checkWindows(windows, 10, NO_INSETS).isFulfilled())
                .isTrue();
    }

    @Test
    public void testMissingOrUndefinedTargetWindow_awaiting() {
        List<WindowInfo> windows = List.of(appWindow(11, /* layer= */ 3, WINDOW_2));

        assertThat(WindowOnTopCondition.checkWindows(windows, 10, NO_INSETS).isAwaiting()).isTrue();
        assertThat(
                        WindowOnTopCondition.checkWindows(
                                        windows,
                                        WindowOnTopCondition.UNDEFINED_WINDOW_ID,
                                        NO_INSETS)
                                .isAwaiting())
                .isTrue();
    }

    @Test
    public void testEmptyBounds_targetAwaitingAndOtherIgnored() {
        Rect emptyInsideWindow1 = new Rect(600, 300, 600, 300);
        ConditionStatus emptyTarget =
                WindowOnTopCondition.checkWindows(
                        List.of(appWindow(10, /* layer= */ 2, emptyInsideWindow1)), 10, NO_INSETS);
        assertThat(emptyTarget.isAwaiting()).isTrue();
        assertThat(emptyTarget.getMessage()).contains("has empty bounds");

        ConditionStatus emptyOther =
                WindowOnTopCondition.checkWindows(
                        List.of(
                                appWindow(10, /* layer= */ 2, WINDOW_1),
                                appWindow(11, /* layer= */ 3, emptyInsideWindow1)),
                        10,
                        NO_INSETS);
        assertThat(emptyOther.isFulfilled()).isTrue();
    }

    @Test
    public void testRobolectricSkipsUiAutomationCheck() throws Exception {
        List<WindowOnTopCondition> captured = new ArrayList<>();
        WindowOnTopCondition.runWithCondition(() -> null, captured::add);
        WindowOnTopCondition condition = captured.get(0);
        condition.onStartMonitoring();
        ConditionStatus status = condition.check();
        assertThat(status.isFulfilled()).isTrue();
        assertThat(status.getMessage()).isEqualTo("Skipped on Robolectric");
    }

    private static WindowInfo appWindow(int id, int layer, Rect bounds) {
        return new WindowInfo(
                id,
                AccessibilityWindowInfo.TYPE_APPLICATION,
                layer,
                WindowOnTopCondition.UNDEFINED_WINDOW_ID,
                /* isInPictureInPictureMode= */ false,
                bounds);
    }
}
