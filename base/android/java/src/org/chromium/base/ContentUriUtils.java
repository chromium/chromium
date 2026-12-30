// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.provider.DocumentsContract;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.text.TextUtils;
import android.webkit.MimeTypeMap;

import androidx.documentfile.provider.DocumentFile;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;
import java.util.Objects;
import java.util.function.Function;

/** This class provides methods to access content URI schemes. */
@JNINamespace("base")
@NullMarked
public abstract class ContentUriUtils {
    private static final String TAG = "ContentUriUtils";
    private static final int INVALID_COLUMN_INDEX = -1;
    private static final String PATH_TREE = "tree";
    private static final String PATH_DOCUMENT = "document";
    private static final String PATH_CREATE_CHILD_DOCUMENT = "create-child-document";
    private static final String PATH_MIME_TYPE = "mime-type";
    private static final String PATH_DISPLAY_NAME = "display-name";
    private static final List<Function<Uri, @Nullable String>> URI_COMPONENT_GETTERS =
            Arrays.asList(
                    Uri::getAuthority,
                    Uri::getEncodedAuthority,
                    Uri::getPath,
                    Uri::getEncodedPath,
                    Uri::getQuery,
                    Uri::getEncodedQuery,
                    Uri::getFragment,
                    Uri::getEncodedFragment);

    static class OpenResult {
        public final @FileError int status;
        public final @Nullable ParcelFileDescriptor parcelFileDescriptor;

        OpenResult(@FileError int status, @Nullable ParcelFileDescriptor parcelFileDescriptor) {
            this.status = status;
            this.parcelFileDescriptor = parcelFileDescriptor;
        }

        @CalledByNative
        @JniType("base::File::Error")
        @FileError
        int getStatus() {
            return this.status;
        }

        @CalledByNative
        @Nullable ParcelFileDescriptor getParcelFileDescriptor() {
            return this.parcelFileDescriptor;
        }
    }

    // Prevent instantiation.
    private ContentUriUtils() {}

    /**
     * Opens the content URI with {@code mode}. The caller is responsible for closing the returned
     * {@link ParcelFileDescriptor}.
     *
     * @param uriString the content URI to open
     * @param mode the mode to open. Allows all values from ParcelFileDescriptor#parseMode(): ("r",
     *     "w", "wt", "wa", "rw" or "rwt"), but disallows "w" which has been the source of android
     *     security issues.
     * @return an {@link OpenResult} containing the opened {@link ParcelFileDescriptor} on success
     *     or the error code explaining why the open failed (for example, {@code
     *     FILE_ERROR_INVALID_OPERATION} when {@code mode} is "w" or is not "r" on a MIME-converted
     *     virtual document)
     */
    @CalledByNative
    static OpenResult openContentUriWithStatus(
            @JniType("std::string") String uriString, @JniType("std::string_view") String mode) {
        try {
            AssetFileDescriptor afd = openAssetFileDescriptor(Uri.parse(uriString), mode);
            if (afd == null) {
                return new OpenResult(FileError.FILE_ERROR_FAILED, null);
            }
            return new OpenResult(FileError.FILE_OK, afd.getParcelFileDescriptor());
        } catch (SecurityException e) {
            return new OpenResult(FileError.FILE_ERROR_ACCESS_DENIED, null);
        } catch (UnsupportedOperationException | IllegalArgumentException e) {
            return new OpenResult(FileError.FILE_ERROR_INVALID_OPERATION, null);
        } catch (FileNotFoundException e) {
            return new OpenResult(FileError.FILE_ERROR_NOT_FOUND, null);
        } catch (Exception e) {
            return new OpenResult(FileError.FILE_ERROR_FAILED, null);
        }
    }

    @CalledByNative
    private static int getFd(ParcelFileDescriptor parcelFileDescriptor) {
        return parcelFileDescriptor.getFd();
    }

    @CalledByNative
    private static void close(ParcelFileDescriptor parcelFileDescriptor) {
        StreamUtil.closeQuietly(parcelFileDescriptor);
    }

    /**
     * Check whether a content URI exists.
     *
     * @param uriString the content URI to query.
     * @return true if the URI exists, or false otherwise.
     */
    @CalledByNative
    public static boolean contentUriExists(@JniType("std::string") String uriString) {
        AssetFileDescriptor asf = null;
        try {
            asf = getAssetFileDescriptor(uriString);
            if (asf != null) {
                return true;
            }
        } finally {
            // Do not use StreamUtil.closeQuietly here, as AssetFileDescriptor
            // does not implement Closeable until KitKat.
            if (asf != null) {
                try {
                    asf.close();
                } catch (IOException e) {
                    // Closing quietly.
                }
            }
        }

        try {
            DocumentFile file =
                    DocumentFile.fromTreeUri(
                            ContextUtils.getApplicationContext(), Uri.parse(uriString));
            return file != null && file.exists();
        } catch (Exception e) {
            return false;
        }
    }

    /**
     * Query with queryUri and populate nativeVector with results.
     *
     * @param uriString the content URI to look up.
     * @param listFiles if true, the children of uri are populated, else uri info is populated.
     * @param fileType the type of files to list. Flags other than FILES and DIRECTORIES are
     *     ignored.
     * @param nativeVector vector to populate with results via Natives#addFileInfoToVector(). Called
     *     only if file is found.
     */
    @SuppressWarnings("NullAway") // Using broad try/catch to catch NullPointerException
    private static void populateFileInfo(
            String uriString, boolean listFiles, @FileType int fileType, long nativeVector) {
        String[] columns = {
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE,
            DocumentsContract.Document.COLUMN_LAST_MODIFIED,
        };

        Uri uri = Uri.parse(uriString);
        Uri queryUri = null;
        try {
            DocumentFile file = DocumentFile.fromTreeUri(ContextUtils.getApplicationContext(), uri);
            if (file != null) {
                if (listFiles) {
                    String documentId = DocumentsContract.getDocumentId(file.getUri());
                    queryUri =
                            DocumentsContract.buildChildDocumentsUriUsingTree(
                                    file.getUri(), documentId);
                } else {
                    queryUri = file.getUri();
                }
            }
        } catch (Exception e) {
            // Ignore.
        }

        if (queryUri == null) {
            if (listFiles) {
                return;
            }
            if (DocumentsContract.isDocumentUri(ContextUtils.getApplicationContext(), uri)) {
                queryUri = uri;
            } else {
                // If URI is not a documents URI, then try to get size from AFD.
                AssetFileDescriptor afd = getAssetFileDescriptor(uriString);
                if (afd != null) {
                    ContentUriUtilsJni.get()
                            .addFileInfoToVector(
                                    nativeVector, uriString, null, false, afd.getLength(), 0);
                    StreamUtil.closeQuietly(afd);
                }
                return;
            }
        }

        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        try (Cursor c = assumeNonNull(resolver.query(queryUri, columns, null, null, null))) {
            while (c.moveToNext()) {
                String path = null;
                if (listFiles) {
                    path =
                            c.isNull(0)
                                    ? null
                                    : DocumentsContract.buildDocumentUriUsingTree(
                                                    queryUri, c.getString(0))
                                            .toString();
                } else {
                    path = uriString;
                }
                String displayName = c.isNull(1) ? null : c.getString(1);
                boolean isDirectory =
                        !c.isNull(2)
                                && DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2));
                long size = c.isNull(3) ? 0 : c.getLong(3);
                long lastModified = c.isNull(4) ? 0 : c.getLong(4);

                if ((fileType & FileType.FILES) == 0 && !isDirectory) {
                    continue;
                }
                if ((fileType & FileType.DIRECTORIES) == 0 && isDirectory) {
                    continue;
                }

                ContentUriUtilsJni.get()
                        .addFileInfoToVector(
                                nativeVector, path, displayName, isDirectory, size, lastModified);
            }
        } catch (Exception e) {
            Log.w(TAG, "Failed query for uri=" + uriString + ", listFiles=" + listFiles, e);
        }
    }

    /**
     * Provides file info of the given content URI if file is found. Files can report size of -1
     * when length is unknown.
     *
     * @param uriString the content URI to look up.
     * @param nativeVector vector to populate with results via Natives#addFileInfoToVector(). Called
     *     once if file is found, else not called.
     */
    @CalledByNative
    private static void getFileInfo(@JniType("std::string") String uriString, long nativeVector) {
        populateFileInfo(uriString, false, FileType.DIRECTORIES | FileType.FILES, nativeVector);
    }

    /**
     * Provices an array of files and directories contained in the given directory.
     *
     * @param uriString the content URI to look up.
     * @param fileType specifies the type of files to be enumerated.
     * @param nativeVector vector to populate with results via Natives#addFileInfoToVector(). Called
     *     for each file in this directory.
     */
    @CalledByNative
    private static void listDirectory(
            @JniType("std::string") String uriString, @FileType int fileType, long nativeVector) {
        populateFileInfo(uriString, true, fileType, nativeVector);
    }

    /**
     * Returns whether uriString is a Document URI as per DocumentsContract#isDocumentUri().
     *
     * @param uriString the content URI to look up.
     * @return whether uriString is a Document URI.
     */
    @CalledByNative
    private static boolean isDocumentUri(@JniType("std::string") String uriString) {
        return DocumentsContract.isDocumentUri(
                ContextUtils.getApplicationContext(), Uri.parse(uriString));
    }

    /**
     * Retrieve the MIME type for the content URI.
     *
     * @param uriString the content URI to look up.
     * @return MIME type or null if the input params are empty or invalid, or the content cannot be
     *     read.
     */
    @CalledByNative
    public static @Nullable @JniType("std::string") String getMimeType(
            @JniType("std::string") String uriString) {
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        Uri uri = Uri.parse(uriString);
        try {
            if (isVirtualDocument(uri)) {
                String[] streamTypes = resolver.getStreamTypes(uri, "*/*");
                return (streamTypes != null && streamTypes.length > 0) ? streamTypes[0] : null;
            }
            return resolver.getType(uri);
        } catch (Exception e) {
            // The provider can throw, e.g. a SecurityException for a document that this app has
            // no permission to read. An exception that reaches native code is fatal.
            Log.w(TAG, "Cannot get MIME type of content uri: %s", uriString, e);
            return null;
        }
    }

    /**
     * Opens a content URI for reading and returns its {@link AssetFileDescriptor}.
     *
     * @param uriString the content URI to open.
     * @return AssetFileDescriptor of the content URI, or null if the file cannot be opened.
     */
    private static @Nullable AssetFileDescriptor getAssetFileDescriptor(String uriString) {
        try {
            return openAssetFileDescriptor(Uri.parse(uriString), "r");
        } catch (Exception e) {
            Log.w(TAG, "Cannot open content uri: %s", uriString, e);
        }
        return null;
    }

    /**
     * Opens {@code uri} and throws on failure so callers can tell failure causes apart. Returns
     * null only when the provider returns no descriptor.
     */
    private static @Nullable AssetFileDescriptor openAssetFileDescriptor(Uri uri, String mode)
            throws FileNotFoundException {
        if ("w".equals(mode)) {
            Log.e(TAG, "Cannot open files with mode 'w'");
            throw new IllegalArgumentException("Cannot open files with mode 'w'");
        }
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        AssetFileDescriptor afd = null;
        if (isVirtualDocument(uri)) {
            // openTypedAssetFileDescriptor() ignores the mode and always returns a read handle.
            if (!"r".equals(mode)) {
                throw new UnsupportedOperationException("Virtual documents are read-only");
            }
            String[] streamTypes = resolver.getStreamTypes(uri, "*/*");
            if (streamTypes != null && streamTypes.length > 0) {
                afd = resolver.openTypedAssetFileDescriptor(uri, streamTypes[0], null);
            }
        } else {
            afd = resolver.openAssetFileDescriptor(uri, mode);
        }
        if (afd != null && afd.getStartOffset() != 0) {
            StreamUtil.closeQuietly(afd);
            throw new SecurityException("Cannot open files with non-zero offset type.");
        }
        return afd;
    }

    /**
     * Method to resolve the display name of a content URI.
     *
     * @param uri the content URI to be resolved.
     * @param context {@link Context} in interest.
     * @param columnField the column field to query.
     * @return the display name of the {@code uri} if present in the database or an empty string
     *     otherwise.
     */
    @SuppressWarnings("NullAway") // Using broad try/catch to catch NullPointerException
    public static String getDisplayName(Uri uri, Context context, String columnField) {
        if (uri == null) return "";

        // For a URI without a document ID such as a directory which is a tree URI /tree/<treeId>,
        // we need to get a URI which includes /tree/<treeId>/document/<docId>.
        if (DocumentsContract.isTreeUri(uri) && !DocumentsContract.isDocumentUri(context, uri)) {
            try {
                uri = DocumentFile.fromTreeUri(context, uri).getUri();
            } catch (Exception e) {
                // Ignore if URI fails to build, and attempt with the existing uri.
            }
        }

        ContentResolver contentResolver = context.getContentResolver();
        try (Cursor cursor = contentResolver.query(uri, null, null, null, null)) {
            if (cursor != null && cursor.getCount() >= 1) {
                cursor.moveToFirst();
                int displayNameIndex = cursor.getColumnIndex(columnField);
                if (displayNameIndex == -1) {
                    return "";
                }
                String displayName = cursor.getString(displayNameIndex);
                // For Virtual documents, try to modify the file extension so it's compatible
                // with the alternative MIME type.
                if (hasVirtualFlag(cursor)) {
                    String[] mimeTypes = contentResolver.getStreamTypes(uri, "*/*");
                    if (mimeTypes != null && mimeTypes.length > 0) {
                        String ext =
                                MimeTypeMap.getSingleton().getExtensionFromMimeType(mimeTypes[0]);
                        if (ext != null) {
                            // Just append, it's simpler and more secure than altering an
                            // existing extension.
                            displayName += "." + ext;
                        }
                    }
                }
                return displayName;
            }
        } catch (RuntimeException e) {
            // Some android models don't handle the provider call correctly.
            // see crbug.com/345393
            Log.w(TAG, "Cannot get display name for %s", uri, e);
            return "";
        }
        return "";
    }

    /**
     * Method to resolve the display name of a content URI if possible.
     *
     * @param uriString the content URI to look up.
     * @return the display name of the uri if present in the database or null otherwise.
     */
    @CalledByNative
    public static @JniType("std::u16string") @Nullable String maybeGetDisplayName(
            @JniType("std::string") String uriString) {
        Uri uri = Uri.parse(uriString);

        try {
            String displayName =
                    getDisplayName(
                            uri,
                            ContextUtils.getApplicationContext(),
                            MediaStore.MediaColumns.DISPLAY_NAME);
            return TextUtils.isEmpty(displayName) ? null : displayName;
        } catch (Exception e) {
            // There are a few Exceptions we can hit here (e.g. SecurityException), but we don't
            // particularly care what kind of Exception we hit. If we hit one, just don't return a
            // display name.
            Log.w(TAG, "Cannot open content uri: %s", uriString, e);
        }

        // If we are unable to query the content URI, just return null.
        return null;
    }

    /**
     * Checks whether the passed Uri represents a virtual document.
     *
     * @param uri the content URI to be resolved.
     * @return True for virtual file, false for any other file.
     */
    private static boolean isVirtualDocument(Uri uri) {
        if (uri == null) return false;
        if (!DocumentsContract.isDocumentUri(ContextUtils.getApplicationContext(), uri)) {
            return false;
        }
        ContentResolver contentResolver = ContextUtils.getApplicationContext().getContentResolver();
        try (Cursor cursor = contentResolver.query(uri, null, null, null, null)) {
            if (cursor != null && cursor.getCount() >= 1) {
                cursor.moveToFirst();
                return hasVirtualFlag(cursor);
            }
        } catch (NullPointerException e) {
            // Some android models don't handle the provider call correctly.
            // see crbug.com/345393
            return false;
        }
        return false;
    }

    /**
     * Checks whether the passed cursor for a document has a virtual document flag.
     *
     * The called must close the passed cursor.
     *
     * @param cursor Cursor with COLUMN_FLAGS.
     * @return True for virtual file, false for any other file.
     */
    private static boolean hasVirtualFlag(Cursor cursor) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.N) return false;
        int index = cursor.getColumnIndex(DocumentsContract.Document.COLUMN_FLAGS);
        return index > -1
                && (cursor.getLong(index) & DocumentsContract.Document.FLAG_VIRTUAL_DOCUMENT) != 0;
    }

    /** Returns whether a Uri has content scheme. */
    public static boolean isContentUri(@Nullable String uri) {
        if (uri == null) return false;
        Uri parsedUri = Uri.parse(uri);
        return parsedUri != null && ContentResolver.SCHEME_CONTENT.equals(parsedUri.getScheme());
    }

    /**
     * Deletes a content uri from the system.
     *
     * @param uriString The content URI to delete.
     * @return True if the uri was deleted.
     */
    @CalledByNative
    public static boolean delete(@JniType("std::string") String uriString) {
        assert isContentUri(uriString);
        Uri parsedUri = Uri.parse(uriString);
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        try {
            if (DocumentsContract.deleteDocument(resolver, parsedUri)) {
                return true;
            }
        } catch (Exception e) {
            Log.w(TAG, "DocumentsContract could not delete %s: %s", uriString, e.getMessage());
        }
        try {
            if (resolver.delete(parsedUri, null, null) > 0) {
                return true;
            }
        } catch (Exception e) {
            Log.w(TAG, "ContentResolver could not delete %s: %s", uriString, e.getMessage());
        }
        return false;
    }

    /**
     * Build URI using treeUri and encodedDocumentId.
     *
     * @param treeUri URI of directory.
     * @param encodedDocumentId URL-encoded documentID of file.
     * @return uri
     * @see DocumentsContract#buildDocumentUriUsingTree(Uri, String)
     */
    @CalledByNative
    public static @Nullable @JniType("std::string") String buildDocumentUriUsingTree(
            @JniType("std::string") String treeUri,
            @JniType("std::string") String encodedDocumentId) {
        try {
            return DocumentsContract.buildDocumentUriUsingTree(
                            Uri.parse(treeUri), Uri.decode(encodedDocumentId))
                    .toString();
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * Return the URI of the matching existing document, or build a URI which can be used by
     * getDocumentFromQuery() to create the specified file or directory.
     *
     * @param parentUri URI of parent directory.
     * @param displayName display name of file / dir.
     * @param mimeType mime type of file, leave empty for directory.
     * @param isDirectory true if document is a directory.
     * @param create set to true if document should be created if it doesn't exist.
     * @return Uri or null if no match is found and create is not set.
     */
    @CalledByNative
    public static @Nullable @JniType("std::string") String getChildDocumentOrQuery(
            @JniType("std::string") String parentUri,
            @JniType("std::string") String displayName,
            @JniType("std::string") String mimeType,
            boolean isDirectory,
            boolean create) {
        if (isDirectory) {
            mimeType = DocumentsContract.Document.MIME_TYPE_DIR;
        } else if (mimeType.isEmpty()) {
            mimeType = "application/octet-string";
        }
        try {
            Uri uri = Uri.parse(parentUri);
            String treeDocumentId = DocumentsContract.getTreeDocumentId(uri);
            String documentId;
            try {
                documentId = DocumentsContract.getDocumentId(uri);
            } catch (Exception e) {
                documentId = treeDocumentId;
            }
            Uri child = findChild(uri.getAuthority(), treeDocumentId, documentId, displayName);
            if (child != null) {
                return child.toString();
            } else if (!create) {
                return null;
            }
            // Format of URL is:
            // /create-child-document/tree/<tid>/document/<did>/mime-type/<mt>/display-name/<dn>.
            return new Uri.Builder()
                    .scheme(uri.getScheme())
                    .authority(uri.getAuthority())
                    .appendPath(PATH_CREATE_CHILD_DOCUMENT)
                    .appendPath(PATH_TREE)
                    .appendPath(treeDocumentId)
                    .appendPath(PATH_DOCUMENT)
                    .appendPath(documentId)
                    .appendPath(PATH_MIME_TYPE)
                    .appendPath(mimeType)
                    .appendPath(PATH_DISPLAY_NAME)
                    .appendPath(displayName)
                    .build()
                    .toString();
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * Find the child document.
     *
     * @param authority the authority of the parent URI.
     * @param tree the document ID of the tree.
     * @param parentDocumentId the document ID of the parent.
     * @param displayName the display name of the document to find.
     * @return the child document if found, or null.
     */
    private static @Nullable Uri findChild(
            @Nullable String authority, String tree, String parentDocumentId, String displayName) {
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();
        String[] columns = {
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
        };
        Uri treeUri = DocumentsContract.buildTreeDocumentUri(authority, tree);
        Uri queryUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocumentId);
        // Use a selection to match displayName, but don't trust that it actually works.
        final String selection = DocumentsContract.Document.COLUMN_DISPLAY_NAME + " = ?";
        String[] selectionArgs = {displayName};
        try (Cursor c =
                assumeNonNull(resolver.query(queryUri, columns, selection, selectionArgs, null))) {
            while (c.moveToNext()) {
                // Verify display-name matches, and we have a valid docid.
                if (c.isNull(0) || c.isNull(1) || !displayName.equals(c.getString(0))) {
                    continue;
                }
                String documentId = c.getString(1);
                return DocumentsContract.buildDocumentUriUsingTree(treeUri, documentId);
            }
        } catch (Exception e) {
            Log.w(TAG, "Failed to find child %s, query=%s ", displayName, queryUri, e);
        }
        return null;
    }

    /**
     * Returns true if this is a create child document query created by #getChildDocumentOrQuery().
     *
     * @param uriString the content URI.
     * @return whether this is a create child document query.
     */
    @CalledByNative
    private static boolean isCreateChildDocumentQuery(@JniType("std::string") String uriString) {
        Uri uri = Uri.parse(uriString);
        final List<String> paths = uri.getPathSegments();
        // Format of URL is:
        // /create-child-document/tree/<tid>/document/<did>/mime-type/<mt>/display-name/<dn>.
        return paths.size() == 9
                && PATH_CREATE_CHILD_DOCUMENT.equals(paths.get(0))
                && PATH_TREE.equals(paths.get(1))
                && PATH_DOCUMENT.equals(paths.get(3))
                && PATH_MIME_TYPE.equals(paths.get(5))
                && PATH_DISPLAY_NAME.equals(paths.get(7));
    }

    /**
     * Gets or creates a document with the details encodied in queryUriString which must be
     * generated from #getChildDocumentOrQuery().
     *
     * @param queryUriString the content URI to create a document from.
     * @param create if true, the document will be created if it does not exist.
     * @return The URI of the created document or null
     */
    @SuppressWarnings("NullAway") // Using broad try/catch to catch NullPointerException
    @CalledByNative
    private static @Nullable @JniType("std::string") String getDocumentFromQuery(
            @JniType("std::string") String queryUriString, boolean create) {
        if (!isCreateChildDocumentQuery(queryUriString)) {
            return null;
        }
        Uri uri = Uri.parse(queryUriString);
        final List<String> paths = uri.getPathSegments();
        // Format of URL is:
        // /create-child-document/tree/<tid>/document/<did>/mime-type/<mt>/display-name/<dn>.
        String tree = paths.get(2);
        String parentDocumentId = paths.get(4);
        String mimeType = paths.get(6);
        String displayName = paths.get(8);
        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();

        // Check if document already exists.
        Uri child = findChild(uri.getAuthority(), tree, parentDocumentId, displayName);
        if (child != null) {
            return child.toString();
        }

        // Create document if requested.
        if (create) {
            Uri treeUri = DocumentsContract.buildTreeDocumentUri(uri.getAuthority(), tree);
            Uri parentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentDocumentId);
            try {
                return DocumentsContract.createDocument(resolver, parentUri, mimeType, displayName)
                        .toString();
            } catch (Exception e) {
                Log.w(TAG, "Failed to create %s: %s", queryUriString, e.getMessage());
            }
        }
        return null;
    }

    /**
     * Checks if the URI is an Openable file with display name and size. This distinguishes files
     * from oversized content streams passed via URI.
     */
    public static boolean isOpenableFile(@Nullable Uri uri) {
        if (uri == null) return false;
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) return true;
        ContentResolver cr = ContextUtils.getApplicationContext().getContentResolver();
        try (Cursor cursor =
                cr.query(
                        uri,
                        /* projection= */ null,
                        /* selection= */ null,
                        /* selectionArgs= */ null,
                        /* sortOrder= */ null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                int sizeIndex = cursor.getColumnIndex(OpenableColumns.SIZE);
                return nameIndex != INVALID_COLUMN_INDEX && sizeIndex != INVALID_COLUMN_INDEX;
            }
        } catch (Exception e) {
            // Catch all exceptions if the external ContentProvider fails or behaves unexpectedly.
            Log.w(TAG, "Failed to query Openable columns for URI: %s", uri, e);
        }
        return false;
    }

    /**
     * Reads text content from a URI stream for the specified MIME type.
     *
     * @param uri The URI to read from.
     * @param mimeType The exact MIME type to read (e.g., "text/html").
     * @return The read text, or null if reading fails or type not supported.
     */
    public static @Nullable String readTextFromUri(@Nullable Uri uri, String mimeType) {
        if (uri == null) return null;
        ContentResolver cr = ContextUtils.getApplicationContext().getContentResolver();

        String[] supportedTypes = cr.getStreamTypes(uri, mimeType);
        if (supportedTypes == null
                || supportedTypes.length == 0
                || !mimeType.equals(supportedTypes[0])) {
            return null;
        }

        try (AssetFileDescriptor assetFileDescriptor =
                cr.openTypedAssetFileDescriptor(uri, supportedTypes[0], /* opts= */ null)) {
            if (assetFileDescriptor == null) return null;
            try (InputStream inputStream = assetFileDescriptor.createInputStream();
                    InputStreamReader reader =
                            new InputStreamReader(inputStream, StandardCharsets.UTF_8)) {
                StringBuilder builder = new StringBuilder();
                char[] buffer = new char[8192];
                int len;
                while ((len = reader.read(buffer)) > 0) {
                    builder.append(buffer, 0, len);
                }
                return builder.toString();
            }
        } catch (IOException e) {
            return null;
        }
    }

    /**
     * Resolves the owner of the ContentProvider that serves the content URI.
     *
     * @param uriString The content URI to resolve.
     * @return The {@link ContentUriOwner} of the URI's provider.
     */
    @CalledByNative
    private static @ContentUriOwner int resolveContentUriOwner(
            @JniType("std::string") String uriString) {
        if (TextUtils.isEmpty(uriString)) return ContentUriOwner.UNRESOLVED;
        try {
            return resolveContentUriOwner(Uri.parse(uriString));
        } catch (Exception e) {
            return ContentUriOwner.UNRESOLVED;
        }
    }

    /**
     * Returns whether {@code uri}'s object components match its re-parsed {@link Uri#parse(String)}
     * form, its string form contains no NUL characters, and any non-empty path with an authority
     * starts with {@code "/"}.
     */
    public static boolean hasConsistentComponents(Uri uri) {
        String uriString = uri.toString();
        if (uriString.indexOf('\0') != -1) {
            return false;
        }
        Uri reparsedUri = Uri.parse(uriString);
        String reparsedEncodedPath = reparsedUri.getEncodedPath();
        if (uri.isOpaque() != reparsedUri.isOpaque()
                || !Objects.equals(uri.getScheme(), reparsedUri.getScheme())
                || (reparsedUri.getAuthority() != null
                        && !TextUtils.isEmpty(reparsedEncodedPath)
                        && !reparsedEncodedPath.startsWith("/"))) {
            return false;
        }
        for (Function<Uri, @Nullable String> getter : URI_COMPONENT_GETTERS) {
            if (!Objects.toString(getter.apply(uri), "")
                    .equals(Objects.toString(getter.apply(reparsedUri), ""))) {
                return false;
            }
        }
        return true;
    }

    /**
     * Resolves the owner of the ContentProvider that serves the content URI.
     *
     * @param uri The content URI to resolve.
     * @return The {@link ContentUriOwner} of the URI's provider, or {@link
     *     ContentUriOwner#NON_EXPORTED_FROM_CURRENT_APP} if the URI object's components do not
     *     match its parsed string representation or its string form contains a NUL character.
     */
    public static @ContentUriOwner int resolveContentUriOwner(@Nullable Uri uri) {
        if (uri == null) return ContentUriOwner.UNRESOLVED;
        try {
            // Callers may check the Uri object (or pass it to checkUriPermission) and then use
            // only its string form. On Android Q-T, a Uri unparcelled from another app can have
            // inconsistent object and string components; a backslash authority delimiter,
            // OpaqueUri, or embedded NUL (truncated by native base::FilePath) can also cause the
            // checked view and used form to diverge. Treat any such mismatch as an attack and
            // return the most restrictive owner.
            if (!hasConsistentComponents(uri)) {
                return ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP;
            }

            String authority = uri.getAuthority();
            if (authority == null) return ContentUriOwner.UNRESOLVED;

            // Preserve existing behavior for user-qualified authorities: discard the user prefix
            // and resolve the bare authority for the context's user. This does not identify the
            // provider in the user named by the URI.
            authority = authority.substring(authority.lastIndexOf('@') + 1);
            if (authority.isEmpty()) return ContentUriOwner.UNRESOLVED;

            PackageManager pm = ContextUtils.getApplicationContext().getPackageManager();
            ProviderInfo info = pm.resolveContentProvider(authority, 0);
            if (info == null) return ContentUriOwner.UNRESOLVED;
            if (info.applicationInfo == null || info.applicationInfo.uid != Process.myUid()) {
                return ContentUriOwner.OTHER_APP;
            }
            return info.exported
                    ? ContentUriOwner.EXPORTED_FROM_CURRENT_APP
                    : ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP;
        } catch (Exception e) {
            return ContentUriOwner.UNRESOLVED;
        }
    }

    @NativeMethods
    interface Natives {
        void addFileInfoToVector(
                long vectorPointer,
                @Nullable @JniType("std::string") String uri,
                @Nullable @JniType("std::string") String displayName,
                boolean isDirectory,
                long size,
                long lastModified);
    }
}
