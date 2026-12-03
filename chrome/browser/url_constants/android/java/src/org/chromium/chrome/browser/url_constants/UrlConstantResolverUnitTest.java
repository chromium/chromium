// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.url_constants;

import static org.junit.Assert.assertEquals;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalBookmarksUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalHistoryUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeBookmarksUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeHistoryUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNtpGurl;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNtpUrl;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.url.GURL;

/** Unit tests for {@link UrlConstantResolver}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
public class UrlConstantResolverUnitTest {
    private static final String OVERRIDE_URL = "OVERRIDE";
    private UrlConstantResolver mResolver;

    @Before
    public void setUp() {
        mResolver = new UrlConstantResolver();
    }

    @Test
    public void testGetNtpUrl_NoOverride() {
        assertEquals(getOriginalNativeNtpUrl(), mResolver.getNtpUrl());
    }

    @Test
    public void testGetBookmarksPageUrl_NoOverride() {
        assertEquals(getOriginalNativeBookmarksUrl(), mResolver.getBookmarksPageUrl());
    }

    @Test
    public void testGetHistoryPageUrl_NoOverride() {
        assertEquals(getOriginalNativeHistoryUrl(), mResolver.getHistoryPageUrl());
    }

    @Test
    public void testGetNtpUrl_WithOverrideEnabled() {
        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> OVERRIDE_URL);
        assertEquals(OVERRIDE_URL, mResolver.getNtpUrl());
    }

    @Test
    public void testGetNtpUrl_WithOverrideDisabled() {
        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> null);
        assertEquals(getOriginalNativeNtpUrl(), mResolver.getNtpUrl());
    }

    @Test
    public void testGetBookmarksPageUrl_WithOverrideEnabled() {
        mResolver.registerOverride(getOriginalNativeBookmarksUrl(), () -> OVERRIDE_URL);
        assertEquals(OVERRIDE_URL, mResolver.getBookmarksPageUrl());
    }

    @Test
    public void testGetBookmarksPageUrl_WithOverrideDisabled() {
        mResolver.registerOverride(getOriginalNativeBookmarksUrl(), () -> null);
        assertEquals(getOriginalNativeBookmarksUrl(), mResolver.getBookmarksPageUrl());
    }

    @Test
    public void testGetHistoryPageUrl_WithOverrideEnabled() {
        mResolver.registerOverride(getOriginalNativeHistoryUrl(), () -> OVERRIDE_URL);
        assertEquals(OVERRIDE_URL, mResolver.getHistoryPageUrl());
    }

    @Test
    public void testGetHistoryPageUrl_WithOverrideDisabled() {
        mResolver.registerOverride(getOriginalNativeHistoryUrl(), () -> null);
        assertEquals(getOriginalNativeHistoryUrl(), mResolver.getHistoryPageUrl());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testAllOverridesEnabled_FeatureDisabled() {
        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> OVERRIDE_URL);
        mResolver.registerOverride(getOriginalNativeBookmarksUrl(), () -> OVERRIDE_URL);
        mResolver.registerOverride(getOriginalNativeHistoryUrl(), () -> OVERRIDE_URL);
        assertEquals(getOriginalNativeNtpUrl(), mResolver.getNtpUrl());
        assertEquals(getOriginalNativeBookmarksUrl(), mResolver.getBookmarksPageUrl());
        assertEquals(getOriginalNativeHistoryUrl(), mResolver.getHistoryPageUrl());
    }

    @Test
    public void testGetNtpGurl_NoOverride() {
        assertEquals(new GURL(getOriginalNativeNtpUrl()), mResolver.getNtpGurl());
    }

    @Test
    public void testGetNtpGurl_WithOverrideEnabled() {
        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> "https://example.com");
        assertEquals(new GURL("https://example.com"), mResolver.getNtpGurl());
    }

    @Test
    public void testGetOriginalNtpGurl() {
        GURL ntpGurl = getOriginalNtpGurl();
        Assert.assertTrue(ntpGurl.isValid());
        Assert.assertEquals(UrlConstants.NTP_HOST, ntpGurl.getHost());
        Assert.assertEquals(UrlConstants.CHROME_SCHEME, ntpGurl.getScheme());
        Assert.assertTrue(UrlUtilities.isNtpUrl(ntpGurl));
    }

    @Test
    public void testNormalizeAndGetUrlOverrideIfPresent() {
        assertEquals(
                getOriginalNativeNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNativeNtpUrl()));
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNtpUrl()));

        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> null);
        assertEquals(
                getOriginalNativeNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNativeNtpUrl()));

        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> OVERRIDE_URL);
        assertEquals(
                OVERRIDE_URL,
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNativeNtpUrl()));
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNtpUrl()));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CHROME_NATIVE_URL_OVERRIDING)
    public void testNormalizeAndGetUrlOverrideIfPresent_FeatureDisabled() {
        mResolver.registerOverride(getOriginalNativeNtpUrl(), () -> OVERRIDE_URL);
        mResolver.registerOverride(getOriginalNativeBookmarksUrl(), () -> OVERRIDE_URL);
        assertEquals(
                getOriginalNativeNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(getOriginalNativeNtpUrl()));
        assertEquals(
                "chrome-native://bookmarks/folder/123",
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://bookmarks/folder/123"));
    }

    @Test
    public void
            testNormalizeAndGetUrlOverrideIfPresent_MatchesSubpathsQueryFragmentsAndMissingTrailingSlash() {
        mResolver.registerOverride(
                getOriginalNativeNtpUrl(), UrlConstantResolver::getOriginalNtpUrl);
        mResolver.registerOverride(
                getOriginalNativeBookmarksUrl(), UrlConstantResolver::getOriginalBookmarksUrl);
        mResolver.registerOverride(
                getOriginalNativeHistoryUrl(), UrlConstantResolver::getOriginalHistoryUrl);

        // Missing trailing slash.
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://newtab"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://bookmarks"));
        assertEquals(
                getOriginalHistoryUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://history"));

        // Subpaths (e.g. BookmarkManagerMediator folder URLs).
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://bookmarks/folder/123"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://bookmarks/folder/123/"));
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://newtab/subpath"));

        // Query parameters (e.g. HistoryPage search queries).
        assertEquals(
                getOriginalHistoryUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://history/?q=search+term"));
        assertEquals(
                getOriginalHistoryUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://history?q=search"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://bookmarks/?q=foo"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://bookmarks?q=foo"));

        // Fragments.
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://newtab/#most_visited"));
        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "chrome-native://newtab#most_visited"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://bookmarks/#123"));
    }

    @Test
    public void testNormalizeAndGetUrlOverrideIfPresent_CaseInsensitiveSchemeAndHost() {
        mResolver.registerOverride(
                getOriginalNativeNtpUrl(), UrlConstantResolver::getOriginalNtpUrl);
        mResolver.registerOverride(
                getOriginalNativeBookmarksUrl(), UrlConstantResolver::getOriginalBookmarksUrl);
        mResolver.registerOverride(
                getOriginalNativeHistoryUrl(), UrlConstantResolver::getOriginalHistoryUrl);

        assertEquals(
                getOriginalNtpUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("CHROME-NATIVE://NEWTAB/"));
        assertEquals(
                getOriginalBookmarksUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent(
                        "Chrome-Native://Bookmarks/folder/1"));
        assertEquals(
                getOriginalHistoryUrl(),
                mResolver.normalizeAndGetUrlOverrideIfPresent("chrome-native://HISTORY/?q=test"));
    }

    @Test
    public void testNormalizeAndGetUrlOverrideIfPresent_OverrideDisabledReturnsOriginalUrl() {
        mResolver.registerOverride(getOriginalNativeBookmarksUrl(), () -> null);
        String folderUrl = "chrome-native://bookmarks/folder/123";
        assertEquals(folderUrl, mResolver.normalizeAndGetUrlOverrideIfPresent(folderUrl));
    }

    @Test
    public void
            testNormalizeAndGetUrlOverrideIfPresent_NonMatchingAndMalformedUrlsReturnUnchanged() {
        mResolver.registerOverride(
                getOriginalNativeNtpUrl(), UrlConstantResolver::getOriginalNtpUrl);
        mResolver.registerOverride(
                getOriginalNativeBookmarksUrl(), UrlConstantResolver::getOriginalBookmarksUrl);
        mResolver.registerOverride(
                getOriginalNativeHistoryUrl(), UrlConstantResolver::getOriginalHistoryUrl);

        String[] nonMatchingUrls = {
            // Different schemes.
            "chrome://newtab/",
            "chrome://bookmarks/folder/123",
            "chrome://history/?q=test",
            "https://newtab/",
            "https://bookmarks/folder/123",
            // Unregistered or prefix-matching hosts.
            "chrome-native://newtablet/",
            "chrome-native://bookmarks-extra/",
            "chrome-native://downloads/",
            // Empty host or opaque URIs.
            "chrome-native:///bookmarks/",
            "chrome-native:///",
            "chrome-native:newtab",
            "chrome-native:bookmarks/folder/123",
            // Userinfo or port in authority.
            "chrome-native://user@bookmarks/",
            "chrome-native://@bookmarks/",
            "chrome-native://bookmarks:8080/",
            "chrome-native://bookmarks:/",
            "chrome-native://bookmarks@pdf/",
            // Percent-encoded host.
            "chrome-native://%62ookmarks/",
            // Empty or invalid strings.
            "",
            "not-a-url",
        };
        for (String url : nonMatchingUrls) {
            assertEquals(url, mResolver.normalizeAndGetUrlOverrideIfPresent(url));
        }
    }
}
