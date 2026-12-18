// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.web_distiller.core;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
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
import org.chromium.url.GURL;

/** Unit tests for {@link WebDistillerUrlUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class WebDistillerUrlUtilsTest {
    private static final String DISTILLER_SCHEME = "chrome-distiller";
    private static final String ARTICLE_SPEC = "https://example.com/article";
    private static final String DISTILLED_SPEC =
            "chrome-distiller://hash/?url=https%3A%2F%2Fexample.com%2Farticle";
    private static final GURL ARTICLE_URL = new GURL(ARTICLE_SPEC);
    private static final GURL DISTILLED_URL = new GURL(DISTILLED_SPEC);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebDistillerUrlUtils.Natives mUrlUtilsJni;

    @Before
    public void setUp() {
        WebDistillerUrlUtilsJni.setInstanceForTesting(mUrlUtilsJni);
    }

    @Test
    public void testGetDistillerViewUrlFromUrl_emptyUrlShortCircuits() {
        assertEquals(
                "", WebDistillerUrlUtils.getDistillerViewUrlFromUrl(DISTILLER_SCHEME, "", "T"));
        verifyNoInteractions(mUrlUtilsJni);
    }

    @Test
    public void testGetDistillerViewUrlFromUrl_nullSchemeAsserts() {
        assertThrows(
                AssertionError.class,
                () -> WebDistillerUrlUtils.getDistillerViewUrlFromUrl(null, ARTICLE_SPEC, "Title"));
        verifyNoInteractions(mUrlUtilsJni);
    }

    @Test
    public void testGetDistillerViewUrlFromUrl_delegatesToJni() {
        when(mUrlUtilsJni.getDistillerViewUrlFromUrl(DISTILLER_SCHEME, ARTICLE_SPEC, "Title"))
                .thenReturn(DISTILLED_SPEC);

        assertEquals(
                DISTILLED_SPEC,
                WebDistillerUrlUtils.getDistillerViewUrlFromUrl(
                        DISTILLER_SCHEME, ARTICLE_SPEC, "Title"));
        verify(mUrlUtilsJni).getDistillerViewUrlFromUrl(DISTILLER_SCHEME, ARTICLE_SPEC, "Title");
    }

    @Test
    public void testGetOriginalUrlFromDistillerUrl_gurlEmptyShortCircuits() {
        GURL empty = GURL.emptyGURL();
        assertSame(empty, WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(empty));
        verifyNoInteractions(mUrlUtilsJni);
    }

    @Test
    public void testGetOriginalUrlFromDistillerUrl_gurlDelegatesToJni() {
        String spec = DISTILLED_URL.getSpec();
        when(mUrlUtilsJni.getOriginalUrlFromDistillerUrl(spec)).thenReturn(ARTICLE_URL);

        assertEquals(
                ARTICLE_URL, WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(DISTILLED_URL));
        verify(mUrlUtilsJni).getOriginalUrlFromDistillerUrl(spec);
    }

    @Test
    @SuppressWarnings("deprecation")
    public void testGetOriginalUrlFromDistillerUrl_stringEmptyAndValid() {
        assertEquals("", WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(""));
        verifyNoInteractions(mUrlUtilsJni);

        when(mUrlUtilsJni.getOriginalUrlFromDistillerUrl(DISTILLED_SPEC)).thenReturn(ARTICLE_URL);
        assertEquals(
                ARTICLE_SPEC, WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(DISTILLED_SPEC));
    }

    @Test
    public void testIsDistilledPage_stringNullEmptyAndNonDistillerSchemeShortCircuit() {
        assertFalse(WebDistillerUrlUtils.isDistilledPage((String) null));
        assertFalse(WebDistillerUrlUtils.isDistilledPage(""));
        assertFalse(WebDistillerUrlUtils.isDistilledPage(ARTICLE_SPEC));
        assertFalse(WebDistillerUrlUtils.isDistilledPage("chrome-distiller"));
        assertFalse(WebDistillerUrlUtils.isDistilledPage(DISTILLER_SCHEME + "x://host/"));
        assertFalse(WebDistillerUrlUtils.isDistilledPage(DISTILLER_SCHEME + "-foo://host/"));
        assertFalse(WebDistillerUrlUtils.isDistilledPage("x" + DISTILLER_SCHEME + "://host/"));
        assertFalse(WebDistillerUrlUtils.isDistilledPage("https://a.test/?u=" + DISTILLED_SPEC));
        verifyNoInteractions(mUrlUtilsJni);
    }

    @Test
    public void testIsDistilledPage_stringDistillerSchemeDelegatesToJni() {
        when(mUrlUtilsJni.isDistilledPage(DISTILLED_SPEC)).thenReturn(true);
        assertTrue(WebDistillerUrlUtils.isDistilledPage(DISTILLED_SPEC));

        String invalidDistillerSpec = "chrome-distiller://invalid";
        when(mUrlUtilsJni.isDistilledPage(invalidDistillerSpec)).thenReturn(false);
        assertFalse(WebDistillerUrlUtils.isDistilledPage(invalidDistillerSpec));
    }

    @Test
    public void testIsDistilledPage_gurlNullAndNonDistillerSchemeShortCircuit() {
        assertFalse(WebDistillerUrlUtils.isDistilledPage((GURL) null));
        assertFalse(WebDistillerUrlUtils.isDistilledPage(ARTICLE_URL));
        verifyNoInteractions(mUrlUtilsJni);
    }

    @Test
    public void testIsDistilledPage_gurlDistillerSchemeDelegatesToJni() {
        when(mUrlUtilsJni.isDistilledPage(DISTILLED_URL.getSpec())).thenReturn(true);
        assertTrue(WebDistillerUrlUtils.isDistilledPage(DISTILLED_URL));

        GURL invalidDistillerUrl = new GURL("chrome-distiller://invalid");
        when(mUrlUtilsJni.isDistilledPage(invalidDistillerUrl.getSpec())).thenReturn(false);
        assertFalse(WebDistillerUrlUtils.isDistilledPage(invalidDistillerUrl));
    }

    @Test
    public void testGetValueForKeyInUrl_emptyNullKeyAndValid() {
        assertNull(WebDistillerUrlUtils.getValueForKeyInUrl("", "url"));
        assertThrows(
                AssertionError.class,
                () -> WebDistillerUrlUtils.getValueForKeyInUrl(DISTILLED_SPEC, null));
        verifyNoInteractions(mUrlUtilsJni);

        when(mUrlUtilsJni.getValueForKeyInUrl(DISTILLED_SPEC, "url")).thenReturn(ARTICLE_SPEC);
        assertEquals(ARTICLE_SPEC, WebDistillerUrlUtils.getValueForKeyInUrl(DISTILLED_SPEC, "url"));
    }
}
