// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base;

import android.content.ContentResolver;
import android.content.Context;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.VirtualDocumentPath.CreateDocumentResult;
import org.chromium.base.VirtualDocumentPath.ResolveResult;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;

/** Test class for {@link VirtualDocumentPath}. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class VirtualDocumentPathTest {
    // Its document ID is the URL-encoded relative path under context.getCacheDir().
    private static final String DOCPROV_AUTHORITY =
            ContextUtils.getApplicationContext().getPackageName() + ".docprov";

    @After
    public void tearDown() {
        TestDocumentsProvider.setSimulateLoadingForTesting(false);
        TestDocumentsProvider.setDuplicateDisplayNameForTesting(null);
        TestDocumentsProvider.setThrowSecurityExceptionForTesting(false);
        FileUtils.recursivelyDeleteFile(ContextUtils.getApplicationContext().getCacheDir(), null);
    }

    @Test
    @SmallTest
    public void testParseSuccess() {
        String[] validPaths = {
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id",
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/",
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/b",
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/Downloads%2FMyFolder",
            "content://" + DOCPROV_AUTHORITY + "/tree/dir-id",
            "content://" + DOCPROV_AUTHORITY + "/tree/Downloads%2FMyFolder"
        };
        for (String path : validPaths) {
            Assert.assertNotNull(path, VirtualDocumentPath.parse(path));
        }
    }

    @Test
    @SmallTest
    public void testParseFail() {
        String[] invalidPaths = {
            "",
            "/",
            "/SAF",
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/", // Incomplete
            "/SAF/" + DOCPROV_AUTHORITY + "/foo/dir-id", // Missing "/tree/"
            "SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id", // Missing leading slash
            "/SAF//tree/dir-id", // Missing authority
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a//b", // Empty subpath component
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/../b", // Parent traversal
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/./a", // Current-dir segment
            "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a\0b", // NUL in segment
            "content://" + DOCPROV_AUTHORITY + "/document/dir-id", // Not a tree URI
            // Tree URI with a document ID
            "content://" + DOCPROV_AUTHORITY + "/tree/dir-id/document/dir-id%2Fchild",
            "content:///tree/dir-id", // No authority
            "content://" + DOCPROV_AUTHORITY + "/tree/", // No document ID
            "file://" + DOCPROV_AUTHORITY + "/tree/dir-id"
        };
        for (String path : invalidPaths) {
            Assert.assertNull(path, VirtualDocumentPath.parse(path));
        }
    }

    @Test
    @SmallTest
    public void testToString() {
        String[][] testCases = {
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id"
            },
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id"
            },
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/b",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/b"
            },
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/b/",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id/a/b"
            },
            {
                "content://" + DOCPROV_AUTHORITY + "/tree/dir-id",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir-id"
            },
            {
                "content://" + DOCPROV_AUTHORITY + "/tree/Downloads%2FMyFolder",
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/Downloads%2FMyFolder"
            },
        };
        for (String[] testCase : testCases) {
            String path = testCase[0];
            String expected = testCase[1];
            Assert.assertEquals(path, expected, VirtualDocumentPath.parse(path).toString());
        }
    }

    @Test
    @SmallTest
    public void testResolveDocument() {
        Context context = ContextUtils.getApplicationContext();

        File root = context.getCacheDir();
        Assert.assertTrue(new File(root, "dir/a/a").mkdirs());
        Assert.assertTrue(new File(root, "dir/a/b").mkdirs());

        String[][] testCases = {
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir",
                "content://" + DOCPROV_AUTHORITY + "/tree/dir/document/dir"
            },
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/a",
                "content://" + DOCPROV_AUTHORITY + "/tree/dir/document/dir%2Fa"
            },
            {
                "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/a/b",
                "content://" + DOCPROV_AUTHORITY + "/tree/dir/document/dir%2Fa%2Fb"
            },
            {"/SAF/" + DOCPROV_AUTHORITY + "/tree/no-such-dir", ""},
            {"/SAF/" + DOCPROV_AUTHORITY + "/tree/no-such-dir/a", ""},
        };

        for (String[] testCase : testCases) {
            String path = testCase[0];
            String expected = testCase[1];
            VirtualDocumentPath vp = VirtualDocumentPath.parse(path);
            ResolveResult res = vp.resolveDocument();
            Assert.assertEquals(
                    path,
                    expected.isEmpty() ? FileError.FILE_ERROR_NOT_FOUND : FileError.FILE_OK,
                    res.getStatus());
            Assert.assertEquals(path, expected, res.getContentUriString());
        }
    }

    @Test
    @SmallTest
    public void testMkdir() {
        Context context = ContextUtils.getApplicationContext();

        File root = context.getCacheDir();
        Assert.assertTrue(new File(root, "dir").mkdir());

        VirtualDocumentPath a =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/a");
        VirtualDocumentPath ab =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/a/b");

        Assert.assertFalse(ab.mkdir()); // No dir/a

        Assert.assertEquals(FileError.FILE_ERROR_NOT_FOUND, a.resolveDocument().getStatus());

        Assert.assertTrue(a.mkdir()); // dir/a created

        ResolveResult aRes = a.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, aRes.getStatus());
        Assert.assertEquals(
                "content://" + DOCPROV_AUTHORITY + "/tree/dir/document/dir%2Fa",
                aRes.getContentUriString());

        Assert.assertFalse(a.mkdir()); // dir/a already exists

        Assert.assertTrue(ab.mkdir()); // dir/a/b created
    }

    @Test
    @SmallTest
    public void testWrite() throws IOException {
        Context context = ContextUtils.getApplicationContext();
        ContentResolver resolver = context.getContentResolver();

        File root = context.getCacheDir();
        Assert.assertTrue(new File(root, "dir/a").mkdirs());

        VirtualDocumentPath txt =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/x.txt");
        VirtualDocumentPath a =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/a");
        VirtualDocumentPath btxt =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/b/x.txt");

        Assert.assertTrue(txt.writeFile(new byte[] {'a', 'b'}));
        Assert.assertEquals(
                "application/octet-stream",
                TestDocumentsProvider.getLastCreatedMimeTypeForTesting());
        ResolveResult txtRes = txt.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, txtRes.getStatus());
        InputStream i = resolver.openInputStream(txtRes.contentUri);
        Assert.assertEquals('a', i.read());
        Assert.assertEquals('b', i.read());
        Assert.assertEquals(-1, i.read());
        i.close();

        Assert.assertTrue(txt.writeFile(new byte[] {'c'}));
        txtRes = txt.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, txtRes.getStatus());
        i = resolver.openInputStream(txtRes.contentUri);
        Assert.assertEquals('c', i.read());
        Assert.assertEquals(-1, i.read());
        i.close();

        Assert.assertFalse(a.writeFile(new byte[] {'a'}));
        Assert.assertFalse(btxt.writeFile(new byte[] {'a'}));
    }

    @Test
    @SmallTest
    public void testResolveDocumentMetadataAndErrors() throws IOException {
        Context context = ContextUtils.getApplicationContext();
        File root = context.getCacheDir();
        Assert.assertTrue(new File(root, "dir/subdir").mkdirs());
        File regularFile = new File(root, "dir/file.txt");
        Assert.assertTrue(regularFile.createNewFile());

        VirtualDocumentPath dirPath =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/subdir");
        ResolveResult dirRes = dirPath.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, dirRes.getStatus());
        Assert.assertTrue(dirRes.isDirectory());

        VirtualDocumentPath filePath =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/file.txt");
        ResolveResult fileRes = filePath.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, fileRes.getStatus());
        Assert.assertFalse(fileRes.isDirectory());

        VirtualDocumentPath childUnderFile =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/file.txt/child");
        ResolveResult notADirRes = childUnderFile.resolveDocument();
        Assert.assertEquals(FileError.FILE_ERROR_NOT_A_DIRECTORY, notADirRes.getStatus());

        VirtualDocumentPath childUnderFileTreeRoot =
                VirtualDocumentPath.parse(
                        "/SAF/" + DOCPROV_AUTHORITY + "/tree/dir%2Ffile.txt/child");
        ResolveResult fileTreeRootRes = childUnderFileTreeRoot.resolveDocument();
        Assert.assertEquals(FileError.FILE_ERROR_NOT_A_DIRECTORY, fileTreeRootRes.getStatus());

        TestDocumentsProvider.setDuplicateDisplayNameForTesting("file.txt");
        ResolveResult dupRes = filePath.resolveDocument();
        Assert.assertEquals(FileError.FILE_ERROR_INVALID_OPERATION, dupRes.getStatus());
        Assert.assertNull(dupRes.contentUri);
        TestDocumentsProvider.setDuplicateDisplayNameForTesting(null);

        VirtualDocumentPath absentPath =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/absent.txt");
        VirtualDocumentPath existingTreeRoot =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir");
        VirtualDocumentPath missingTreeRoot =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/no-such-dir");
        TestDocumentsProvider.setSimulateLoadingForTesting(true);
        ResolveResult loadingRes = absentPath.resolveDocument();
        Assert.assertEquals(FileError.FILE_ERROR_FAILED, loadingRes.getStatus());
        Assert.assertEquals(FileError.FILE_ERROR_FAILED, filePath.resolveDocument().getStatus());
        Assert.assertEquals(
                FileError.FILE_ERROR_FAILED, existingTreeRoot.resolveDocument().getStatus());
        Assert.assertEquals(
                FileError.FILE_ERROR_FAILED, missingTreeRoot.resolveDocument().getStatus());
        Assert.assertFalse(absentPath.writeFile(new byte[] {'x'}));
        Assert.assertFalse(new File(root, "dir/absent.txt").exists());
        TestDocumentsProvider.setSimulateLoadingForTesting(false);

        TestDocumentsProvider.setThrowSecurityExceptionForTesting(true);
        Assert.assertEquals(
                FileError.FILE_ERROR_ACCESS_DENIED, filePath.resolveDocument().getStatus());
        TestDocumentsProvider.setThrowSecurityExceptionForTesting(false);
    }

    @Test
    @SmallTest
    public void testCreateDocument() throws IOException {
        Context context = ContextUtils.getApplicationContext();
        File root = context.getCacheDir();
        Assert.assertTrue(new File(root, "dir").mkdirs());

        VirtualDocumentPath missingParent =
                VirtualDocumentPath.parse(
                        "/SAF/" + DOCPROV_AUTHORITY + "/tree/missing_dir/file.txt");
        CreateDocumentResult resMissingParent = missingParent.createDocument("text/plain");
        Assert.assertEquals(FileError.FILE_ERROR_NOT_FOUND, resMissingParent.getStatus());

        VirtualDocumentPath path =
                VirtualDocumentPath.parse("/SAF/" + DOCPROV_AUTHORITY + "/tree/dir/doc.txt");
        CreateDocumentResult res1 = path.createDocument("text/plain");
        Assert.assertEquals(FileError.FILE_OK, res1.getStatus());
        Assert.assertEquals("text/plain", TestDocumentsProvider.getLastCreatedMimeTypeForTesting());
        Assert.assertEquals(
                "content://" + DOCPROV_AUTHORITY + "/tree/dir/document/dir%2Fdoc.txt",
                res1.getContentUriString());
        Assert.assertTrue(path.writeFile(new byte[] {'a'}));

        CreateDocumentResult res2 = path.createDocument("text/plain");
        Assert.assertEquals(FileError.FILE_OK, res2.getStatus());
        Assert.assertNotEquals(res1.getContentUriString(), res2.getContentUriString());
        Assert.assertTrue(res2.getContentUriString().contains("doc%20(1).txt"));

        ResolveResult resolvedPath = path.resolveDocument();
        Assert.assertEquals(FileError.FILE_OK, resolvedPath.getStatus());
        try (InputStream i =
                context.getContentResolver().openInputStream(resolvedPath.contentUri)) {
            Assert.assertEquals('a', i.read());
            Assert.assertEquals(-1, i.read());
        }

        TestDocumentsProvider.setThrowSecurityExceptionForTesting(true);
        Assert.assertEquals(
                FileError.FILE_ERROR_ACCESS_DENIED, path.createDocument("text/plain").getStatus());
        TestDocumentsProvider.setThrowSecurityExceptionForTesting(false);
    }
}
