// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import static org.junit.Assert.assertEquals;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link HandoffUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HandoffUtilsUnitTest {
    @Test
    public void testAppendTextFragment_PreservesEmptyQueryAndCollapsesDirectives() {
        assertEquals(
                "https://example.com/page#section-1:~:text=hello%20world",
                HandoffUtils.appendTextFragment(
                        "https://example.com/page#section-1", "hello%20world"));
        assertEquals(
                "https://example.com/form?#:~:text=new",
                HandoffUtils.appendTextFragment("https://example.com/form?", "new"));
        assertEquals(
                "https://example.com/form?",
                HandoffUtils.appendTextFragment("https://example.com/form?#:~:text=old", ""));
        assertEquals(
                "https://example.com/form#sec:~:text=new",
                HandoffUtils.appendTextFragment(
                        "https://example.com/form#sec:~:targetText=foo&text=old", "new"));
        assertEquals(
                "https://example.com/form#sec",
                HandoffUtils.appendTextFragment(
                        "https://example.com/form#sec:~:targetText=foo&text=old", ""));
    }
}
