// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.text.TextUtils;
import android.util.SparseArray;
import android.view.View;

import androidx.annotation.ColorInt;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.layouts.content.TitleBitmapFactory;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.DefaultFaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.FaviconImageCallback;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.resources.dynamics.BitmapDynamicResource;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;
import org.chromium.ui.resources.dynamics.ViewResourceAdapter;
import org.chromium.url.GURL;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Objects;

/**
 * A version of the {@link LayerTitleCache} that builds native cc::Layer objects that represent the
 * cached title textures.
 */
@JNINamespace("android")
@NullMarked
public class LayerTitleCache {
    @JniType("::android::LayerTitleCache")
    interface NativeLayerTitleCache extends JniTypeToken {}

    private final Context mContext;
    private final TabModelSelector mTabModelSelector;

    private final SparseArray<FaviconTitle> mTabTitles = new SparseArray<>();
    private final Map<TabGroupId, Title> mGroupTitles = new HashMap<>();
    private final Map<TabGroupId, Integer> mSharedAvatarResIds = new HashMap<>();
    private final HashSet<Integer> mTabBubbles = new HashSet<>();
    private final BitmapDynamicResource mGlicButtonTextRes;
    private final BitmapDynamicResource mGlicActorButtonTextRes;
    private final int mFaviconSize;
    private final int mSharedGroupAvatarPaddingPx;
    private final int mBubbleOuterCircleSize;
    private final int mBubbleInnerCircleSize;
    private final int mBubbleOffset;
    private final @ColorInt int mBubbleFillColor;
    private final @ColorInt int mBubbleBorderColor;

    private @Nullable JniUniquePtr<NativeLayerTitleCache> mNativeLayerTitleCache;
    private final ResourceManager mResourceManager;

    private @Nullable FaviconHelper mFaviconHelper;
    private final DefaultFaviconHelper mDefaultFaviconHelper;

    /** Responsible for building titles on light themes or standard tabs. */
    protected final TitleBitmapFactory mStandardTitleBitmapFactory;

    /** Responsible for building incognito or dark theme titles. */
    protected final TitleBitmapFactory mDarkTitleBitmapFactory;

    private static @Nullable Boolean sIsRtlForTesting;

    /**
     * @param context The Android {@link Context}.
     * @param resourceManager The manager for static resources to be used by native layers.
     * @param tabStripHeightPx The height of the tab strip in pixels.
     * @param tabModelSelector The {@link TabModelSelector} to retrieve {@link TabModel} and get
     *     {@link Tab} by id.
     */
    public LayerTitleCache(
            Context context,
            ResourceManager resourceManager,
            int tabStripHeightPx,
            TabModelSelector tabModelSelector) {
        mContext = context;
        mResourceManager = resourceManager;
        mTabModelSelector = tabModelSelector;
        Resources res = context.getResources();
        final int fadeWidthPx = res.getDimensionPixelOffset(R.dimen.border_texture_title_fade);
        final int faviconStartPaddingPx =
                res.getDimensionPixelSize(R.dimen.tab_title_favicon_start_padding);
        final int faviconEndPaddingPx =
                res.getDimensionPixelSize(R.dimen.tab_title_favicon_end_padding);
        mSharedGroupAvatarPaddingPx =
                res.getDimensionPixelSize(R.dimen.tablet_shared_group_avatar_padding);
        mFaviconSize = res.getDimensionPixelSize(R.dimen.compositor_tab_title_favicon_size);
        mStandardTitleBitmapFactory =
                new TitleBitmapFactory(context, /* incognito= */ false, tabStripHeightPx);
        mDarkTitleBitmapFactory =
                new TitleBitmapFactory(context, /* incognito= */ true, tabStripHeightPx);
        mGlicButtonTextRes = new BitmapDynamicResource(View.generateViewId());
        mGlicActorButtonTextRes = new BitmapDynamicResource(View.generateViewId());
        mDefaultFaviconHelper = new DefaultFaviconHelper();
        mBubbleOuterCircleSize =
                res.getDimensionPixelSize(R.dimen.compositor_tab_title_favicon_bubble_outer_size);
        mBubbleInnerCircleSize =
                res.getDimensionPixelSize(R.dimen.compositor_tab_title_favicon_bubble_inner_size);
        mBubbleOffset =
                res.getDimensionPixelSize(R.dimen.compositor_tab_title_favicon_bubble_offset);
        mBubbleBorderColor =
                TabUiThemeUtil.getTabStripBackgroundColor(context, /* isIncognito= */ false);
        mBubbleFillColor = TabUiThemeProvider.getTabBubbleFillColor(context);
        mNativeLayerTitleCache =
                LayerTitleCacheJni.get()
                        .init(
                                fadeWidthPx,
                                faviconStartPaddingPx,
                                faviconEndPaddingPx,
                                R.drawable.spinner,
                                R.drawable.spinner_white,
                                mBubbleInnerCircleSize,
                                mBubbleOuterCircleSize,
                                mBubbleOffset,
                                mBubbleFillColor,
                                mBubbleBorderColor,
                                mResourceManager);
    }

    /** Destroys the native reference. */
    public void shutDown() {
        if (mFaviconHelper != null) {
            mFaviconHelper.destroy();
            mFaviconHelper = null;
        }

        if (mNativeLayerTitleCache == null) return;
        mNativeLayerTitleCache.destroy();
        mNativeLayerTitleCache = null;
    }

    @CalledByNative
    private @Nullable JniPtr<NativeLayerTitleCache> getNativePtr() {
        return mNativeLayerTitleCache;
    }

    /**
     * Builds and uploads the title layer for {@code tabId} if it is not already cached. Must be
     * called before pushing strip layers that reference {@code tabId}.
     */
    public void ensureTitleBuilt(int tabId) {
        assert mNativeLayerTitleCache != null;
        // mTabTitles mirrors native layer_cache_ while native is alive: every put/remove calls
        // updateLayer() with positive generated view IDs or Resources.ID_NULL.
        if (tabId == Tab.INVALID_TAB_ID || mTabTitles.get(tabId) != null) return;
        if (mTabModelSelector == null) return;

        Tab tab = mTabModelSelector.getTabById(tabId);
        if (tab == null || tab.isDestroyed()) return;

        getUpdatedTitle(tab, "");
    }

    /**
     * @param tabId The ID of the tab that needs to show the notification bubble.
     */
    public void updateTabBubble(int tabId, boolean showBubble) {
        if (showBubble) {
            mTabBubbles.add(tabId);
        } else {
            mTabBubbles.remove(tabId);
        }
        if (mNativeLayerTitleCache == null) return;
        LayerTitleCacheJni.get().updateTabBubble(mNativeLayerTitleCache, tabId, showBubble);
    }

    public String getUpdatedTitle(Tab tab, String defaultTitle) {
        // If content view core is null, tab does not have direct access to the favicon, and we
        // will initially show default favicon. But favicons are stored in the history database, so
        // we will fetch favicons asynchronously from database.
        String titleString = getTitleForTab(tab, defaultTitle);
        boolean isDefaultFavicon = getUpdatedTitleInternal(tab, titleString);
        if (isDefaultFavicon) fetchFaviconForTab(tab);
        return titleString;
    }

    /**
     * Updates only the title texture for a cached tab without dirtying or re-uploading its favicon,
     * falling back to a full update if the tab is not cached yet, its URL changed, or a live
     * favicon is now available to replace a cached default favicon.
     */
    public String getUpdatedTitleOnly(Tab tab, String defaultTitle) {
        final int tabId = tab.getId();
        FaviconTitle title = mTabTitles.get(tabId);
        if (title == null) {
            return getUpdatedTitle(tab, defaultTitle);
        }

        if (!Objects.equals(title.getFaviconUrl(), tab.getUrl())
                || (title.isUsingDefaultFavicon() && TabFavicon.getBitmap(tab) != null)) {
            return getUpdatedTitle(tab, defaultTitle);
        }

        String titleString = getTitleForTab(tab, defaultTitle);
        boolean isDarkTheme = tab.isIncognito();
        TitleBitmapFactory titleBitmapFactory =
                isDarkTheme ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;
        title.set(titleBitmapFactory.getTabTitleBitmap(titleString));

        if (mNativeLayerTitleCache != null) {
            LayerTitleCacheJni.get()
                    .updateTitle(
                            mNativeLayerTitleCache,
                            tabId,
                            title.getTitleResId(),
                            isDarkTheme,
                            isRtl(tab.getTitle()));
        }
        return titleString;
    }

    /**
     * Updates only the favicon texture for a cached tab via {@code updateIcon} without rebuilding
     * or dirtying its title texture, falling back to a full update if the tab is not cached yet.
     */
    public void updateFavicon(Tab tab, String defaultTitle) {
        final int tabId = tab.getId();
        FaviconTitle title = mTabTitles.get(tabId);
        if (title == null) {
            getUpdatedTitle(tab, defaultTitle);
            return;
        }

        TitleBitmapFactory titleBitmapFactory =
                tab.isIncognito() ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;
        boolean isDefaultFavicon = resolveAndSetFavicon(tab, title, titleBitmapFactory);

        if (mNativeLayerTitleCache != null) {
            LayerTitleCacheJni.get()
                    .updateIcon(mNativeLayerTitleCache, tabId, title.getFaviconResId());
        }
        if (isDefaultFavicon) fetchFaviconForTab(tab);
    }

    private boolean resolveAndSetFavicon(
            Tab tab, FaviconTitle title, TitleBitmapFactory titleBitmapFactory) {
        Bitmap tabFavicon = TabFavicon.getBitmap(tab);
        boolean isDefaultFavicon = tabFavicon == null;
        if (isDefaultFavicon) {
            tabFavicon = getDefaultFavicon(tab);
        }
        assert tabFavicon != null;

        title.setFavicon(
                titleBitmapFactory.getFaviconBitmap(tabFavicon), isDefaultFavicon, tab.getUrl());
        return isDefaultFavicon;
    }

    static void setIsRtlForTesting(boolean isRtl) {
        sIsRtlForTesting = isRtl;
        ResettersForTesting.register(() -> sIsRtlForTesting = null);
    }

    private static boolean isRtl(@Nullable String text) {
        if (TextUtils.isEmpty(text)) return false;
        if (sIsRtlForTesting != null) return sIsRtlForTesting;
        return LocalizationUtils.getFirstStrongCharacterDirection(text)
                == LocalizationUtils.RIGHT_TO_LEFT;
    }

    private boolean getUpdatedTitleInternal(Tab tab, String titleString) {
        final int tabId = tab.getId();
        boolean isDarkTheme = tab.isIncognito();
        TitleBitmapFactory titleBitmapFactory =
                isDarkTheme ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;

        FaviconTitle title = mTabTitles.get(tabId);
        if (title == null) {
            title = new FaviconTitle();
            mTabTitles.put(tabId, title);
            title.register();
        }

        title.set(titleBitmapFactory.getTabTitleBitmap(titleString));
        boolean isDefaultFavicon = resolveAndSetFavicon(tab, title, titleBitmapFactory);

        boolean showBubble = mTabBubbles.contains(tabId);
        if (mNativeLayerTitleCache != null) {
            LayerTitleCacheJni.get()
                    .updateLayer(
                            mNativeLayerTitleCache,
                            tabId,
                            title.getTitleResId(),
                            title.getFaviconResId(),
                            isDarkTheme,
                            isRtl(tab.getTitle()),
                            showBubble);
        }
        return isDefaultFavicon;
    }

    /**
     * Builds and uploads the title layer for {@code groupId} if it is not already cached. Must be
     * called before pushing strip layers that reference {@code groupId}.
     */
    public void ensureGroupTitleBuilt(TabGroupId groupId, boolean incognito) {
        assert mNativeLayerTitleCache != null;
        // mGroupTitles mirrors native group_layer_cache_ while native is alive: every put/remove
        // calls updateGroupLayer() with a positive generated view ID or Resources.ID_NULL.
        if (mGroupTitles.containsKey(groupId)) return;
        TabModel tabModel = mTabModelSelector.getModel(incognito);
        if (!tabModel.containsTabGroup(groupId)) return;

        String titleString = TabGroupTitleUtils.getDisplayableTitle(mContext, tabModel, groupId);
        getUpdatedGroupTitle(groupId, titleString, incognito);
    }

    public @Nullable String getUpdatedGroupTitle(
            TabGroupId groupId, @Nullable String titleString, boolean incognito) {
        if (TextUtils.isEmpty(titleString)) return null;

        getUpdatedGroupTitleInternal(groupId, titleString, incognito);
        return titleString;
    }

    private void getUpdatedGroupTitleInternal(
            TabGroupId groupId, String titleString, boolean incognito) {
        TitleBitmapFactory titleBitmapFactory =
                incognito ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;

        TabModel tabModel = mTabModelSelector.getModel(incognito);
        Bitmap titleBitmap =
                titleBitmapFactory.getGroupTitleBitmap(tabModel, mContext, groupId, titleString);
        if (titleBitmap == null) return;

        Title title = mGroupTitles.get(groupId);
        if (title == null) {
            title = new Title();
            mGroupTitles.put(groupId, title);
            title.register();
        }
        title.set(titleBitmap);

        Integer avatarResId = mSharedAvatarResIds.get(groupId);
        ViewResourceAdapter avatarResource = null;
        int nativeAvatarResId = Resources.ID_NULL;
        if (avatarResId != null) {
            avatarResource = getResourceAdapterFromLoader(avatarResId);
            if (avatarResource != null) {
                avatarResource.invalidate(null);
                nativeAvatarResId = avatarResId;
            }
        }

        if (mNativeLayerTitleCache != null) {
            LayerTitleCacheJni.get()
                    .updateGroupLayer(
                            mNativeLayerTitleCache,
                            groupId,
                            title.getTitleResId(),
                            nativeAvatarResId,
                            avatarResource == null ? 0 : mSharedGroupAvatarPaddingPx,
                            incognito,
                            isRtl(titleString));
        }
    }

    /**
     * @param incognito Whether or not the tab group is from the Incognito model.
     * @param titleString The title to measure.
     * @return The width in px of the title.
     */
    public int getTitleWidth(boolean incognito, @Nullable String titleString) {
        if (titleString == null) return 0;

        TitleBitmapFactory titleBitmapFactory =
                incognito ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;
        return titleBitmapFactory.getTitleWidth(titleString);
    }

    /**
     * @param titleString The button text to measure.
     * @return The width in px of the button text.
     */
    public int getButtonTextWidth(@Nullable String titleString) {
        if (titleString == null) return 0;
        return mStandardTitleBitmapFactory.getButtonTextWidth(titleString);
    }

    /**
     * Updates the Glic button text texture.
     *
     * @param titleString The text to be displayed on the button.
     * @param isActor Whether the button is the actor button.
     * @param isIncognito Whether the button is in incognito mode.
     * @return The resource ID for the generated text bitmap.
     */
    public int getUpdatedGlicButtonText(
            @Nullable String titleString, boolean isActor, boolean isIncognito) {
        BitmapDynamicResource res = isActor ? mGlicActorButtonTextRes : mGlicButtonTextRes;
        if (TextUtils.isEmpty(titleString)) {
            mResourceManager.getDynamicResourceLoader().unregisterResource(res.getResId());
            return Resources.ID_NULL;
        }

        TitleBitmapFactory titleBitmapFactory =
                isIncognito ? mDarkTitleBitmapFactory : mStandardTitleBitmapFactory;
        Bitmap titleBitmap = titleBitmapFactory.getButtonTextBitmap(titleString);
        res.setBitmap(titleBitmap);
        if (mResourceManager.getDynamicResourceLoader().getResource(res.getResId()) == null) {
            mResourceManager.getDynamicResourceLoader().registerResource(res.getResId(), res);
        }

        return res.getResId();
    }

    private void fetchFaviconForTab(final Tab tab) {
        final GURL originalUrl = tab.getUrl();
        fetchFaviconWithCallback(
                tab,
                (favicon, iconUrl) -> {
                    if (originalUrl.equals(tab.getUrl())) {
                        updateFaviconFromHistory(tab, favicon);
                    }
                });
    }

    /**
     * Requests the favicon for the given tab.
     *
     * @param tab The {@link Tab} to request the favicon for.
     * @param callback A callback to run when the favicon is available.
     */
    public void fetchFaviconWithCallback(final Tab tab, FaviconImageCallback callback) {
        if (mFaviconHelper == null) mFaviconHelper = new FaviconHelper();

        if (tab.getTabGroupId() != null && !tab.isOffTheRecord()) {
            // This mirrors the async tab favicon request implementation for tab list.
            // See TabListFaviconProvider#getFaviconForTabAsync for more detailed notes.
            // TODO(crbug.com/394165786): Unify with the aforementioned TabListFaviconProvider code.
            mFaviconHelper.getForeignFaviconImageForURL(
                    tab.getProfile(),
                    tab.getUrl(),
                    mFaviconSize,
                    /* fallbackToHost= */ false,
                    callback);
        } else {
            mFaviconHelper.getLocalFaviconImageForURL(
                    tab.getProfile(),
                    tab.getUrl(),
                    mFaviconSize,
                    /* fallbackToHost= */ false,
                    callback);
        }
    }

    /** Returns a chrome favicon if the tab is a native page. else returns a default favicon. */
    public Bitmap getDefaultFavicon(Tab tab) {
        boolean isDarkTheme = tab.isIncognito();
        return IncognitoUtils.shouldOpenIncognitoAsWindow() && isDarkTheme
                ? mDefaultFaviconHelper.getDefaultFaviconBitmap(
                        mContext,
                        tab.getUrl(),
                        /* useDarkIcon= */ false,
                        /* useIncognitoNtpIcon= */ true)
                : mDefaultFaviconHelper.getDefaultFaviconBitmap(
                        mContext, tab.getUrl(), !isDarkTheme, /* useIncognitoNtpIcon= */ false);
    }

    private @Nullable ViewResourceAdapter getResourceAdapterFromLoader(int resId) {
        DynamicResourceLoader dynamicResourceLoader = mResourceManager.getDynamicResourceLoader();
        return (ViewResourceAdapter) dynamicResourceLoader.getResource(resId);
    }

    public void registerSharedGroupAvatar(TabGroupId groupId, ViewResourceAdapter avatarResource) {
        DynamicResourceLoader dynamicResourceLoader = mResourceManager.getDynamicResourceLoader();
        int resId = View.generateViewId();
        dynamicResourceLoader.registerResource(resId, avatarResource);
        mSharedAvatarResIds.put(groupId, resId);
    }

    private void unregisterSharedGroupAvatar(int resId) {
        DynamicResourceLoader dynamicResourceLoader = mResourceManager.getDynamicResourceLoader();
        dynamicResourceLoader.unregisterResource(resId);
    }

    /**
     * Comes up with a valid title to return for a tab.
     *
     * @param tab The {@link Tab} to build a title for.
     * @return The title to use.
     */
    private String getTitleForTab(Tab tab, String defaultTitle) {
        String title = tab.getTitle();
        if (TextUtils.isEmpty(title)) {
            title = tab.getUrl().getSpec();
            if (TextUtils.isEmpty(title)) {
                title = defaultTitle;
                if (TextUtils.isEmpty(title)) {
                    title = "";
                }
            }
        }
        return title;
    }

    private void updateFaviconFromHistory(Tab tab, @Nullable Bitmap faviconBitmap) {
        if (!tab.isInitialized()) return;

        int tabId = tab.getId();
        FaviconTitle title = mTabTitles.get(tabId);
        if (title == null) return;

        if (!title.updateFaviconFromHistory(faviconBitmap)) return;

        if (mNativeLayerTitleCache != null) {
            LayerTitleCacheJni.get()
                    .updateIcon(mNativeLayerTitleCache, tabId, title.getFaviconResId());
        }
    }

    public void removeTabTitle(int tabId) {
        FaviconTitle title = mTabTitles.get(tabId);
        if (title == null) return;
        title.unregister();
        mTabTitles.remove(tabId);
        if (mNativeLayerTitleCache == null) return;
        LayerTitleCacheJni.get()
                .updateLayer(
                        mNativeLayerTitleCache,
                        tabId,
                        Resources.ID_NULL,
                        Resources.ID_NULL,
                        false,
                        false,
                        false);
    }

    public void removeGroupTitle(@Nullable TabGroupId groupId) {
        Title title = mGroupTitles.get(groupId);
        if (title == null) return;
        title.unregister();
        mGroupTitles.remove(groupId);
        if (mNativeLayerTitleCache == null) return;
        LayerTitleCacheJni.get()
                .updateGroupLayer(
                        mNativeLayerTitleCache,
                        groupId,
                        Resources.ID_NULL,
                        Resources.ID_NULL,
                        0,
                        false,
                        false);
    }

    public void removeSharedGroupAvatar(TabGroupId groupId) {
        Integer resId = mSharedAvatarResIds.get(groupId);
        if (resId == null) return;
        unregisterSharedGroupAvatar(resId);
        mSharedAvatarResIds.remove(groupId);
    }

    private class Title {
        final BitmapDynamicResource mTitle = new BitmapDynamicResource(View.generateViewId());

        public Title() {}

        public void set(@Nullable Bitmap titleBitmap) {
            mTitle.setBitmap(titleBitmap);
        }

        public void register() {
            DynamicResourceLoader loader = mResourceManager.getBitmapDynamicResourceLoader();
            loader.registerResource(mTitle.getResId(), mTitle);
        }

        public void unregister() {
            DynamicResourceLoader loader = mResourceManager.getBitmapDynamicResourceLoader();
            loader.unregisterResource(mTitle.getResId());
        }

        public int getTitleResId() {
            return mTitle.getResId();
        }
    }

    private class FaviconTitle extends Title {
        private final BitmapDynamicResource mFavicon =
                new BitmapDynamicResource(View.generateViewId());

        // We don't want to override updated favicon (e.g. from Tab#onFaviconAvailable) with one
        // fetched from history. You can set this to true / false to control that.
        private boolean mExpectUpdateFromHistory;
        private boolean mIsDefaultFavicon;
        private @Nullable GURL mFaviconUrl;

        public FaviconTitle() {}

        public void setFavicon(
                @Nullable Bitmap faviconBitmap,
                boolean isDefaultFavicon,
                @Nullable GURL faviconUrl) {
            mFavicon.setBitmap(faviconBitmap);
            mIsDefaultFavicon = isDefaultFavicon;
            mFaviconUrl = faviconUrl;
            mExpectUpdateFromHistory = isDefaultFavicon;
        }

        public boolean isUsingDefaultFavicon() {
            return mIsDefaultFavicon;
        }

        public @Nullable GURL getFaviconUrl() {
            return mFaviconUrl;
        }

        public boolean updateFaviconFromHistory(@Nullable Bitmap faviconBitmap) {
            if (!mExpectUpdateFromHistory) return false;
            mExpectUpdateFromHistory = false;
            if (faviconBitmap == null) return false;
            mFavicon.setBitmap(faviconBitmap);
            mIsDefaultFavicon = false;
            return true;
        }

        @Override
        public void register() {
            super.register();
            DynamicResourceLoader loader = mResourceManager.getBitmapDynamicResourceLoader();
            loader.registerResource(mFavicon.getResId(), mFavicon);
        }

        @Override
        public void unregister() {
            super.unregister();
            DynamicResourceLoader loader = mResourceManager.getBitmapDynamicResourceLoader();
            loader.unregisterResource(mFavicon.getResId());
        }

        public int getFaviconResId() {
            return mFavicon.getResId();
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeLayerTitleCache> init(
                int fadeWidth,
                int faviconStartPadding,
                int faviconEndPadding,
                int spinnerResId,
                int spinnerIncognitoResId,
                int tabBubbleInnerDimension,
                int tabBubbleOuterDimension,
                int bubbleOffset,
                @ColorInt int tabBubbleInnerColor,
                @ColorInt int tabBubbleOuterColor,
                @JniType("ui::ResourceManager*") ResourceManager resourceManager);

        void updateLayer(
                JniPtr<NativeLayerTitleCache> self,
                int tabId,
                int titleResId,
                int faviconResId,
                boolean isIncognito,
                boolean isRtl,
                boolean showBubble);

        void updateGroupLayer(
                JniPtr<NativeLayerTitleCache> self,
                @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId groupId,
                int titleResId,
                int avatarResId,
                int avatarPadding,
                boolean isIncognito,
                boolean isRtl);

        void updateTitle(
                JniPtr<NativeLayerTitleCache> self,
                int tabId,
                int titleResId,
                boolean isIncognito,
                boolean isRtl);

        void updateIcon(JniPtr<NativeLayerTitleCache> self, int tabId, int faviconResId);

        void updateTabBubble(JniPtr<NativeLayerTitleCache> self, int tabId, boolean showBubble);
    }
}
