// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW_SCENE_LAYER;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.HEIGHT;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.IS_VISIBLE;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.Y_OFFSET;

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
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

@RunWith(BaseRobolectricTestRunner.class)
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

        verify(mSceneLayer, atLeastOnce()).setCanShow(eq(true));
        verify(mSceneLayer, atLeastOnce()).setIsVisible(eq(true));
        assertEquals(View.VISIBLE, mAndroidView.getVisibility());
        clearInvocations(mSceneLayer);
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
    public void testUpdate_IsVisible() {
        mModel.set(IS_VISIBLE, false);
        verify(mSceneLayer).setIsVisible(eq(false));

        mModel.set(IS_VISIBLE, true);
        verify(mSceneLayer).setIsVisible(eq(true));
    }
}
