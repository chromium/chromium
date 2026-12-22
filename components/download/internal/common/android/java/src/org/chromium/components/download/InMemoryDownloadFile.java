// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.download;

import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;

/** Helper class for publishing download files to the public download collection. */
@JNINamespace("download")
@NullMarked
public class InMemoryDownloadFile {
    private static final String TAG = "InMemoryDownload";
    private @Nullable FileOutputStream mFos;
    private final ParcelFileDescriptor mPfd;

    @CalledByNative
    @SuppressWarnings("NullAway") // NPE caught by broad catch handler.
    @VisibleForTesting
    static @Nullable InMemoryDownloadFile createFile(@JniType("std::string") String filename) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return null;
        }
        try {
            return new InMemoryDownloadFile(filename);
        } catch (Exception e) {
            return null;
        }
    }

    @RequiresApi(Build.VERSION_CODES.R)
    private InMemoryDownloadFile(String filename) throws Exception {
        FileDescriptor fd = Os.memfd_create(filename, 0);
        ParcelFileDescriptor pfd = null;
        try {
            pfd = ParcelFileDescriptor.dup(fd);
            mFos = new FileOutputStream(fd);
            mPfd = pfd;
        } catch (Exception e) {
            if (pfd != null) {
                try {
                    pfd.close();
                } catch (IOException closeException) {
                    Log.e(TAG, "failed to close duplicated file descriptor.", closeException);
                }
            }
            try {
                Os.close(fd);
            } catch (ErrnoException closeException) {
                Log.e(TAG, "failed to close memory file descriptor.", closeException);
            }
            throw e;
        }
    }

    @CalledByNative
    @SuppressWarnings("NullAway") // NPE caught by broad catch handler.
    private void writeData(@JniType("base::span<const uint8_t>") byte[] data) {
        try {
            mFos.write(data);
        } catch (Exception e) {
            Log.e(TAG, "failed to write data to file.", e);
        }
    }

    @CalledByNative
    private void finish() {
        try {
            if (mFos != null) {
                mFos.close();
                mFos = null;
            }
            // Detach the file descriptor, so native can use it even this
            // class is destroyed.
            if (mPfd != null) {
                mPfd.detachFd();
            }
        } catch (Exception e) {
            Log.e(TAG, "failed to close output stream.", e);
        }
    }

    @CalledByNative
    private int getFd() {
        return mPfd != null ? mPfd.getFd() : 0;
    }

    @CalledByNative
    private void destroy() {
        try {
            if (mFos != null) {
                mFos.close();
            }
            if (mPfd != null) {
                mPfd.close();
            }
        } catch (IOException e) {
            Log.e(TAG, "failed to close memory file.", e);
        }
    }
}
