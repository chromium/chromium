// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabpersistence;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;

import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.OnTabStateReadCallback;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelMetadata;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;

import java.io.BufferedInputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;

/** Unit tests for {@link TabMetadataFileManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabMetadataFileManagerUnitTest {
    @Rule public TemporaryFolder mTemporaryFolder = new TemporaryFolder();

    private static class TabReadDetails {
        public final int index;
        public final int id;
        public final String url;
        public final @TriState int isIncognito;
        public final boolean isStandardActiveIndex;
        public final boolean isIncognitoActiveIndex;

        TabReadDetails(
                int index,
                int id,
                String url,
                @TriState int isIncognito,
                boolean isStandardActiveIndex,
                boolean isIncognitoActiveIndex) {
            this.index = index;
            this.id = id;
            this.url = url;
            this.isIncognito = isIncognito;
            this.isStandardActiveIndex = isStandardActiveIndex;
            this.isIncognitoActiveIndex = isIncognitoActiveIndex;
        }
    }

    @Test
    public void testSaveAndReadMetadataFile() throws Exception {
        File file = mTemporaryFolder.newFile("tab_state0");

        TabModelMetadata normalModel = new TabModelMetadata(0);
        normalModel.ids.add(101);
        normalModel.urls.add("https://google.com");
        normalModel.ids.add(102);
        normalModel.urls.add("https://chromium.org");

        TabModelMetadata incognitoModel = new TabModelMetadata(0);
        incognitoModel.ids.add(201);
        incognitoModel.urls.add("https://secret.com");

        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(normalModel, incognitoModel);
        assertTrue(TabMetadataFileManager.saveListToFile(file, metadata));

        List<TabReadDetails> readDetails = new ArrayList<>();
        OnTabStateReadCallback callback =
                (index, id, url, isIncognito, isStandardActiveIndex, isIncognitoActiveIndex) -> {
                    readDetails.add(
                            new TabReadDetails(
                                    index,
                                    id,
                                    url,
                                    isIncognito,
                                    isStandardActiveIndex,
                                    isIncognitoActiveIndex));
                };

        try (DataInputStream stream =
                new DataInputStream(new BufferedInputStream(new FileInputStream(file)))) {
            int nextId = TabMetadataFileManager.readSavedMetadataFile(stream, callback, null);
            assertEquals(202, nextId);
        }

        assertEquals(3, readDetails.size());

        // Incognito tab is stored first.
        TabReadDetails tab0 = readDetails.get(0);
        assertEquals(201, tab0.id);
        assertEquals("https://secret.com", tab0.url);
        assertEquals(TriState.TRUE, tab0.isIncognito);
        assertTrue(tab0.isIncognitoActiveIndex);
        assertFalse(tab0.isStandardActiveIndex);

        // Standard tabs follow.
        TabReadDetails tab1 = readDetails.get(1);
        assertEquals(101, tab1.id);
        assertEquals("https://google.com", tab1.url);
        assertEquals(TriState.FALSE, tab1.isIncognito);
        assertTrue(tab1.isStandardActiveIndex);
        assertFalse(tab1.isIncognitoActiveIndex);

        TabReadDetails tab2 = readDetails.get(2);
        assertEquals(102, tab2.id);
        assertEquals("https://chromium.org", tab2.url);
        assertEquals(TriState.FALSE, tab2.isIncognito);
        assertFalse(tab2.isStandardActiveIndex);
        assertFalse(tab2.isIncognitoActiveIndex);
    }

    @Test
    public void testReadLegacyMetadataFile_unknownIncognito() throws Exception {
        // Version 4 without incognito count.
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        DataOutputStream out = new DataOutputStream(baos);
        out.writeInt(4); // Version 4
        out.writeInt(1); // Total count
        out.writeInt(-1); // incognitoActiveIndex
        out.writeInt(0); // standardActiveIndex
        out.writeInt(101); // Tab ID
        out.writeUTF("https://google.com"); // Tab URL
        out.flush();

        List<TabReadDetails> readDetails = new ArrayList<>();
        OnTabStateReadCallback callback =
                (index, id, url, isIncognito, isStandardActiveIndex, isIncognitoActiveIndex) -> {
                    readDetails.add(
                            new TabReadDetails(
                                    index,
                                    id,
                                    url,
                                    isIncognito,
                                    isStandardActiveIndex,
                                    isIncognitoActiveIndex));
                };

        try (DataInputStream stream =
                new DataInputStream(new ByteArrayInputStream(baos.toByteArray()))) {
            int nextId = TabMetadataFileManager.readSavedMetadataFile(stream, callback, null);
            assertEquals(102, nextId);
        }

        assertEquals(1, readDetails.size());
        TabReadDetails tab0 = readDetails.get(0);
        assertEquals(101, tab0.id);
        assertEquals(TriState.NOT_SET, tab0.isIncognito);
        assertTrue(tab0.isStandardActiveIndex);
    }

    @Test
    public void testReadRegularTabsFromMetadataFile() throws Exception {
        File file1 = mTemporaryFolder.newFile("tab_state_app_1");
        TabModelMetadata normalModel1 = new TabModelMetadata(0);
        normalModel1.ids.add(101);
        normalModel1.urls.add("https://google.com");
        normalModel1.ids.add(102);
        normalModel1.urls.add("https://chromium.org");
        TabModelMetadata incognitoModel1 = new TabModelMetadata(0);
        incognitoModel1.ids.add(201);
        incognitoModel1.urls.add("https://secret.com");
        assertTrue(
                TabMetadataFileManager.saveListToFile(
                        file1, new TabModelSelectorMetadata(normalModel1, incognitoModel1)));

        LinkedHashMap<Integer, String> regularTabs = new LinkedHashMap<>();
        assertTrue(TabMetadataFileManager.readRegularTabsFromMetadataFile(file1, regularTabs));
        assertEquals(List.of(101, 102), new ArrayList<>(regularTabs.keySet()));
        assertEquals("https://google.com", regularTabs.get(101));
        assertEquals("https://chromium.org", regularTabs.get(102));
        assertFalse(regularTabs.containsKey(201));

        // Reading a second file with a duplicate tab ID updates the URL and moves it to the end.
        File file2 = mTemporaryFolder.newFile("tab_state_app_2");
        TabModelMetadata normalModel2 = new TabModelMetadata(0);
        normalModel2.ids.add(101);
        normalModel2.urls.add("https://updated.example.com");
        normalModel2.ids.add(103);
        normalModel2.urls.add("https://new.example.com");
        assertTrue(
                TabMetadataFileManager.saveListToFile(
                        file2,
                        new TabModelSelectorMetadata(normalModel2, new TabModelMetadata(-1))));

        assertTrue(TabMetadataFileManager.readRegularTabsFromMetadataFile(file2, regularTabs));
        assertEquals(List.of(102, 101, 103), new ArrayList<>(regularTabs.keySet()));
        assertEquals("https://updated.example.com", regularTabs.get(101));
        assertEquals("https://new.example.com", regularTabs.get(103));

        // Truncated file failing mid-read returns false and leaves existing regularTabs unmodified.
        File truncatedFile = mTemporaryFolder.newFile("tab_state_truncated");
        try (DataOutputStream out = new DataOutputStream(new FileOutputStream(truncatedFile))) {
            out.writeInt(5); // Version 5
            out.writeInt(2); // Total count (2 entries promised)
            out.writeInt(0); // incognitoCount
            out.writeInt(-1); // incognitoActiveIndex
            out.writeInt(0); // standardActiveIndex
            // Complete first entry modifying existing ID 101 and adding new ID if unbuffered.
            out.writeInt(101);
            out.writeUTF("https://partial.example.com");
            // Truncate second entry mid-stream.
            out.writeInt(104);
        }
        assertFalse(
                TabMetadataFileManager.readRegularTabsFromMetadataFile(truncatedFile, regularTabs));
        assertEquals(List.of(102, 101, 103), new ArrayList<>(regularTabs.keySet()));
        assertEquals("https://updated.example.com", regularTabs.get(101));
        assertFalse(regularTabs.containsKey(104));

        // Corrupt and missing files return false.
        File corruptFile = mTemporaryFolder.newFile("tab_state_corrupt");
        try (FileOutputStream out = new FileOutputStream(corruptFile)) {
            out.write(new byte[] {1, 2});
        }
        assertFalse(
                TabMetadataFileManager.readRegularTabsFromMetadataFile(
                        corruptFile, new LinkedHashMap<>()));
        assertFalse(
                TabMetadataFileManager.readRegularTabsFromMetadataFile(
                        new File(mTemporaryFolder.getRoot(), "does_not_exist"),
                        new LinkedHashMap<>()));
    }
}
