// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW_SCENE_LAYER;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.IS_VISIBLE;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.OFFSET_TAG;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.Y_OFFSET;

import android.view.View;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modelutil.PropertyKey;

import java.util.Set;

@RunWith(BaseRobolectricTestRunner.class)
public class EdgeToEdgeBottomChinCoordinatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private InsetObserver mInsetObserver;
    @Mock private LayoutManager mLayoutManager;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private EdgeToEdgeBottomChinSceneLayer mEdgeToEdgeBottomChinSceneLayer;
    @Mock private FullscreenManager mFullscreenManager;

    private final View mView = new View(ContextUtils.getApplicationContext());

    @Test
    @EnableFeatures(ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT)
    public void testEdgeToEdgeBottomChinCoordinator_jankImprovementEnabled() {
        verifyCoordinatorCreationAndDestroy(Set.of(Y_OFFSET, OFFSET_TAG, IS_VISIBLE, CAN_SHOW));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT)
    public void testEdgeToEdgeBottomChinCoordinator_jankImprovementDisabled() {
        verifyCoordinatorCreationAndDestroy(Set.of(CAN_SHOW_SCENE_LAYER));
    }

    private void verifyCoordinatorCreationAndDestroy(Set<PropertyKey> expectedExclusions) {
        EdgeToEdgeBottomChinCoordinator coordinator =
                new EdgeToEdgeBottomChinCoordinator(
                        mView,
                        mKeyboardVisibilityDelegate,
                        mInsetObserver,
                        mLayoutManager,
                        mEdgeToEdgeController,
                        mBottomControlsStacker,
                        mEdgeToEdgeBottomChinSceneLayer,
                        mFullscreenManager,
                        false);
        verify(mLayoutManager)
                .createCompositorMCPWithExclusions(
                        any(), eq(mEdgeToEdgeBottomChinSceneLayer), any(), eq(expectedExclusions));
        verify(mLayoutManager).addSceneOverlay(eq(mEdgeToEdgeBottomChinSceneLayer));

        coordinator.destroy();
        verify(mEdgeToEdgeBottomChinSceneLayer).destroy();
    }
}
