// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link BubbleManagerProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BubbleManagerProviderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BubbleManager mBubbleManager1;
    @Mock private BubbleManager mBubbleManager2;

    private final List<UnownedUserDataHost> mHosts = new ArrayList<>();

    private WindowAndroid createWindow() {
        UnownedUserDataHost host = new UnownedUserDataHost();
        mHosts.add(host);
        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getUnownedUserDataHost()).thenReturn(host);
        return window;
    }

    @After
    public void tearDown() {
        for (UnownedUserDataHost host : mHosts) {
            host.destroy();
        }
        mHosts.clear();
    }

    @Test
    public void testFromNullWindow_returnsNull() {
        assertNull(BubbleManagerProvider.from(null));
    }

    @Test
    public void testFromUnattachedWindow_returnsNull() {
        WindowAndroid window = createWindow();
        assertNull(BubbleManagerProvider.from(window));
    }

    @Test
    public void testAttachAndDetach() {
        WindowAndroid window = createWindow();
        BubbleManagerProvider.attach(window, mBubbleManager1);
        assertSame(mBubbleManager1, BubbleManagerProvider.from(window));

        BubbleManagerProvider.detach(mBubbleManager1);
        assertNull(BubbleManagerProvider.from(window));
    }

    @Test
    public void testAttachReplacesExistingManager() {
        WindowAndroid window = createWindow();
        BubbleManagerProvider.attach(window, mBubbleManager1);
        BubbleManagerProvider.attach(window, mBubbleManager2);
        assertSame(mBubbleManager2, BubbleManagerProvider.from(window));

        // Detaching the previously replaced manager must not detach the active one.
        BubbleManagerProvider.detach(mBubbleManager1);
        assertSame(mBubbleManager2, BubbleManagerProvider.from(window));
    }

    @Test
    public void testMultipleWindows_independentAttachment() {
        WindowAndroid window1 = createWindow();
        WindowAndroid window2 = createWindow();
        BubbleManagerProvider.attach(window1, mBubbleManager1);
        BubbleManagerProvider.attach(window2, mBubbleManager2);

        assertSame(mBubbleManager1, BubbleManagerProvider.from(window1));
        assertSame(mBubbleManager2, BubbleManagerProvider.from(window2));

        BubbleManagerProvider.detach(mBubbleManager1);
        assertNull(BubbleManagerProvider.from(window1));
        assertSame(mBubbleManager2, BubbleManagerProvider.from(window2));
    }

    @Test
    public void testDetachRemovesFromAllHosts() {
        WindowAndroid window1 = createWindow();
        WindowAndroid window2 = createWindow();
        BubbleManagerProvider.attach(window1, mBubbleManager1);
        BubbleManagerProvider.attach(window2, mBubbleManager1);

        BubbleManagerProvider.detach(mBubbleManager1);
        assertNull(BubbleManagerProvider.from(window1));
        assertNull(BubbleManagerProvider.from(window2));
    }
}
