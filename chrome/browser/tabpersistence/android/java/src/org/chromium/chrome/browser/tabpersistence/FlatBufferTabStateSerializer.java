// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabpersistence;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import com.google.flatbuffers.FlatBufferBuilder;

import org.chromium.base.Log;
import org.chromium.base.Token;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabUserAgent;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.flatbuffer.ExtraDataEntry;
import org.chromium.chrome.browser.tab.flatbuffer.TabGroupIdToken;
import org.chromium.chrome.browser.tab.flatbuffer.TabLaunchTypeAtCreation;
import org.chromium.chrome.browser.tab.flatbuffer.TabStateFlatBufferV1;
import org.chromium.chrome.browser.tab.flatbuffer.UserAgentType;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.nio.ByteBuffer;
import java.util.HashMap;
import java.util.Map;

/** {@link TabStateSerializer} backed by a FlatBuffer */
@NullMarked
public class FlatBufferTabStateSerializer implements TabStateSerializer {
    private static final String TAG = "FBTSS";
    private static final String NULL_STR = " ";
    private static final long NO_TAB_GROUP_ID = 0L;

    private final boolean mIsEncrypted;

    public FlatBufferTabStateSerializer(boolean isEncrypted) {
        mIsEncrypted = isEncrypted;
    }

    @IntDef({
        TabStateFlatBufferDeserializeResult.SUCCESS,
        TabStateFlatBufferDeserializeResult.FAILURE_UNKNOWN_REASON,
        TabStateFlatBufferDeserializeResult.FAILURE_INDEX_OUT_OF_BOUNDS_EXCEPTION,
        TabStateFlatBufferDeserializeResult.NUM_ENTRIES,
    })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    public @interface TabStateFlatBufferDeserializeResult {
        /** FlatBuffer was successfully deserialized to TabState. */
        int SUCCESS = 0;

        /** FlatBuffer deserialization failed because of an unknown reason. */
        int FAILURE_UNKNOWN_REASON = 1;

        /** FlatBuffer deserialization failed because of an index out of bounds exception. */
        int FAILURE_INDEX_OUT_OF_BOUNDS_EXCEPTION = 2;

        /** FlatBuffer deserialization failed because of an illegal argument exception. */
        int FAILURE_ILLEGAL_ARGUMENT_EXCEPTION = 3;

        int NUM_ENTRIES = 4;
    }

    @Override
    public ByteBuffer serialize(TabState state) {
        FlatBufferBuilder fbb = new FlatBufferBuilder();
        ByteBuffer contentsStateBuffer =
                state.contentsState == null
                        ? ByteBuffer.allocate(0).asReadOnlyBuffer()
                        : state.contentsState.buffer().asReadOnlyBuffer();
        contentsStateBuffer.rewind();
        int webContentsState =
                TabStateFlatBufferV1.createWebContentsStateBytesVector(fbb, contentsStateBuffer);
        int openerAppId =
                fbb.createString(state.openerAppId == null ? NULL_STR : state.openerAppId);
        int url = fbb.createString(state.url == null ? NULL_STR : state.url.getSpec());
        int extraData = 0;
        if (state.extraData != null && !state.extraData.isEmpty()) {
            int[] entryOffsets = new int[state.extraData.size()];
            int i = 0;
            for (Map.Entry<String, String> entry : state.extraData.entrySet()) {
                int keyOffset = fbb.createString(entry.getKey());
                int valueOffset = fbb.createString(entry.getValue());
                entryOffsets[i++] =
                        ExtraDataEntry.createExtraDataEntry(fbb, keyOffset, valueOffset);
            }
            extraData = TabStateFlatBufferV1.createExtraDataVector(fbb, entryOffsets);
        }
        TabStateFlatBufferV1.startTabStateFlatBufferV1(fbb);
        TabStateFlatBufferV1.addParentId(fbb, state.parentId);
        TabStateFlatBufferV1.addRootId(fbb, state.rootId);
        TabStateFlatBufferV1.addTimestampMillis(fbb, state.timestampMillis);
        TabStateFlatBufferV1.addWebContentsStateBytes(fbb, webContentsState);
        TabStateFlatBufferV1.addOpenerAppId(fbb, openerAppId);
        TabStateFlatBufferV1.addThemeColor(fbb, state.themeColor);
        TabStateFlatBufferV1.addLaunchTypeAtCreation(
                fbb, getLaunchTypeToFlatBuffer(state.tabLaunchTypeAtCreation));
        TabStateFlatBufferV1.addUserAgent(fbb, getUserAgentTypeToFlatBuffer(state.userAgent));
        TabStateFlatBufferV1.addLastNavigationCommittedTimestampMillis(
                fbb, state.lastNavigationCommittedTimestampMillis);
        long tokenHigh = NO_TAB_GROUP_ID;
        long tokenLow = NO_TAB_GROUP_ID;
        if (state.tabGroupId != null) {
            tokenHigh = state.tabGroupId.getToken().getHigh();
            tokenLow = state.tabGroupId.getToken().getLow();
        }
        TabStateFlatBufferV1.addTabGroupId(
                fbb, TabGroupIdToken.createTabGroupIdToken(fbb, tokenHigh, tokenLow));
        TabStateFlatBufferV1.addTabHasSensitiveContent(fbb, state.tabHasSensitiveContent);
        TabStateFlatBufferV1.addIsPinned(fbb, state.isPinned);

        TabStateFlatBufferV1.addUrl(fbb, url);
        if (extraData != 0) {
            TabStateFlatBufferV1.addExtraData(fbb, extraData);
        }
        int r = TabStateFlatBufferV1.endTabStateFlatBufferV1(fbb);
        fbb.finish(r);
        return fbb.dataBuffer();
    }

    @Override
    public @Nullable TabState deserialize(ByteBuffer bytes) {
        try {
            TabStateFlatBufferV1 tabStateFlatBuffer =
                    TabStateFlatBufferV1.getRootAsTabStateFlatBufferV1(bytes);

            TabState state = new TabState();
            state.isIncognito = mIsEncrypted;
            state.parentId = tabStateFlatBuffer.parentId();
            state.rootId = tabStateFlatBuffer.rootId();
            String openerAppId = tabStateFlatBuffer.openerAppId();
            state.openerAppId = NULL_STR.equals(openerAppId) ? null : openerAppId;
            state.timestampMillis = tabStateFlatBuffer.timestampMillis();
            state.lastNavigationCommittedTimestampMillis =
                    tabStateFlatBuffer.lastNavigationCommittedTimestampMillis();

            TabGroupId tabGroupId = null;
            var flatBufferTabGroupId = tabStateFlatBuffer.tabGroupId();
            if (flatBufferTabGroupId != null
                    && (flatBufferTabGroupId.high() != 0 || flatBufferTabGroupId.low() != 0)) {
                tabGroupId =
                        TabGroupId.fromRawToken(
                                new Token(flatBufferTabGroupId.high(), flatBufferTabGroupId.low()));
            }
            state.tabGroupId = tabGroupId;
            state.userAgent = getTabUserAgentTypeFromFlatBuffer(tabStateFlatBuffer.userAgent());
            state.tabLaunchTypeAtCreation =
                    getLaunchTypeFromFlatBuffer(tabStateFlatBuffer.launchTypeAtCreation());
            state.themeColor = tabStateFlatBuffer.themeColor();
            state.tabHasSensitiveContent = tabStateFlatBuffer.tabHasSensitiveContent();
            state.isPinned = tabStateFlatBuffer.isPinned();

            String url = tabStateFlatBuffer.url();
            state.url = NULL_STR.equals(url) ? null : new GURL(url);
            if (state.url != null && !state.url.isValid()) state.url = null;

            int extraDataLength = tabStateFlatBuffer.extraDataLength();
            if (extraDataLength > 0) {
                Map<String, String> map = new HashMap<>(extraDataLength);
                ExtraDataEntry entry = new ExtraDataEntry();
                for (int i = 0; i < extraDataLength; i++) {
                    tabStateFlatBuffer.extraData(entry, i);
                    String key = entry.key();
                    String value = entry.value();
                    if (key != null && value != null) {
                        map.put(key, value);
                    }
                }
                if (!map.isEmpty()) {
                    state.extraData = map;
                }
            }

            @Nullable ByteBuffer rawBuffer = tabStateFlatBuffer.webContentsStateBytesAsByteBuffer();
            ByteBuffer webContentsStateBuffer =
                    rawBuffer == null ? ByteBuffer.allocateDirect(0) : rawBuffer.slice();
            if (mIsEncrypted || !webContentsStateBuffer.isDirect()) {
                ByteBuffer buffer = ByteBuffer.allocateDirect(webContentsStateBuffer.remaining());
                buffer.put(webContentsStateBuffer);
                buffer.rewind();
                webContentsStateBuffer = buffer;
            }
            state.contentsState =
                    new WebContentsState(
                            webContentsStateBuffer,
                            WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
            return state;
        } catch (IndexOutOfBoundsException e) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Tabs.TabState.FlatBufferDeserializeResult",
                    TabStateFlatBufferDeserializeResult.FAILURE_INDEX_OUT_OF_BOUNDS_EXCEPTION,
                    TabStateFlatBufferDeserializeResult.NUM_ENTRIES);
        } catch (IllegalArgumentException e) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Tabs.TabState.FlatBufferDeserializeResult",
                    TabStateFlatBufferDeserializeResult.FAILURE_ILLEGAL_ARGUMENT_EXCEPTION,
                    TabStateFlatBufferDeserializeResult.NUM_ENTRIES);
        } catch (Exception e) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Tabs.TabState.FlatBufferDeserializeResult",
                    TabStateFlatBufferDeserializeResult.FAILURE_UNKNOWN_REASON,
                    TabStateFlatBufferDeserializeResult.NUM_ENTRIES);
            Log.e(TAG, "Error deserializing tabState FlatBuffer", e);
            assert false : e.getMessage();
        }
        return null;
    }

    @VisibleForTesting
    public static @TabLaunchType int getLaunchTypeFromFlatBuffer(int flatBufferLaunchType) {
        switch (flatBufferLaunchType) {
            case TabLaunchTypeAtCreation.FROM_LINK:
                return TabLaunchType.FROM_LINK;
            case TabLaunchTypeAtCreation.FROM_EXTERNAL_APP:
                return TabLaunchType.FROM_EXTERNAL_APP;
            case TabLaunchTypeAtCreation.FROM_CHROME_UI:
                return TabLaunchType.FROM_CHROME_UI;
            case TabLaunchTypeAtCreation.FROM_RESTORE:
                return TabLaunchType.FROM_RESTORE;
            case TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND:
                return TabLaunchType.FROM_LONGPRESS_FOREGROUND;
            case TabLaunchTypeAtCreation.FROM_LONGPRESS_INCOGNITO:
                return TabLaunchType.FROM_LONGPRESS_INCOGNITO;
            case TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND:
                return TabLaunchType.FROM_LONGPRESS_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_REPARENTING:
                return TabLaunchType.FROM_REPARENTING;
            case TabLaunchTypeAtCreation.FROM_REPARENTING_BACKGROUND:
                return TabLaunchType.FROM_REPARENTING_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_LAUNCHER_SHORTCUT:
                return TabLaunchType.FROM_LAUNCHER_SHORTCUT;
            case TabLaunchTypeAtCreation.FROM_SPECULATIVE_BACKGROUND_CREATION:
                return TabLaunchType.FROM_SPECULATIVE_BACKGROUND_CREATION;
            case TabLaunchTypeAtCreation.FROM_BROWSER_ACTIONS:
                return TabLaunchType.FROM_BROWSER_ACTIONS;
            case TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB:
                return TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB;
            case TabLaunchTypeAtCreation.FROM_STARTUP:
                return TabLaunchType.FROM_STARTUP;
            case TabLaunchTypeAtCreation.FROM_START_SURFACE:
                return TabLaunchType.FROM_START_SURFACE;
            case TabLaunchTypeAtCreation.FROM_TAB_GROUP_UI:
                return TabLaunchType.FROM_TAB_GROUP_UI;
            case TabLaunchTypeAtCreation.FROM_TAB_SWITCHER_UI:
                return TabLaunchType.FROM_TAB_SWITCHER_UI;
            case TabLaunchTypeAtCreation.FROM_RESTORE_TABS_UI:
                return TabLaunchType.FROM_RESTORE_TABS_UI;
            case TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND_IN_GROUP:
                return TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP;
            case TabLaunchTypeAtCreation.FROM_APP_WIDGET:
                return TabLaunchType.FROM_APP_WIDGET;
            case TabLaunchTypeAtCreation.FROM_RECENT_TABS:
                return TabLaunchType.FROM_RECENT_TABS;
            case TabLaunchTypeAtCreation.FROM_READING_LIST:
                return TabLaunchType.FROM_READING_LIST;
            case TabLaunchTypeAtCreation.FROM_OMNIBOX:
                return TabLaunchType.FROM_OMNIBOX;
            case TabLaunchTypeAtCreation.FROM_OMNIBOX_BACKGROUND:
                return TabLaunchType.FROM_OMNIBOX_BACKGROUND;
            case TabLaunchTypeAtCreation.UNSET:
                return TabLaunchType.UNSET;
            case TabLaunchTypeAtCreation.FROM_SYNC_BACKGROUND:
                return TabLaunchType.FROM_SYNC_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_RECENT_TABS_FOREGROUND:
                return TabLaunchType.FROM_RECENT_TABS_FOREGROUND;
            case TabLaunchTypeAtCreation.FROM_COLLABORATION_BACKGROUND_IN_GROUP:
                return TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP;
            case TabLaunchTypeAtCreation.FROM_BOOKMARK_BAR_BACKGROUND:
                return TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_BACKGROUND:
                return TabLaunchType.FROM_HISTORY_NAVIGATION_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND:
                return TabLaunchType.FROM_HISTORY_NAVIGATION_FOREGROUND;
            case TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND_IN_GROUP:
                return TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP;
            case TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE:
                return TabLaunchType.FROM_TAB_LIST_INTERFACE;
            case TabLaunchTypeAtCreation.FROM_LINK_CREATING_NEW_WINDOW:
                return TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW;
            case TabLaunchTypeAtCreation.FROM_TIPS_NOTIFICATIONS:
                return TabLaunchType.FROM_TIPS_NOTIFICATIONS;
            case TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE_BACKGROUND:
                return TabLaunchType.FROM_TAB_LIST_INTERFACE_BACKGROUND;
            case TabLaunchTypeAtCreation.FROM_SESSION_STARTUP_WITH_URLS_PREF:
                return TabLaunchType.FROM_SESSION_STARTUP_WITH_URLS_PREF;
            case TabLaunchTypeAtCreation.FROM_UNDO_CLOSURE:
                return TabLaunchType.FROM_UNDO_CLOSURE;
            case TabLaunchTypeAtCreation.FROM_AUTO_TOPLEVEL:
                return TabLaunchType.FROM_AUTO_TOPLEVEL;
            case TabLaunchTypeAtCreation.SIZE:
                return TabLaunchType.SIZE;
            case TabLaunchTypeAtCreation.UNKNOWN:
                return TabLaunchType.UNSET;
            default:
                assert false
                        : "Unexpected deserialization of LaunchAtCreationType: "
                                + flatBufferLaunchType;
                // shouldn't happen
                return TabLaunchType.UNSET;
        }
    }

    @VisibleForTesting
    public static int getLaunchTypeToFlatBuffer(@TabLaunchType int tabLaunchType) {
        switch (tabLaunchType) {
            case TabLaunchType.FROM_LINK:
                return TabLaunchTypeAtCreation.FROM_LINK;
            case TabLaunchType.FROM_EXTERNAL_APP:
                return TabLaunchTypeAtCreation.FROM_EXTERNAL_APP;
            case TabLaunchType.FROM_CHROME_UI:
                return TabLaunchTypeAtCreation.FROM_CHROME_UI;
            case TabLaunchType.FROM_RESTORE:
                return TabLaunchTypeAtCreation.FROM_RESTORE;
            case TabLaunchType.FROM_LONGPRESS_FOREGROUND:
                return TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND;
            case TabLaunchType.FROM_LONGPRESS_INCOGNITO:
                return TabLaunchTypeAtCreation.FROM_LONGPRESS_INCOGNITO;
            case TabLaunchType.FROM_LONGPRESS_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND;
            case TabLaunchType.FROM_REPARENTING:
                return TabLaunchTypeAtCreation.FROM_REPARENTING;
            case TabLaunchType.FROM_LAUNCHER_SHORTCUT:
                return TabLaunchTypeAtCreation.FROM_LAUNCHER_SHORTCUT;
            case TabLaunchType.FROM_SPECULATIVE_BACKGROUND_CREATION:
                return TabLaunchTypeAtCreation.FROM_SPECULATIVE_BACKGROUND_CREATION;
            case TabLaunchType.FROM_BROWSER_ACTIONS:
                return TabLaunchTypeAtCreation.FROM_BROWSER_ACTIONS;
            case TabLaunchType.FROM_LAUNCH_NEW_INCOGNITO_TAB:
                return TabLaunchTypeAtCreation.FROM_LAUNCH_NEW_INCOGNITO_TAB;
            case TabLaunchType.FROM_STARTUP:
                return TabLaunchTypeAtCreation.FROM_STARTUP;
            case TabLaunchType.FROM_START_SURFACE:
                return TabLaunchTypeAtCreation.FROM_START_SURFACE;
            case TabLaunchType.FROM_TAB_GROUP_UI:
                return TabLaunchTypeAtCreation.FROM_TAB_GROUP_UI;
            case TabLaunchType.FROM_TAB_SWITCHER_UI:
                return TabLaunchTypeAtCreation.FROM_TAB_SWITCHER_UI;
            case TabLaunchType.FROM_RESTORE_TABS_UI:
                return TabLaunchTypeAtCreation.FROM_RESTORE_TABS_UI;
            case TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP:
                return TabLaunchTypeAtCreation.FROM_LONGPRESS_BACKGROUND_IN_GROUP;
            case TabLaunchType.FROM_APP_WIDGET:
                return TabLaunchTypeAtCreation.FROM_APP_WIDGET;
            case TabLaunchType.FROM_RECENT_TABS:
                return TabLaunchTypeAtCreation.FROM_RECENT_TABS;
            case TabLaunchType.FROM_READING_LIST:
                return TabLaunchTypeAtCreation.FROM_READING_LIST;
            case TabLaunchType.FROM_OMNIBOX:
                return TabLaunchTypeAtCreation.FROM_OMNIBOX;
            case TabLaunchType.FROM_OMNIBOX_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_OMNIBOX_BACKGROUND;
            case TabLaunchType.UNSET:
                return TabLaunchTypeAtCreation.UNSET;
            case TabLaunchType.FROM_SYNC_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_SYNC_BACKGROUND;
            case TabLaunchType.FROM_RECENT_TABS_FOREGROUND:
                return TabLaunchTypeAtCreation.FROM_RECENT_TABS_FOREGROUND;
            case TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP:
                return TabLaunchTypeAtCreation.FROM_COLLABORATION_BACKGROUND_IN_GROUP;
            case TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_BOOKMARK_BAR_BACKGROUND;
            case TabLaunchType.FROM_REPARENTING_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_REPARENTING_BACKGROUND;
            case TabLaunchType.FROM_HISTORY_NAVIGATION_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_BACKGROUND;
            case TabLaunchType.FROM_HISTORY_NAVIGATION_FOREGROUND:
                return TabLaunchTypeAtCreation.FROM_HISTORY_NAVIGATION_FOREGROUND;
            case TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP:
                return TabLaunchTypeAtCreation.FROM_LONGPRESS_FOREGROUND_IN_GROUP;
            case TabLaunchType.FROM_TAB_LIST_INTERFACE:
                return TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE;
            case TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW:
                return TabLaunchTypeAtCreation.FROM_LINK_CREATING_NEW_WINDOW;
            case TabLaunchType.FROM_TIPS_NOTIFICATIONS:
                return TabLaunchTypeAtCreation.FROM_TIPS_NOTIFICATIONS;
            case TabLaunchType.FROM_TAB_LIST_INTERFACE_BACKGROUND:
                return TabLaunchTypeAtCreation.FROM_TAB_LIST_INTERFACE_BACKGROUND;
            case TabLaunchType.FROM_SESSION_STARTUP_WITH_URLS_PREF:
                return TabLaunchTypeAtCreation.FROM_SESSION_STARTUP_WITH_URLS_PREF;
            case TabLaunchType.FROM_UNDO_CLOSURE:
                return TabLaunchTypeAtCreation.FROM_UNDO_CLOSURE;
            case TabLaunchType.FROM_AUTO_TOPLEVEL:
                return TabLaunchTypeAtCreation.FROM_AUTO_TOPLEVEL;
            case TabLaunchType.SIZE:
                return TabLaunchTypeAtCreation.SIZE;
            default:
                assert false : "Unexpected serialization of LaunchAtCreationType: " + tabLaunchType;
                // shouldn't happen
                return TabLaunchTypeAtCreation.UNSET;
        }
    }

    @VisibleForTesting
    public static @TabUserAgent int getTabUserAgentTypeFromFlatBuffer(int flatbufferUserAgentType) {
        switch (flatbufferUserAgentType) {
            case UserAgentType.DEFAULT:
                return TabUserAgent.DEFAULT;
            case UserAgentType.MOBILE:
                return TabUserAgent.MOBILE;
            case UserAgentType.DESKTOP:
                return TabUserAgent.DESKTOP;
            case UserAgentType.UNSET:
                return TabUserAgent.UNSET;
            case UserAgentType.USER_AGENT_SIZE:
                return TabUserAgent.SIZE;
            default:
                assert false
                        : "Unexpected deserialization of UserAgentType: " + flatbufferUserAgentType;
                // shouldn't happen
                return TabUserAgent.DEFAULT;
        }
    }

    @VisibleForTesting
    public static int getUserAgentTypeToFlatBuffer(@TabUserAgent int userAgent) {
        switch (userAgent) {
            case TabUserAgent.DEFAULT:
                return UserAgentType.DEFAULT;
            case TabUserAgent.MOBILE:
                return UserAgentType.MOBILE;
            case TabUserAgent.DESKTOP:
                return UserAgentType.DESKTOP;
            case TabUserAgent.UNSET:
                return UserAgentType.UNSET;
            case TabUserAgent.SIZE:
                return UserAgentType.USER_AGENT_SIZE;
            default:
                assert false : "Unexpected serialization of UserAgentType: " + userAgent;
                // shouldn't happen
                return UserAgentType.USER_AGENT_UNKNOWN;
        }
    }
}
