// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

/** Tests for {@link UseNetworkAnnotations}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class UseNetworkAnnotationsTest {
    @Rule public TemporaryFolder mTempFolder = new TemporaryFolder();

    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(UseNetworkAnnotations.class, getClass());
    private Path mFakeSrcDir;

    @Before
    public void setUp() throws IOException {
        // UseNetworkAnnotations locates the repo root by walking up from the source file's URI
        // path until it finds a tools/android/errorprone_plugin directory on disk.
        mFakeSrcDir = mTempFolder.newFolder("src").toPath();
        Files.createDirectories(mFakeSrcDir.resolve("tools/android/errorprone_plugin"));
    }

    private String sourcePath(String relativePath) {
        // CompilationTestHelper.addSourceLines() prepends "file:///", so strip the leading slash.
        return mFakeSrcDir.resolve(relativePath).toAbsolutePath().toUri().getRawPath().substring(1);
    }

    @Test
    public void testDirectUrlCallsFlagged() {
        mCompilationHelper
                .addSourceLines(
                        sourcePath("chrome/Caller.java"),
                        """
                        import java.io.IOException;
                        import java.net.Proxy;
                        import java.net.URL;

                        class Caller {
                          void fetch(URL url, Proxy proxy) throws IOException {
                            // BUG: Diagnostic contains: ChromiumNetworkAdapter#openConnection()
                            url.openConnection();
                            // BUG: Diagnostic contains: ChromiumNetworkAdapter#openConnection()
                            url.openConnection(proxy);
                            // BUG: Diagnostic contains: ChromiumNetworkAdapter#openStream()
                            url.openStream();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testMissingSrcDirFlagged() {
        // Use a path directly under "/" rather than mTempFolder so the test stays independent of
        // whether java.io.tmpdir sits inside a Chromium checkout.
        mCompilationHelper
                .addSourceLines(
                        "nonexistent_chromium_src_root/Caller.java",
                        """
                        import java.io.IOException;
                        import java.net.URL;

                        class Caller {
                          void fetch(URL url) throws IOException {
                            // BUG: Diagnostic contains: Could not find the top-level src/ directory
                            url.openConnection();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowlistedPathsAndOtherMethodsAllowed() {
        String[] allowlistedPaths = {
            "net/android/java/src/org/chromium/net/ChromiumNetworkAdapter.java",
            "android_webview/nonembedded/java/src/org/chromium/android_webview/nonembedded/"
                    + "NetworkFetcherTask.java",
            "components/cronet/CronetCaller.java",
            "chromecast/CastCaller.java",
            "clank/test/TestCaller.java",
        };
        CompilationTestHelper helper = mCompilationHelper;
        for (String relativePath : allowlistedPaths) {
            String fileName = Path.of(relativePath).getFileName().toString();
            String className = fileName.substring(0, fileName.length() - ".java".length());
            helper =
                    helper.addSourceLines(
                            sourcePath(relativePath),
                            """
                            import java.io.IOException;
                            import java.net.URL;

                            class %s {
                              void fetch(URL url) throws IOException {
                                url.openConnection();
                                url.openStream();
                              }
                            }
                            """
                                    .formatted(className));
        }
        helper.addSourceLines(
                        sourcePath("chrome/SafeCaller.java"),
                        """
                        import java.net.URL;

                        class SafeCaller {
                          String host(URL url) {
                            return url.getHost();
                          }
                        }
                        """)
                .doTest();
    }
}
