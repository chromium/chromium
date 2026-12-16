// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.ShowTermsOfService;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.ChildAccountStatusLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MediatorCreated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.NativeReady;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.PoliciesLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.TosLinkClicked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.UmaLinkClicked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninStateMachine.ExternalState;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninStateMachine.Phase;

import java.util.List;

/**
 * Unit tests for {@link FullscreenSigninStateMachine}.
 *
 * <p>Behaviour visible outside the screen is tested through {@link FullscreenSigninMediatorTest}.
 * These tests cover only transitions that can't be observed or set up through the mediator.
 */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class FullscreenSigninStateMachineTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ExternalState mExternalState;
    private FullscreenSigninStateMachine mStateMachine;

    @Before
    public void setUp() {
        mStateMachine = new FullscreenSigninStateMachine(mExternalState);
    }

    @Test
    public void testLoadEventsAfterReady_areIgnored() {
        when(mExternalState.getAccountIdsIfLoaded()).thenReturn(List.of());
        when(mExternalState.isChildAccountStatusLoaded()).thenReturn(true);
        when(mExternalState.arePoliciesLoaded()).thenReturn(true);
        mStateMachine.handle(new MediatorCreated());
        assertEquals(Phase.READY, mStateMachine.getPhase());

        assertTrue(mStateMachine.handle(new NativeReady()).isEmpty());
        assertTrue(mStateMachine.handle(new PoliciesLoaded()).isEmpty());
        assertTrue(mStateMachine.handle(new ChildAccountStatusLoaded()).isEmpty());
        assertEquals(Phase.READY, mStateMachine.getPhase());
    }

    @Test
    public void testFooterLinkClicks_ignoredWhileLoadingOrWhenMetricsDisabledByPolicy() {
        assertTrue(mStateMachine.handle(new TosLinkClicked()).isEmpty());
        assertTrue(mStateMachine.handle(new UmaLinkClicked()).isEmpty());

        when(mExternalState.getAccountIdsIfLoaded()).thenReturn(List.of());
        when(mExternalState.isChildAccountStatusLoaded()).thenReturn(true);
        when(mExternalState.arePoliciesLoaded()).thenReturn(true);
        when(mExternalState.isMetricsReportingPermittedByPolicy()).thenReturn(false);
        mStateMachine.handle(new MediatorCreated());

        assertEquals(
                List.of(ShowTermsOfService.INSTANCE), mStateMachine.handle(new TosLinkClicked()));
        assertTrue(mStateMachine.handle(new UmaLinkClicked()).isEmpty());
    }
}
