// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ATTRIBUTES;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.SUBTITLE;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.TITLE;

import android.view.View;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetBridge.NativeAutofillAiAttributionVerificationSheetBridge;
import org.chromium.components.autofill.autofill_ai.EntityAttributeUpdateType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.util.List;

/** Unit tests for {@link AutofillAiAttributionVerificationSheetBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillAiAttributionVerificationSheetBridgeTest {
    private static final long NATIVE_BRIDGE = 12345L;
    private static final long OTHER_NATIVE_BRIDGE = 67890L;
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

    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AutofillAiAttributionVerificationSheetBridge.Natives mBridgeNatives;

    private TestActivity mActivity;
    private WindowAndroid mWindow;
    private JniRawPtr<NativeAutofillAiAttributionVerificationSheetBridge> mNativeBridge;
    private AutofillAiAttributionVerificationSheetBridge mBridge;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mWindow = new WindowAndroid(mActivity, /* occlusionTrackingAllowed= */ true);
        lenient()
                .when(mBottomSheetController.requestShowContent(any(), anyBoolean()))
                .thenReturn(true);
        BottomSheetControllerFactory.attach(mWindow, mBottomSheetController);
        AutofillAiAttributionVerificationSheetBridgeJni.setInstanceForTesting(mBridgeNatives);
        mNativeBridge = JniRawPtr.createForTesting(NATIVE_BRIDGE);
        mBridge = new AutofillAiAttributionVerificationSheetBridge(mNativeBridge, mWindow);
    }

    @After
    public void tearDown() {
        mBridge.destroy();
        BottomSheetControllerFactory.detach(mBottomSheetController);
        mWindow.destroy();
    }

    @Test
    public void testRequestShowContent_showsAndExpandsSheet() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        AutofillAiAttributionVerificationSheetCoordinator coordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(coordinator);
        assertEquals(SAMPLE_TITLE, coordinator.getPropertyModelForTesting().get(TITLE));
        assertEquals(SAMPLE_SUBTITLE, coordinator.getPropertyModelForTesting().get(SUBTITLE));
        assertEquals(SAMPLE_ATTRIBUTES, coordinator.getPropertyModelForTesting().get(ATTRIBUTES));
        verify(mBottomSheetController)
                .requestShowContent(eq(coordinator.getViewForTesting()), /* animate= */ eq(true));
        verify(mBottomSheetController).expandSheet();
    }

    @Test
    public void testRequestShowContent_calledMultipleTimes_destroysPreviousCoordinator() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator firstCoordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(firstCoordinator);

        mBridge.requestShowContent(OTHER_TITLE, OTHER_SUBTITLE, OTHER_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator secondCoordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(secondCoordinator);
        assertEquals(OTHER_TITLE, secondCoordinator.getPropertyModelForTesting().get(TITLE));
        assertEquals(OTHER_SUBTITLE, secondCoordinator.getPropertyModelForTesting().get(SUBTITLE));
        assertEquals(
                OTHER_ATTRIBUTES, secondCoordinator.getPropertyModelForTesting().get(ATTRIBUTES));

        verify(mBottomSheetController)
                .hideContent(eq(firstCoordinator.getViewForTesting()), /* animate= */ eq(false));
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_whenBottomSheetControllerNull_notifiesDismissed() {
        WindowAndroid windowWithoutController =
                new WindowAndroid(mActivity, /* occlusionTrackingAllowed= */ true);
        JniRawPtr<NativeAutofillAiAttributionVerificationSheetBridge> nativeBridge =
                JniRawPtr.createForTesting(OTHER_NATIVE_BRIDGE);
        AutofillAiAttributionVerificationSheetBridge bridge =
                new AutofillAiAttributionVerificationSheetBridge(
                        nativeBridge, windowWithoutController);

        bridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        verify(mBridgeNatives).onDismissed(nativeBridge);
        verifyNoMoreInteractions(mBridgeNatives);
        assertNull(bridge.getCoordinatorForTesting());
        bridge.destroy();
        windowWithoutController.destroy();
    }

    @Test
    public void testRequestShowContent_whenContextNull_notifiesDismissed() {
        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getContext()).thenReturn(new WeakReference<>(null));
        BottomSheetControllerProvider.setInstanceForTesting(mBottomSheetController);
        JniRawPtr<NativeAutofillAiAttributionVerificationSheetBridge> nativeBridge =
                JniRawPtr.createForTesting(OTHER_NATIVE_BRIDGE);
        AutofillAiAttributionVerificationSheetBridge bridge =
                new AutofillAiAttributionVerificationSheetBridge(nativeBridge, window);

        bridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        verify(mBridgeNatives).onDismissed(nativeBridge);
        verifyNoMoreInteractions(mBridgeNatives);
        assertNull(bridge.getCoordinatorForTesting());
        bridge.destroy();
    }

    @Test
    public void testOnConfirmed_notifiesNativeAndClearsCoordinator() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator coordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(coordinator);
        AutofillAiAttributionVerificationSheetView view = coordinator.getViewForTesting();

        View confirmButton =
                view.getContentView()
                        .findViewById(
                                R.id.autofill_ai_attribution_verification_sheet_confirm_button);
        confirmButton.performClick();

        assertNull(mBridge.getCoordinatorForTesting());
        verify(mBottomSheetController, times(1))
                .hideContent(
                        eq(view),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mBottomSheetController, never()).hideContent(eq(view), anyBoolean());
        verify(mBridgeNatives).onConfirmed(mNativeBridge);
        verifyNoMoreInteractions(mBridgeNatives);
    }

    @Test
    public void testOnConfirmed_whenNativeDestroyed_doesNothing() {
        mBridge.destroy();
        mBridge.onConfirmed();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnRemoved_notifiesNativeAndClearsCoordinator() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator coordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(coordinator);
        AutofillAiAttributionVerificationSheetView view = coordinator.getViewForTesting();

        View removeButton =
                view.getContentView()
                        .findViewById(
                                R.id.autofill_ai_attribution_verification_sheet_remove_button);
        removeButton.performClick();

        assertNull(mBridge.getCoordinatorForTesting());
        verify(mBottomSheetController, times(1))
                .hideContent(
                        eq(view),
                        /* animate= */ eq(true),
                        eq(StateChangeReason.INTERACTION_COMPLETE));
        verify(mBottomSheetController, never()).hideContent(eq(view), anyBoolean());
        verify(mBridgeNatives).onRemoved(mNativeBridge);
        verifyNoMoreInteractions(mBridgeNatives);
    }

    @Test
    public void testOnRemoved_whenNativeDestroyed_doesNothing() {
        mBridge.destroy();
        mBridge.onRemoved();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnDismissed_notifiesNativeAndClearsCoordinator() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator coordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(coordinator);
        AutofillAiAttributionVerificationSheetView view = coordinator.getViewForTesting();

        view.destroy();

        assertNull(mBridge.getCoordinatorForTesting());
        verify(mBottomSheetController, never()).hideContent(eq(view), anyBoolean());
        verify(mBridgeNatives).onDismissed(mNativeBridge);
        verifyNoMoreInteractions(mBridgeNatives);
    }

    @Test
    public void testDestroy_hidesCoordinatorWithoutNotifyingNative() {
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);
        AutofillAiAttributionVerificationSheetCoordinator coordinator =
                mBridge.getCoordinatorForTesting();
        assertNotNull(coordinator);

        mBridge.destroy();

        assertNull(mBridge.getCoordinatorForTesting());
        verify(mBottomSheetController)
                .hideContent(eq(coordinator.getViewForTesting()), /* animate= */ eq(false));
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testDestroy_whenCoordinatorNotCreated_noOp() {
        mBridge.destroy();

        verifyNoInteractions(mBottomSheetController);
        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testOnDismissed_whenNativeDestroyed_doesNothing() {
        mBridge.destroy();
        mBridge.onDismissed();

        verifyNoInteractions(mBridgeNatives);
    }

    @Test
    public void testRequestShowContent_whenNativeDestroyed_doesNothing() {
        mBridge.destroy();
        mBridge.requestShowContent(SAMPLE_TITLE, SAMPLE_SUBTITLE, SAMPLE_ATTRIBUTES);

        assertNull(mBridge.getCoordinatorForTesting());
        verifyNoInteractions(mBottomSheetController);
        verifyNoInteractions(mBridgeNatives);
    }
}
