// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ATTRIBUTES;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.DISMISS_HANDLER;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_CONFIRM_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_REMOVE_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.SUBTITLE;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.TITLE;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetCoordinator.Delegate;
import org.chromium.components.autofill.autofill_ai.EntityAttributeUpdateType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/** Unit tests for {@link AutofillAiAttributionVerificationSheetMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillAiAttributionVerificationSheetMediatorTest {
    private static final String SAMPLE_TITLE = "Passport filled with Gemini";
    private static final String OTHER_TITLE = "Driver's license filled with Gemini";
    private static final String SAMPLE_SUBTITLE =
            "From your Photos. To stop seeing this suggestion, remove it from Chrome.";
    private static final String OTHER_SUBTITLE =
            "From your Gmail. To stop seeing this suggestion, remove it from Chrome.";
    private static final List<EntityAttributeUpdateDetails> SAMPLE_ATTRIBUTES =
            List.of(
                    new EntityAttributeUpdateDetails(
                            "Name",
                            "Alex Park",
                            /* oldAttributeValue= */ "",
                            EntityAttributeUpdateType.NEW_ENTITY_ATTRIBUTE_ADDED));
    private static final List<EntityAttributeUpdateDetails> OTHER_ATTRIBUTES =
            List.of(
                    new EntityAttributeUpdateDetails(
                            "Number",
                            "E12345678",
                            /* oldAttributeValue= */ "",
                            EntityAttributeUpdateType.NEW_ENTITY_ATTRIBUTE_ADDED));

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomSheetContent mBottomSheetContent;
    @Mock private Delegate mDelegate;

    private PropertyModel mModel;
    private AutofillAiAttributionVerificationSheetMediator mMediator;

    @Before
    public void setUp() {
        mMediator =
                new AutofillAiAttributionVerificationSheetMediator(
                        mBottomSheetController, mBottomSheetContent, mDelegate);
        mModel = mMediator.getModel();
    }

    @Test
    public void testInitialModel() {
        assertNotNull(mModel.get(DISMISS_HANDLER));
        assertNotNull(mModel.get(ON_CONFIRM_CLICKED));
        assertNotNull(mModel.get(ON_REMOVE_CLICKED));
        assertNull(mModel.get(TITLE));
        assertNull(mModel.get(SUBTITLE));
        assertNull(mModel.get(ATTRIBUTES));
    }

    @Test
    public void testRequestShowContent_showsAndExpandsSheetOnce() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(true);

        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        mMediator.requestShowContent(OTHER_TITLE, OTHER_SUBTITLE, OTHER_ATTRIBUTES);

        assertEquals(SAMPLE_TITLE, mModel.get(TITLE));
        assertEquals(SAMPLE_SUBTITLE, mModel.get(SUBTITLE));
        assertEquals(SAMPLE_ATTRIBUTES, mModel.get(ATTRIBUTES));
        InOrder inOrder = Mockito.inOrder(mBottomSheetController);
        inOrder.verify(mBottomSheetController)
                .requestShowContent(eq(mBottomSheetContent), /* animate= */ eq(true));
        inOrder.verify(mBottomSheetController).expandSheet();
        verify(mBottomSheetController, times(1))
                .requestShowContent(eq(mBottomSheetContent), anyBoolean());
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testRequestShowContent_rejectedPurgesQueueAndNotifiesDelegate() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(false);

        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        mModel.get(DISMISS_HANDLER).run();

        verify(mBottomSheetController)
                .hideContent(eq(mBottomSheetContent), /* animate= */ eq(false));
        verify(mBottomSheetController, never()).expandSheet();
        verify(mDelegate, times(1)).onDismissed();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void
            testRequestShowContent_dismissedSynchronouslyDuringShow_notifiesDelegateWithoutExpanding() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenAnswer(
                        invocation -> {
                            mModel.get(DISMISS_HANDLER).run();
                            return true;
                        });

        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        mModel.get(DISMISS_HANDLER).run();

        verify(mBottomSheetController, never()).expandSheet();
        verify(mDelegate, times(1)).onDismissed();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnConfirmClicked_whenShowing_hidesSheetAndNotifiesDelegateOnce() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(true);
        doAnswer(
                        invocation -> {
                            mModel.get(DISMISS_HANDLER).run();
                            return null;
                        })
                .when(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        mModel.get(ON_CONFIRM_CLICKED).run();
        mModel.get(ON_CONFIRM_CLICKED).run();
        mModel.get(ON_REMOVE_CLICKED).run();
        mModel.get(DISMISS_HANDLER).run();

        InOrder inOrder = Mockito.inOrder(mBottomSheetController, mDelegate);
        inOrder.verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        inOrder.verify(mDelegate).onConfirmed();
        verify(mBottomSheetController, times(1))
                .hideContent(eq(mBottomSheetContent), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onConfirmed();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnConfirmClicked_ignoredWhenNotShowing() {
        mModel.get(ON_CONFIRM_CLICKED).run();

        verifyNoInteractions(mBottomSheetController, mDelegate);
    }

    @Test
    public void testOnRemoveClicked_whenShowing_hidesSheetAndNotifiesDelegateOnce() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(true);
        doAnswer(
                        invocation -> {
                            mModel.get(DISMISS_HANDLER).run();
                            return null;
                        })
                .when(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        mModel.get(ON_REMOVE_CLICKED).run();
        mModel.get(ON_REMOVE_CLICKED).run();
        mModel.get(ON_CONFIRM_CLICKED).run();
        mModel.get(DISMISS_HANDLER).run();

        InOrder inOrder = Mockito.inOrder(mBottomSheetController, mDelegate);
        inOrder.verify(mBottomSheetController)
                .hideContent(
                        eq(mBottomSheetContent),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        inOrder.verify(mDelegate).onRemoved();
        verify(mBottomSheetController, times(1))
                .hideContent(eq(mBottomSheetContent), anyBoolean(), anyInt());
        verify(mDelegate, times(1)).onRemoved();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testOnRemoveClicked_ignoredWhenNotShowing() {
        mModel.get(ON_REMOVE_CLICKED).run();

        verifyNoInteractions(mBottomSheetController, mDelegate);
    }

    @Test
    public void testDismissHandler_whenShowing_notifiesDelegateOnceWithoutRehiding() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(true);
        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        mModel.get(DISMISS_HANDLER).run();
        mModel.get(DISMISS_HANDLER).run();

        verify(mBottomSheetController, never()).hideContent(eq(mBottomSheetContent), anyBoolean());
        verify(mDelegate, times(1)).onDismissed();
        verifyNoMoreInteractions(mDelegate);
    }

    @Test
    public void testDismissHandler_ignoredWhenNotShowing() {
        mModel.get(DISMISS_HANDLER).run();

        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testDestroy_whenShowing_hidesContentWithoutNotifyingDelegate() {
        when(mBottomSheetController.requestShowContent(eq(mBottomSheetContent), eq(true)))
                .thenReturn(true);
        doAnswer(
                        invocation -> {
                            mModel.get(DISMISS_HANDLER).run();
                            return null;
                        })
                .when(mBottomSheetController)
                .hideContent(eq(mBottomSheetContent), eq(false));
        mMediator.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        mMediator.destroy();
        mMediator.destroy();

        verify(mBottomSheetController, times(1))
                .hideContent(eq(mBottomSheetContent), /* animate= */ eq(false));
        verifyNoInteractions(mDelegate);
    }

    @Test
    public void testDestroy_whenNotShowing_noOp() {
        mMediator.destroy();

        verifyNoInteractions(mBottomSheetController, mDelegate);
    }
}
