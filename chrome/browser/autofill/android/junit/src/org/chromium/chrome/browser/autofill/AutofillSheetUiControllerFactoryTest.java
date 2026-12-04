// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;

import java.util.List;

/** Unit tests for {@link AutofillSheetUiControllerFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillSheetUiControllerFactoryTest {
    private static final List<Integer> ALL_SHOW_CONTENT_RESULTS =
            List.of(
                    ShowContentResult.UNKNOWN,
                    ShowContentResult.SHOWN,
                    ShowContentResult.QUEUED,
                    ShowContentResult.FAILED);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    @Mock private BottomSheetContent mContent;

    @Test
    public void testBottomSheetAdapter_requestShowContentWithResult_forwardsAndReturnsResult() {
        AutofillSheetUiController controller =
                AutofillSheetUiControllerFactory.createBottomSheetUiController(
                        mBottomSheetController);

        for (@ShowContentResult int expected : ALL_SHOW_CONTENT_RESULTS) {
            for (boolean animate : new boolean[] {true, false}) {
                when(mBottomSheetController.requestShowContentWithResult(mContent, animate))
                        .thenReturn(expected);

                assertEquals(expected, controller.requestShowContentWithResult(mContent, animate));
                verify(mBottomSheetController).requestShowContentWithResult(mContent, animate);
                verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
                clearInvocations(mBottomSheetController);
            }
        }
    }

    @Test
    public void testBottomSheetAdapter_requestShowContent_forwardsDirectlyToLegacyMethod() {
        AutofillSheetUiController controller =
                AutofillSheetUiControllerFactory.createBottomSheetUiController(
                        mBottomSheetController);

        for (boolean expected : new boolean[] {true, false}) {
            for (boolean animate : new boolean[] {true, false}) {
                when(mBottomSheetController.requestShowContent(mContent, animate))
                        .thenReturn(expected);

                assertEquals(expected, controller.requestShowContent(mContent, animate));
                verify(mBottomSheetController).requestShowContent(mContent, animate);
                verify(mBottomSheetController, never())
                        .requestShowContentWithResult(any(), anyBoolean());
                clearInvocations(mBottomSheetController);
            }
        }
    }

    @Test
    public void testAnchoredDialogAdapter_requestShowContentWithResult_forwardsAndReturnsResult() {
        AutofillSheetUiController controller =
                AutofillSheetUiControllerFactory.createAnchoredDialogUiController(
                        mAnchoredDialogCoordinator);

        for (@ShowContentResult int expected : ALL_SHOW_CONTENT_RESULTS) {
            for (boolean animate : new boolean[] {true, false}) {
                when(mAnchoredDialogCoordinator.requestShowContentWithResult(mContent))
                        .thenReturn(expected);

                assertEquals(expected, controller.requestShowContentWithResult(mContent, animate));
                verify(mAnchoredDialogCoordinator).requestShowContentWithResult(mContent);
                verify(mAnchoredDialogCoordinator, never()).requestShowContent(any());
                clearInvocations(mAnchoredDialogCoordinator);
            }
        }
    }

    @Test
    public void testAnchoredDialogAdapter_requestShowContent_forwardsDirectlyToLegacyMethod() {
        AutofillSheetUiController controller =
                AutofillSheetUiControllerFactory.createAnchoredDialogUiController(
                        mAnchoredDialogCoordinator);

        for (boolean expected : new boolean[] {true, false}) {
            for (boolean animate : new boolean[] {true, false}) {
                when(mAnchoredDialogCoordinator.requestShowContent(mContent)).thenReturn(expected);

                assertEquals(expected, controller.requestShowContent(mContent, animate));
                verify(mAnchoredDialogCoordinator).requestShowContent(mContent);
                verify(mAnchoredDialogCoordinator, never()).requestShowContentWithResult(any());
                clearInvocations(mAnchoredDialogCoordinator);
            }
        }
    }
}
