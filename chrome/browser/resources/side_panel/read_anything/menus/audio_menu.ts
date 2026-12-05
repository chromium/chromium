// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './grouped_action_menu.js';
import '../read_aloud/accent_menu.js';
import '../read_aloud/voice_selection_dialog.js';

import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {ToolbarEvent} from '../content/read_anything_types.js';
import type {ShowAtConfigPrefs} from '../content/read_anything_types.js';
import type {AudioBrowserProxy} from '../read_aloud/audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from '../read_aloud/audio_browser_proxy.js';
import {getVoiceDisplayName, getVoiceTitleAndNatureNaming} from '../read_aloud/voice_menu_display.js';
import {HighlightGranularity} from '../read_anything_webui_enums.mojom-webui.js';

import {getHtml} from './audio_menu.html.js';
import type {GroupedActionMenuElement} from './grouped_action_menu.js';
import {SettingsItemType} from './menu_util.js';
import type {MenuGroup, MenuStateItem, ToolbarMenu} from './menu_util.js';

export interface AudioMenuElement {
  $: {
    menu: GroupedActionMenuElement,
  };
}

const VOICE_GROUP_INDEX = 0;
const VOICE_SELECTION_ITEM_INDEX = 0;
const ACCENT_MENU_ITEM_INDEX = 1;

const AudioMenuElementBase = WebUiListenerMixinLit(CrLitElement);

export class AudioMenuElement extends AudioMenuElementBase implements
    ToolbarMenu {
  static get is() {
    return 'audio-menu';
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      highlightGranularity: {type: Number},
      selectedVoice: {type: Object},
      previewVoicePlaying: {type: Object},
      showVoiceSelectionDialog_: {type: Boolean},
      nonModal: {type: Boolean},
      groups_: {type: Array},
      enabledLangs: {type: Array},
      availableVoices: {type: Array},
      localeToDisplayName: {type: Object},
      selectedLang: {type: String},
      showAccentMenuDialog_: {type: Boolean},
    };
  }

  accessor highlightGranularity: HighlightGranularity =
      HighlightGranularity.kOn;
  accessor nonModal: boolean = false;
  accessor enabledLangs: string[] = [];
  accessor availableVoices: SpeechSynthesisVoice[] = [];
  accessor localeToDisplayName: {[lang: string]: string} = {};
  accessor previewVoicePlaying: SpeechSynthesisVoice|null = null;
  accessor selectedLang: string = '';
  accessor selectedVoice: SpeechSynthesisVoice|null = null;
  protected accessor showAccentMenuDialog_: boolean = false;
  protected accessor showVoiceSelectionDialog_: boolean = false;

  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();

  private highlightOptions_: Array<MenuStateItem<HighlightGranularity>> = [
    {
      title: loadTimeData.getString('autoHighlightTitle'),
      data: HighlightGranularity.kOn,
    },
    {
      title: loadTimeData.getString('wordHighlightTitle'),
      data: HighlightGranularity.kWord,
    },
    // TODO: b/444029483 - Don't show the phrase highlighting option on
    // non-English pages, since phrase highlighting only supports English.
    ...(this.audioBrowserProxy_.isPhraseHighlightingEnabled()?[{
      title: loadTimeData.getString('phraseHighlightTitle'),
      data: HighlightGranularity.kPhrase,
    }]: []),
    {
      title: loadTimeData.getString('sentenceHighlightTitle'),
      data: HighlightGranularity.kSentence,
    },
    {
      title: loadTimeData.getString('noHighlightTitle'),
      data: HighlightGranularity.kOff,
    },
  ];

  protected accessor groups_: Array<MenuGroup<HighlightGranularity|string>> =
      this.computeGroups_();

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('highlightGranularity') ||
        changedProperties.has('selectedVoice')) {
      this.groups_ = this.computeGroups_();
    }
  }

  private computeGroups_(): Array<MenuGroup<HighlightGranularity|string>> {
    return [
      {
        header: {
          title: loadTimeData.getString('voiceLabel'),
          separator: false,
        },
        items: [
          {
            title: getVoiceDisplayName(
                getVoiceTitleAndNatureNaming(this.selectedVoice)),
            icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
                'read-anything:voice-selection' :
                'read-anything:voice-selection-old',
            data: 'open-voice-selection-dialog',
            itemType: SettingsItemType.ACTION,
            eventName: 'open-voice-selection-dialog',
            opensDialog: true,
          },
          {
            title: loadTimeData.getString('accentMenuLabel'),
            icon: 'read-anything:translate',
            itemType: SettingsItemType.ACTION,
            data: 'open-accent-menu',
            eventName: 'open-accent-menu',
            opensDialog: true,
          },
        ],
      },
      {
        header: {
          title: loadTimeData.getString('voiceHighlightLabel'),
          separator: true,
        },
        items: this.highlightOptions_,
        eventName: ToolbarEvent.HIGHLIGHT_CHANGE,
        selectedValue: this.highlightGranularity,
      },
    ];
  }

  open(anchor: HTMLElement, showAtConfig?: ShowAtConfigPrefs) {
    this.$.menu.open(anchor, showAtConfig);
  }

  close() {
    this.$.menu.close();
  }

  protected onOpenAccentMenu_() {
    this.showAccentMenuDialog_ = true;
  }

  protected onAccentMenuClose_(event: CustomEvent<void>) {
    event.preventDefault();
    event.stopPropagation();
    this.showAccentMenuDialog_ = false;
    this.focusMenuItem_(ACCENT_MENU_ITEM_INDEX);
  }

  protected onOpenVoiceSelectionDialog_() {
    this.showVoiceSelectionDialog_ = true;
    this.fire(ToolbarEvent.VOICE_MENU_OPEN);
  }

  protected onVoiceSelectionDialogClose_(event: CustomEvent<void>) {
    event.preventDefault();
    event.stopPropagation();
    this.showVoiceSelectionDialog_ = false;
    this.fire(ToolbarEvent.VOICE_MENU_CLOSE);
    this.focusMenuItem_(VOICE_SELECTION_ITEM_INDEX);
  }

  private focusMenuItem_(itemIndex: number) {
    this.updateComplete.then(() => {
      this.$.menu.focusItem(VOICE_GROUP_INDEX, itemIndex);
    });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'audio-menu': AudioMenuElement;
  }
}

customElements.define(AudioMenuElement.is, AudioMenuElement);
