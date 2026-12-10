// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.media;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.fail;

import android.graphics.Bitmap;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.services.media_session.MediaMetadata;

import java.util.HashSet;
import java.util.Set;

/** Robolectric tests for MediaImageManager. */
@RunWith(BaseRobolectricTestRunner.class)
public class MediaNotificationInfoTest {
    @Mock private MediaNotificationListener mListener;
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Test
    public void testEmptyBuilderDoesNotBuild() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        try {
            builder.build();
        } catch (AssertionError exception) {
            assertEquals("java.lang.AssertionError", exception.toString());
            return;
        }
        fail("Expected AssertionError");
    }

    @Test
    public void testBuilderWithOriginMetadataListener() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        builder.setOrigin("https://example.com");
        builder.setMetadata(new MediaMetadata("title", "artist", "album"));
        builder.setListener(mListener);

        try {
            builder.build();
        } catch (AssertionError exception) {
            assertEquals("java.lang.AssertionError", exception.toString());
            return;
        }
        fail("Expected AssertionError");
    }

    @Test
    public void testMinimalBuilder() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        builder.setOrigin("https://example.com");
        builder.setMetadata(new MediaMetadata("title", "artist", "album"));
        builder.setListener(mListener);
        builder.setInstanceId(0);
        builder.setId(0);

        MediaNotificationInfo info = builder.build();
        assertNotNull(info);
        assertEquals("https://example.com", info.origin);
        assertEquals("title", info.metadata.getTitle());
        assertEquals("artist", info.metadata.getArtist());
        assertEquals("album", info.metadata.getAlbum());
        assertEquals(mListener, info.listener);
        assertEquals(0, info.instanceId);
        assertEquals(0, info.id);
    }

    @Test
    public void testMinimalHashCode() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        builder.setOrigin("https://example.com");
        builder.setMetadata(new MediaMetadata("title", "artist", "album"));
        builder.setListener(mListener);
        builder.setInstanceId(0);
        builder.setId(0);

        MediaNotificationInfo info = builder.build();
        assertNotNull(info);

        // Make sure hashCode() doesn't crash.
        var _ = info.hashCode();
    }

    @Test
    public void testBuilderCopyConstructor() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        builder.setOrigin("https://example.com");
        builder.setMetadata(new MediaMetadata("title", "artist", "album"));
        builder.setListener(mListener);
        builder.setInstanceId(42);
        builder.setId(100);
        builder.setPaused(true);
        builder.setPrivate(false);
        builder.setNotificationSmallIcon(1);
        Bitmap smallIconBitmap = Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888);
        builder.setNotificationSmallIconBitmap(smallIconBitmap);

        builder.setActions(
                MediaNotificationInfo.ACTION_PLAY_PAUSE | MediaNotificationInfo.ACTION_STOP);
        Set<Integer> sessionActions = new HashSet<>();
        sessionActions.add(1);
        sessionActions.add(2);
        builder.setMediaSessionActions(sessionActions);

        MediaNotificationInfo original = builder.build();
        MediaNotificationInfo copy = new MediaNotificationInfo.Builder(original).build();

        assertNotNull(copy);
        assertEquals(original, copy);
        assertEquals(original.origin, copy.origin);
        assertEquals(original.metadata.getTitle(), copy.metadata.getTitle());
        assertEquals(original.metadata.getArtist(), copy.metadata.getArtist());
        assertEquals(original.metadata.getAlbum(), copy.metadata.getAlbum());
        assertEquals(original.listener, copy.listener);
        assertEquals(original.instanceId, copy.instanceId);
        assertEquals(original.id, copy.id);
        assertEquals(original.isPaused, copy.isPaused);
        assertEquals(original.isPrivate, copy.isPrivate);
        assertEquals(original.notificationSmallIcon, copy.notificationSmallIcon);
        assertSame(smallIconBitmap, copy.notificationSmallIconBitmap);

        assertEquals(original.supportsPlayPause(), copy.supportsPlayPause());
        assertEquals(original.supportsStop(), copy.supportsStop());
        assertEquals(original.mediaSessionActions, copy.mediaSessionActions);
    }

    @Test
    public void testSmallIconBitmapBuilderGetterAndEquality() {
        Bitmap iconA = Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888);
        Bitmap iconACopy = Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888);
        assertNotSame(iconA, iconACopy);
        Bitmap iconB = Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888);
        iconB.eraseColor(0xFFFFFFFF);

        MediaNotificationInfo.Builder builder =
                new MediaNotificationInfo.Builder()
                        .setOrigin("https://example.com")
                        .setMetadata(new MediaMetadata("title", "artist", "album"))
                        .setListener(mListener)
                        .setInstanceId(1)
                        .setId(1);
        assertNull(builder.getNotificationSmallIconBitmap());

        builder.setNotificationSmallIconBitmap(iconA);
        assertSame(iconA, builder.getNotificationSmallIconBitmap());

        MediaNotificationInfo info1 = builder.build();
        MediaNotificationInfo info2 = new MediaNotificationInfo.Builder(info1).build();
        assertEquals(info1, info2);
        assertEquals(info1.hashCode(), info2.hashCode());

        MediaNotificationInfo identicalPixelsBitmap =
                new MediaNotificationInfo.Builder(info1)
                        .setNotificationSmallIconBitmap(iconACopy)
                        .build();
        assertEquals(info1, identicalPixelsBitmap);
        assertEquals(info1.hashCode(), identicalPixelsBitmap.hashCode());

        MediaNotificationInfo differentBitmap =
                new MediaNotificationInfo.Builder(info1)
                        .setNotificationSmallIconBitmap(iconB)
                        .build();
        assertNotEquals(info1, differentBitmap);

        MediaNotificationInfo nullBitmap =
                new MediaNotificationInfo.Builder(info1)
                        .setNotificationSmallIconBitmap(null)
                        .build();
        assertNotEquals(info1, nullBitmap);
    }

    @Test
    public void testBuilderWithSourceTitle() {
        MediaNotificationInfo.Builder builder = new MediaNotificationInfo.Builder();
        builder.setOrigin("https://example.com");
        builder.setMetadata(new MediaMetadata("title", "artist", "album", "example.com"));
        builder.setListener(mListener);
        builder.setInstanceId(0);
        builder.setId(0);

        MediaNotificationInfo info = builder.build();
        assertNotNull(info);
        assertEquals("https://example.com", info.origin);
        assertEquals("title", info.metadata.getTitle());
        assertEquals("artist", info.metadata.getArtist());
        assertEquals("album", info.metadata.getAlbum());
        assertEquals("example.com", info.metadata.getSourceTitle());
    }
}
