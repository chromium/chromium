// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.util;

import static org.junit.Assert.assertEquals;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;

@RunWith(BaseRobolectricTestRunner.class)
public class HashUtilTest {
    private static final String TEST_TEXT = "Chrome for Android";
    private static final String TEST_SALT = "mySalt";

    @Test
    @Feature({"Sync", "Omaha"})
    public void testMd5HashGivesCorrectString() {
        assertEquals(
                "8e8cd7e8797678284984aa304e779ba5",
                HashUtil.getMd5Hash(new HashUtil.Params(TEST_TEXT)));
        // WARNING: The expected value for this must NEVER EVER change. Ever.
        // See http://crbug.com/40303774.
        assertEquals(
                "6aa987da27016dade54b24ff5b846111",
                HashUtil.getMd5Hash(new HashUtil.Params(TEST_TEXT).withSalt(TEST_SALT)));
    }

    @Test
    public void testSha256HashGivesCorrectString() {
        assertEquals(
                "b822fe0bafc4526db706e887786afa42132167c73c5d87a66cdc485bbc0f2be8",
                HashUtil.getSha256Hash(new HashUtil.Params(TEST_TEXT)));
        assertEquals(
                "2ae9a5e64a190932c4a3ed69c093fbffc525dbd62fc0cf111643ac937a857a12",
                HashUtil.getSha256Hash(new HashUtil.Params(TEST_TEXT).withSalt(TEST_SALT)));
    }
}
