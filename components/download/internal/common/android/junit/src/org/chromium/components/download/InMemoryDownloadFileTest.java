// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.download;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import org.junit.After;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowParcelFileDescriptor;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.io.File;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;

/** Unit tests for {@link InMemoryDownloadFile}. */
@RunWith(BaseRobolectricTestRunner.class)
public class InMemoryDownloadFileTest {
    @Implements(Os.class)
    public static class ShadowOs {
        static boolean sMemfdCreateCalled;
        static ErrnoException sErrnoException;
        static FileDescriptor sFileDescriptor;
        static FileDescriptor sClosedFd;

        static void reset() {
            sMemfdCreateCalled = false;
            sErrnoException = null;
            sFileDescriptor = null;
            sClosedFd = null;
        }

        @Implementation
        protected static FileDescriptor memfd_create(String name, int flags) throws ErrnoException {
            sMemfdCreateCalled = true;
            if (sErrnoException != null) {
                throw sErrnoException;
            }
            return sFileDescriptor;
        }

        @Implementation
        protected static void close(FileDescriptor fd) throws ErrnoException {
            sClosedFd = fd;
        }
    }

    @Implements(ParcelFileDescriptor.class)
    public static class CustomShadowParcelFileDescriptor extends ShadowParcelFileDescriptor {
        static IOException sDupException;

        @Implementation
        protected static ParcelFileDescriptor dup(FileDescriptor orig) throws IOException {
            if (sDupException != null) {
                throw sDupException;
            }
            File tempFile = File.createTempFile("shadow_memfd", ".pdf");
            tempFile.deleteOnExit();
            return ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_READ_WRITE);
        }
    }

    @After
    public void tearDown() {
        ShadowOs.reset();
        CustomShadowParcelFileDescriptor.sDupException = null;
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.Q,
            shadows = {ShadowOs.class})
    public void testCreateFile_BelowApiR_ReturnsNull() {
        assertNull(InMemoryDownloadFile.createFile("test.pdf"));
        assertFalse(ShadowOs.sMemfdCreateCalled);
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.R,
            shadows = {ShadowOs.class})
    public void testCreateFile_ApiR_ErrnoExceptionReturnsNull() {
        ShadowOs.sErrnoException = new ErrnoException("memfd_create", OsConstants.ENOSYS);

        assertNull(InMemoryDownloadFile.createFile("test.pdf"));
        assertTrue(ShadowOs.sMemfdCreateCalled);
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.R,
            shadows = {ShadowOs.class, CustomShadowParcelFileDescriptor.class})
    public void testCreateFile_ApiR_Success() throws Exception {
        File tempFile = File.createTempFile("test_memfd_orig", ".pdf");
        tempFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            ShadowOs.sFileDescriptor = fos.getFD();

            InMemoryDownloadFile file = InMemoryDownloadFile.createFile("test.pdf");
            assertNotNull(file);
            assertTrue(ShadowOs.sMemfdCreateCalled);
        }
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.R,
            shadows = {ShadowOs.class, CustomShadowParcelFileDescriptor.class})
    public void testCreateFile_ApiR_DupThrowsIOExceptionClosesFdAndReturnsNull() throws Exception {
        File tempFile = File.createTempFile("test_memfd_dup_fail", ".pdf");
        tempFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            ShadowOs.sFileDescriptor = fos.getFD();
            CustomShadowParcelFileDescriptor.sDupException = new IOException("dup failed");

            assertNull(InMemoryDownloadFile.createFile("test.pdf"));
            assertTrue(ShadowOs.sMemfdCreateCalled);
            assertSame(fos.getFD(), ShadowOs.sClosedFd);
        }
    }
}
