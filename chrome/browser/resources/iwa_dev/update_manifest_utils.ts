// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ComboboxOption} from './combobox.js';
import type {ChannelMetadata, VersionEntry} from './iwa_dev.mojom-webui.js';

export const DEFAULT_UPDATE_CHANNEL = 'default';

function compareVersions(v1: string, v2: string): number {
  return v1.localeCompare(v2, undefined, {numeric: true, sensitivity: 'base'});
}

export function getSortedChannelOptions(channels: ChannelMetadata[]):
    ComboboxOption[] {
  return [...channels]
      .sort((a, b) => {
        if (a.channel === b.channel) {
          return 0;
        }
        if (a.channel === DEFAULT_UPDATE_CHANNEL) {
          return -1;
        }
        if (b.channel === DEFAULT_UPDATE_CHANNEL) {
          return 1;
        }
        return a.channel.localeCompare(b.channel);
      })
      .map(item => {
        return {
          value: item.channel,
          label: item.displayName || item.channel,
        };
      });
}

export function getFilteredSortedVersions(
    versions: VersionEntry[], channel: string): VersionEntry[] {
  return versions.filter(v => v.channels.includes(channel))
      .sort((a, b) => compareVersions(b.version, a.version));
}
