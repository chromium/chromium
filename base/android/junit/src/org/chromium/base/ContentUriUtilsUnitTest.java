// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.ContentProvider;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.content.pm.ResolveInfo;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.MockitoAnnotations;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileWriter;
import java.util.Arrays;
import java.util.List;

/** Tests for {@link ContentUriUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ContentUriUtilsUnitTest {

    @Mock private Context mMockContext;
    @Mock private ContentResolver mMockContentResolver;
    @Mock private PackageManager mMockPackageManager;
    @Mock private Cursor mMockCursor;
    @Mock private AssetFileDescriptor mMockAfd;
    @Mock private ParcelFileDescriptor mMockPfd;

    private AutoCloseable mCloseable;

    @Before
    public void setUp() {
        mCloseable = MockitoAnnotations.openMocks(this);
        when(mMockContext.getContentResolver()).thenReturn(mMockContentResolver);
        when(mMockContext.getPackageName()).thenReturn("org.chromium.test");
        when(mMockContext.getPackageManager()).thenReturn(mMockPackageManager);
        ContextUtils.initApplicationContextForTests(mMockContext);
    }

    @After
    public void tearDown() throws Exception {
        if (mCloseable != null) {
            mCloseable.close();
        }
    }

    @Test
    public void testIsOpenableFile_ValidFile() {
        Uri uri = Uri.parse("content://tmp/test/file.jpg");
        when(mMockContentResolver.query(uri, null, null, null, null)).thenReturn(mMockCursor);
        when(mMockCursor.moveToFirst()).thenReturn(true);
        when(mMockCursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)).thenReturn(0);
        when(mMockCursor.getColumnIndex(OpenableColumns.SIZE)).thenReturn(1);

        assertTrue(ContentUriUtils.isOpenableFile(uri));
    }

    @Test
    public void testIsOpenableFile_NotFile() {
        Uri uri = Uri.parse("content://tmp/test/stream");
        when(mMockContentResolver.query(uri, null, null, null, null)).thenReturn(mMockCursor);
        when(mMockCursor.moveToFirst()).thenReturn(true);
        when(mMockCursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)).thenReturn(-1);

        assertFalse(ContentUriUtils.isOpenableFile(uri));
    }

    @Test
    public void testReadTextFromUri_NullUri() {
        assertNull(ContentUriUtils.readTextFromUri(null, "text/html"));
    }

    @Test
    public void testReadTextFromUri_Success() throws Exception {
        Uri uri = Uri.parse("content://tmp/test/stream");
        String mimeType = "text/html";
        String content = "<html><body>Hello</body></html>";

        when(mMockContentResolver.getStreamTypes(uri, mimeType))
                .thenReturn(new String[] {mimeType});
        when(mMockContentResolver.openTypedAssetFileDescriptor(uri, mimeType, null))
                .thenReturn(mMockAfd);

        File tempFile = File.createTempFile("test", "html");
        tempFile.deleteOnExit();
        try (FileWriter writer = new FileWriter(tempFile)) {
            writer.write(content);
        }
        FileInputStream fileInputStream = new FileInputStream(tempFile);
        when(mMockAfd.createInputStream()).thenReturn(fileInputStream);

        assertEquals(content, ContentUriUtils.readTextFromUri(uri, mimeType));
    }

    @Test
    public void testReadTextFromUri_MimeTypeMismatch() throws Exception {
        Uri uri = Uri.parse("content://tmp/test/stream");
        String requestedType = "text/html";
        String actualType = "text/plain";

        when(mMockContentResolver.getStreamTypes(uri, requestedType))
                .thenReturn(new String[] {actualType});

        assertNull(ContentUriUtils.readTextFromUri(uri, requestedType));
    }

    @Test
    public void testGetMimeType_DocumentQueryThrows() {
        // Make the URI a document URI, so that its provider is queried.
        String authority = "org.chromium.test.documents";
        Uri uri = Uri.parse("content://" + authority + "/document/doc-id");
        ResolveInfo info = new ResolveInfo();
        info.providerInfo = new ProviderInfo();
        info.providerInfo.authority = authority;
        when(mMockPackageManager.queryIntentContentProviders(any(Intent.class), anyInt()))
                .thenReturn(List.of(info));
        // E.g. the app has no permission to read the document.
        when(mMockContentResolver.query(uri, null, null, null, null))
                .thenThrow(new SecurityException("Permission Denial"));

        assertNull(ContentUriUtils.getMimeType(uri.toString()));
        verify(mMockContentResolver).query(uri, null, null, null, null);
    }

    private ProviderInfo mockProvider(String authority, String packageName, int uid) {
        ProviderInfo provider = new ProviderInfo();
        provider.packageName = packageName;
        provider.applicationInfo = new ApplicationInfo();
        provider.applicationInfo.uid = uid;
        when(mMockPackageManager.resolveContentProvider(authority, 0)).thenReturn(provider);
        return provider;
    }

    @Test
    public void testResolveContentUriOwner_UsesProcessUidNotContextApplicationUid() {
        ApplicationInfo contextApplication = new ApplicationInfo();
        contextApplication.uid = Process.myUid() + 1;
        when(mMockContext.getApplicationInfo()).thenReturn(contextApplication);
        mockProvider("shared.uid", "org.chromium.other_package", Process.myUid());

        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://shared.uid/path")));
    }

    @Test
    public void testResolveContentUriOwner_RejectsSamePackageWithDifferentUid() {
        mockProvider("different.uid", "org.chromium.test", Process.myUid() + 1);

        assertEquals(
                ContentUriOwner.OTHER_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://different.uid/path")));
    }

    @Test
    public void testResolveContentUriOwner_WithoutProviderApplicationInfo() {
        ProviderInfo provider = new ProviderInfo();
        provider.packageName = "org.chromium.test";
        when(mMockPackageManager.resolveContentProvider("missing.info", 0)).thenReturn(provider);

        assertEquals(
                ContentUriOwner.OTHER_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://missing.info/path")));
        assertEquals(
                ContentUriOwner.UNRESOLVED,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://unresolved/path")));
    }

    @Test
    public void testResolveContentUriOwner_OpaqueUriWithAuthorityInStringForm() {
        mockProvider("shared.uid", "org.chromium.other_package", Process.myUid());
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);

        // An OpaqueUri reports a null authority even though its string form encodes one. A caller
        // could use this to smuggle one of this app's own content URIs past the check, so any such
        // Uri is treated as the most restrictive owner, whichever provider its string form names.
        Uri opaque =
                new Uri.Builder().scheme("content").encodedOpaquePart("//shared.uid/path").build();
        assertNull(opaque.getAuthority());
        assertEquals("content://shared.uid/path", opaque.toString());
        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(opaque));

        Uri otherApp =
                new Uri.Builder()
                        .scheme("content")
                        .encodedOpaquePart("//other.provider/path")
                        .build();
        assertNull(otherApp.getAuthority());
        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(otherApp));
    }

    @Test
    public void testResolveContentUriOwner_OpaqueUriWithoutAuthority() {
        // An OpaqueUri whose string form has no authority (e.g. "content:foo") must resolve to
        // UNRESOLVED without recursing.
        Uri opaque = new Uri.Builder().scheme("content").encodedOpaquePart("foo").build();
        assertNull(opaque.getAuthority());

        assertEquals(ContentUriOwner.UNRESOLVED, ContentUriUtils.resolveContentUriOwner(opaque));
    }

    /**
     * Creates a HierarchicalUri through {@code Uri.CREATOR} whose authority part has independent
     * encoded (used by {@code toString()}) and decoded (used by {@code getAuthority()}) strings.
     * Android Q accepts this parcel from another app; Android R+ throws when reading it.
     */
    private static Uri createSplitAuthorityUri(String encodedAuthority, String decodedAuthority) {
        return new ParcelHierarchicalUriOnQBuilder()
                .authority(encodedAuthority, decodedAuthority)
                .build();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.Q)
    public void testResolveContentUriOwner_SplitAuthorityUri() {
        mockProvider("own.provider", "org.chromium.test", Process.myUid());
        mockProvider("own.exported", "org.chromium.test", Process.myUid()).exported = true;
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);
        mockProvider("another.provider", "org.chromium.another_package", Process.myUid() + 2);

        // The string form, which native passes back to Java to open, names this app's provider
        // while the object's authority names another app's provider.
        Uri split = createSplitAuthorityUri("own.provider", "other.provider");
        assertEquals("other.provider", split.getAuthority());
        assertEquals("content://own.provider/path", split.toString());
        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(split));

        // Any split authority is treated as the most sensitive kind of content URI.
        String[][] authorities = {
            {"other.provider", "own.provider"},
            {"own.exported", "other.provider"},
            {"other.provider", "own.exported"},
            {"own.exported", "own.provider"},
            {"own.provider", "own.exported"},
            {"other.provider", "another.provider"},
        };
        for (String[] pair : authorities) {
            assertEquals(
                    pair[0] + " / " + pair[1],
                    ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                    ContentUriUtils.resolveContentUriOwner(
                            createSplitAuthorityUri(pair[0], pair[1])));
        }
    }

    @Test
    public void testResolveContentUriOwner_ExportedFromCurrentApp() {
        mockProvider("exported", "org.chromium.test", Process.myUid()).exported = true;

        assertEquals(
                ContentUriOwner.EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://exported/path")));
    }

    @Test
    public void testResolveContentUriOwner_NonExportedFromCurrentApp() {
        mockProvider("unexported", "org.chromium.test", Process.myUid());

        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://unexported/path")));
    }

    @Test
    public void testResolveContentUriOwner_OtherApp() {
        mockProvider("different.uid", "org.chromium.other_package", Process.myUid() + 1);

        assertEquals(
                ContentUriOwner.OTHER_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://different.uid/path")));
    }

    @Test
    public void testResolveContentUriOwner_Unresolved() {
        assertEquals(
                ContentUriOwner.UNRESOLVED,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://unresolved/path")));
    }

    private static void writeParcelString(Parcel parcel, @Nullable String value) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            parcel.writeString8(value);
        } else {
            parcel.writeString(value);
        }
    }

    /** Builder for {@link Uri} parcels with {@code Representation.BOTH} on Android Q. */
    private static class ParcelHierarchicalUriOnQBuilder {
        private String mScheme = "content";
        private String mEncodedAuthority = "other.provider";
        private String mDecodedAuthority = "other.provider";
        private String mEncodedPath = "/path";
        private String mDecodedPath = "/path";
        private String mEncodedQuery = "";
        private String mDecodedQuery = "";
        private String mEncodedFragment = "";
        private String mDecodedFragment = "";

        ParcelHierarchicalUriOnQBuilder scheme(String scheme) {
            mScheme = scheme;
            return this;
        }

        ParcelHierarchicalUriOnQBuilder authority(String authority) {
            return authority(authority, authority);
        }

        ParcelHierarchicalUriOnQBuilder authority(String encoded, String decoded) {
            mEncodedAuthority = encoded;
            mDecodedAuthority = decoded;
            return this;
        }

        ParcelHierarchicalUriOnQBuilder path(String path) {
            return path(path, path);
        }

        ParcelHierarchicalUriOnQBuilder path(String encoded, String decoded) {
            mEncodedPath = encoded;
            mDecodedPath = decoded;
            return this;
        }

        ParcelHierarchicalUriOnQBuilder query(String encoded, String decoded) {
            mEncodedQuery = encoded;
            mDecodedQuery = decoded;
            return this;
        }

        ParcelHierarchicalUriOnQBuilder fragment(String encoded, String decoded) {
            mEncodedFragment = encoded;
            mDecodedFragment = decoded;
            return this;
        }

        Uri build() {
            final int hierarchicalUriTypeId = 3;
            Parcel parcel = Parcel.obtain();
            try {
                parcel.writeInt(hierarchicalUriTypeId);
                parcel.writeString(mScheme);
                writeBothPart(parcel, mEncodedAuthority, mDecodedAuthority);
                writeBothPart(parcel, mEncodedPath, mDecodedPath);
                writeBothPart(parcel, mEncodedQuery, mDecodedQuery);
                writeBothPart(parcel, mEncodedFragment, mDecodedFragment);
                parcel.setDataPosition(0);
                return Uri.CREATOR.createFromParcel(parcel);
            } finally {
                parcel.recycle();
            }
        }

        private static void writeBothPart(Parcel parcel, String encoded, String decoded) {
            final int representationBoth = 0;
            parcel.writeInt(representationBoth);
            parcel.writeString(encoded);
            parcel.writeString(decoded);
        }
    }

    private static Uri createEncodedHierarchicalUri(
            String authority,
            String encodedPath,
            @Nullable String encodedQuery,
            @Nullable String encodedFragment) {
        final int hierarchicalUriTypeId = 3;
        final int representationEncoded = 1;
        Parcel parcel = Parcel.obtain();
        try {
            parcel.writeInt(hierarchicalUriTypeId);
            writeParcelString(parcel, "content");
            parcel.writeInt(representationEncoded);
            writeParcelString(parcel, authority);
            parcel.writeInt(representationEncoded);
            writeParcelString(parcel, encodedPath);
            parcel.writeInt(representationEncoded);
            writeParcelString(parcel, encodedQuery);
            parcel.writeInt(representationEncoded);
            writeParcelString(parcel, encodedFragment);
            parcel.setDataPosition(0);
            return Uri.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }
    }

    // Android Q is the last release whose Uri parcel reader accepts Representation.BOTH
    // (separate encoded and decoded strings); Android R+ rejects it with
    // IllegalArgumentException.
    @Test
    @Config(sdk = Build.VERSION_CODES.Q)
    public void testResolveContentUriOwner_InconsistentComponentsOnQ() {
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);

        // Decoded authority matches reparsed authority, while encodedAuthority injects a different
        // path before '?'.
        Uri authorityPathMismatch =
                new ParcelHierarchicalUriOnQBuilder()
                        .authority("other.provider/restricted.pdf?", "other.provider")
                        .path("/allowed.pdf")
                        .build();
        assertEquals("other.provider", authorityPathMismatch.getAuthority());
        assertEquals("other.provider", Uri.parse(authorityPathMismatch.toString()).getAuthority());
        assertEquals(
                "content://other.provider/allowed.pdf",
                ContentProvider.getUriWithoutUserId(authorityPathMismatch).toString());

        // Relative path (no leading '/') with authority concatenates into an alternate authority
        // in toString().
        Uri relativePath =
                new ParcelHierarchicalUriOnQBuilder()
                        .scheme("CONTENT")
                        .authority("org.chromium.test")
                        .path(".FileProvider/item")
                        .build();
        assertEquals("CONTENT://org.chromium.test.FileProvider/item", relativePath.toString());

        for (Uri uri :
                Arrays.asList(
                        authorityPathMismatch,
                        new ParcelHierarchicalUriOnQBuilder()
                                .path("/restricted.pdf", "/allowed.pdf")
                                .build(),
                        new ParcelHierarchicalUriOnQBuilder().query("id=2", "id=1").build(),
                        new ParcelHierarchicalUriOnQBuilder().fragment("part2", "part1").build(),
                        relativePath)) {
            assertEquals(
                    uri.toString(),
                    ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                    ContentUriUtils.resolveContentUriOwner(uri));
        }
    }

    // Android T is the last release that unparcels HierarchicalUri component-by-component;
    // Android U+ delegates HierarchicalUri parcel reading to Uri.parse() on the full URI string.
    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testResolveContentUriOwner_EncodedDelimiterInPathOrQueryOnTiramisu() {
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);

        for (Uri uri :
                Arrays.asList(
                        createEncodedHierarchicalUri(
                                "other.provider",
                                "/allowed_prefix/item?extra=value",
                                /* encodedQuery= */ null,
                                /* encodedFragment= */ null),
                        createEncodedHierarchicalUri(
                                "other.provider",
                                "/allowed_prefix/item#section",
                                /* encodedQuery= */ null,
                                /* encodedFragment= */ null),
                        createEncodedHierarchicalUri(
                                "other.provider",
                                "/allowed_prefix/item",
                                "key=value#section",
                                /* encodedFragment= */ null))) {
            assertEquals(
                    uri.toString(),
                    ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                    ContentUriUtils.resolveContentUriOwner(uri));
        }
    }

    @Test
    public void testResolveContentUriOwner_BackslashAndMalformedAuthoritiesAndValidBuilderUris() {
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);
        mockProvider(
                "com.android.externalstorage.documents",
                "com.android.externalstorage",
                Process.myUid() + 2);

        for (Uri uri :
                Arrays.asList(
                        (Uri) null,
                        Uri.parse("content://10@/missing_auth"),
                        Uri.parse("content://@/missing_auth"),
                        Uri.parse("relative/path"))) {
            assertEquals(
                    String.valueOf(uri),
                    ContentUriOwner.UNRESOLVED,
                    ContentUriUtils.resolveContentUriOwner(uri));
        }

        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(
                        Uri.parse("content://other.provider\\restricted/item.pdf")));

        for (Uri uri :
                Arrays.asList(
                        DocumentsContract.buildDocumentUriUsingTree(
                                Uri.parse(
                                        "content://com.android.externalstorage.documents/tree/"
                                                + "primary%3ADownload"),
                                "primary:Download/my report+final.pdf"),
                        new Uri.Builder().scheme("content").authority("other.provider").build(),
                        new Uri.Builder()
                                .scheme("content")
                                .authority("other.provider")
                                .path("/item")
                                .encodedQuery("")
                                .build(),
                        ContentProvider.maybeAddUserId(
                                Uri.parse("content://other.provider/item"), /* userId= */ 10))) {
            assertEquals(
                    uri.toString(),
                    ContentUriOwner.OTHER_APP,
                    ContentUriUtils.resolveContentUriOwner(uri));
        }
    }

    @Test
    public void testResolveContentUriOwner_UserQualifiedAuthorityUsesBareAuthority() {
        mockProvider("exported", "org.chromium.test", Process.myUid()).exported = true;
        mockProvider("unexported", "org.chromium.test", Process.myUid());

        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(Uri.parse("content://10@unexported/path")));
        assertEquals(
                ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                ContentUriUtils.resolveContentUriOwner(
                        Uri.parse("content://10@exported@unexported/path")));
    }

    @Test
    public void testResolveContentUriOwner_EmbeddedNulRejected() {
        mockProvider("other.provider", "org.chromium.other_package", Process.myUid() + 1);

        for (Uri uri :
                Arrays.asList(
                        Uri.parse("content://org.chromium.test.FileProvider\u0000.evil"),
                        Uri.parse("content://org.chromium.test.FileProvider\u0000@other.provider"),
                        Uri.parse("content://other.provider/path\u0000suffix"))) {
            assertFalse(uri.toString(), ContentUriUtils.hasConsistentComponents(uri));
            assertEquals(
                    uri.toString(),
                    ContentUriOwner.NON_EXPORTED_FROM_CURRENT_APP,
                    ContentUriUtils.resolveContentUriOwner(uri));
        }
    }

    private Uri mockVirtualDocumentUri() throws Exception {
        String authority = "org.chromium.test.documents";
        Uri uri = Uri.parse("content://" + authority + "/document/virtual-doc-id");
        ResolveInfo info = new ResolveInfo();
        info.providerInfo = new ProviderInfo();
        info.providerInfo.authority = authority;
        when(mMockPackageManager.queryIntentContentProviders(any(Intent.class), anyInt()))
                .thenReturn(List.of(info));
        when(mMockContentResolver.query(uri, null, null, null, null)).thenReturn(mMockCursor);
        when(mMockCursor.getCount()).thenReturn(1);
        when(mMockCursor.moveToFirst()).thenReturn(true);
        when(mMockCursor.getColumnIndex(DocumentsContract.Document.COLUMN_FLAGS)).thenReturn(0);
        when(mMockCursor.getLong(0))
                .thenReturn((long) DocumentsContract.Document.FLAG_VIRTUAL_DOCUMENT);
        when(mMockContentResolver.getStreamTypes(uri, "*/*"))
                .thenReturn(new String[] {"text/plain"});
        when(mMockContentResolver.openTypedAssetFileDescriptor(uri, "text/plain", null))
                .thenReturn(mMockAfd);
        when(mMockAfd.getStartOffset()).thenReturn(0L);
        when(mMockAfd.getParcelFileDescriptor()).thenReturn(mMockPfd);
        return uri;
    }

    @Test
    public void testOpenContentUriWithStatus_DisallowsModeW() {
        ContentUriUtils.OpenResult result =
                ContentUriUtils.openContentUriWithStatus("content://tmp/test/file.txt", "w");
        assertEquals(FileError.FILE_ERROR_INVALID_OPERATION, result.getStatus());
        assertNull(result.getParcelFileDescriptor());
    }

    @Test
    public void testOpenContentUriWithStatus_VirtualDocumentRejectsWriteModes() throws Exception {
        Uri uri = mockVirtualDocumentUri();
        for (String mode : new String[] {"wt", "rwt", "rw", "wa"}) {
            ContentUriUtils.OpenResult result =
                    ContentUriUtils.openContentUriWithStatus(uri.toString(), mode);
            assertEquals(mode, FileError.FILE_ERROR_INVALID_OPERATION, result.getStatus());
            assertNull(mode, result.getParcelFileDescriptor());
        }
        verify(mMockContentResolver, never()).openTypedAssetFileDescriptor(any(), any(), any());
        verify(mMockContentResolver, never()).openAssetFileDescriptor(any(), any());
    }

    @Test
    public void testOpenContentUriWithStatus_VirtualDocumentAllowsReadMode() throws Exception {
        Uri uri = mockVirtualDocumentUri();

        ContentUriUtils.OpenResult result =
                ContentUriUtils.openContentUriWithStatus(uri.toString(), "r");
        assertEquals(FileError.FILE_OK, result.getStatus());
        assertSame(mMockPfd, result.getParcelFileDescriptor());
        verify(mMockContentResolver).openTypedAssetFileDescriptor(uri, "text/plain", null);
        verify(mMockContentResolver, never()).openAssetFileDescriptor(any(), any());
    }
}
