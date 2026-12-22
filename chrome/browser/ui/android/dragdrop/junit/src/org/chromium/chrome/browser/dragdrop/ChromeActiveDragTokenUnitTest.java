// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.content.ClipDescription;
import android.os.PersistableBundle;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link ChromeActiveDragToken}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class ChromeActiveDragTokenUnitTest {
    private static final String MIME_TYPE = "test/type";

    @After
    public void tearDown() {
        ChromeActiveDragToken.endDrag();
    }

    @Test
    public void testVerify_activeDrag() {
        ChromeActiveDragToken.beginDrag();
        assertTrue(ChromeActiveDragToken.verify(createDescriptionWithActiveToken()));
    }

    @Test
    public void testVerify_afterEndDrag() {
        ChromeActiveDragToken.beginDrag();
        ClipDescription desc = createDescriptionWithActiveToken();

        ChromeActiveDragToken.endDrag();

        assertFalse(ChromeActiveDragToken.verify(desc));
    }

    @Test
    public void testVerify_noDragStarted() {
        PersistableBundle extras = new PersistableBundle();
        extras.putString("unrelated", "value");
        ClipDescription desc = new ClipDescription(null, new String[] {MIME_TYPE});
        desc.setExtras(extras);

        assertFalse(ChromeActiveDragToken.verify(desc));
    }

    @Test
    public void testVerify_tokenFromPreviousDragRejected() {
        ChromeActiveDragToken.beginDrag();
        ClipDescription previousDrag = createDescriptionWithActiveToken();
        ChromeActiveDragToken.endDrag();

        ChromeActiveDragToken.beginDrag();
        ClipDescription currentDrag = createDescriptionWithActiveToken();

        assertFalse(ChromeActiveDragToken.verify(previousDrag));
        assertTrue(ChromeActiveDragToken.verify(currentDrag));
    }

    @Test
    public void testBeginDrag_whileDragActive_asserts() {
        ChromeActiveDragToken.beginDrag();
        assertThrows(AssertionError.class, ChromeActiveDragToken::beginDrag);
    }

    @Test
    public void testVerify_nullDescription() {
        ChromeActiveDragToken.beginDrag();
        assertFalse(ChromeActiveDragToken.verify(null));
    }

    @Test
    public void testVerify_nullExtras() {
        ChromeActiveDragToken.beginDrag();
        assertFalse(
                ChromeActiveDragToken.verify(new ClipDescription(null, new String[] {MIME_TYPE})));
    }

    @Test
    public void testVerify_missingToken() {
        ChromeActiveDragToken.beginDrag();
        PersistableBundle extras = new PersistableBundle();
        extras.putString("unrelated", "value");
        ClipDescription desc = new ClipDescription(null, new String[] {MIME_TYPE});
        desc.setExtras(extras);

        assertFalse(ChromeActiveDragToken.verify(desc));
    }

    /** Returns a ClipDescription carrying the token of the drag active at call time. */
    private ClipDescription createDescriptionWithActiveToken() {
        PersistableBundle extras = new PersistableBundle();
        ChromeActiveDragToken.attach(extras);
        ClipDescription desc = new ClipDescription(null, new String[] {MIME_TYPE});
        desc.setExtras(extras);
        return desc;
    }
}
