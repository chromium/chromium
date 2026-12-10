// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;

import android.text.SpannableString;

import androidx.annotation.Nullable;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.url.GURL;

/** Unit tests for {@link UrlBarData}. */
@RunWith(BaseRobolectricTestRunner.class)
public class UrlBarDataUnitTest {
    @Test
    public void forUrlAndText_nonHttpOrHttps_DisplayTextDiffersFromUrl() {
        var url = new GURL("data:text/html,blah,blah");
        UrlBarData data = UrlBarData.forUrlAndText(url, "data:text/html,blah", "BLAH");
        assertEquals(url, data.url);
        assertEquals("data:text/html,blah", data.displayText);
        assertEquals(0, data.originStartIndex);
        // Ensure that the end index is the length of the display text and not the URL.
        assertEquals(data.displayText.length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_aboutUri_NoSlashes() {
        var aboutUrl = new GURL("about:blank#verylongurl.totallylegit.notsuspicious.url.com");
        UrlBarData data = UrlBarData.forUrlAndText(aboutUrl, aboutUrl.getSpec());
        assertEquals(aboutUrl, data.url);
        assertEquals(aboutUrl.getSpec(), data.displayText);
        assertEquals(0, data.originStartIndex);
        // Ensure that the end index is the length of the display text and not the URL.
        assertEquals(aboutUrl.getSpec().length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_aboutUri_WithSlashes() {
        var aboutUrl = new GURL("about://blank#verylongurl.totallylegit.notsuspicious.url.com");
        UrlBarData data = UrlBarData.forUrlAndText(aboutUrl, aboutUrl.getSpec());
        assertEquals(aboutUrl, data.url);
        assertEquals(aboutUrl.getSpec(), data.displayText);
        assertEquals(0, data.originStartIndex);
        // Ensure that the end index is the length of the display text and not the URL.
        assertEquals(aboutUrl.getSpec().length(), data.originEndIndex);
    }

    @Test
    public void originSpans() {
        verifyOriginSpan("", null, "");
        verifyOriginSpan("about:blank", null, "about:blank");

        verifyOriginSpan("chrome://flags/", null, "chrome://flags");
        verifyOriginSpan("chrome://flags/?egads", null, "chrome://flags/?egads");

        verifyOriginSpan("http://www.google.com", null, "http://www.google.com");
        verifyOriginSpan("http://www.google.com", null, "http://www.google.com/");
        verifyOriginSpan("http://www.google.com", "/?q=blah", "http://www.google.com/?q=blah");

        verifyOriginSpan("https://www.google.com", null, "https://www.google.com");
        verifyOriginSpan("https://www.google.com", null, "https://www.google.com/");
        verifyOriginSpan("https://www.google.com", "/?q=blah", "https://www.google.com/?q=blah");

        // crbug.com/41132542
        String testUrl =
                "https://disneyworld.disney.go.com/special-offers/"
                    + "?CMP=KNC-WDW_FY15_DOM_Q1RO_BR_Gold_SpOffer|G|4141300.RR.AM.01.47"
                    + "&keyword_id=s6JyxRifG_dm|walt%20disney%20world|37174067873|e|1540wwa14043";
        verifyOriginSpan(
                "https://disneyworld.disney.go.com",
                "/special-offers/?CMP=KNC-WDW_FY15_DOM_Q1RO_BR_Gold_SpOffer|G|4141300.RR.AM.01.47"
                        + "&keyword_id=s6JyxRifG_dm|walt%20disney%20world|37174067873|e|"
                        + "1540wwa14043",
                testUrl);

        // crbug.com/41132753
        verifyOriginSpan("ftp://example.com/ftp.html", null, "ftp://example.com/ftp.html");

        // crbug.com/40400510
        verifyOriginSpan("file:///dev/blah", null, "file:///dev/blah");
        verifyOriginSpan(
                "javascript:window.alert('hello');", null, "javascript:window.alert('hello');");
        verifyOriginSpan(
                "data:text/html;charset=utf-8,Page%201",
                null, "data:text/html;charset=utf-8,Page%201");

        // crbug.com/40052250
        verifyOriginSpan("blob:https://origin", "/GUID", "blob:https://origin/GUID");
        verifyOriginSpan("blob:http://origin", "/GUID", "blob:http://origin/GUID");
        verifyOriginSpan("blob:google.com", "/GUID", "blob:google.com/GUID");

        // crbug.com/40200799
        verifyOriginSpan("content://dev/blah", null, "content://dev/blah");
    }

    // http://crbug.com/40072988
    @Test
    public void forUrlAndText_missingDisplayTextSchemeDoesNotConfuseHosts() {
        var url = new GURL("https://www.a.com/https://bbb.com/i.htm");
        var displayText = "a.com/https://bbb.com/i.htm";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("a.com".length(), data.originEndIndex);
    }

    // http://crbug.com/40072988
    @Test
    public void forUrlAndText_missingDisplayTextSchemeDoesNotConfusePaths() {
        var url = new GURL("https://www.a.com/?k=v/bbb.com/i.htm");
        var displayText = "a.com/?k=v/bbb.com/i.htm";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("a.com".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_portNumberDoesNotConfuseHostForScheme() {
        var url = new GURL("https://https:1234/abcd");
        var displayText = "https:1234/abcd";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("https:1234".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_doesNotExtractPathFromUnsupportedSchemes() {
        var url = new GURL("data:google.com/test");
        var displayText = "data:google.com/test";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals(displayText.length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_lookupPathInEligibleBlobScheme() {
        var url = new GURL("blob:https://www.a.com/1234-5678");
        var displayText = "blob:https://www.a.com/1234-5678";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("blob:https://www.a.com".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_lookupPathInUppercaseScheme() {
        var url = new GURL("HTTPS://www.a.com/1234-5678");
        var displayText = "HTTPS://www.a.com/1234-5678";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("HTTPS://www.a.com".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_lookupPathInUppercaseOuterBlobScheme() {
        var url = new GURL("BLOB:https://www.a.com/1234-5678");
        var displayText = "BLOB:https://www.a.com/1234-5678";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("BLOB:https://www.a.com".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_lookupPathInUppercaseInnerBlobScheme() {
        var url = new GURL("blob:HTTPS://www.a.com/1234-5678");
        var displayText = "blob:HTTPS://www.a.com/1234-5678";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("blob:HTTPS://www.a.com".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_skipPathInNonEligibleBlobScheme() {
        var url = new GURL("blob:object://www.a.com/1234-5678");
        var displayText = "blob:object://www.a.com/1234-5678";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("blob:object:".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_misleadingBlobUrlHandledCorrectly() {
        var url = new GURL("blob:https:///");
        // Pick embedded scheme that is eligible for host/path split.
        var displayText = "blob:https:///";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("blob:https:///".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_maliciousHostName() {
        // Captures a corner case variant, where DNS resolves "https" host.
        var url = new GURL("https://https:1234/https://a.com/");
        var displayText = "https:1234/https://a.com/";
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(url, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals("https:1234".length(), data.originEndIndex);
    }

    @Test
    public void forUrlAndText_invalidUrl() {
        var displayText = "example.com/https://www.google.com";
        var url = new GURL(displayText); // invalid.
        assertFalse(url.isValid());
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(null, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals(0, data.originEndIndex);
    }

    @Test
    public void forUrlAndText_emptyUrl() {
        var displayText = "example.com/https://www.google.com";
        var url = GURL.emptyGURL();
        assertFalse(url.isValid());
        UrlBarData data = UrlBarData.forUrlAndText(url, displayText);
        assertEquals(null, data.url);
        assertEquals(displayText, data.displayText);
        assertEquals(0, data.originStartIndex);
        assertEquals(0, data.originEndIndex);
    }

    @Test
    public void forUrlAndText_filesystemSchemeOriginBoundary() {
        verifyOriginSpan(
                "filesystem:https://accounts.google.com.attacker.com",
                "/temporary/index.html",
                "filesystem:https://accounts.google.com.attacker.com/temporary/index.html");
        verifyOriginSpan(
                "filesystem:http://accounts.google.com.attacker.com:8080",
                "/temporary/spoof.html",
                "filesystem:http://accounts.google.com.attacker.com:8080/temporary/spoof.html");
        verifyOriginSpan(
                "filesystem:https://origin",
                "/persistent/file.txt",
                "filesystem:https://origin/persistent/file.txt");
    }

    @Test
    public void forUrlAndText_filesystemPreservesSpannableAndHandlesUppercaseDisplayText() {
        String rawUrl = "filesystem:https://accounts.google.com.attacker.com/temporary/index.html";
        SpannableString styledText = new SpannableString(rawUrl);
        UrlBarData styledData = UrlBarData.forUrlAndText(new GURL(rawUrl), styledText);
        assertSame(styledText, styledData.displayText);
        assertEquals(0, styledData.originStartIndex);
        assertEquals(
                "filesystem:https://accounts.google.com.attacker.com".length(),
                styledData.originEndIndex);

        String upperDisplay =
                "FILESYSTEM:HTTPS://accounts.google.com.attacker.com/temporary/index.html";
        GURL upperUrl = new GURL(upperDisplay);
        UrlBarData upperData = UrlBarData.forUrlAndText(upperUrl, upperDisplay);
        assertEquals(upperUrl, upperData.url);
        assertEquals(upperDisplay, upperData.displayText);
        assertEquals(0, upperData.originStartIndex);
        assertEquals(
                "FILESYSTEM:HTTPS://accounts.google.com.attacker.com".length(),
                upperData.originEndIndex);
    }

    @Test
    public void getDomainEndIndex_handlesSchemesPortsAndOpaqueUrls() {
        assertEquals(
                "google.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("https://www.google.com/search?q=test"),
                        "google.com/search?q=test"));
        assertEquals(
                "http://example.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("http://example.com:8080/foo"), "http://example.com:8080/foo"));
        assertEquals(
                "example.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("http://example.com:8080?q=1"), "example.com:8080?q=1"));
        assertEquals(
                "http://[::1]".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("http://[::1]:8080/foo"), "http://[::1]:8080/foo"));
        assertEquals(
                "chrome://settings".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("chrome://settings/syncSetup"), "chrome://settings/syncSetup"));
        assertEquals(
                "blob:https://sub.attacker.example.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("blob:https://sub.attacker.example.com/uuid"),
                        "blob:https://sub.attacker.example.com/uuid"));
        assertEquals(
                "blob:https://www.google.com:443@sub.attacker.example.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("blob:https://www.google.com:443@sub.attacker.example.com/uuid"),
                        "blob:https://www.google.com:443@sub.attacker.example.com/uuid"));
        assertEquals(
                "blob:https://user:pass@[::1]".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("blob:https://user:pass@[::1]:8080/uuid"),
                        "blob:https://user:pass@[::1]:8080/uuid"));
        assertEquals(
                "filesystem:https://sub.attacker.example.com".length(),
                UrlBarData.getDomainEndIndex(
                        new GURL("filesystem:https://sub.attacker.example.com/temporary/a.txt"),
                        "filesystem:https://sub.attacker.example.com/temporary/a.txt"));
        assertEquals(
                "example.com".length(),
                UrlBarData.getDomainEndIndex(new GURL("https://example.com"), "example.com"));
        assertEquals(
                0,
                UrlBarData.getDomainEndIndex(
                        new GURL("javascript:alert(1)"), "javascript:alert(1)"));
        assertEquals(0, UrlBarData.getDomainEndIndex(null, "example.com"));
        assertEquals(0, UrlBarData.getDomainEndIndex(new GURL("https://example.com"), ""));
    }

    private void verifyOriginSpan(
            String expectedOrigin, @Nullable String expectedOriginSuffix, String url) {
        UrlBarData urlBarData = UrlBarData.forUrl(new GURL(url));
        String displayText =
                urlBarData.displayText == null ? "" : urlBarData.displayText.toString();
        assertEquals(
                expectedOriginSuffix == null
                        ? expectedOrigin
                        : expectedOrigin + expectedOriginSuffix,
                displayText);
        assertEquals(
                "Original start index, end index did not generate expected origin",
                expectedOrigin,
                displayText.substring(urlBarData.originStartIndex, urlBarData.originEndIndex));
    }
}
