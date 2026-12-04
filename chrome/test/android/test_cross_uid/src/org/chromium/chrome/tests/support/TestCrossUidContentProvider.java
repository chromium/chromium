// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.tests.support;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;
import java.util.Objects;
import java.util.UUID;

/**
 * Test ContentProvider running in org.chromium.chrome.tests.support's UID to simulate cross-UID
 * file sharing and transient Intent grants without sticky grants to Chrome.
 */
@NullMarked
public class TestCrossUidContentProvider extends ContentProvider {
    public static final String AUTHORITY = "org.chromium.chrome.tests.support.provider";
    public static final String CONTROL_AUTHORITY =
            "org.chromium.chrome.tests.support.provider.control";

    public static final String METHOD_STAGE_FILE = "stageFile";
    public static final String METHOD_RESET = "reset";

    public static final String EXTRA_BYTES = "bytes";
    public static final String EXTRA_DISPLAY_NAME = "displayName";
    public static final String EXTRA_MIME_TYPE = "mimeType";
    public static final String EXTRA_GRANT_TO_PACKAGE = "grantToPackage";
    public static final String EXTRA_MODE_FLAGS = "modeFlags";
    public static final String EXTRA_URI = "uri";

    private static class StagedFileInfo {
        final File mFile;
        final String mDisplayName;
        final String mMimeType;

        StagedFileInfo(File file, String displayName, String mimeType) {
            mFile = file;
            mDisplayName = displayName;
            mMimeType = mimeType;
        }
    }

    private static final Map<String, StagedFileInfo> sStagedFiles =
            Collections.synchronizedMap(new HashMap<>());

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public @Nullable ParcelFileDescriptor openFile(Uri uri, String mode)
            throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new IllegalArgumentException(
                    "Read-only test provider does not support mode: " + mode);
        }
        String id = uri.getLastPathSegment();
        if (id == null) {
            throw new FileNotFoundException("Invalid URI: " + uri);
        }
        StagedFileInfo info = sStagedFiles.get(id);
        if (info == null || !info.mFile.exists()) {
            throw new FileNotFoundException("File not found for: " + uri);
        }
        return ParcelFileDescriptor.open(info.mFile, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public @Nullable String getType(Uri uri) {
        String id = uri.getLastPathSegment();
        if (id == null) return null;
        StagedFileInfo info = sStagedFiles.get(id);
        return info != null ? info.mMimeType : null;
    }

    @Override
    public @Nullable Cursor query(
            Uri uri,
            String @Nullable [] projection,
            @Nullable String selection,
            String @Nullable [] selectionArgs,
            @Nullable String sortOrder) {
        String id = uri.getLastPathSegment();
        if (id == null) return null;
        StagedFileInfo info = sStagedFiles.get(id);
        if (info == null) return null;

        String[] columnNames =
                projection != null
                        ? projection
                        : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor cursor = new MatrixCursor(columnNames, 1);
        MatrixCursor.RowBuilder row = cursor.newRow();
        for (String col : columnNames) {
            if (OpenableColumns.DISPLAY_NAME.equals(col)) {
                row.add(OpenableColumns.DISPLAY_NAME, info.mDisplayName);
            } else if (OpenableColumns.SIZE.equals(col)) {
                row.add(OpenableColumns.SIZE, info.mFile.length());
            } else {
                row.add(col, null);
            }
        }
        return cursor;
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

    /**
     * Exported control provider to allow tests in Chrome's process to stage and reset files from
     * org.chromium.chrome.tests.support's UID. Intentionally exported without a permission guard
     * because ChromePublicTestSupport.apk is a test-only APK.
     */
    public static class ControlProvider extends ContentProvider {
        @Override
        public boolean onCreate() {
            return true;
        }

        @Override
        public @Nullable Bundle call(String method, @Nullable String arg, @Nullable Bundle extras) {
            Context context = Objects.requireNonNull(getContext());
            if (METHOD_STAGE_FILE.equals(method)) {
                if (extras == null) {
                    throw new IllegalArgumentException(
                            METHOD_STAGE_FILE + " requires non-null extras");
                }
                byte[] bytes = extras.getByteArray(EXTRA_BYTES);
                if (bytes == null) bytes = new byte[0];
                String id = UUID.randomUUID().toString();
                String displayName = extras.getString(EXTRA_DISPLAY_NAME);
                if (displayName == null) displayName = id;
                String mimeType = extras.getString(EXTRA_MIME_TYPE);
                if (mimeType == null) mimeType = "application/octet-stream";

                File sharedDir = new File(context.getCacheDir(), "shared");
                if (!sharedDir.exists()) {
                    sharedDir.mkdirs();
                }
                File stagedFile = new File(sharedDir, id);
                try (FileOutputStream fos = new FileOutputStream(stagedFile)) {
                    fos.write(bytes);
                } catch (IOException e) {
                    throw new RuntimeException("Failed to write staged file", e);
                }

                sStagedFiles.put(id, new StagedFileInfo(stagedFile, displayName, mimeType));
                Uri uri = Uri.parse("content://" + AUTHORITY + "/files/" + id);

                String grantToPackage = extras.getString(EXTRA_GRANT_TO_PACKAGE);
                int modeFlags =
                        extras.getInt(EXTRA_MODE_FLAGS, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                if (grantToPackage != null && !grantToPackage.isEmpty()) {
                    context.grantUriPermission(grantToPackage, uri, modeFlags);
                }

                Bundle response = new Bundle();
                response.putString(EXTRA_URI, uri.toString());
                return response;
            }

            if (METHOD_RESET.equals(method)) {
                synchronized (sStagedFiles) {
                    for (String id : sStagedFiles.keySet()) {
                        Uri uri = Uri.parse("content://" + AUTHORITY + "/files/" + id);
                        context.revokeUriPermission(
                                uri,
                                Intent.FLAG_GRANT_READ_URI_PERMISSION
                                        | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                    }
                    sStagedFiles.clear();
                }
                File sharedDir = new File(context.getCacheDir(), "shared");
                File[] files = sharedDir.listFiles();
                if (files != null) {
                    for (File f : files) {
                        f.delete();
                    }
                }
                return new Bundle();
            }

            throw new IllegalArgumentException("Unsupported control method: " + method);
        }

        @Override
        public @Nullable Cursor query(
                Uri uri,
                String @Nullable [] projection,
                @Nullable String selection,
                String @Nullable [] selectionArgs,
                @Nullable String sortOrder) {
            return null;
        }

        @Override
        public @Nullable String getType(Uri uri) {
            return null;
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
}
