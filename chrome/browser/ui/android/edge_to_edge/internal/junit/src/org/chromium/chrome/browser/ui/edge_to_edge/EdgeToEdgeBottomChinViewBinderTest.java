// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW_SCENE_LAYER;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.COLOR;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.HEIGHT;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.IS_VISIBLE;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.Y_OFFSET;

import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.View;
import android.view.ViewGroup;

import org.junit.Before;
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
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
public class EdgeToEdgeBottomChinViewBinderTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ViewGroup.LayoutParams mAndroidViewLayoutParams;
    @Mock private EdgeToEdgeBottomChinSceneLayer mSceneLayer;

    private final View mAndroidView = new View(ContextUtils.getApplicationContext());
    private PropertyModel mModel;

    @Before
    public void setUp() {
        mAndroidView.setLayoutParams(mAndroidViewLayoutParams);
        mAndroidView.setVisibility(View.GONE);

        mModel =
                new PropertyModel.Builder(EdgeToEdgeBottomChinProperties.ALL_KEYS)
                        .with(EdgeToEdgeBottomChinProperties.CAN_SHOW, true)
                        .with(EdgeToEdgeBottomChinProperties.CAN_SHOW_SCENE_LAYER, true)
                        .with(EdgeToEdgeBottomChinProperties.Y_OFFSET, 0)
                        .with(EdgeToEdgeBottomChinProperties.HEIGHT, 60)
                        .with(EdgeToEdgeBottomChinProperties.IS_VISIBLE, true)
                        .build();
        PropertyModelChangeProcessor.create(
                mModel,
                new EdgeToEdgeBottomChinViewBinder.ViewHolder(mAndroidView, mSceneLayer),
                EdgeToEdgeBottomChinViewBinder::bind);

        verify(mSceneLayer, atLeastOnce()).setCanShow(eq(!isAndroidViewDrawn()));
        verify(mSceneLayer, atLeastOnce()).setIsVisible(eq(!isAndroidViewDrawn()));
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
        clearInvocations(mSceneLayer);
    }

    /** With Controls-in-Browser, the Android view draws the chin instead of the scene layer. */
    private static boolean isAndroidViewDrawn() {
        return BrowserControlsUtils.isBrowserPositioningControls();
    }

    @Test
    public void testUpdate_YOffset() {
        // Set the y-offset to partial height.
        mModel.set(Y_OFFSET, mModel.get(HEIGHT) / 2);
        verify(mSceneLayer).setYOffset(mModel.get(HEIGHT) / 2);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());

        // Set the y-offset to full height.
        mModel.set(Y_OFFSET, mModel.get(HEIGHT));
        verify(mSceneLayer).setYOffset(mModel.get(HEIGHT));
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());

        clearInvocations(mSceneLayer);

        // Clear the y-offset.
        mModel.set(Y_OFFSET, 0);
        verify(mSceneLayer).setYOffset(0);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
    }

    @Test
    public void testUpdate_Height() {
        mModel.set(HEIGHT, 0);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());

        mAndroidView.setVisibility(View.GONE);
        mModel.set(HEIGHT, 60);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
    }

    @Test
    public void testUpdate_CanShow() {
        mModel.set(CAN_SHOW, false);
        assertEquals(View.GONE, mAndroidView.getVisibility());
        verify(mSceneLayer, never()).setCanShow(anyBoolean());

        mModel.set(CAN_SHOW, true);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
        verify(mSceneLayer, never()).setCanShow(anyBoolean());
    }

    @Test
    public void testUpdate_CanShowSceneLayer() {
        mModel.set(CAN_SHOW_SCENE_LAYER, false);
        verify(mSceneLayer).setCanShow(eq(false));

        mModel.set(CAN_SHOW_SCENE_LAYER, true);
        verify(mSceneLayer).setCanShow(eq(true));
    }

    @Test
    public void testUpdate_CanShowSceneLayer_DoesNotShowAndroidView() {
        // E.g. in the Hub while another bottom layer keeps the chin visible. The scene layer draws
        // the chin there, and the Android view stays hidden.
        mModel.set(CAN_SHOW, false);
        assertEquals(View.GONE, mAndroidView.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testUpdate_CanShowSceneLayer_ShowsAndroidView_ControlsInBrowser() {
        // E.g. in the Hub while another bottom layer keeps the chin visible. The Android view draws
        // the chin instead of the scene layer, so it stays shown.
        mModel.set(CAN_SHOW, false);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
        verify(mSceneLayer, never()).setCanShow(eq(true));

        mModel.set(CAN_SHOW_SCENE_LAYER, false);
        assertEquals(View.GONE, mAndroidView.getVisibility());

        mModel.set(CAN_SHOW_SCENE_LAYER, true);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
        verify(mSceneLayer, never()).setCanShow(eq(true));
    }

    @Test
    public void testUpdate_IsVisible() {
        mModel.set(IS_VISIBLE, false);
        verify(mSceneLayer).setIsVisible(eq(false));

        mModel.set(IS_VISIBLE, true);
        verify(mSceneLayer).setIsVisible(eq(true));
    }

    @Test
    public void testUpdate_YOffsetAndColor_DoNotChangeAndroidView() {
        // Without Controls-in-Browser, the Android view is only a placeholder that stays in place.
        mModel.set(Y_OFFSET, 30);
        verify(mSceneLayer).setYOffset(30);
        assertEquals(0.f, mAndroidView.getTranslationY(), 0.f);

        mModel.set(COLOR, Color.RED);
        verify(mSceneLayer).setColor(Color.RED);
        assertNull(mAndroidView.getBackground());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testUpdate_YOffset_ControlsInBrowser() {
        // The Android view draws the chin, so it moves with it.
        mModel.set(Y_OFFSET, 30);
        verify(mSceneLayer).setYOffset(30);
        assertEquals(30.f, mAndroidView.getTranslationY(), 0.f);
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());

        mModel.set(Y_OFFSET, mModel.get(HEIGHT));
        assertEquals(mModel.get(HEIGHT), mAndroidView.getTranslationY(), 0.f);

        mModel.set(Y_OFFSET, 0);
        assertEquals(0.f, mAndroidView.getTranslationY(), 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testUpdate_Color_ControlsInBrowser() {
        // The Android view draws the chin, so it draws its color.
        mModel.set(COLOR, Color.RED);
        verify(mSceneLayer).setColor(Color.RED);
        assertEquals(Color.RED, ((ColorDrawable) mAndroidView.getBackground()).getColor());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testUpdate_SceneLayerHidden_ControlsInBrowser() {
        // The Android view draws the chin, so the scene layer is never shown.
        mModel.set(CAN_SHOW_SCENE_LAYER, false);
        mModel.set(CAN_SHOW_SCENE_LAYER, true);
        verify(mSceneLayer, times(2)).setCanShow(eq(false));
        verify(mSceneLayer, never()).setCanShow(eq(true));

        mModel.set(IS_VISIBLE, false);
        mModel.set(IS_VISIBLE, true);
        verify(mSceneLayer, times(2)).setIsVisible(eq(false));
        verify(mSceneLayer, never()).setIsVisible(eq(true));
    }
}
