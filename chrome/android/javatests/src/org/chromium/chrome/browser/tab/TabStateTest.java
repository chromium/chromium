// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tabmodel.TestTabModelDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.Origin;

import java.io.File;
import java.nio.ByteBuffer;

/**
 * Tests whether TabState can be saved and restored to disk properly. Also checks to see if
 * TabStates from previous versions of Chrome can still be loaded and upgraded.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
public class TabStateTest {
    private TestTabModelDirectory mTestTabModelDirectory;
    private SessionStateCryptor mSessionStateCryptor;

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        mSessionStateCryptor = new SessionStateCryptor();
        mTestTabModelDirectory =
                new TestTabModelDirectory(
                        ApplicationProvider.getApplicationContext(), "TabStateTest", null);
    }

    @After
    public void tearDown() {
        if (mTestTabModelDirectory != null) {
            mTestTabModelDirectory.tearDown();
        }
    }

    private void loadAndCheckTabState(TestTabModelDirectory.TabStateInfo info) throws Exception {
        mTestTabModelDirectory.writeTabStateFile(info);

        File tabStateFile = new File(mTestTabModelDirectory.getBaseDirectory(), info.filename);
        TabState tabState =
                TabStateFileManager.restoreTabStateInternal(
                        tabStateFile, false, mSessionStateCryptor);
        Assert.assertNotNull(tabState);
        Assert.assertEquals(info.url, tabState.contentsState.getVirtualUrlFromState());
        Assert.assertEquals(info.title, tabState.contentsState.getDisplayTitleFromState());
        Assert.assertEquals(info.version, tabState.contentsState.version());
    }

    @Test
    @SmallTest
    public void testLoadV2Tabs() throws Exception {
        // Standard English tabs.
        loadAndCheckTabState(TestTabModelDirectory.V2_DUCK_DUCK_GO);
        loadAndCheckTabState(TestTabModelDirectory.V2_TEXTAREA);
        loadAndCheckTabState(TestTabModelDirectory.V2_GOOGLE_COM_FBS);
        loadAndCheckTabState(TestTabModelDirectory.V2_GOOGLE_CA_FBS);

        // Chinese characters.
        loadAndCheckTabState(TestTabModelDirectory.V2_BAIDU);

        // Hebrew, RTL.
        loadAndCheckTabState(TestTabModelDirectory.V2_HAARETZ);
    }

    @Test
    @SmallTest
    public void testWebContentsStateMetadataCaching() throws Exception {
        TestTabModelDirectory.TabStateInfo info = TestTabModelDirectory.V2_DUCK_DUCK_GO;
        mTestTabModelDirectory.writeTabStateFile(info);
        File tabStateFile = new File(mTestTabModelDirectory.getBaseDirectory(), info.filename);
        TabState tabState =
                TabStateFileManager.restoreTabStateInternal(
                        tabStateFile, false, mSessionStateCryptor);
        Assert.assertNotNull(tabState);
        WebContentsState state = tabState.contentsState;
        Assert.assertNotNull(state);

        // 1. First call extracts and caches
        WebContentsState.WebContentsStateMetadata metadata1 = state.getMetadata();
        Assert.assertNotNull(metadata1);
        Assert.assertEquals(info.title, metadata1.title);
        Assert.assertEquals(info.url, metadata1.virtualUrl);
        Assert.assertEquals(1, metadata1.entryCount);

        // 2. Second call returns the exact same cached instance
        WebContentsState.WebContentsStateMetadata metadata2 = state.getMetadata();
        Assert.assertSame("Should return cached metadata instance", metadata1, metadata2);

        // 3. New WebContentsState wrapping a buffer starts with a fresh metadata cache
        WebContentsState newState = new WebContentsState(state.buffer(), state.version());
        WebContentsState.WebContentsStateMetadata metadata3 = newState.getMetadata();
        Assert.assertNotNull(metadata3);
        Assert.assertNotSame("New state should extract fresh metadata", metadata1, metadata3);
        Assert.assertEquals(info.title, metadata3.title);
    }

    @Test
    @SmallTest
    public void testWebContentsStateMetadataFallback() throws Exception {
        TestTabModelDirectory.TabStateInfo info = TestTabModelDirectory.V2_DUCK_DUCK_GO;
        mTestTabModelDirectory.writeTabStateFile(info);
        File tabStateFile = new File(mTestTabModelDirectory.getBaseDirectory(), info.filename);
        TabState tabState =
                TabStateFileManager.restoreTabStateInternal(
                        tabStateFile, false, mSessionStateCryptor);
        Assert.assertNotNull(tabState);
        WebContentsState state = tabState.contentsState;
        Assert.assertNotNull(state);

        // Create a new WebContentsState with an unsupported version (e.g., 999)
        WebContentsState fallbackState = new WebContentsState(state.buffer(), 999);

        // 1. getMetadata() should return null (fallback triggered)
        Assert.assertNull(
                "Should return null for unsupported version", fallbackState.getMetadata());

        // 2. Title and URL queries should now return null as fallback JNI paths are deleted
        Assert.assertNull(fallbackState.getDisplayTitleFromState());
        Assert.assertNull(fallbackState.getVirtualUrlFromState());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    public void testWebContentsStateMetadataUrlSanitization() throws Exception {
        // We need a profile to create a single navigation state
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(() -> ProfileManager.getLastUsedRegularProfile());
        Assert.assertNotNull(profile);

        // 1. Create a serialized state with a raw NTP URL: "chrome://newtab/"
        ByteBuffer buffer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return WebContentsStateJni.get()
                                    .createSingleNavigationStateAsByteBuffer(
                                            profile, "New Tab", "chrome://newtab/", null, 0, null);
                        });
        Assert.assertNotNull(buffer);

        WebContentsState state = new WebContentsState(buffer, 2); // Version 2

        // 2. Query virtual URL. It should be sanitized to "chrome-native://newtab/" on the fast
        // path!
        WebContentsState.WebContentsStateMetadata metadata = state.getMetadata();
        Assert.assertNotNull(metadata);
        Assert.assertEquals("chrome-native://newtab/", metadata.virtualUrl);
        Assert.assertEquals("New Tab", metadata.title);
        Assert.assertEquals(1, metadata.entryCount);
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    public void testWebContentsStateMetadataUrlSanitization_DesktopWebUiNtp() throws Exception {
        // We need a profile to create a single navigation state
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(() -> ProfileManager.getLastUsedRegularProfile());
        Assert.assertNotNull(profile);

        // 1. Create a serialized state with a raw NTP URL: "chrome://newtab/"
        ByteBuffer buffer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return WebContentsStateJni.get()
                                    .createSingleNavigationStateAsByteBuffer(
                                            profile, "New Tab", "chrome://newtab/", null, 0, null);
                        });
        Assert.assertNotNull(buffer);

        WebContentsState state = new WebContentsState(buffer, 2); // Version 2

        // 2. Query virtual URL. It should remain "chrome://newtab/" when Desktop WebUI NTP is
        // enabled.
        WebContentsState.WebContentsStateMetadata metadata = state.getMetadata();
        Assert.assertNotNull(metadata);
        Assert.assertEquals("chrome://newtab/", metadata.virtualUrl);
        Assert.assertEquals("New Tab", metadata.title);
        Assert.assertEquals(1, metadata.entryCount);
    }

    @Test
    @SmallTest
    public void testWebContentsStateMetadataMultiEntry() throws Exception {
        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(() -> ProfileManager.getLastUsedRegularProfile());
        Assert.assertNotNull(profile);

        WebContentsState state =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            LoadUrlParams firstParams =
                                    new LoadUrlParams("https://www.example.com/");
                            firstParams.setInitiatorOrigin(Origin.createOpaqueOrigin());
                            WebContentsState initial =
                                    WebContentsState.createSingleNavigationWebContentsState(
                                            profile, "Example", firstParams);
                            Assert.assertNotNull(initial);
                            LoadUrlParams secondParams =
                                    new LoadUrlParams("chrome-native://newtab/");
                            secondParams.setInitiatorOrigin(Origin.createOpaqueOrigin());
                            return initial.appendPendingNavigation(
                                    profile,
                                    "New Tab",
                                    secondParams,
                                    /* trackLastEntryWasPending= */ false);
                        });
        Assert.assertNotNull(state);

        WebContentsState.WebContentsStateMetadata metadata = state.getMetadata();
        Assert.assertNotNull(metadata);
        Assert.assertEquals(2, metadata.entryCount);
        Assert.assertEquals("New Tab", metadata.title);
        Assert.assertEquals("chrome-native://newtab/", metadata.virtualUrl);
    }
}
