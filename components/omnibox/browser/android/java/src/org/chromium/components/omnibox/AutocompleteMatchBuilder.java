// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.omnibox;

import androidx.collection.ArraySet;

import org.chromium.chrome.browser.omnibox.MatchClassificationStyle;
import org.chromium.components.omnibox.AutocompleteMatch.MatchClassification;
import org.chromium.components.omnibox.SuggestTemplateInfoProto.SuggestTemplateInfo.IconType;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/**
 * Utility class for all omnibox suggestions related tests that aids constructing of Omnibox
 * Suggestions.
 */
public class AutocompleteMatchBuilder {
    // Fields below directly represent fields used in AutocompleteMatch.java.
    private @OmniboxSuggestionType int mType;
    private Set<Integer> mSubtypes;
    private boolean mIsSearchType;
    private @OmniboxSuggestionKind int mSuggestionKind;
    private int mIconType;
    private String mDisplayText;
    private List<MatchClassification> mDisplayTextClassifications;
    private String mDescription;
    private List<MatchClassification> mDescriptionClassifications;
    private String mFillIntoEdit;
    private GURL mUrl;
    private GURL mImageUrl;
    private String mImageDominantColor;
    private int mTransition;
    private boolean mIsDeletable;
    private @StarterPackId int mStarterPackId;
    private String mPostContentType;
    private byte[] mPostData;
    private int mGroupId;
    private byte[] mClipboardImageData;
    private boolean mHasTabMatch;
    private int mAndroidTabId;
    private List<OmniboxAction> mActions;
    private OmniboxAction mTakeoverAction;
    private boolean mAllowedToBeDefaultMatch;
    private String mInlineAutocompletion;
    private String mAdditionalText;
    private String mTabGroupUuid;
    private String mAssociatedKeyword;
    private byte[] mSerializedSuggestTemplate;
    private @DocumentType int mDocumentType;
    private boolean mIsExtensionMatch;
    private String mVectorIconName;
    private String mBookmarkVectorIconName;

    /**
     * Create a suggestion builder for a search suggestion.
     *
     * @return Omnibox suggestion builder that can be further refined by the user.
     */
    public static AutocompleteMatchBuilder searchWithType(@OmniboxSuggestionType int type) {
        return new AutocompleteMatchBuilder(type)
                .setIsSearch(true)
                .setDisplayText("Placeholder Suggestion")
                .setDescription("Placeholder Description")
                .setUrl(JUnitTestGURLs.SEARCH_URL);
    }

    public AutocompleteMatchBuilder(@OmniboxSuggestionType int type) {
        reset();
        mType = type;
    }

    public AutocompleteMatchBuilder() {
        this(AutocompleteMatch.INVALID_TYPE);
    }

    /** Reset the Builder to its default state. */
    public void reset() {
        mType = AutocompleteMatch.INVALID_TYPE;
        mSubtypes = new ArraySet<>();
        mIsSearchType = false;
        mSuggestionKind = OmniboxSuggestionKind.SEARCH;
        mDisplayText = null;
        mDisplayTextClassifications = new ArrayList<>();
        mDescription = null;
        mDescriptionClassifications = new ArrayList<>();
        mFillIntoEdit = "";
        mUrl = GURL.emptyGURL();
        mImageUrl = GURL.emptyGURL();
        mImageDominantColor = null;
        mTransition = 0;
        mIsDeletable = false;
        mStarterPackId = StarterPackId.NONE;
        mPostContentType = null;
        mPostData = null;
        mGroupId = AutocompleteMatch.INVALID_GROUP;
        mClipboardImageData = null;
        mHasTabMatch = false;
        mAndroidTabId = 0;
        mActions = null;
        mTakeoverAction = null;
        mAllowedToBeDefaultMatch = false;
        mInlineAutocompletion = null;
        mAdditionalText = null;
        mTabGroupUuid = null;
        mAssociatedKeyword = null;
        mSerializedSuggestTemplate = null;
        mDocumentType = DocumentType.NONE;
        mIsExtensionMatch = false;
        mVectorIconName = "";
        mBookmarkVectorIconName = "";

        mDisplayTextClassifications.add(new MatchClassification(0, MatchClassificationStyle.NONE));
        mDescriptionClassifications.add(new MatchClassification(0, MatchClassificationStyle.NONE));
    }

    /**
     * Construct AutocompleteMatch from user set parameters. Default/fallback values for not
     * explicitly initialized fields are supplied by the builder.
     *
     * @return New AutocompleteMatch.
     */
    public AutocompleteMatch build() {
        return new AutocompleteMatch(
                mType,
                mSubtypes,
                mIsSearchType,
                mSuggestionKind,
                mIconType,
                mTransition,
                mDisplayText,
                mDisplayTextClassifications,
                mDescription,
                mDescriptionClassifications,
                mFillIntoEdit,
                mUrl,
                mImageUrl,
                mImageDominantColor,
                mIsDeletable,
                mStarterPackId,
                mPostContentType,
                mPostData,
                mGroupId,
                /* swapContentsAndDescription= */ false,
                mClipboardImageData,
                mHasTabMatch,
                mAndroidTabId,
                mActions,
                mTakeoverAction,
                mAllowedToBeDefaultMatch,
                mInlineAutocompletion,
                mAdditionalText,
                mTabGroupUuid,
                mAssociatedKeyword,
                mSerializedSuggestTemplate,
                mDocumentType,
                mIsExtensionMatch,
                mVectorIconName,
                mBookmarkVectorIconName);
    }

    /**
     * @param transition PageTransition value to be used with the built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setTransition(int transition) {
        mTransition = transition;
        return this;
    }

    /**
     * @param text Display text to be used with the built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setDisplayText(String text) {
        mDisplayText = text;
        return this;
    }

    /**
     * @param text Description text to be used with the built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setDescription(String text) {
        mDescription = text;
        return this;
    }

    /**
     * @param classifications Classifications of the description text.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setDescriptionClassifications(
            List<MatchClassification> classifications) {
        mDescriptionClassifications = classifications;
        return this;
    }

    /**
     * @param text The text to replace the Omnibox content with.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setFillIntoEdit(String text) {
        mFillIntoEdit = text;
        return this;
    }

    /**
     * @param id Group Id for newly built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setGroupId(int id) {
        mGroupId = id;
        return this;
    }

    /**
     * @param type Post content type to set for this suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setPostContentType(String type) {
        mPostContentType = type;
        return this;
    }

    /**
     * @param data Post data to set for this suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setPostData(byte[] data) {
        mPostData = data;
        return this;
    }

    /**
     * @param url URL for the built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setUrl(GURL url) {
        mUrl = url;
        return this;
    }

    /**
     * @param url Image URL for the built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setImageUrl(GURL url) {
        mImageUrl = url;
        return this;
    }

    /**
     * @param color Image dominant color to set for built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setImageDominantColor(String color) {
        mImageDominantColor = color;
        return this;
    }

    /**
     * @param isSearch Whether built suggestion is a search suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setIsSearch(boolean isSearch) {
        mIsSearchType = isSearch;
        mSuggestionKind =
                isSearch ? OmniboxSuggestionKind.SEARCH : OmniboxSuggestionKind.NAVIGATION;
        return this;
    }

    /**
     * @param type Accessibility type for TalkBack announcements.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setSuggestionKind(@OmniboxSuggestionKind int kind) {
        mSuggestionKind = kind;
        return this;
    }

    /**
     * @param iconType The icon type to apply to newly built suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setIconType(IconType iconType) {
        mIconType = iconType.getNumber();
        return this;
    }

    /**
     * @param answer The type of answer in the Omnibox suggestion.
     * @return Omnibox suggestion builder.
     */

    /**
     * @param clipboardImageData Image data to set for this suggestion.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setClipboardImageData(byte[] clipboardImageData) {
        mClipboardImageData = clipboardImageData;
        return this;
    }

    /**
     * @param hasTabMatch Whether built suggestion has tab match.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setHasTabMatch(boolean hasTabMatch) {
        mHasTabMatch = hasTabMatch;
        return this;
    }

    /**
     * @param androidTabId Android Tab ID for the matching tab.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setAndroidTabId(int androidTabId) {
        mAndroidTabId = androidTabId;
        return this;
    }

    /**
     * @param type Suggestion type.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setType(@OmniboxSuggestionType int type) {
        mType = type;
        return this;
    }

    /**
     * @param subtype Suggestion subtype.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder addSubtype(int subtype) {
        mSubtypes.add(subtype);
        return this;
    }

    /**
     * @param actions List of actions to add to the AutocompleteMatch.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setActions(List<OmniboxAction> actions) {
        mActions = actions;
        return this;
    }

    /**
     * @param takeoverAction Takeover action to set on the AutocompleteMatch.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setTakeoverAction(OmniboxAction takeoverAction) {
        mTakeoverAction = takeoverAction;
        return this;
    }

    /**
     * @param isDeletable Whether the match should be made deletable.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setDeletable(boolean isDeletable) {
        mIsDeletable = isDeletable;
        return this;
    }

    /**
     * @param starterPackId The starter pack engine id.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setStarterPackId(@StarterPackId int starterPackId) {
        mStarterPackId = starterPackId;
        return this;
    }

    /**
     * @param allowedToBeDefaultMatch Whether the match is allowed to be the default match.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setAllowedToBeDefaultMatch(boolean allowedToBeDefaultMatch) {
        mAllowedToBeDefaultMatch = allowedToBeDefaultMatch;
        return this;
    }

    /**
     * @param inlineAutocompletion The inline autocompletion to display after the user's input in
     *     the omnibox.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setInlineAutocompletion(String inlineAutocompletion) {
        mInlineAutocompletion = inlineAutocompletion;
        return this;
    }

    /**
     * @param additionalText This string is displayed adjacent to the omnibox if this match is the
     *     default.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setAdditionalText(String additionalText) {
        mAdditionalText = additionalText;
        return this;
    }

    /**
     * @param tabGroupUuid Matching tab group's uuid.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setTabGroupUuid(String tabGroupUuid) {
        mTabGroupUuid = tabGroupUuid;
        return this;
    }

    /**
     * @param associatedKeyword Associated keyword.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setAssociatedKeyword(String associatedKeyword) {
        mAssociatedKeyword = associatedKeyword;
        return this;
    }

    /**
     * @param serializedSuggestTemplate Serialized SuggestTemplateInfo proto.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setSerializedSuggestTemplate(byte[] serializedSuggestTemplate) {
        mSerializedSuggestTemplate = serializedSuggestTemplate;
        return this;
    }

    /**
     * @param documentType DocumentType to set.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setDocumentType(@DocumentType int documentType) {
        mDocumentType = documentType;
        return this;
    }

    /**
     * @param isExtensionMatch Whether the suggestion represents an extension match.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setIsExtensionMatch(boolean isExtensionMatch) {
        mIsExtensionMatch = isExtensionMatch;
        return this;
    }

    /**
     * @param vectorIconName Name of the native vector icon for the suggestion.
     * @param bookmarkVectorIconName Name of the native vector icon when the suggestion is
     *     bookmarked.
     * @return Omnibox suggestion builder.
     */
    public AutocompleteMatchBuilder setVectorIconNames(
            String vectorIconName, String bookmarkVectorIconName) {
        mVectorIconName = vectorIconName;
        mBookmarkVectorIconName = bookmarkVectorIconName;
        return this;
    }
}
