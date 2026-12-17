// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.Intent;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.dragdrop.DragDropMetricUtils.UrlIntentSource;

/** Unit tests for {@link ChromeDragDropUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeDragDropUtilsUnitTest {
    @Test
    public void testGetDragDropTypeFromIntent() {
        testGetDragDropTypeFromIntent(UrlIntentSource.LINK, DragDropType.LINK_TO_NEW_INSTANCE);
        testGetDragDropTypeFromIntent(
                UrlIntentSource.TAB_IN_STRIP, DragDropType.TAB_STRIP_TO_NEW_INSTANCE);
        testGetDragDropTypeFromIntent(
                UrlIntentSource.UNKNOWN, DragDropType.UNKNOWN_TO_NEW_INSTANCE);
    }

    @Test
    public void testGetFromGlobalState_NullState_ReturnsNull() {
        assertNull(ChromeDragDropUtils.getTabFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getTabsFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getPrimaryTabFromGlobalState(null));
        assertNull(ChromeDragDropUtils.getTabGroupMetadataFromGlobalState(null));
    }

    @Test
    public void testHandleDropInDifferentModel_nonIncognitoOtrTab() {
        TabModelSelector selector = mock(TabModelSelector.class);
        TabModel otrModel = mock(TabModel.class);
        Tab destTab = mock(Tab.class);
        when(selector.getCurrentTab()).thenReturn(destTab);
        when(destTab.isIncognitoBranded()).thenReturn(false);
        when(destTab.isOffTheRecord()).thenReturn(true);
        when(selector.getModel(true)).thenReturn(otrModel);
        when(otrModel.indexOf(destTab)).thenReturn(2);

        // TODO(b/598182590): Pass isSourceIncognito=true once doesBelongToCurrentModel() switches
        // to isOffTheRecord() after crrev.com/c/9000447.
        assertEquals(
                3,
                ChromeDragDropUtils.handleDropInDifferentModel(
                        mock(Context.class), /* isSourceIncognito= */ false, selector));
    }

    private void testGetDragDropTypeFromIntent(
            @UrlIntentSource int intentSrc, @DragDropType int dragDropType) {
        Intent intent = new Intent();
        intent.putExtra(ChromeDragDropUtils.EXTRA_URL_DRAG_SOURCE, intentSrc);
        assertEquals(
                "The DragDropType should match.",
                dragDropType,
                ChromeDragDropUtils.getDragDropTypeFromIntent(intent));
    }
}
