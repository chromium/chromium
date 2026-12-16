// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;

import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.FileUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.util.AdvancedMockContext;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabIdManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;

import java.io.File;

/** Tests restoring the tab state that several windows saved. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class RestoreMigrateTest {
    private final TestProfile mProfile = TestProfile.createRegular();
    private final TestProfile mIncognitoProfile = TestProfile.createIncognito(mProfile);

    private SessionStateCryptor mSessionStateCryptor;

    private void writeStateFile(final TabModelSelector selector, int index) {
        TabModelSelectorMetadata data =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                                        selector,
                                        /* tabsBeingRestored= */ null,
                                        /* isRecreating= */ false));

        File f = TabStateDirectory.getOrCreateTabbedModeStateDirectory();
        TabMetadataFileManager.saveListToFile(
                new File(f, TabbedModeTabPersistencePolicy.getMetadataFileNameForIndex(index)),
                data);
    }

    private int getMaxId(TabModelSelector selector) {
        int maxId = 0;
        for (TabList list : selector.getModels()) {
            for (int i = 0; i < list.getCount(); i++) {
                maxId = Math.max(maxId, list.getTabAt(i).getId());
            }
        }
        return maxId;
    }

    @Before
    public void setUp() {
        AdvancedMockContext appContext =
                new AdvancedMockContext(
                        InstrumentationRegistry.getInstrumentation()
                                .getTargetContext()
                                .getApplicationContext());
        ContextUtils.initApplicationContextForTests(appContext);
        TabIdManager.resetInstanceForTesting();

        mSessionStateCryptor = new SessionStateCryptor();
    }

    @After
    public void tearDown() {
        FileUtils.recursivelyDeleteFile(
                TabStateDirectory.getOrCreateTabbedModeStateDirectory(), null);
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();
        ThreadUtils.runOnUiThreadBlocking(
                TabWindowManagerSingleton::resetTabModelSelectorFactoryForTesting);
    }

    private TabPersistentStoreImpl buildTabPersistentStore(
            final TabModelSelector selector, final int selectorIndex) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabPersistencePolicy persistencePolicy =
                            new TabbedModeTabPersistencePolicy(
                                    selectorIndex,
                                    false,
                                    true,
                                    ObservableSuppliers.createNonNull(false));
                    return new TabPersistentStoreImpl(
                            TabOrchestratorType.TABBED,
                            persistencePolicy,
                            selector,
                            null,
                            TabWindowManagerSingleton.getInstance(),
                            mSessionStateCryptor,
                            /* isAuthoritative= */ true,
                            /* recordLegacyTabCountMetrics= */ true);
                });
    }

    /** Tests that the max id returned is the max of all of the tab models. */
    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    @UiThreadTest
    public void testFindsMaxIdProperly() {
        TabModelSelector selector0 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 1, 1, null);
        TabModelSelector selector1 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 1, 1, null);

        writeStateFile(selector0, 0);
        writeStateFile(selector1, 1);

        TabModelSelector selectorIn =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null);
        TabPersistentStore storeIn = buildTabPersistentStore(selectorIn, 0);

        int maxId = Math.max(getMaxId(selector0), getMaxId(selector1));
        storeIn.loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        assertEquals(
                "Invalid next id",
                maxId + 1,
                TabIdManager.getInstance().generateValidId(Tab.INVALID_TAB_ID));
    }

    /**
     * Tests that each model loads the subset of tabs it is responsible for. In this case, just
     * check that the model has the expected number of tabs to load. Since each model is loading a
     * different number of tabs we can tell if they are each attempting to load their specific set.
     */
    @Test
    @SmallTest
    @Feature({"TabPersistentStore"})
    @UiThreadTest
    public void testOnlyLoadsSingleModel() {
        TabModelSelector selector0 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 3, 3, null);
        TabModelSelector selector1 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 2, 1, null);

        writeStateFile(selector0, 0);
        writeStateFile(selector1, 1);

        TabModelSelector selectorIn0 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null);
        TabModelSelector selectorIn1 =
                new MockTabModelSelector(mProfile, mIncognitoProfile, 0, 0, null);

        TabPersistentStore storeIn0 = buildTabPersistentStore(selectorIn0, 0);

        TabPersistentStore storeIn1 = buildTabPersistentStore(selectorIn1, 1);

        storeIn0.loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        storeIn1.loadState(/* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        assertEquals("Unexpected number of tabs to load", 6, storeIn0.getRestoredTabCount());
        assertEquals("Unexpected number of tabs to load", 3, storeIn1.getRestoredTabCount());
    }
}
