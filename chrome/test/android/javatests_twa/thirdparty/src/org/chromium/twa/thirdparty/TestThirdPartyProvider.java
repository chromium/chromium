// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.thirdparty;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Non-exported {@link ContentProvider} in the third-party app ({@code org.chromium.twa.thirdparty})
 * with {@code grantUriPermissions="true"} to verify genuine three-UID URI grant propagation and
 * isolation.
 */
@NullMarked
public class TestThirdPartyProvider extends ContentProvider {
    private static final String PROVIDER_DIR = "provider_files";
    private static final Object sFileLock = new Object();

    @Override
    public boolean onCreate() {
        return true;
    }

    static File getStorageDir(Context context) {
        synchronized (sFileLock) {
            File dir = new File(context.getFilesDir(), PROVIDER_DIR);
            if (!dir.isDirectory() && !dir.mkdirs()) {
                throw new IllegalStateException("Failed to create provider directory: " + dir);
            }
            return dir;
        }
    }

    private static boolean isValidFileName(String fileName) {
        return !fileName.isEmpty()
                && !".".equals(fileName)
                && !fileName.contains("/")
                && !fileName.contains("..");
    }

    static @Nullable File resolveSafeFile(Context context, Uri uri) {
        String rawPath = uri.getPath();
        if (TextUtils.isEmpty(rawPath)) {
            return null;
        }
        String fileName = rawPath.startsWith("/") ? rawPath.substring(1) : rawPath;
        if (!isValidFileName(fileName)) {
            return null;
        }
        return new File(getStorageDir(context), fileName);
    }

    static void seedFile(Context context, String fileName, String content) throws IOException {
        if (!isValidFileName(fileName)) {
            throw new IllegalArgumentException("Invalid file name: " + fileName);
        }
        synchronized (sFileLock) {
            File target = new File(getStorageDir(context), fileName);
            try (FileOutputStream out = new FileOutputStream(target, false)) {
                out.write(content.getBytes(StandardCharsets.UTF_8));
            }
        }
    }

    static void clearAllFiles(Context context) {
        synchronized (sFileLock) {
            File dir = getStorageDir(context);
            File[] children = dir.listFiles();
            if (children != null) {
                for (File child : children) {
                    child.delete();
                }
            }
        }
    }

    @Override
    public @Nullable ParcelFileDescriptor openFile(Uri uri, String mode)
            throws FileNotFoundException {
        Context context = getContext();
        if (context == null) {
            throw new FileNotFoundException("Provider context is null");
        }
        synchronized (sFileLock) {
            File target = resolveSafeFile(context, uri);
            if (target == null) {
                throw new FileNotFoundException("Invalid URI path: " + uri);
            }
            int modeBits = ParcelFileDescriptor.parseMode(mode);
            return ParcelFileDescriptor.open(target, modeBits);
        }
    }

    @Override
    public @Nullable Cursor query(
            Uri uri,
            String @Nullable [] projection,
            @Nullable String selection,
            String @Nullable [] selectionArgs,
            @Nullable String sortOrder) {
        Context context = getContext();
        if (context == null) {
            return null;
        }
        synchronized (sFileLock) {
            File target = resolveSafeFile(context, uri);
            if (target == null) {
                return null;
            }
            String[] cols =
                    projection != null
                            ? projection
                            : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
            MatrixCursor cursor = new MatrixCursor(cols, 1);
            @Nullable Object[] row = new @Nullable Object[cols.length];
            for (int i = 0; i < cols.length; i++) {
                if (OpenableColumns.DISPLAY_NAME.equals(cols[i])) {
                    row[i] = target.getName();
                } else if (OpenableColumns.SIZE.equals(cols[i])) {
                    row[i] = target.exists() ? target.length() : 0L;
                }
            }
            cursor.addRow(row);
            return cursor;
        }
    }

    @Override
    public @Nullable String getType(Uri uri) {
        return "text/plain";
    }

    @Override
    public @Nullable Uri insert(Uri uri, @Nullable ContentValues values) {
        return null;
    }

    @Override
    public int delete(Uri uri, @Nullable String selection, String @Nullable [] selectionArgs) {
        return 0;
    }

    @Override
    public int update(
            Uri uri,
            @Nullable ContentValues values,
            @Nullable String selection,
            String @Nullable [] selectionArgs) {
        return 0;
    }
}
