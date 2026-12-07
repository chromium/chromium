// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.status;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics;
import org.chromium.chrome.browser.omnibox.status.StatusMediator.StatusIconType;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.ui.base.TestActivity;

import java.util.function.BooleanSupplier;

/** Unit tests for {@link FuseboxPlusButtonIphController}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class FuseboxPlusButtonIphControllerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private UserEducationHelper mUserEducationHelper;
    @Mock private FuseboxSessionState mSessionState;
    @Mock private FuseboxMetrics mMetrics;
    @Captor private ArgumentCaptor<IphCommand> mIphCommandCaptor;

    private final SettableNonNullObservableSupplier<@FuseboxState Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
    private final SettableNonNullObservableSupplier<@StatusIconType Integer>
            mStatusIconTypeSupplier = ObservableSuppliers.createNonNull(StatusIconType.NONE);
    private boolean mIsFuseboxGuidedTourModeActive;
    private boolean mIsOffTheRecord;

    private View mStatusView;
    private FuseboxPlusButtonIphController mController;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        mStatusView = new View(activity);
        activity.setContentView(mStatusView);
        mController =
                createController(
                        mFuseboxStateSupplier,
                        mStatusIconTypeSupplier,
                        () -> mIsFuseboxGuidedTourModeActive,
                        () -> mIsOffTheRecord);
    }

    private FuseboxPlusButtonIphController createController(
            SettableNonNullObservableSupplier<@FuseboxState Integer> fuseboxStateSupplier,
            SettableNonNullObservableSupplier<@StatusIconType Integer> statusIconTypeSupplier,
            BooleanSupplier isFuseboxGuidedTourModeActiveSupplier,
            BooleanSupplier isOffTheRecordSupplier) {
        return new FuseboxPlusButtonIphController(
                mUserEducationHelper,
                mStatusView,
                fuseboxStateSupplier,
                statusIconTypeSupplier,
                isFuseboxGuidedTourModeActiveSupplier,
                isOffTheRecordSupplier);
    }

    private void setIphShowingState() {
        setIphShowingState(mFuseboxStateSupplier, mStatusIconTypeSupplier);
    }

    private void setIphShowingState(
            SettableNonNullObservableSupplier<@FuseboxState Integer> fuseboxStateSupplier,
            SettableNonNullObservableSupplier<@StatusIconType Integer> statusIconTypeSupplier) {
        fuseboxStateSupplier.set(FuseboxState.COMPACT);
        statusIconTypeSupplier.set(StatusIconType.FUSEBOX_PLUS_BUTTON);
    }

    @Test
    public void updateVisibility_compactAndPlusButton_showsIph() {
        doReturn(mMetrics).when(mSessionState).getMetrics();
        mController.beginInput(mSessionState);
        setIphShowingState();

        assertTrue(mController.isShowingForTesting());
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());
        IphCommand command = mIphCommandCaptor.getValue();
        command.fetchFromResources();
        assertEquals(FeatureConstants.FUSEBOX_PLUS_BUTTON_HINT_FEATURE, command.featureName);
        assertEquals(mStatusView, command.anchorView);
        assertEquals(R.string.fusebox_attachment_button_iph, command.stringId);
        assertEquals(R.string.fusebox_attachment_button_iph, command.accessibilityStringId);
        assertEquals(
                mStatusView.getContext().getString(R.string.fusebox_attachment_button_iph),
                command.contentString);
        command.onShowCallback.run();
        verify(mMetrics).notifyPlusButtonIphShown();
    }

    @Test
    public void updateVisibility_unfocusedNtpPlusButton_doesNotShowIph() {
        setIphShowingState();

        mFuseboxStateSupplier.set(FuseboxState.DISABLED);

        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void updateVisibility_compactWithOtherIcon_doesNotShowIph() {
        setIphShowingState();

        mStatusIconTypeSupplier.set(StatusIconType.PREVIEW_FAVICON);

        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void updateVisibility_anchorHidden_doesNotShowIph() {
        mStatusView.setVisibility(View.GONE);

        setIphShowingState();

        assertFalse(mController.isShowingForTesting());
    }

    @Test
    @Config(qualifiers = "land")
    public void updateVisibility_landscapeOnPhone_doesNotShowIph() {
        setIphShowingState();

        assertFalse(mController.isShowingForTesting());
    }

    @Test
    @Config(qualifiers = "sw600dp-land")
    public void updateVisibility_landscapeOnTablet_showsIph() {
        setIphShowingState();

        assertTrue(mController.isShowingForTesting());
    }

    @Test
    public void updateVisibility_expandedState_dismissesBubble() {
        setIphShowingState();

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void fuseboxGuidedTourMode_usesAlwaysTriggerFeature() {
        mIsFuseboxGuidedTourModeActive = true;

        setIphShowingState();

        assertTrue(mController.isShowingForTesting());
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());
        IphCommand command = mIphCommandCaptor.getValue();
        assertEquals(FeatureConstants.GENERIC_ALWAYS_TRIGGER_HELP_UI_FEATURE, command.featureName);
    }

    @Test
    public void updateVisibility_onNotShownCallback_resetsShowingState() {
        setIphShowingState();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());

        mIphCommandCaptor.getValue().onBlockedCallback.run();
        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void updateVisibility_onDismissCallback_resetsShowingState() {
        setIphShowingState();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());

        mIphCommandCaptor.getValue().onDismissCallback.run();
        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void destroy_unregistersObserversAndDismissesBubble() {
        setIphShowingState();

        mController.destroy();
        assertFalse(mController.isShowingForTesting());

        // Subsequent supplier updates after destroy should not trigger IPH.
        mFuseboxStateSupplier.set(FuseboxState.DISABLED);
        setIphShowingState();
        assertFalse(mController.isShowingForTesting());
    }

    @Test
    public void desktopPlatform_doesNotObserveOrShowIph() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        var fuseboxStateSupplier = ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
        var statusIconTypeSupplier = ObservableSuppliers.createNonNull(StatusIconType.NONE);

        var controller =
                createController(
                        fuseboxStateSupplier, statusIconTypeSupplier, () -> false, () -> false);

        assertFalse(fuseboxStateSupplier.hasObservers());
        assertFalse(statusIconTypeSupplier.hasObservers());

        setIphShowingState(fuseboxStateSupplier, statusIconTypeSupplier);

        assertFalse(controller.isShowingForTesting());
        verifyNoInteractions(mUserEducationHelper);
    }

    @Test
    public void updateVisibility_onNotShownCallback_doesNotNotifyMetrics() {
        doReturn(mMetrics).when(mSessionState).getMetrics();
        mController.beginInput(mSessionState);
        setIphShowingState();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());

        mIphCommandCaptor.getValue().onBlockedCallback.run();

        verifyNoInteractions(mMetrics);
    }

    @Test
    public void updateVisibility_offTheRecord_doesNotShowIph() {
        mIsOffTheRecord = true;

        setIphShowingState();

        assertFalse(mController.isShowingForTesting());
        verifyNoInteractions(mUserEducationHelper);
    }

    @Test
    public void onShowCallback_afterEndInput_doesNotNotifyMetrics() {
        doReturn(mMetrics).when(mSessionState).getMetrics();
        mController.beginInput(mSessionState);
        setIphShowingState();
        verify(mUserEducationHelper).requestShowIph(mIphCommandCaptor.capture());

        mController.endInput();
        mIphCommandCaptor.getValue().onShowCallback.run();

        verifyNoInteractions(mMetrics);
    }
}
