// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;

import android.content.ClipDescription;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.url.GURL;

/** Tests for {@link MimeTypeUtils}, verifying behavior across OS versions. */
@RunWith(BaseRobolectricTestRunner.class)
@SuppressWarnings("DoNotMock") // Mocking GURL
public class MimeTypeUtilsTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private GURL mMockedUrl;

    @Test
    public void testGetMimeTypeFromUrlText() {
        updateMockGurlSpec("file://file.txt");
        assertEquals(
                "Expecting text mime type",
                MimeTypeUtils.Type.TEXT,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testGetMimeTypeFromUrlImage() {
        updateMockGurlSpec("file://file.jpg");
        assertEquals(
                "Expecting image mime type",
                MimeTypeUtils.Type.IMAGE,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testGetMimeTypeFromUrlAudio() {
        updateMockGurlSpec("file://file.mp3");
        assertEquals(
                "Expecting audio mime type",
                MimeTypeUtils.Type.AUDIO,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testGetMimeTypeFromUrlVideo() {
        updateMockGurlSpec("file://file.mp4");
        assertEquals(
                "Expecting video mime type",
                MimeTypeUtils.Type.VIDEO,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testGetMimeTypeFromUrlPDF() {
        updateMockGurlSpec("file://file.pdf");
        assertEquals(
                "Expecting PDF mime type",
                MimeTypeUtils.Type.PDF,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testGetMimeTypeFromUrlUnknown() {
        updateMockGurlSpec("file://file.foo");
        assertEquals(
                "Expecting unknown mime type",
                MimeTypeUtils.Type.UNKNOWN,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));

        updateMockGurlSpec("file://file");
        assertEquals(
                "Expecting unknown mime type for file with no extension",
                MimeTypeUtils.Type.UNKNOWN,
                MimeTypeUtils.getMimeTypeForUrl(mMockedUrl));
    }

    @Test
    public void testClipDescriptionHasBookmarkContent() {
        assertTrue(
                MimeTypeUtils.clipDescriptionHasBookmarkContent(
                        createDescription(
                                MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM,
                                ClipDescription.MIMETYPE_TEXT_INTENT,
                                ClipDescription.MIMETYPE_TEXT_PLAIN)));
        assertTrue(
                MimeTypeUtils.clipDescriptionHasBookmarkContent(
                        createDescription(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkContent(
                        createDescription(ClipDescription.MIMETYPE_TEXT_PLAIN)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkContent(
                        createDescription(MimeTypeUtils.CHROME_MIMETYPE_TAB)));
        assertFalse(MimeTypeUtils.clipDescriptionHasBookmarkContent(null));
    }

    @Test
    public void testClipDescriptionHasBookmarkItem() {
        assertTrue(
                MimeTypeUtils.clipDescriptionHasBookmarkItem(
                        createDescription(
                                MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM,
                                ClipDescription.MIMETYPE_TEXT_PLAIN)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkItem(
                        createDescription(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkItem(
                        createDescription(ClipDescription.MIMETYPE_TEXT_PLAIN)));
        assertFalse(MimeTypeUtils.clipDescriptionHasBookmarkItem(null));
    }

    @Test
    public void testClipDescriptionHasBookmarkFolder() {
        assertTrue(
                MimeTypeUtils.clipDescriptionHasBookmarkFolder(
                        createDescription(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkFolder(
                        createDescription(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM)));
        assertFalse(
                MimeTypeUtils.clipDescriptionHasBookmarkFolder(
                        createDescription(ClipDescription.MIMETYPE_TEXT_PLAIN)));
        assertFalse(MimeTypeUtils.clipDescriptionHasBookmarkFolder(null));
    }

    private static ClipDescription createDescription(String... mimeTypes) {
        return new ClipDescription(/* label= */ null, mimeTypes);
    }

    private void updateMockGurlSpec(String spec) {
        doReturn(spec).when(mMockedUrl).getSpec();
    }
}
