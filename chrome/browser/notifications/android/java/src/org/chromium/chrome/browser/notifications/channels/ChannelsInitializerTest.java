// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications.channels;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.containsInAnyOrder;
import static org.hamcrest.Matchers.empty;
import static org.hamcrest.Matchers.hasSize;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.not;
import static org.hamcrest.Matchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;
import android.app.NotificationManager;
import android.content.Context;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.notifications.NotificationSettingsBridge;
import org.chromium.chrome.browser.notifications.R;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.channels.ChannelsInitializer;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

/** Robolectric tests for ChannelsInitializer, using ChromeChannelDefinitions. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChannelsInitializerTest {

    private ChannelsInitializer mChannelsInitializer;
    private BaseNotificationManagerProxy mNotificationManagerProxy;
    private Context mContext;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mNotificationManagerProxy = BaseNotificationManagerProxyFactory.create();

        mChannelsInitializer =
                new ChannelsInitializer(
                        mNotificationManagerProxy,
                        ChromeChannelDefinitions.getInstance(),
                        mContext.getResources());

        // Delete any channels and channel groups that may already have been initialized. Cleaning
        // up here rather than in tearDown in case tests running before these ones caused channels
        // to be created.
        mNotificationManagerProxy.getNotificationChannels(
                (channels) -> {
                    for (NotificationChannel channel : channels) {
                        if (!channel.getId().equals(NotificationChannel.DEFAULT_CHANNEL_ID)) {
                            mNotificationManagerProxy.deleteNotificationChannel(channel.getId());
                        }
                    }
                });

        mNotificationManagerProxy.getNotificationChannelGroups(
                (channelGroups) -> {
                    for (NotificationChannelGroup group : channelGroups) {
                        mNotificationManagerProxy.deleteNotificationChannelGroup(group.getId());
                    }
                });
        runUntilIdle();
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_noopOnCurrentDefinitions() {
        assertThat(getChannelsIgnoringDefault(), is(empty()));

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        assertThat(getChannelsIgnoringDefault(), is(empty()));

        mChannelsInitializer.initializeStartupChannels();
        assertThat(getChannelsIgnoringDefault(), is(not(empty())));

        int nChannels = getChannelsIgnoringDefault().size();
        mChannelsInitializer.deleteLegacyChannels(() -> {});
        assertThat(getChannelsIgnoringDefault(), hasSize(nChannels));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_copiesEnabledChannelToReplacement() {
        createChannel(
                ChromeChannelDefinitions.ChannelId.TIPS, NotificationManager.IMPORTANCE_DEFAULT);
        AtomicBoolean completed = new AtomicBoolean();

        mChannelsInitializer.deleteLegacyChannels(() -> completed.set(true));
        runUntilIdle();

        assertThat(findChannel(ChromeChannelDefinitions.ChannelId.TIPS), nullValue());
        NotificationChannel tipsV2 = findChannel(ChromeChannelDefinitions.ChannelId.TIPS_V2);
        assertThat(tipsV2, notNullValue());
        assertThat(
                tipsV2.getName().toString(),
                is(mContext.getString(R.string.notification_category_tips)));
        assertThat(tipsV2.getImportance(), is(NotificationManager.IMPORTANCE_DEFAULT));
        assertThat(tipsV2.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
        assertThat(completed.get(), is(true));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_capsReplacementAtPredefinedImportance() {
        createChannel(ChromeChannelDefinitions.ChannelId.TIPS, NotificationManager.IMPORTANCE_HIGH);

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        runUntilIdle();

        assertThat(findChannel(ChromeChannelDefinitions.ChannelId.TIPS), nullValue());
        assertThat(
                findChannel(ChromeChannelDefinitions.ChannelId.TIPS_V2).getImportance(),
                is(NotificationManager.IMPORTANCE_DEFAULT));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_keepsLowerImportanceOnReplacement() {
        createChannel(ChromeChannelDefinitions.ChannelId.TIPS, NotificationManager.IMPORTANCE_LOW);

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        runUntilIdle();

        assertThat(findChannel(ChromeChannelDefinitions.ChannelId.TIPS), nullValue());
        assertThat(
                findChannel(ChromeChannelDefinitions.ChannelId.TIPS_V2).getImportance(),
                is(NotificationManager.IMPORTANCE_LOW));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_doesNotCopyDisabledChannel() {
        createChannel(ChromeChannelDefinitions.ChannelId.TIPS, NotificationManager.IMPORTANCE_NONE);

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        runUntilIdle();

        assertThat(getChannelsIgnoringDefault(), is(empty()));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_keepsExistingReplacement() {
        // The user turned the replacement off, which the legacy channel must not override.
        createChannel(
                ChromeChannelDefinitions.ChannelId.TIPS, NotificationManager.IMPORTANCE_DEFAULT);
        createChannel(
                ChromeChannelDefinitions.ChannelId.TIPS_V2, NotificationManager.IMPORTANCE_NONE);

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        runUntilIdle();

        assertThat(findChannel(ChromeChannelDefinitions.ChannelId.TIPS), nullValue());
        assertThat(
                findChannel(ChromeChannelDefinitions.ChannelId.TIPS_V2).getImportance(),
                is(NotificationManager.IMPORTANCE_NONE));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_emptyChannelListDeletesNothing() {
        // A failed read of the existing channels is reported as an empty list. A legacy channel
        // can't be copied then, so it must not be deleted, and the caller must not be told that
        // the cleanup is done.
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        doAnswer(
                        invocation -> {
                            Callback<List<NotificationChannel>> callback =
                                    invocation.getArgument(0);
                            callback.onResult(Collections.emptyList());
                            return null;
                        })
                .when(proxy)
                .getNotificationChannels(any());
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());
        AtomicBoolean completed = new AtomicBoolean();

        channelsInitializer.deleteLegacyChannels(() -> completed.set(true));
        runUntilIdle();

        verify(proxy, never()).deleteNotificationChannel(any());
        verify(proxy, never()).createNotificationChannel(any());
        assertThat(completed.get(), is(false));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testDeleteLegacyChannels_runsNextPendingTask() {
        mChannelsInitializer.initializeStartupChannels();
        AtomicBoolean secondCompleted = new AtomicBoolean();

        mChannelsInitializer.deleteLegacyChannels(() -> {});
        mChannelsInitializer.deleteLegacyChannels(() -> secondCompleted.set(true));
        runUntilIdle();

        assertThat(secondCompleted.get(), is(true));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testInitializeStartupChannels() {
        mChannelsInitializer.initializeStartupChannels();
        List<String> notificationChannelIds = new ArrayList<>();
        for (NotificationChannel channel : getChannelsIgnoringDefault()) {
            notificationChannelIds.add(channel.getId());
        }
        assertThat(
                notificationChannelIds,
                containsInAnyOrder(
                        ChromeChannelDefinitions.ChannelId.BROWSER,
                        ChromeChannelDefinitions.ChannelId.DOWNLOADS,
                        ChromeChannelDefinitions.ChannelId.INCOGNITO,
                        ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testInitializeStartupChannels_groupCreated() {
        mChannelsInitializer.initializeStartupChannels();
        mNotificationManagerProxy.getNotificationChannelGroups(
                (channelGroups) -> {
                    assertThat(channelGroups, hasSize(1));
                    assertThat(
                            channelGroups.get(0).getId(),
                            is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
                });
        runUntilIdle();
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testUpdateLocale_otherChannelsDoNotThrowException() {
        NotificationChannelGroup group =
                ChromeChannelDefinitions.getInstance()
                        .getChannelGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL)
                        .toNotificationChannelGroup(mContext.getResources());
        NotificationChannel channel =
                new NotificationChannel("ACCOUNT", "Account", NotificationManager.IMPORTANCE_LOW);
        channel.setGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL);
        mNotificationManagerProxy.createNotificationChannelGroup(group);
        mNotificationManagerProxy.createNotificationChannel(channel);
        mContext = RuntimeEnvironment.getApplication();
        mChannelsInitializer.updateLocale(mContext.getResources());
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testdeleteLegacyChannelDuringUpdateLocale_channelWillBeDeleted() {
        NotificationChannelGroup group =
                ChromeChannelDefinitions.getInstance()
                        .getChannelGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL)
                        .toNotificationChannelGroup(mContext.getResources());
        NotificationChannel channel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.SITES,
                        "Sites",
                        NotificationManager.IMPORTANCE_LOW);
        channel.setGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL);
        mNotificationManagerProxy.createNotificationChannelGroup(group);
        mNotificationManagerProxy.createNotificationChannel(channel);
        mContext = RuntimeEnvironment.getApplication();
        mChannelsInitializer.updateLocale(mContext.getResources());

        mChannelsInitializer.deleteLegacyChannels(() -> {});

        runUntilIdle();
        assertThat(getChannelsIgnoringDefault(), hasSize(0));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_browserChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.BROWSER);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.BROWSER));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_browser)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_downloadsChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.DOWNLOADS);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.DOWNLOADS));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_downloads)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_incognitoChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.INCOGNITO);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.INCOGNITO));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_incognito)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_mediaChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_media_playback)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_sitesChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.SITES);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));

        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.SITES));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_sites)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_DEFAULT));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_contentSuggestionsDisabled() {
        // This test does not cover ensureInitialized() with ChannelId.CONTENT_SUGGESTIONS, because
        // channels ignore construction parameters when re-created. If one test created the channel
        // enabled, and the other disabled, the second test would fail.
        mChannelsInitializer.ensureInitializedAndDisabled(
                ChromeChannelDefinitions.ChannelId.CONTENT_SUGGESTIONS);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));

        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.CONTENT_SUGGESTIONS));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_content_suggestions)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_NONE));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_webappActions() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.WEBAPP_ACTIONS);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));

        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.WEBAPP_ACTIONS));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_fullscreen_controls)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_MIN));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_singleOriginSiteChannel() {
        String origin = "https://example.com";
        long creationTime = 621046800000L;
        NotificationSettingsBridge.SiteChannel siteChannel =
                SiteChannelsManager.getInstance().createSiteChannel(origin, creationTime, true);
        mChannelsInitializer.ensureInitialized(siteChannel.getId());

        assertThat(getChannelsIgnoringDefault(), hasSize(1));

        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getName().toString(), is("example.com"));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_DEFAULT));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.SITES));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_multipleCalls() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.SITES);
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.BROWSER);
        assertThat(getChannelsIgnoringDefault(), hasSize(2));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_multipleIds() {
        Collection<String> groupIds =
                Set.of(
                        ChromeChannelDefinitions.ChannelGroupId.SITES,
                        ChromeChannelDefinitions.ChannelGroupId.GENERAL);
        Collection<String> channelIds =
                Set.of(
                        ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK,
                        ChromeChannelDefinitions.ChannelId.BROWSER);
        mChannelsInitializer.ensureInitialized(groupIds, channelIds);
        assertThat(getChannelsIgnoringDefault(), hasSize(2));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_priceDropDefaultChannel() {
        mChannelsInitializer.ensureInitialized(
                ChromeChannelDefinitions.ChannelId.PRICE_DROP_DEFAULT);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.PRICE_DROP_DEFAULT));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_price_drop)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_DEFAULT));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_securityKeyChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.SECURITY_KEY);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.SECURITY_KEY));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_security_key)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_HIGH));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_bluetoothChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.BLUETOOTH);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.BLUETOOTH));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_bluetooth)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_usbChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.USB);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.USB));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_usb)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_serialChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.SERIAL);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.SERIAL));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_serial)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_hidChannel() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.HID);

        assertThat(getChannelsIgnoringDefault(), hasSize(1));
        NotificationChannel channel = getChannelsIgnoringDefault().get(0);
        assertThat(channel.getId(), is(ChromeChannelDefinitions.ChannelId.HID));
        assertThat(
                channel.getName().toString(),
                is(mContext.getString(R.string.notification_category_hid)));
        assertThat(channel.getImportance(), is(NotificationManager.IMPORTANCE_LOW));
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_recreatesChannelAndGroupAfterCleared() {
        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);
        assertThat(findChannel(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK), notNullValue());

        // Simulate OS clearing all channels and groups (e.g. Settings -> Reset app preferences).
        mNotificationManagerProxy.deleteNotificationChannelGroup(
                ChromeChannelDefinitions.ChannelGroupId.GENERAL);
        assertThat(getChannelsIgnoringDefault(), is(empty()));

        mChannelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);

        NotificationChannel channel =
                findChannel(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);
        assertThat(channel, notNullValue());
        assertThat(channel.getGroup(), is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
        mNotificationManagerProxy.getNotificationChannelGroups(
                (channelGroups) -> {
                    assertThat(channelGroups, hasSize(1));
                    assertThat(
                            channelGroups.get(0).getId(),
                            is(ChromeChannelDefinitions.ChannelGroupId.GENERAL));
                });
        runUntilIdle();
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_skipsCreationIfChannelExists() {
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        NotificationChannel existingChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK,
                        "Media",
                        NotificationManager.IMPORTANCE_LOW);
        when(proxy.getNotificationChannel(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK))
                .thenReturn(existingChannel);
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());

        channelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);

        verify(proxy, never()).createNotificationChannelGroup(any());
        verify(proxy, never()).createNotificationChannel(any());
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitialized_retriesAfterFailedCreation() {
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        // Simulate creation failing silently so getNotificationChannel() keeps returning null.
        when(proxy.getNotificationChannel(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK))
                .thenReturn(null);
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());

        channelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);
        channelsInitializer.ensureInitialized(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK);

        verify(proxy, times(2)).createNotificationChannelGroup(any());
        verify(proxy, times(2)).createNotificationChannel(any());
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testUpdateLocale_recreatesExistingKnownChannels() {
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        NotificationChannelGroup existingGroup =
                new NotificationChannelGroup(
                        ChromeChannelDefinitions.ChannelGroupId.GENERAL, "General");
        NotificationChannel existingChannel =
                new NotificationChannel(
                        ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK,
                        "Old Name",
                        NotificationManager.IMPORTANCE_LOW);
        doAnswer(
                        invocation -> {
                            Callback<List<NotificationChannelGroup>> callback =
                                    invocation.getArgument(0);
                            callback.onResult(List.of(existingGroup));
                            return null;
                        })
                .when(proxy)
                .getNotificationChannelGroups(any());
        doAnswer(
                        invocation -> {
                            Callback<List<NotificationChannel>> callback =
                                    invocation.getArgument(0);
                            callback.onResult(List.of(existingChannel));
                            return null;
                        })
                .when(proxy)
                .getNotificationChannels(any());
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());

        channelsInitializer.updateLocale(mContext.getResources());
        runUntilIdle();

        verify(proxy, never()).getNotificationChannel(any());
        verify(proxy).createNotificationChannelGroup(any());
        ArgumentCaptor<NotificationChannel> channelCaptor =
                ArgumentCaptor.forClass(NotificationChannel.class);
        verify(proxy).createNotificationChannel(channelCaptor.capture());
        assertThat(
                channelCaptor.getValue().getId(),
                is(ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK));
        assertThat(
                channelCaptor.getValue().getName().toString(),
                is(mContext.getString(R.string.notification_category_media_playback)));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testInitializeStartupChannels_updatesExistingStartupChannels() {
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());

        channelsInitializer.initializeStartupChannels();

        verify(proxy, never()).getNotificationChannel(any());
        verify(
                        proxy,
                        times(
                                ChromeChannelDefinitions.getInstance()
                                        .getStartupChannelGroupIds()
                                        .size()))
                .createNotificationChannelGroup(any());
        ArgumentCaptor<NotificationChannel> channelCaptor =
                ArgumentCaptor.forClass(NotificationChannel.class);
        verify(proxy, times(ChromeChannelDefinitions.getInstance().getStartupChannelIds().size()))
                .createNotificationChannel(channelCaptor.capture());
        NotificationChannel mediaChannel = null;
        for (NotificationChannel channel : channelCaptor.getAllValues()) {
            if (ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK.equals(channel.getId())) {
                mediaChannel = channel;
                break;
            }
        }
        assertThat(mediaChannel, notNullValue());
        assertThat(
                mediaChannel.getName().toString(),
                is(mContext.getString(R.string.notification_category_media_playback)));
    }

    @Test
    @Feature({"Browser", "Notifications"})
    public void testEnsureInitializedAndDisabled_updatesExistingChannel() {
        BaseNotificationManagerProxy proxy = mock(BaseNotificationManagerProxy.class);
        ChannelsInitializer channelsInitializer =
                new ChannelsInitializer(
                        proxy, ChromeChannelDefinitions.getInstance(), mContext.getResources());

        channelsInitializer.ensureInitializedAndDisabled(
                ChromeChannelDefinitions.ChannelId.CONTENT_SUGGESTIONS);

        verify(proxy, never()).getNotificationChannel(any());
        verify(proxy).createNotificationChannelGroup(any());
        ArgumentCaptor<NotificationChannel> channelCaptor =
                ArgumentCaptor.forClass(NotificationChannel.class);
        verify(proxy).createNotificationChannel(channelCaptor.capture());
        assertThat(
                channelCaptor.getValue().getId(),
                is(ChromeChannelDefinitions.ChannelId.CONTENT_SUGGESTIONS));
        assertThat(
                channelCaptor.getValue().getImportance(), is(NotificationManager.IMPORTANCE_NONE));
    }

    private void createChannel(String channelId, int importance) {
        mNotificationManagerProxy.createNotificationChannelGroup(
                ChromeChannelDefinitions.getInstance()
                        .getChannelGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL)
                        .toNotificationChannelGroup(mContext.getResources()));
        NotificationChannel channel = new NotificationChannel(channelId, channelId, importance);
        channel.setGroup(ChromeChannelDefinitions.ChannelGroupId.GENERAL);
        mNotificationManagerProxy.createNotificationChannel(channel);
    }

    private @Nullable NotificationChannel findChannel(String channelId) {
        for (NotificationChannel channel : getChannelsIgnoringDefault()) {
            if (channel.getId().equals(channelId)) return channel;
        }
        return null;
    }

    /**
     * Gets the current notification channels from the notification manager, except for any with the
     * default ID, which will be removed from the list before returning.
     *
     * <p>(Android *might* add a default 'Misc' channel on our behalf, but we don't want to tie our
     * tests to its presence, as this could change).
     */
    private List<NotificationChannel> getChannelsIgnoringDefault() {
        List<NotificationChannel> channels = new ArrayList<>();
        mNotificationManagerProxy.getNotificationChannels(
                (notificationChannels) -> {
                    channels.addAll(notificationChannels);
                });
        runUntilIdle();
        for (Iterator<NotificationChannel> it = channels.iterator(); it.hasNext(); ) {
            NotificationChannel channel = it.next();
            if (channel.getId().equals(NotificationChannel.DEFAULT_CHANNEL_ID)) it.remove();
        }
        return channels;
    }

    /** Runs the UI tasks, and the background task that deleteLegacyChannels() posts. */
    private static void runUntilIdle() {
        RobolectricUtil.runAllBackgroundAndUi();
    }
}
