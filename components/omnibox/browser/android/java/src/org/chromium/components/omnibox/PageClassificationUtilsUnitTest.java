// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;

import java.util.Set;

/** Tests for {@link PageClassificationUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PageClassificationUtilsUnitTest {
    @Test
    public void testIsHubOrTabSearch() {
        assertTrue(PageClassificationUtils.isHubOrTabSearch(PageClassification.ANDROID_HUB));
        assertTrue(
                PageClassificationUtils.isHubOrTabSearch(
                        PageClassification.ANDROID_TAB_SEARCH_OVERLAY));
        assertFalse(PageClassificationUtils.isHubOrTabSearch(PageClassification.NTP));
        assertFalse(PageClassificationUtils.isHubOrTabSearch(PageClassification.BLANK));
    }

    @Test
    public void testIsFuseboxSupportedPageClassification() {
        verifyFuseboxSupportedPageClassifications(
                /* isOneStepAimAccessEnabled= */ false,
                Set.of(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                        PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                        PageClassification.BLANK,
                        PageClassification.HOME_PAGE,
                        PageClassification.OTHER));
    }

    @Test
    public void testIsFuseboxSupportedPageClassification_oneStepAimAccessEnabled() {
        verifyFuseboxSupportedPageClassifications(
                /* isOneStepAimAccessEnabled= */ true,
                Set.of(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                        PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                        PageClassification.BLANK,
                        PageClassification.HOME_PAGE,
                        PageClassification.OTHER,
                        PageClassification.ANDROID_SEARCH_WIDGET,
                        PageClassification.ANDROID_SHORTCUTS_WIDGET));
    }

    private void verifyFuseboxSupportedPageClassifications(
            boolean isOneStepAimAccessEnabled,
            Set<@PageClassification Integer> supportedPageClassifications) {
        for (@PageClassification int pageClass = PageClassification.MIN_VALUE;
                pageClass <= PageClassification.MAX_VALUE;
                pageClass++) {
            assertEquals(
                    "PageClassification=" + pageClass,
                    supportedPageClassifications.contains(pageClass),
                    PageClassificationUtils.isFuseboxSupportedPageClassification(
                            pageClass, isOneStepAimAccessEnabled));
        }
    }
}
