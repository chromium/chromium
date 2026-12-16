// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.translate;

import static org.chromium.build.NullUtil.assertNonNull;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.LocaleUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.language.settings.LanguageItem;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.WebContents;

import java.util.ArrayList;
import java.util.List;

/** Bridge class that lets Android code access native code to execute translate on a tab. */
@NullMarked
public class TranslateBridge {
    /**
     * Translates the given tab when the necessary state has been computed (e.g. source language).
     */
    public static void translateTabWhenReady(Tab tab) {
        RecordUserAction.record("Android.ManualTranslate");
        TranslateBridgeJni.get().manualTranslateWhenReady(assertNonNull(tab.getWebContents()));
    }

    /**
     * Returns true iff the current tab can be manually translated.
     * Logging should only be performed when this method is called to show the translate menu item.
     */
    public static boolean canManuallyTranslate(Tab tab, boolean menuLogging) {
        return canManuallyTranslate(assertNonNull(tab.getWebContents()), menuLogging);
    }

    /**
     * Returns true iff the contents can be manually translated.
     * Logging should only be performed when this method is called to show the translate menu item.
     */
    public static boolean canManuallyTranslate(WebContents webContents, boolean menuLogging) {
        return TranslateBridgeJni.get().canManuallyTranslate(webContents, menuLogging);
    }

    /** Returns true iff we're in a state where the manual translate IPH could be shown. */
    public static boolean shouldShowManualTranslateIph(Tab tab) {
        return TranslateBridgeJni.get()
                .shouldShowManualTranslateIph(assertNonNull(tab.getWebContents()));
    }

    /**
     * Sets the language that the contents of the tab needs to be translated to. No-op in case
     * target language is invalid or not supported.
     *
     * @param targetLanguage language code in ISO 639 format.
     * @param shouldAutoTranslate If true, the page should be automatically translated immediately
     *     to targetLanguage.
     */
    public static void setPredefinedTargetLanguage(
            Tab tab, String targetLanguage, boolean shouldAutoTranslate) {
        TranslateBridgeJni.get()
                .setPredefinedTargetLanguage(
                        assertNonNull(tab.getWebContents()), targetLanguage, shouldAutoTranslate);
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return The best target language based on what the Translate Service knows about the user.
     */
    public static String getTargetLanguage(Profile profile) {
        return TranslateBridgeJni.get().getTargetLanguage(profile);
    }

    /**
     * The target language is stored in Translate format, which uses the old deprecated Java codes
     * for several languages (Hebrew, Indonesian), and uses "tl" while Chromium uses "fil" for
     * Tagalog/Filipino. This converts the target language into the correct Chromium format.
     *
     * @param profile The current {@link Profile} for this session.
     * @return The Chrome version of the users translate target language.
     */
    public static String getTargetLanguageForChromium(Profile profile) {
        return LocaleUtils.getUpdatedLanguageForChromium(getTargetLanguage(profile));
    }

    /**
     * Set the default target language the Translate Service will use.
     *
     * @param profile The current {@link Profile} for this session.
     * @param targetLanguage Language code of new target language.
     */
    public static void setDefaultTargetLanguage(Profile profile, @Nullable String targetLanguage) {
        TranslateBridgeJni.get().setDefaultTargetLanguage(profile, targetLanguage);
    }

    @CalledByNative
    private static void addNewLanguageItemToList(
            List<LanguageItem> list,
            @JniType("std::string") String code,
            @JniType("std::string") String displayName,
            @JniType("std::string") String nativeDisplayName,
            boolean supportTranslate) {
        list.add(new LanguageItem(code, displayName, nativeDisplayName, supportTranslate));
    }

    /**
     * Reset accept-languages to its default value.
     *
     * @param profile The current {@link Profile} for this session.
     * @param defaultLocale A fall-back value such as en_US, de_DE, zh_CN, etc.
     */
    public static void resetAcceptLanguages(Profile profile, String defaultLocale) {
        TranslateBridgeJni.get().resetAcceptLanguages(profile, defaultLocale);
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return A list of LanguageItems sorted by display name that represent all languages that can
     *     be on the Chrome accept languages list.
     */
    public static List<LanguageItem> getChromeLanguageList(Profile profile) {
        List<LanguageItem> list = new ArrayList<>();
        TranslateBridgeJni.get().getChromeAcceptLanguages(profile, list);
        return list;
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return A sorted list of accept language codes for the current user. Note that for the
     *     signed-in user, the list might contain some language codes from other platforms but not
     *     supported on Android.
     */
    public static List<String> getUserLanguageCodes(Profile profile) {
        return new ArrayList<>(TranslateBridgeJni.get().getUserAcceptLanguages(profile));
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return List of policy-forced language codes in policy order.
     */
    public static List<String> getForcedLanguages(Profile profile) {
        return new ArrayList<>(TranslateBridgeJni.get().getForcedLanguages(profile));
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return List of languages to always translate.
     */
    public static List<String> getAlwaysTranslateLanguages(Profile profile) {
        return new ArrayList<>(TranslateBridgeJni.get().getAlwaysTranslateLanguages(profile));
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return List of languages that translation should not be prompted for.
     */
    public static List<String> getNeverTranslateLanguages(Profile profile) {
        return new ArrayList<>(TranslateBridgeJni.get().getNeverTranslateLanguages(profile));
    }

    /**
     * Specifies whether a language should be automatically translated.
     *
     * @param profile The current {@link Profile} for this session.
     * @param languageCode A valid language code to update.
     * @param alwaysTranslate Whether the specified language should be automatically translated.
     */
    public static void setLanguageAlwaysTranslateState(
            Profile profile, @Nullable String languageCode, boolean alwaysTranslate) {
        TranslateBridgeJni.get()
                .setLanguageAlwaysTranslateState(profile, languageCode, alwaysTranslate);
    }

    /**
     * Update accept language for the current user.
     *
     * @param profile The current {@link Profile} for this session.
     * @param languageCode A valid language code to update.
     * @param add Whether this is an "add" operation or "delete" operation.
     */
    public static void updateUserAcceptLanguages(
            Profile profile, @Nullable String languageCode, boolean add) {
        TranslateBridgeJni.get().updateUserAcceptLanguages(profile, languageCode, add);
    }

    /**
     * Move a language to the given position of the user's accept language.
     *
     * @param profile The current {@link Profile} for this session.
     * @param languageCode A valid language code to set.
     * @param offset The offset from the original position of the language.
     */
    public static void moveAcceptLanguage(Profile profile, String languageCode, int offset) {
        TranslateBridgeJni.get().moveAcceptLanguage(profile, languageCode, offset);
    }

    /**
     * Given an array of language codes, sets the order of the user's accepted languages to match.
     *
     * @param profile The current {@link Profile} for this session.
     * @param codes The new order for the user's accepted languages.
     */
    public static void setLanguageOrder(Profile profile, String[] codes) {
        TranslateBridgeJni.get().setLanguageOrder(profile, codes);
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @param language The language code to check.
     * @return boolean Whether the given string is blocked for translation.
     */
    public static boolean isBlockedLanguage(Profile profile, String language) {
        return TranslateBridgeJni.get().isBlockedLanguage(profile, language);
    }

    /**
     * Sets the blocked state of a given language.
     *
     * @param profile The current {@link Profile} for this session.
     * @param languageCode A valid language code to change.
     * @param blocked Whether to set language blocked.
     */
    public static void setLanguageBlockedState(
            Profile profile, @Nullable String languageCode, boolean blocked) {
        TranslateBridgeJni.get().setLanguageBlockedState(profile, languageCode, blocked);
    }

    /**
     * @param profile The current {@link Profile} for this session.
     * @return Whether the app language prompt has been shown or not.
     */
    public static boolean getAppLanguagePromptShown(Profile profile) {
        return TranslateBridgeJni.get().getAppLanguagePromptShown(profile);
    }

    /** Set the pref indicating the app language prompt has been shown to the user. */
    public static void setAppLanguagePromptShown(Profile profile) {
        TranslateBridgeJni.get().setAppLanguagePromptShown(profile);
    }

    public static void setIgnoreMissingKeyForTesting(boolean ignore) {
        TranslateBridgeJni.get().setIgnoreMissingKeyForTesting(ignore); // IN-TEST
    }

    /**
     * Get current page language.
     *
     * @param tab Tab to get the current language for
     * @return The current language code or empty string if no language detected.
     */
    public static String getCurrentLanguage(Tab tab) {
        return getCurrentLanguage(assertNonNull(tab.getWebContents()));
    }

    /**
     * Get the current page language.
     *
     * @param webContents Web contents to get the current language for
     * @return The current language code or empty string if no language detected.
     */
    public static String getCurrentLanguage(WebContents webContents) {
        return TranslateBridgeJni.get().getCurrentLanguage(webContents);
    }

    /**
     * Get the HTML declared language for the page.
     *
     * @param webContents Web contents to get the HTML language for
     * @return The HTML language code or empty string if no language detected.
     */
    public static String getHtmlLanguage(WebContents webContents) {
        return TranslateBridgeJni.get().getHtmlLanguage(webContents);
    }

    /**
     * Add an observer for translation events.
     *
     * @param webContents WebContents to observe.
     * @param observer Observer.
     * @return Native observer pointer, needed for removeTranslationObserver().
     */
    public static long addTranslationObserver(
            WebContents webContents, TranslationObserver observer) {
        return TranslateBridgeJni.get().addTranslationObserver(webContents, observer);
    }

    /**
     * Remove a previously added TranslationObserver, destroying the native observer.
     *
     * @param webContents WebContents the observer was registered on.
     * @param observerNativePtr Pointer to the native observer object.
     */
    public static void removeTranslationObserver(WebContents webContents, long observerNativePtr) {
        TranslateBridgeJni.get().removeTranslationObserver(webContents, observerNativePtr);
    }

    /** Whether or not the WebContents have been translated. */
    public static boolean isPageTranslated(WebContents webContents) {
        return TranslateBridgeJni.get().isPageTranslated(webContents);
    }

    @NativeMethods
    public interface Natives {
        long addTranslationObserver(
                @JniType("content::WebContents*") WebContents webContents,
                TranslationObserver observer);

        void removeTranslationObserver(
                @JniType("content::WebContents*") WebContents webContents, long observerNativePtr);

        void manualTranslateWhenReady(@JniType("content::WebContents*") WebContents webContents);

        boolean canManuallyTranslate(
                @JniType("content::WebContents*") WebContents webContents, boolean menuLogging);

        boolean shouldShowManualTranslateIph(
                @JniType("content::WebContents*") WebContents webContents);

        boolean isPageTranslated(@JniType("content::WebContents*") WebContents webContents);

        void setPredefinedTargetLanguage(
                @JniType("content::WebContents*") WebContents webContents,
                @JniType("std::string") String targetLanguage,
                boolean shouldAutoTranslate);

        @JniType("std::string")
        String getTargetLanguage(@JniType("Profile*") Profile profile);

        void setDefaultTargetLanguage(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") @Nullable String targetLanguage);

        void resetAcceptLanguages(
                @JniType("Profile*") Profile profile, @JniType("std::string") String defaultLocale);

        void getChromeAcceptLanguages(
                @JniType("Profile*") Profile profile, List<LanguageItem> list);

        @JniType("std::vector<std::string>")
        List<String> getUserAcceptLanguages(@JniType("Profile*") Profile profile);

        @JniType("std::vector<std::string>")
        List<String> getForcedLanguages(@JniType("Profile*") Profile profile);

        @JniType("std::vector<std::string>")
        List<String> getAlwaysTranslateLanguages(@JniType("Profile*") Profile profile);

        @JniType("std::vector<std::string>")
        List<String> getNeverTranslateLanguages(@JniType("Profile*") Profile profile);

        void setLanguageAlwaysTranslateState(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") @Nullable String language,
                boolean alwaysTranslate);

        void updateUserAcceptLanguages(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") @Nullable String language,
                boolean add);

        void moveAcceptLanguage(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") String language,
                int offset);

        void setLanguageOrder(
                @JniType("Profile*") Profile profile,
                @JniType("std::vector<std::string>") String[] codes);

        boolean isBlockedLanguage(
                @JniType("Profile*") Profile profile, @JniType("std::string") String language);

        void setLanguageBlockedState(
                @JniType("Profile*") Profile profile,
                @JniType("std::string") @Nullable String language,
                boolean blocked);

        boolean getAppLanguagePromptShown(@JniType("Profile*") Profile profile);

        void setAppLanguagePromptShown(@JniType("Profile*") Profile profile);

        void setIgnoreMissingKeyForTesting(boolean ignore);

        @JniType("std::string")
        String getCurrentLanguage(@JniType("content::WebContents*") WebContents webContents);

        @JniType("std::string")
        String getHtmlLanguage(@JniType("content::WebContents*") WebContents webContents);
    }
}
