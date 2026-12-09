// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabpersistence;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import androidx.annotation.Nullable;

import com.google.flatbuffers.FlatBufferBuilder;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.Mockito;

import org.chromium.base.StreamUtil;
import org.chromium.base.Token;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabUserAgent;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.flatbuffer.TabLaunchTypeAtCreation;
import org.chromium.chrome.browser.tab.flatbuffer.TabStateFlatBufferV1;
import org.chromium.chrome.browser.tab.flatbuffer.UserAgentType;
import org.chromium.chrome.browser.tabpersistence.FlatBufferTabStateSerializer.TabStateFlatBufferDeserializeResult;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager.RestoreTabStateException;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager.TabStateMigrationStatus;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager.TabStateRestoreMethod;
import org.chromium.chrome.test.util.ByteBufferTestUtils;
import org.chromium.url.GURL;

import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.util.Map;

/** Unit tests for {@link TabStateFileManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabStateFileManagerUnitTest {
    private static final byte[] CONTENTS_STATE_BYTES = new byte[] {1, 2, 3};
    private static final long TIMESTAMP = 10L;
    private static final int PARENT_ID = 1;
    private static final int VERSION = 2;
    private static final int THEME_COLOR = 4;
    private static final String OPENER_APP_ID = "test";
    private static final @TabLaunchType int LAUNCH_TYPE_AT_CREATION = TabLaunchType.UNSET;
    private static final int ROOT_ID = 1;
    private static final @TabUserAgent int USER_AGENT = TabUserAgent.MOBILE;
    private static final long TAB_GROUP_ID_TOKEN_HIGH = 0x1234567890L;
    private static final long TAB_GROUP_ID_TOKEN_LOW = 0xABCDEF1234L;
    private static final Token TAB_GROUP_ID =
            new Token(TAB_GROUP_ID_TOKEN_HIGH, TAB_GROUP_ID_TOKEN_LOW);
    private static final boolean CONTENT_IS_SENSITIVE = true;
    private static final boolean IS_PINNED = true;
    private static final GURL URL = new GURL(getOriginalNativeNtpUrl());

    @Rule public TemporaryFolder temporaryFolder = new TemporaryFolder();

    private SessionStateCryptor mSessionStateCryptor;

    @Before
    public void setUp() {
        mSessionStateCryptor = new SessionStateCryptor();
    }

    @Test
    public void testSaveTabStateWithMemoryMappedContentsState_WithoutTabGroupId()
            throws IOException {
        Token tabGroupId = null;
        File file = createTestTabStateFile();
        TabState state = createTabStateWithMappedByteBuffer(file, tabGroupId);
        TabStateFileManager.saveStateInternal(file, state, false, mSessionStateCryptor);

        validateTestTabState(
                TabStateFileManager.restoreTabStateInternal(file, false, mSessionStateCryptor),
                tabGroupId);
    }

    @Test
    public void testSaveTabStateWithMemoryMappedContentsState_WithTabGroupId() throws IOException {
        Token tabGroupId = new Token(TAB_GROUP_ID_TOKEN_HIGH, TAB_GROUP_ID_TOKEN_LOW);
        File file = createTestTabStateFile();
        TabState state = createTabStateWithMappedByteBuffer(file, tabGroupId);
        TabStateFileManager.saveStateInternal(file, state, false, mSessionStateCryptor);

        validateTestTabState(
                TabStateFileManager.restoreTabStateInternal(file, false, mSessionStateCryptor),
                tabGroupId);
    }

    @Test
    public void testRestoreTabStateInternal_NullSessionStateCryptorAndUnencrypted()
            throws IOException {
        Token tabGroupId = null;
        File file = createTestTabStateFile();
        TabState state = createTabStateWithMappedByteBuffer(file, tabGroupId);
        TabStateFileManager.saveStateInternal(file, state, false, mSessionStateCryptor);

        validateTestTabState(
                TabStateFileManager.restoreTabStateInternal(file, false, null), tabGroupId);
    }

    @Test(expected = AssertionError.class)
    public void testRestoreTabStateInternal_NullSessionStateCryptorAndEncrypted()
            throws IOException {
        File file = createTestTabStateFile();
        TabStateFileManager.restoreTabStateInternal(file, true, null);
    }

    @Test
    public void testInvalidBuffer() {
        byte[] bytes = new byte[5000];
        for (int i = 0; i < bytes.length; i++) {
            bytes[i] = (byte) i;
        }

        var builder =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.TabState.FlatBufferDeserializeResult",
                                TabStateFlatBufferDeserializeResult
                                        .FAILURE_INDEX_OUT_OF_BOUNDS_EXCEPTION);
        HistogramWatcher histograms = builder.build();
        FlatBufferTabStateSerializer serializer = new FlatBufferTabStateSerializer(false);
        Assert.assertNull(serializer.deserialize(ByteBuffer.wrap(bytes)));
        histograms.assertExpected();
    }

    @Test
    public void testFlatBufferSerializationWithExtraData() {
        TabState state = createTabStateWithDefaultContents();
        state.extraData = Map.of("key1", "value1", "key2", "value2");

        TabState deserialized = serializeAndDeserialize(state);
        Assert.assertEquals(state.extraData, deserialized.extraData);
    }

    @Test
    public void testFlatBufferSerializationWithNullExtraData() {
        TabState state = createTabStateWithDefaultContents();
        state.extraData = null;

        TabState deserialized = serializeAndDeserialize(state);
        Assert.assertNull(deserialized.extraData);
    }

    @Test
    public void testFlatBufferSerializationWithEmptyExtraData() {
        TabState state = createTabStateWithDefaultContents();
        state.extraData = Map.of();

        TabState deserialized = serializeAndDeserialize(state);
        Assert.assertNull(deserialized.extraData);
    }

    @Test
    public void testFlatBufferDeserializationWithMissingExtraDataField() {
        FlatBufferTabStateSerializer serializer = new FlatBufferTabStateSerializer(false);
        FlatBufferBuilder fbb = new FlatBufferBuilder();
        int webContentsState = fbb.createByteVector(CONTENTS_STATE_BYTES);
        TabStateFlatBufferV1.startTabStateFlatBufferV1(fbb);
        TabStateFlatBufferV1.addWebContentsStateBytes(fbb, webContentsState);
        int r = TabStateFlatBufferV1.endTabStateFlatBufferV1(fbb);
        fbb.finish(r);

        TabState deserialized = serializer.deserialize(fbb.dataBuffer());
        Assert.assertNotNull(deserialized);
        Assert.assertNull(deserialized.extraData);
    }

    @Test
    public void testFlatBufferValuesUnchanged() {
        // FlatBuffer enum values should not be changed as they are persisted across restarts.
        // Changing them would cause backward compatibility issues
        Assert.assertEquals(-2, TabLaunchTypeAtCreation.SIZE);
        // UNKNOWN is effectively deprecated.
        Assert.assertEquals(-1, TabLaunchTypeAtCreation.UNKNOWN);
        Assert.assertEquals(0, TabLaunchTypeAtCreation.FROM_LINK);
        Assert.assertEquals(1, TabLaunchTypeAtCreation.FROM_EXTERNAL_APP);
        Assert.assertEquals(2, TabLaunchTypeAtCreation.FROM_CHROME_UI);
        Assert.assertEquals(3, TabLaunchTypeAtCreation.FROM_RESTORE);
        Assert.assertEquals(4, TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND);
        Assert.assertEquals(5, TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND);
        Assert.assertEquals(6, TabLaunchTypeAtCreation.FROM_REPARENTING);
        Assert.assertEquals(7, TabLaunchTypeAtCreation.FROM_LAUNCHER_SHORTCUT);
        Assert.assertEquals(8, TabLaunchTypeAtCreation.FROM_SPECULATIVE_BACKGROUND_CREATION);
        Assert.assertEquals(9, TabLaunchTypeAtCreation.FROM_BROWSER_ACTIONS);
        Assert.assertEquals(10, TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB);
        Assert.assertEquals(11, TabLaunchTypeAtCreation.FROM_STARTUP);
        Assert.assertEquals(12, TabLaunchTypeAtCreation.FROM_START_SURFACE);
        Assert.assertEquals(13, TabLaunchTypeAtCreation.FROM_TAB_GROUP_UI);
        Assert.assertEquals(14, TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND_IN_GROUP);
        Assert.assertEquals(15, TabLaunchTypeAtCreation.FROM_APP_WIDGET);
        Assert.assertEquals(16, TabLaunchTypeAtCreation.FROM_LONGPRESS_INCOGNITO);
        Assert.assertEquals(17, TabLaunchTypeAtCreation.FROM_RECENT_TABS);
        Assert.assertEquals(18, TabLaunchTypeAtCreation.FROM_READING_LIST);
        Assert.assertEquals(19, TabLaunchTypeAtCreation.FROM_TAB_SWITCHER_UI);
        Assert.assertEquals(20, TabLaunchTypeAtCreation.FROM_RESTORE_TABS_UI);
        Assert.assertEquals(21, TabLaunchTypeAtCreation.FROM_OMNIBOX);
        Assert.assertEquals(22, TabLaunchTypeAtCreation.UNSET);
        Assert.assertEquals(23, TabLaunchTypeAtCreation.FROM_SYNC_BACKGROUND);
        Assert.assertEquals(24, TabLaunchTypeAtCreation.FROM_RECENT_TABS_FOREGROUND);
        Assert.assertEquals(25, TabLaunchTypeAtCreation.FROM_COLLABORATION_BACKGROUND_IN_GROUP);
        Assert.assertEquals(26, TabLaunchTypeAtCreation.FROM_BOOKMARK_BAR_BACKGROUND);
        Assert.assertEquals(27, TabLaunchTypeAtCreation.FROM_REPARENTING_BACKGROUND);
        Assert.assertEquals(28, TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_BACKGROUND);
        Assert.assertEquals(29, TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND);
        Assert.assertEquals(30, TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND_IN_GROUP);
        Assert.assertEquals(31, TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE);
        Assert.assertEquals(32, TabLaunchTypeAtCreation.FROM_LINK_CREATING_NEW_WINDOW);
        Assert.assertEquals(33, TabLaunchTypeAtCreation.FROM_TIPS_NOTIFICATIONS);
        Assert.assertEquals(34, TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE_BACKGROUND);
        Assert.assertEquals(35, TabLaunchTypeAtCreation.FROM_SESSION_STARTUP_WITH_URLS_PREF);
        Assert.assertEquals(36, TabLaunchTypeAtCreation.FROM_OMNIBOX_BACKGROUND);
        Assert.assertEquals(37, TabLaunchTypeAtCreation.FROM_UNDO_CLOSURE);
        Assert.assertEquals(38, TabLaunchTypeAtCreation.FROM_AUTO_TOPLEVEL);
        // Note this should be the total number of TabLaunchTypeAtCreation values including
        // SIZE and UNKNOWN so it should be equal to the last value +3.
        Assert.assertEquals(
                "Need to increment 1 to expected value each time a LaunchTypeAtCreation "
                        + "is added. Also need to add any new LaunchTypeAtCreation to this test.",
                41,
                TabLaunchTypeAtCreation.names.length);
    }

    @Test
    public void testTabLaunchTypeAddShouldUpdateFlatBuffer() {
        Assert.assertEquals(
                "When adding a new TabLaunchType please update tab_state_common.fbs,"
                        + " FlatBufferTabStateSerializer#getLaunchTypeFromFlatBuffer,"
                        + " FlatBufferTabStateSerializer#getLaunchTypeToFlatBuffer"
                        + " and this test file.",
                39,
                TabLaunchType.SIZE);
    }

    @Test
    public void testUserAgentUnchanged() {
        // User agent enum values should not be changed as they are persisted across restarts.
        // Changing them would cause backward compatibility issues
        Assert.assertEquals(-2, UserAgentType.USER_AGENT_SIZE);
        Assert.assertEquals(-1, UserAgentType.USER_AGENT_UNKNOWN);
        Assert.assertEquals(0, UserAgentType.DEFAULT);
        Assert.assertEquals(1, UserAgentType.MOBILE);
        Assert.assertEquals(2, UserAgentType.DESKTOP);
        Assert.assertEquals(3, UserAgentType.UNSET);
    }

    @Test
    public void testLaunchTypeFromFlatBufferConversion() {
        Assert.assertEquals(
                TabLaunchType.FROM_LINK,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LINK));
        Assert.assertEquals(
                TabLaunchType.FROM_EXTERNAL_APP,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_EXTERNAL_APP));
        Assert.assertEquals(
                TabLaunchType.FROM_CHROME_UI,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_CHROME_UI));
        Assert.assertEquals(
                TabLaunchType.FROM_RESTORE,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_RESTORE));
        Assert.assertEquals(
                TabLaunchType.FROM_LONGPRESS_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_LONGPRESS_INCOGNITO,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LONGPRESS_INCOGNITO));
        Assert.assertEquals(
                TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_REPARENTING,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_REPARENTING));
        Assert.assertEquals(
                TabLaunchType.FROM_LAUNCHER_SHORTCUT,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LAUNCHER_SHORTCUT));
        Assert.assertEquals(
                TabLaunchType.FROM_SPECULATIVE_BACKGROUND_CREATION,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_SPECULATIVE_BACKGROUND_CREATION));
        Assert.assertEquals(
                TabLaunchType.FROM_BROWSER_ACTIONS,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_BROWSER_ACTIONS));
        Assert.assertEquals(
                TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB));
        Assert.assertEquals(
                TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB));
        Assert.assertEquals(
                TabLaunchType.FROM_STARTUP,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_STARTUP));
        Assert.assertEquals(
                TabLaunchType.FROM_START_SURFACE,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_START_SURFACE));
        Assert.assertEquals(
                TabLaunchType.FROM_TAB_GROUP_UI,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_TAB_GROUP_UI));
        Assert.assertEquals(
                TabLaunchType.FROM_TAB_SWITCHER_UI,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_TAB_SWITCHER_UI));
        Assert.assertEquals(
                TabLaunchType.FROM_RESTORE_TABS_UI,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_RESTORE_TABS_UI));
        Assert.assertEquals(
                TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchType.FROM_APP_WIDGET,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_APP_WIDGET));
        Assert.assertEquals(
                TabLaunchType.FROM_RECENT_TABS,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_RECENT_TABS));
        Assert.assertEquals(
                TabLaunchType.FROM_READING_LIST,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_READING_LIST));
        Assert.assertEquals(
                TabLaunchType.FROM_OMNIBOX,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_OMNIBOX));
        Assert.assertEquals(
                TabLaunchType.UNSET,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.UNSET));
        Assert.assertEquals(
                TabLaunchType.FROM_SYNC_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_SYNC_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_RECENT_TABS_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_RECENT_TABS_FOREGROUND));
        Assert.assertEquals(
                TabLaunchType.SIZE,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.SIZE));
        Assert.assertEquals(
                TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_COLLABORATION_BACKGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_BOOKMARK_BAR_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_REPARENTING_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_REPARENTING_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_HISTORY_NAVIGATION_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_HISTORY_NAVIGATION_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchType.FROM_TAB_LIST_INTERFACE,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE));
        Assert.assertEquals(
                TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_LINK_CREATING_NEW_WINDOW));
        Assert.assertEquals(
                TabLaunchType.FROM_TIPS_NOTIFICATIONS,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_TIPS_NOTIFICATIONS));
        Assert.assertEquals(
                TabLaunchType.FROM_TAB_LIST_INTERFACE_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_SESSION_STARTUP_WITH_URLS_PREF,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_SESSION_STARTUP_WITH_URLS_PREF));
        Assert.assertEquals(
                TabLaunchType.FROM_OMNIBOX_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_OMNIBOX_BACKGROUND));
        Assert.assertEquals(
                TabLaunchType.FROM_UNDO_CLOSURE,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_UNDO_CLOSURE));
        Assert.assertEquals(
                TabLaunchType.FROM_AUTO_TOPLEVEL,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.FROM_AUTO_TOPLEVEL));
        Assert.assertEquals(
                TabLaunchType.UNSET,
                FlatBufferTabStateSerializer.getLaunchTypeFromFlatBuffer(
                        TabLaunchTypeAtCreation.UNKNOWN));
    }

    @Test
    public void testLaunchTypeToFlatBufferConversion() {
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LINK,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.FROM_LINK));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_EXTERNAL_APP,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_EXTERNAL_APP));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_CHROME_UI,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_CHROME_UI));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_RESTORE,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.FROM_RESTORE));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LONGPRESS_FOREGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LONGPRESS_INCOGNITO,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LONGPRESS_INCOGNITO));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LONGPRESS_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_REPARENTING,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_REPARENTING));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LAUNCHER_SHORTCUT,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LAUNCHER_SHORTCUT));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_SPECULATIVE_BACKGROUND_CREATION,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_SPECULATIVE_BACKGROUND_CREATION));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_BROWSER_ACTIONS,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_BROWSER_ACTIONS));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_STARTUP,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.FROM_STARTUP));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_START_SURFACE,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_START_SURFACE));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_TAB_GROUP_UI,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_TAB_GROUP_UI));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_TAB_SWITCHER_UI,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_TAB_SWITCHER_UI));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_RESTORE_TABS_UI,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_RESTORE_TABS_UI));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_APP_WIDGET,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_APP_WIDGET));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_RECENT_TABS,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_RECENT_TABS));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_READING_LIST,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_READING_LIST));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_OMNIBOX,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.FROM_OMNIBOX));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_SYNC_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_SYNC_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_RECENT_TABS_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_RECENT_TABS_FOREGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_COLLABORATION_BACKGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_BOOKMARK_BAR_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_REPARENTING_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_REPARENTING_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_HISTORY_NAVIGATION_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_HISTORY_NAVIGATION_FOREGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND_IN_GROUP,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_TAB_LIST_INTERFACE));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_LINK_CREATING_NEW_WINDOW,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_TIPS_NOTIFICATIONS,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_TIPS_NOTIFICATIONS));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_TAB_LIST_INTERFACE_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_SESSION_STARTUP_WITH_URLS_PREF,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_SESSION_STARTUP_WITH_URLS_PREF));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_OMNIBOX_BACKGROUND,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_OMNIBOX_BACKGROUND));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_UNDO_CLOSURE,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_UNDO_CLOSURE));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.FROM_AUTO_TOPLEVEL,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(
                        TabLaunchType.FROM_AUTO_TOPLEVEL));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.UNSET,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.UNSET));
        Assert.assertEquals(
                TabLaunchTypeAtCreation.SIZE,
                FlatBufferTabStateSerializer.getLaunchTypeToFlatBuffer(TabLaunchType.SIZE));
    }

    @Test
    public void testUserAgentFromFromBufferConversion() {
        Assert.assertEquals(
                TabUserAgent.DEFAULT,
                FlatBufferTabStateSerializer.getTabUserAgentTypeFromFlatBuffer(
                        UserAgentType.DEFAULT));
        Assert.assertEquals(
                TabUserAgent.DESKTOP,
                FlatBufferTabStateSerializer.getTabUserAgentTypeFromFlatBuffer(
                        UserAgentType.DESKTOP));
        Assert.assertEquals(
                TabUserAgent.MOBILE,
                FlatBufferTabStateSerializer.getTabUserAgentTypeFromFlatBuffer(
                        UserAgentType.MOBILE));
        Assert.assertEquals(
                TabUserAgent.UNSET,
                FlatBufferTabStateSerializer.getTabUserAgentTypeFromFlatBuffer(
                        UserAgentType.UNSET));
        Assert.assertEquals(
                TabUserAgent.SIZE,
                FlatBufferTabStateSerializer.getTabUserAgentTypeFromFlatBuffer(
                        UserAgentType.USER_AGENT_SIZE));
    }

    @Test
    public void testUserAgentFromToBufferConversion() {
        Assert.assertEquals(
                UserAgentType.DEFAULT,
                FlatBufferTabStateSerializer.getUserAgentTypeToFlatBuffer(TabUserAgent.DEFAULT));
        Assert.assertEquals(
                UserAgentType.DESKTOP,
                FlatBufferTabStateSerializer.getUserAgentTypeToFlatBuffer(TabUserAgent.DESKTOP));
        Assert.assertEquals(
                UserAgentType.MOBILE,
                FlatBufferTabStateSerializer.getUserAgentTypeToFlatBuffer(TabUserAgent.MOBILE));
        Assert.assertEquals(
                UserAgentType.UNSET,
                FlatBufferTabStateSerializer.getUserAgentTypeToFlatBuffer(TabUserAgent.UNSET));
        Assert.assertEquals(
                UserAgentType.USER_AGENT_SIZE,
                FlatBufferTabStateSerializer.getUserAgentTypeToFlatBuffer(TabUserAgent.SIZE));
    }

    @Test
    public void testFlatBufferTabStateSerializer_RoundTripDirectByteBuffer() {
        ByteBuffer directBuffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        directBuffer.put(CONTENTS_STATE_BYTES);
        directBuffer.rewind();
        WebContentsState contentsState =
                new WebContentsState(directBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        TabState state = createTabState(contentsState, TAB_GROUP_ID);

        FlatBufferTabStateSerializer serializer =
                new FlatBufferTabStateSerializer(/* isEncrypted= */ false);
        ByteBuffer serialized = serializer.serialize(state);
        Assert.assertNotNull(serialized);

        TabState deserialized = serializer.deserialize(serialized);
        Assert.assertNotNull(deserialized);
        validateTestTabState(deserialized, TAB_GROUP_ID, contentsState);
    }

    @Test
    public void testSaveAndRestoreFlatBufferTabState() throws IOException {
        Token tabGroupId = new Token(TAB_GROUP_ID_TOKEN_HIGH, TAB_GROUP_ID_TOKEN_LOW);
        File file = temporaryFolder.newFile(TabStateFileManager.FLATBUFFER_PREFIX + "tab_1");
        ByteBuffer directBuffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        directBuffer.put(CONTENTS_STATE_BYTES);
        directBuffer.rewind();
        WebContentsState contentsState =
                new WebContentsState(directBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        TabState state = createTabState(contentsState, tabGroupId);

        TabStateFileManager.saveStateInternal(
                file, state, /* encrypted= */ false, mSessionStateCryptor);

        TabState restoredState =
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ false, mSessionStateCryptor);
        Assert.assertNotNull(restoredState);
        validateTestTabState(restoredState, tabGroupId, contentsState);
    }

    @Test
    public void testSaveAndRestoreFlatBufferTabState_Encrypted() throws IOException {
        Token tabGroupId = new Token(TAB_GROUP_ID_TOKEN_HIGH, TAB_GROUP_ID_TOKEN_LOW);
        File file = temporaryFolder.newFile(TabStateFileManager.FLATBUFFER_PREFIX + "tab_2");
        ByteBuffer directBuffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        directBuffer.put(CONTENTS_STATE_BYTES);
        directBuffer.rewind();
        WebContentsState contentsState =
                new WebContentsState(directBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        TabState state = createTabState(contentsState, tabGroupId);

        TabStateFileManager.saveStateInternal(
                file, state, /* encrypted= */ true, mSessionStateCryptor);

        TabState restoredState =
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ true, mSessionStateCryptor);
        Assert.assertNotNull(restoredState);
        validateTestTabState(restoredState, tabGroupId, contentsState);
    }

    @Test
    public void testSaveAndRestoreFlatBufferTabState_EncryptedTamperedAndWrongKey()
            throws IOException {
        File file = temporaryFolder.newFile(TabStateFileManager.FLATBUFFER_PREFIX + "tab_tamper");
        TabState state = createTabStateWithDefaultContents();
        TabStateFileManager.saveStateInternal(
                file, state, /* encrypted= */ true, mSessionStateCryptor);

        assertWrongKeyAndTamperedFailClosed(file);
    }

    @Test
    public void testSaveAndRestoreLegacyTabState_EncryptedTamperedAndWrongKey() throws IOException {
        File file = temporaryFolder.newFile("cryptonito_legacy_tamper");
        TabState state = createTabStateWithDefaultContents();
        TabStateFileManager.saveStateInternal(
                file, state, /* encrypted= */ true, mSessionStateCryptor);

        TabState restored =
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ true, mSessionStateCryptor);
        assertNotNull(restored);
        assertTrue(restored.isIncognito);
        validateTestTabState(restored, null);

        assertWrongKeyAndTamperedFailClosed(file);

        // Empty legacy encrypted file must record IO_EXCEPTION and return null.
        File emptyLegacyFile = temporaryFolder.newFile("cryptonito_legacy_empty");
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.RestoreTabStateException",
                                RestoreTabStateException.IO_EXCEPTION)
                        .build();
        assertNull(
                TabStateFileManager.restoreTabStateInternal(
                        emptyLegacyFile, /* isEncrypted= */ true, mSessionStateCryptor));
        histograms.assertExpected();
    }

    private void assertWrongKeyAndTamperedFailClosed(File file) throws IOException {
        // Wrong key (distinct initialized GCM key) must fail closed.
        SessionStateCryptor otherSessionStateCryptor = new SessionStateCryptor();
        otherSessionStateCryptor.ensureGcmKey();
        assertNull(
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ true, otherSessionStateCryptor));

        // Flipping a mid-payload byte must fail GCM authentication.
        byte[] encrypted = Files.readAllBytes(file.toPath());
        encrypted[encrypted.length / 2] ^= 0x01;
        Files.write(file.toPath(), encrypted);
        assertNull(
                TabStateFileManager.restoreTabStateInternal(
                        file, /* isEncrypted= */ true, mSessionStateCryptor));
    }

    @Test
    public void testNullStateDirectoryDeleteFlatBuffer() {
        try {
            TabStateFileManager.deleteFlatBufferFiles(null);
        } catch (NullPointerException e) {
            throw new AssertionError(
                    "deleteFlatBufferFiles should not throw NullPointerException", e);
        }
    }

    @Test
    public void testNullListFilesDeleteFlatBuffer() {
        try {
            File stateDirectory = Mockito.mock(File.class);
            Mockito.doReturn(null).when(stateDirectory).listFiles();
            TabStateFileManager.deleteFlatBufferFiles(stateDirectory);
        } catch (NullPointerException e) {
            throw new AssertionError(
                    "deleteFlatBufferFiles should not throw NullPointerException", e);
        }
    }

    private TabState createTabStateWithMappedByteBuffer(File file, @Nullable Token tabGroupId)
            throws IOException {
        FileInputStream fileInputStream = null;
        try {
            fileInputStream = new FileInputStream(file);
            return createTabState(
                    new WebContentsState(
                            fileInputStream
                                    .getChannel()
                                    .map(
                                            FileChannel.MapMode.READ_ONLY,
                                            fileInputStream.getChannel().position(),
                                            file.length()),
                            VERSION),
                    tabGroupId);
        } finally {
            StreamUtil.closeQuietly(fileInputStream);
        }
    }

    private static TabState createTabStateWithDefaultContents() {
        ByteBuffer buffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        buffer.put(CONTENTS_STATE_BYTES);
        buffer.rewind();
        WebContentsState contentsState =
                new WebContentsState(buffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        return createTabState(contentsState, null);
    }

    private static TabState serializeAndDeserialize(TabState state) {
        FlatBufferTabStateSerializer serializer = new FlatBufferTabStateSerializer(false);
        ByteBuffer serialized = serializer.serialize(state);
        TabState deserialized = serializer.deserialize(serialized);
        Assert.assertNotNull(deserialized);
        return deserialized;
    }

    private static TabState createTabState(
            WebContentsState contentsState, @Nullable Token tabGroupId) {
        TabState state = new TabState();
        state.contentsState = contentsState;
        state.timestampMillis = TIMESTAMP;
        state.parentId = PARENT_ID;
        state.themeColor = THEME_COLOR;
        state.openerAppId = OPENER_APP_ID;
        state.tabLaunchTypeAtCreation = LAUNCH_TYPE_AT_CREATION;
        state.rootId = ROOT_ID;
        state.userAgent = USER_AGENT;
        state.lastNavigationCommittedTimestampMillis = TIMESTAMP;
        state.tabGroupId = tabGroupId;
        state.tabHasSensitiveContent = CONTENT_IS_SENSITIVE;
        state.isPinned = IS_PINNED;
        state.url = URL;
        return state;
    }

    private void validateTestTabState(TabState state, @Nullable Token tabGroupId) {
        ByteBuffer byteBuffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        byteBuffer.put(CONTENTS_STATE_BYTES);
        validateTestTabState(state, tabGroupId, new WebContentsState(byteBuffer, VERSION));
    }

    private static void validateTestTabState(
            TabState state, @Nullable Token tabGroupId, WebContentsState contentsState) {
        assertEquals(TIMESTAMP, state.timestampMillis);
        assertEquals(PARENT_ID, state.parentId);
        assertEquals(OPENER_APP_ID, state.openerAppId);
        assertEquals(VERSION, state.contentsState.version());
        assertEquals(THEME_COLOR, state.themeColor);
        assertEquals(LAUNCH_TYPE_AT_CREATION, state.tabLaunchTypeAtCreation);
        assertEquals(ROOT_ID, state.rootId);
        assertEquals(USER_AGENT, state.userAgent);
        assertEquals(TIMESTAMP, state.lastNavigationCommittedTimestampMillis);
        assertEquals(CONTENT_IS_SENSITIVE, state.tabHasSensitiveContent);
        assertEquals(IS_PINNED, state.isPinned);
        assertEquals(URL, state.url);
        if (tabGroupId == null) {
            assertNull(state.tabGroupId);
        } else {
            assertEquals(tabGroupId, state.tabGroupId);
        }
        ByteBufferTestUtils.verifyByteBuffer(state.contentsState.buffer(), contentsState.buffer());
    }

    private File createTestTabStateFile() throws IOException {
        File file = temporaryFolder.newFile("tabStateByteBufferTestFile");
        FileOutputStream fileOutputStream = null;
        DataOutputStream dataOutputStream = null;
        try {
            fileOutputStream = new FileOutputStream(file);
            dataOutputStream = new DataOutputStream(fileOutputStream);
            dataOutputStream.write(CONTENTS_STATE_BYTES);
        } finally {
            StreamUtil.closeQuietly(fileOutputStream);
            StreamUtil.closeQuietly(dataOutputStream);
        }
        return file;
    }

    @Test
    public void testFlatBufferFormatIncognito_RestoreTabState() {
        saveFlatBufferTabState(/* tabId= */ 4, /* isIncognito= */ true);
        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, TriState.NOT_SET);
        assertNotNull(restored);
        assertTrue(restored.isIncognito);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FastPathRegularFlatBuffer() {
        verifyFastPathFlatBufferRestore(/* isIncognito= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FastPathIncognitoFlatBuffer() {
        verifyFastPathFlatBufferRestore(/* isIncognito= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FastPathMissFallbackToLegacy() throws IOException {
        File file = createTestTabStateFile();
        TabState state = createTabStateWithMappedByteBuffer(file, TAB_GROUP_ID);

        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        temporaryFolder.getRoot(),
                        /* tabId= */ 4,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ false),
                state,
                /* encrypted= */ false,
                mSessionStateCryptor);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.TabState.RestoreMethod",
                                TabStateRestoreMethod.LEGACY_HAND_WRITTEN)
                        .expectNoRecords("Tabs.TabState.MigrationStatus")
                        .build();

        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, TriState.FALSE);
        assertNotNull(restored);
        assertFalse(restored.isIncognito);
        assertTrue(restored.shouldMigrate);
        validateTestTabState(restored, TAB_GROUP_ID);
        histograms.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FastPathEmptyFlatBufferFallbackToLegacy() throws IOException {
        File file = createTestTabStateFile();
        TabState state = createTabStateWithMappedByteBuffer(file, TAB_GROUP_ID);
        state.isIncognito = true;

        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        temporaryFolder.getRoot(),
                        /* tabId= */ 4,
                        /* encrypted= */ true,
                        /* isFlatbuffer= */ false),
                state,
                /* encrypted= */ true,
                mSessionStateCryptor);
        File emptyFlatBufferFile =
                TabStateFileManager.getTabStateFile(
                        temporaryFolder.getRoot(),
                        /* tabId= */ 4,
                        /* encrypted= */ true,
                        /* isFlatbuffer= */ true);
        assertTrue(emptyFlatBufferFile.createNewFile());

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.RestoreTabStateException",
                                RestoreTabStateException.IO_EXCEPTION)
                        .expectIntRecord(
                                "Tabs.TabState.RestoreMethod",
                                TabStateRestoreMethod.LEGACY_HAND_WRITTEN)
                        .expectNoRecords("Tabs.TabState.MigrationStatus")
                        .build();

        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, TriState.TRUE);
        assertNotNull(restored);
        assertTrue(restored.isIncognito);
        assertTrue(restored.shouldMigrate);
        validateTestTabState(restored, TAB_GROUP_ID);
        histograms.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FastPathMissOnIncognitoMismatchFallback() {
        WebContentsState contentsState =
                saveFlatBufferTabState(/* tabId= */ 4, /* isIncognito= */ true);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.TabState.RestoreMethod", TabStateRestoreMethod.FLATBUFFER)
                        .expectNoRecords("Tabs.TabState.MigrationStatus")
                        .build();

        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, TriState.FALSE);
        assertNotNull(restored);
        assertTrue(restored.isIncognito);
        validateTestTabState(restored, TAB_GROUP_ID, contentsState);
        histograms.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_TriStateNotSetUsesFourFileCheck() {
        verifyFourFileFlatBufferRestore(TriState.NOT_SET);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTabState_FeatureDisabledUsesFourFileCheck() {
        verifyFourFileFlatBufferRestore(TriState.FALSE);
    }

    private WebContentsState saveFlatBufferTabState(int tabId, boolean isIncognito) {
        ByteBuffer directBuffer = ByteBuffer.allocateDirect(CONTENTS_STATE_BYTES.length);
        directBuffer.put(CONTENTS_STATE_BYTES);
        directBuffer.rewind();
        WebContentsState contentsState =
                new WebContentsState(directBuffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        TabState state = createTabState(contentsState, TAB_GROUP_ID);
        state.isIncognito = isIncognito;

        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        temporaryFolder.getRoot(),
                        tabId,
                        /* encrypted= */ isIncognito,
                        /* isFlatbuffer= */ true),
                state,
                /* encrypted= */ isIncognito,
                mSessionStateCryptor);
        return contentsState;
    }

    private void verifyFastPathFlatBufferRestore(boolean isIncognito) {
        WebContentsState contentsState = saveFlatBufferTabState(/* tabId= */ 4, isIncognito);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.TabState.RestoreMethod", TabStateRestoreMethod.FLATBUFFER)
                        .expectAnyRecord("Tabs.TabState.LoadTime")
                        .expectNoRecords("Tabs.TabState.MigrationStatus")
                        .build();

        @TriState int isIncognitoArg = isIncognito ? TriState.TRUE : TriState.FALSE;
        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, isIncognitoArg);
        assertNotNull(restored);
        assertEquals(isIncognito, restored.isIncognito);
        assertNull(restored.legacyFileToDelete);
        validateTestTabState(restored, TAB_GROUP_ID, contentsState);
        histograms.assertExpected();
    }

    private void verifyFourFileFlatBufferRestore(@TriState int isIncognitoArg) {
        WebContentsState contentsState =
                saveFlatBufferTabState(/* tabId= */ 4, /* isIncognito= */ false);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tabs.TabState.RestoreMethod", TabStateRestoreMethod.FLATBUFFER)
                        .expectIntRecord(
                                "Tabs.TabState.MigrationStatus", TabStateMigrationStatus.FLATBUFFER)
                        .build();

        TabState restored =
                TabStateFileManager.restoreTabState(
                        temporaryFolder.getRoot(), 4, mSessionStateCryptor, isIncognitoArg);
        assertNotNull(restored);
        assertFalse(restored.isIncognito);
        validateTestTabState(restored, TAB_GROUP_ID, contentsState);
        histograms.assertExpected();
    }
}
