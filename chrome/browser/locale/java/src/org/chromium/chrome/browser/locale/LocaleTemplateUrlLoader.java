// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.locale;

import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;

/**
 * A loader class for changes of template url in a given special locale. This is a JNI bridge and it
 * owns the native object. Make sure to call destroy() after this object is not used anymore.
 */
@NullMarked
public class LocaleTemplateUrlLoader {
    @JniType("::LocaleTemplateUrlLoader")
    interface NativeLocaleTemplateUrlLoader extends JniTypeToken {}

    private final JniUniquePtr<NativeLocaleTemplateUrlLoader> mNativeLocaleTemplateUrlLoader;
    private boolean mAddedToService;

    /**
     * @param localeId Country id of the locale. Should be 2 characters long.
     * @deprecated Use {@link #LocaleTemplateUrlLoader(String, Profile)} instead.
     */
    @Deprecated
    public LocaleTemplateUrlLoader(String localeId) {
        this(localeId, ProfileManager.getLastUsedRegularProfile());
    }

    /**
     * Creates a {@link LocaleTemplateUrlLoader} that handles changes for the given locale.
     *
     * @param localeId Country id of the locale. Should be 2 characters long.
     * @param profile Profile of the user.
     */
    public LocaleTemplateUrlLoader(String localeId, Profile profile) {
        assert localeId.length() == 2;
        mNativeLocaleTemplateUrlLoader = LocaleTemplateUrlLoaderJni.get().init(localeId, profile);
    }

    /** This *must* be called after the {@link LocaleTemplateUrlLoader} is not used anymore. */
    public void destroy() {
        mNativeLocaleTemplateUrlLoader.destroy();
    }

    /**
     * Loads the template urls for this locale, and adds it to template url service. If the device
     * was initialized in the given special locale, no-op here.
     *
     * @return Whether loading is needed.
     */
    public boolean loadTemplateUrls() {
        // If the locale is the same as the one set at install time, there is no need to load the
        // search engines, as they are already cached in the template url service.
        mAddedToService =
                LocaleTemplateUrlLoaderJni.get().loadTemplateUrls(mNativeLocaleTemplateUrlLoader);
        return mAddedToService;
    }

    /**
     * Removes the template urls that was added by {@link #loadTemplateUrls()}. No-op if {@link
     * #loadTemplateUrls()} returned false.
     */
    public void removeTemplateUrls() {
        if (mAddedToService) {
            LocaleTemplateUrlLoaderJni.get().removeTemplateUrls(mNativeLocaleTemplateUrlLoader);
        }
    }

    /**
     * Overrides the default search provider in special locale.
     *
     * @return Whether the effective default search provider was changed.
     */
    public boolean overrideDefaultSearchProvider() {
        return LocaleTemplateUrlLoaderJni.get()
                .overrideDefaultSearchProvider(mNativeLocaleTemplateUrlLoader);
    }

    /**
     * Sets the default search provider back to Google.
     *
     * @return Whether the effective default search provider was changed.
     */
    public boolean setGoogleAsDefaultSearch() {
        return LocaleTemplateUrlLoaderJni.get()
                .setGoogleAsDefaultSearch(mNativeLocaleTemplateUrlLoader);
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeLocaleTemplateUrlLoader> init(
                @JniType("std::string") String localeId, @JniType("Profile*") Profile profile);

        boolean loadTemplateUrls(JniPtr<NativeLocaleTemplateUrlLoader> self);

        void removeTemplateUrls(JniPtr<NativeLocaleTemplateUrlLoader> self);

        boolean overrideDefaultSearchProvider(JniPtr<NativeLocaleTemplateUrlLoader> self);

        boolean setGoogleAsDefaultSearch(JniPtr<NativeLocaleTemplateUrlLoader> self);
    }
}
