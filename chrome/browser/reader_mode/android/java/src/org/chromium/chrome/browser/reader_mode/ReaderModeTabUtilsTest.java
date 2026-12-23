// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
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

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.navigation_interception.InterceptNavigationDelegate;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.components.web_distiller.core.DistillerHeuristicsType;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

/** Unit tests for {@link ReaderModeTabUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ReaderModeTabUtilsTest {
    private static final GURL ARTICLE_URL = new GURL("https://example.com/article");
    private static final GURL ARTICLE_URL_WITH_REF = new GURL("https://example.com/article#top");
    private static final GURL OTHER_ARTICLE_URL = new GURL("https://example.com/other");
    private static final GURL DISTILLED_URL =
            new GURL("chrome-distiller://hash/?url=https%3A%2F%2Fexample.com%2Farticle");
    private static final GURL OTHER_DISTILLED_URL =
            new GURL("chrome-distiller://hash/?url=https%3A%2F%2Fexample.com%2Fother");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ReaderModeTabUtils.Natives mReaderModeTabUtilsJni;
    @Mock private WebDistillerUrlUtils.Natives mWebDistillerUrlUtilsJni;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    @Mock private PrefService mPrefService;
    @Mock private PrefService mOtrPrefService;
    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private WebContents mDestinationWebContents;
    @Mock private Callback<Boolean> mDistillCallback;
    @Mock private InterceptNavigationDelegate mInterceptNavigationDelegate;

    @Before
    public void setUp() {
        ReaderModeTabUtilsJni.setInstanceForTesting(mReaderModeTabUtilsJni);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
    }

    @Test
    public void testIsDistillerHeuristicsEnabled() {
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.NONE);
        assertFalse(ReaderModeTabUtils.isDistillerHeuristicsEnabled());

        int[] enabledTypes = {
            DistillerHeuristicsType.OG_ARTICLE,
            DistillerHeuristicsType.ADABOOST_MODEL,
            DistillerHeuristicsType.ALL_ARTICLES,
            DistillerHeuristicsType.ALWAYS_TRUE,
        };
        for (int type : enabledTypes) {
            ReaderModeTabUtils.setDistillerHeuristicsForTesting(type);
            assertTrue(
                    "Expected enabled for heuristic " + type,
                    ReaderModeTabUtils.isDistillerHeuristicsEnabled());
        }
    }

    @Test
    public void testIsHeuristicAlwaysTrue() {
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.ALWAYS_TRUE);
        assertTrue(ReaderModeTabUtils.isHeuristicAlwaysTrue());

        int[] nonAlwaysTrueTypes = {
            DistillerHeuristicsType.NONE,
            DistillerHeuristicsType.OG_ARTICLE,
            DistillerHeuristicsType.ADABOOST_MODEL,
            DistillerHeuristicsType.ALL_ARTICLES,
        };
        for (int type : nonAlwaysTrueTypes) {
            ReaderModeTabUtils.setDistillerHeuristicsForTesting(type);
            assertFalse(
                    "Expected false for heuristic " + type,
                    ReaderModeTabUtils.isHeuristicAlwaysTrue());
        }
    }

    @Test
    public void testIsExitingReaderMode_nullAndNonDistilledUrlsReturnFalse() {
        assertFalse(ReaderModeTabUtils.isExitingReaderMode(null, ARTICLE_URL));
        assertFalse(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, null));
        assertFalse(ReaderModeTabUtils.isExitingReaderMode(null, null));
        verifyNoInteractions(mWebDistillerUrlUtilsJni);

        assertFalse(ReaderModeTabUtils.isExitingReaderMode(ARTICLE_URL, OTHER_ARTICLE_URL));
    }

    @Test
    public void testIsExitingReaderMode_distilledToDistilledReturnsFalse() {
        when(mWebDistillerUrlUtilsJni.isDistilledPage(DISTILLED_URL.getSpec())).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.isDistilledPage(OTHER_DISTILLED_URL.getSpec()))
                .thenReturn(true);

        assertFalse(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, OTHER_DISTILLED_URL));
    }

    @Test
    public void testIsExitingReaderMode_emptyOrInvalidOriginalUrlReturnsFalse() {
        when(mWebDistillerUrlUtilsJni.isDistilledPage(DISTILLED_URL.getSpec())).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(DISTILLED_URL.getSpec()))
                .thenReturn(GURL.emptyGURL());

        assertFalse(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, GURL.emptyGURL()));

        GURL invalidUrl = new GURL("not a valid url");
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(DISTILLED_URL.getSpec()))
                .thenReturn(invalidUrl);
        assertFalse(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, invalidUrl));
    }

    @Test
    public void testIsExitingReaderMode_matchesOriginalUrlIgnoringRef() {
        when(mWebDistillerUrlUtilsJni.isDistilledPage(DISTILLED_URL.getSpec())).thenReturn(true);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(DISTILLED_URL.getSpec()))
                .thenReturn(ARTICLE_URL);

        assertTrue(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, ARTICLE_URL));
        assertTrue(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, ARTICLE_URL_WITH_REF));
        assertFalse(ReaderModeTabUtils.isExitingReaderMode(DISTILLED_URL, OTHER_ARTICLE_URL));
    }

    @Test
    public void testShouldExcludeMobileFriendly_respectsAccessibilityPrefAndHeuristics() {
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);

        // ADABOOST_MODEL excludes mobile-friendly pages only when a11y setting is disabled.
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.ADABOOST_MODEL);
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(false);
        assertTrue(ReaderModeTabUtils.shouldExcludeMobileFriendly(mTab));

        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(true);
        assertFalse(ReaderModeTabUtils.shouldExcludeMobileFriendly(mTab));

        // Non-ADABOOST heuristics do not exclude mobile-friendly pages even when a11y is disabled.
        when(mPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(false);
        int[] otherHeuristics = {
            DistillerHeuristicsType.NONE,
            DistillerHeuristicsType.OG_ARTICLE,
            DistillerHeuristicsType.ALL_ARTICLES,
            DistillerHeuristicsType.ALWAYS_TRUE,
        };
        for (int type : otherHeuristics) {
            ReaderModeTabUtils.setDistillerHeuristicsForTesting(type);
            assertFalse(
                    "Expected false for heuristic " + type,
                    ReaderModeTabUtils.shouldExcludeMobileFriendly(mTab));
        }
    }

    @Test
    public void testShouldExcludeMobileFriendly_routesToTabOtrProfilePrefs() {
        ReaderModeTabUtils.setDistillerHeuristicsForTesting(DistillerHeuristicsType.ADABOOST_MODEL);
        when(mTab.getProfile()).thenReturn(mOtrProfile);
        when(mUserPrefsJni.get(mOtrProfile)).thenReturn(mOtrPrefService);
        when(mOtrPrefService.getBoolean(Pref.READER_FOR_ACCESSIBILITY)).thenReturn(true);

        assertFalse(ReaderModeTabUtils.shouldExcludeMobileFriendly(mTab));
        assertTrue(ReaderModeTabUtils.isReaderModeAccessibilitySettingEnabled(mOtrProfile));
        verifyNoInteractions(mPrefService);
    }

    @Test
    public void testJniDelegationMethods() {
        ReaderModeTabUtils.distillCurrentPageAndViewIfSuccessful(mWebContents, mDistillCallback);
        verify(mReaderModeTabUtilsJni)
                .distillCurrentPageAndViewIfSuccessful(mWebContents, mDistillCallback);

        ReaderModeTabUtils.distillCurrentPage(mWebContents);
        verify(mReaderModeTabUtilsJni).distillCurrentPage(mWebContents);

        ReaderModeTabUtils.distillAndView(mWebContents, mDestinationWebContents);
        verify(mReaderModeTabUtilsJni).distillAndView(mWebContents, mDestinationWebContents);

        when(mReaderModeTabUtilsJni.getFormattedUrlFromOriginalDistillerUrl(ARTICLE_URL))
                .thenReturn("example.com/article");
        assertEquals(
                "example.com/article",
                ReaderModeTabUtils.getFormattedUrlFromOriginalDistillerUrl(ARTICLE_URL));

        ReaderModeTabUtils.setInterceptNavigationDelegate(
                mInterceptNavigationDelegate, mWebContents);
        verify(mReaderModeTabUtilsJni)
                .setInterceptNavigationDelegate(mInterceptNavigationDelegate, mWebContents);
    }
}
