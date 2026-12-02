// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/theme_color_picker/theme_color_picker.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_input/cr_input.js';
import 'chrome://resources/cr_elements/cr_profile_avatar_selector/cr_profile_avatar_selector.js';
import 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import 'chrome://resources/cr_elements/icons.html.js';
import 'chrome://resources/cr_elements/policy/cr_policy_indicator.js';
import '/strings.m.js';

import {ColorChangeUpdater} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrInputElement} from 'chrome://resources/cr_elements/cr_input/cr_input.js';
import type {AvatarIcon} from 'chrome://resources/cr_elements/cr_profile_avatar_selector/cr_profile_avatar_selector.js';
import type {CrViewManagerElement} from 'chrome://resources/cr_elements/cr_view_manager/cr_view_manager.js';
import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {WebUiListenerMixinLit} from 'chrome://resources/cr_elements/web_ui_listener_mixin_lit.js';
import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './profile_customization_app.css.js';
import {getHtml} from './profile_customization_app.html.js';
import type {ProfileCustomizationBrowserProxy, ProfileInfo} from './profile_customization_browser_proxy.js';
import {ProfileCustomizationBrowserProxyImpl, ProfileCustomizationStyle} from './profile_customization_browser_proxy.js';


export interface ProfileCustomizationAppElement {
  $: {
    doneButton: CrButtonElement,
    nameInput: CrInputElement,
    title: HTMLElement,
    viewManager: CrViewManagerElement,
  };
}

const ProfileCustomizationAppElementBase =
    WebUiListenerMixinLit(I18nMixinLit(CrLitElement));

export class ProfileCustomizationAppElement extends
    ProfileCustomizationAppElementBase {
  static get is() {
    return 'profile-customization-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /** Whether the account is managed (Enterprise). */
      isManaged_: {
        type: Boolean,
      },

      /** Local profile name, editable by user input. */
      profileName_: {
        type: String,
      },

      /** URL for the profile picture. */
      pictureUrl_: {type: String},

      /** Welcome title for the bubble. */
      welcomeTitle_: {type: String},

      /** List of available profile icon URLs and labels. */
      availableIcons_: {type: Array},

      /** The currently selected profile avatar, if any. */
      selectedAvatar_: {type: Object},

      /** Exposed to CSS as 'is-refreshed-ui_'. */
      isRefreshedUI_: {type: Boolean, reflect: true},

      hasEnterpriseLabel: {type: Boolean},
    };
  }

  protected accessor isManaged_: boolean = false;
  protected accessor hasEnterpriseLabel: boolean = false;
  protected accessor profileName_: string = '';
  protected accessor pictureUrl_: string = '';
  protected accessor welcomeTitle_: string = '';
  protected accessor availableIcons_: AvatarIcon[] = [];
  protected accessor selectedAvatar_: AvatarIcon|null = null;
  private confirmedAvatar_: AvatarIcon|null = null;
  private style_: ProfileCustomizationStyle =
      loadTimeData.getInteger('profileCustomizationStyle');
  protected accessor isRefreshedUI_: boolean =
      loadTimeData.getBoolean('isRefreshedUI');
  private profileCustomizationBrowserProxy_: ProfileCustomizationBrowserProxy =
      ProfileCustomizationBrowserProxyImpl.getInstance();

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    ColorChangeUpdater.forDocument().start();
    // profileName_ is only set now, because it triggers a validation of the
    // input which crashes if it's done too early.
    if (!this.isStyle_(ProfileCustomizationStyle.SIGNED_OUT_PROFILE_CREATION)) {
      this.profileName_ = loadTimeData.getString('profileName');
    }
    this.addWebUiListener(
        'on-profile-info-changed',
        (info: ProfileInfo) => this.setProfileInfo_(info));
    this.addWebUiListener(
        'on-available-icons-changed',
        (icons: AvatarIcon[]) => this.setAvailableIcons_(icons));
    this.profileCustomizationBrowserProxy_.initialized().then(
        info => this.setProfileInfo_(info));
    if (this.shouldShowCustomizeAvatar_()) {
      this.profileCustomizationBrowserProxy_.getAvailableIcons().then(
          icons => this.setAvailableIcons_(icons));
    }
  }

  /**
   * Called when the Done button is clicked. Sends the profile name back to
   * native.
   */
  protected onDoneCustomizationClick_() {
    this.profileCustomizationBrowserProxy_.done(this.profileName_);
  }

  protected isDoneButtonDisabled_(): boolean {
    return !this.profileName_ || !this.$.nameInput.validate();
  }

  // Whether the page is in the given `style`.
  private isStyle_(style: ProfileCustomizationStyle): boolean {
    return this.style_ === style;
  }

  private setProfileInfo_(profileInfo: ProfileInfo) {
    this.style.setProperty(
        '--header-background-color', profileInfo.backgroundColor);
    this.pictureUrl_ = profileInfo.pictureUrl;
    this.isManaged_ = profileInfo.isManaged;
    this.hasEnterpriseLabel = profileInfo.hasEnterpriseLabel;
    this.welcomeTitle_ =
        this.isStyle_(ProfileCustomizationStyle.SIGNED_OUT_PROFILE_CREATION) ?
        this.i18n('signedOutProfileCreationTitle') :
        this.i18n('profileCustomizationTitle');
  }

  protected getNameInputPlaceHolder_(): string {
    return this.isRefreshedUI_ ?
        '' :
        this.i18n('profileCustomizationInputPlaceholder');
  }

  // The secondary button reads "Skip", "Delete profile" or "Cancel" depending
  // on the style.
  protected getSecondaryButtonLabel_(): string {
    switch (this.style_) {
      case ProfileCustomizationStyle.SIGNED_IN_PROFILE_CREATION:
        return this.i18n('profileCustomizationSkipLabel');
      case ProfileCustomizationStyle.SIGNED_OUT_PROFILE_CREATION:
        return this.i18n('profileCustomizationDeleteProfileLabel');
      case ProfileCustomizationStyle.EDIT_PROFILE:
        return this.i18n('profileCustomizationCancelLabel');
      default:
        assertNotReachedCase(this.style_);
    }
  }

  // Whether the "edit" button on the avatar, which opens the avatar selection
  // view, is shown. It takes priority over the work badge of managed profiles.
  protected shouldShowCustomizeAvatar_(): boolean {
    return this.isStyle_(
               ProfileCustomizationStyle.SIGNED_OUT_PROFILE_CREATION) ||
        this.isStyle_(ProfileCustomizationStyle.EDIT_PROFILE);
  }

  // In signed-out profile creation, the secondary button deletes the profile
  // being created. Otherwise, it closes the page without saving the profile
  // name.
  protected onSecondaryButtonClick_() {
    if (this.isStyle_(ProfileCustomizationStyle.SIGNED_OUT_PROFILE_CREATION)) {
      this.profileCustomizationBrowserProxy_.deleteProfile();
      return;
    }
    this.profileCustomizationBrowserProxy_.skip();
  }

  protected onCustomizeAvatarClick_() {
    assert(this.shouldShowCustomizeAvatar_());
    this.$.viewManager.switchView('selectAvatarDialog');
  }

  private setAvailableIcons_(icons: AvatarIcon[]) {
    // If there is no selectedAvatar_ yet, get it from the icons list.
    // Setting all the icons in availableIcons_ as not selected so the only
    // source of truth for the currently selected icon is selectedAvatar_ and
    // there is only one icon marked as selected.
    icons.forEach((icon, index) => {
      if (icon.selected) {
        icons[index]!.selected = false;
        this.confirmedAvatar_ = icons[index]!;
        if (!this.selectedAvatar_) {
          this.selectedAvatar_ = icons[index]!;
        }
      }
    });
    this.availableIcons_ = icons;
  }

  protected onSelectAvatarConfirmClick_() {
    assert(this.shouldShowCustomizeAvatar_());
    assert(this.selectedAvatar_);
    if (this.selectedAvatar_.isGaiaAvatar) {
      // The Google Account picture (offered to signed-in profiles) is not a
      // default avatar index.
      this.profileCustomizationBrowserProxy_.setGaiaPictureAsAvatar();
    } else {
      this.profileCustomizationBrowserProxy_.setAvatarIcon(
          this.selectedAvatar_.index);
    }
    this.confirmedAvatar_ = this.selectedAvatar_;
    this.closeSelectAvatar_();
  }

  protected onSelectAvatarBackClick_() {
    assert(this.shouldShowCustomizeAvatar_());
    this.closeSelectAvatar_();
    this.selectedAvatar_ = this.confirmedAvatar_;
  }

  private closeSelectAvatar_() {
    this.$.viewManager.switchView('customizeDialog');
  }

  protected onNameInputBlur_() {
    this.$.nameInput.validate();
  }

  protected onProfileNameValueChanged_(e: CustomEvent<{value: string}>) {
    this.profileName_ = e.detail.value;
  }

  protected onSelectedAvatarChanged_(e: CustomEvent<{value: AvatarIcon}>) {
    this.selectedAvatar_ = e.detail.value;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'profile-customization-app': ProfileCustomizationAppElement;
  }
}

customElements.define(
    ProfileCustomizationAppElement.is, ProfileCustomizationAppElement);
