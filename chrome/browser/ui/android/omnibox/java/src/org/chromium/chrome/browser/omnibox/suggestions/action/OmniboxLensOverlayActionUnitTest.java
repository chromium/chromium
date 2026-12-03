// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.action.ActionPresentationMode;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.components.omnibox.action.OmniboxActionId;

/** Tests for {@link OmniboxLensOverlayAction}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OmniboxLensOverlayActionUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private OmniboxActionDelegate mGenericDelegate;

    private OmniboxLensOverlayAction mAction;

    @Before
    public void setUp() {
        mAction = new OmniboxLensOverlayAction(12345L, "Ask Google", "Ask Google");
    }

    @Test
    public void testConstructor() {
        assertEquals(OmniboxActionId.CONTEXTUAL_SEARCH_OPEN_LENS, mAction.actionId);
        assertEquals(ActionPresentationMode.CHIP, mAction.presentationMode);
        assertEquals("Ask Google", mAction.hint);
        assertEquals("Ask Google", mAction.accessibilityHint);
    }

    @Test
    public void testExecute_success() {
        assertTrue(mAction.execute(mGenericDelegate));
        verify(mGenericDelegate).openLensOverlay();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTEXTUAL_TASKS_ENTRY_POINTS)
    public void testIcon_usesSparkOnDesktopWhenEntryPointsEnabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        var action = new OmniboxLensOverlayAction(12345L, "Ask Google", "Ask Google");
        assertEquals(R.drawable.search_spark_black_24dp, action.icon.chipIconRes);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTEXTUAL_TASKS_ENTRY_POINTS)
    public void testIcon_usesLensOnNonDesktopWhenEntryPointsEnabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        var action = new OmniboxLensOverlayAction(12345L, "Ask Google", "Ask Google");
        assertEquals(LensController.getInstance().getLensIconResourceId(), action.icon.chipIconRes);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTEXTUAL_TASKS_ENTRY_POINTS)
    public void testIcon_usesLensWhenEntryPointsDisabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        var action = new OmniboxLensOverlayAction(12345L, "Ask Google", "Ask Google");
        assertEquals(LensController.getInstance().getLensIconResourceId(), action.icon.chipIconRes);
    }
}
