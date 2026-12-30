// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.offline_items_collection;

import static org.mockito.Mockito.verifyNoInteractions;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link OfflineContentAggregatorBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OfflineContentAggregatorBridgeTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private OfflineContentAggregatorBridge.Natives mNativeMock;

    @Before
    public void setUp() {
        OfflineContentAggregatorBridgeJni.setInstanceForTesting(mNativeMock);
    }

    @Test
    public void testNoJniCallsAfterNativeDestroyed() {
        OfflineContentAggregatorBridge bridge = OfflineContentAggregatorBridge.create(1234L);
        ContentId id = new ContentId("LEGACY_DOWNLOAD", "guid-1");

        bridge.onNativeDestroyed();

        bridge.getVisualsForItem(id, (contentId, visuals) -> {});
        bridge.getShareInfoForItem(id, (contentId, shareInfo) -> {});
        bridge.renameItem(id, "new_name.pdf", result -> {});

        verifyNoInteractions(mNativeMock);
    }
}
