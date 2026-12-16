/*
 * Copyright 2023 Google LLC.
 * Copyright (c) Microsoft Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 */

/**
 * @fileoverview Utility functions for the Network module.
 */
import type {Protocol} from 'devtools-protocol';

import {
  InvalidArgumentException,
  UnableToSetCookieException,
} from '../../../protocol/ErrorResponse.js';
import {
  type GoogNetwork,
  type GoogStorage,
  Network,
} from '../../../protocol/protocol.js';
import {base64ToString} from '../../../utils/base64.js';

export function computeHeadersSize(headers: Network.Header[]): number {
  const requestHeaders = headers.reduce((acc, header) => {
    return `${acc}${header.name}: ${header.value.value}\r\n`;
  }, '');

  return new TextEncoder().encode(requestHeaders).length;
}

export function stringToBase64(str: string): string {
  return typedArrayToBase64(new TextEncoder().encode(str));
}

function typedArrayToBase64(typedArray: Uint8Array): string {
  // chunkSize should be less V8 limit on number of arguments!
  // https://github.com/v8/v8/blob/d3de848bea727518aee94dd2fd42ba0b62037a27/src/objects/code.h#L444
  const chunkSize = 65534;
  const chunks = [];

  for (let i = 0; i < typedArray.length; i += chunkSize) {
    const chunk = typedArray.subarray(i, i + chunkSize);
    chunks.push(String.fromCodePoint.apply(null, chunk as unknown as number[]));
  }

  const binaryString = chunks.join('');
  return btoa(binaryString);
}

/** Converts from CDP Network domain headers to BiDi network headers. */
export function bidiNetworkHeadersFromCdpNetworkHeaders(
  headers?: Protocol.Network.Headers,
): Network.Header[] {
  if (!headers) {
    return [];
  }

  return Object.entries(headers).flatMap(([name, value]) =>
    value.split('\n').map((headerValue) => ({
      name,
      value: {
        type: 'string',
        value: headerValue,
      },
    })),
  );
}

/** Merges two CDP header maps case-insensitively without mutating inputs. */
export function mergeCdpNetworkHeaders(
  base?: Protocol.Network.Headers,
  extra?: Protocol.Network.Headers,
): Protocol.Network.Headers | undefined {
  if (!base && !extra) {
    return undefined;
  }

  const result: Protocol.Network.Headers = {};
  const extraLowerKeys = new Set(
    Object.keys(extra ?? {}).map((key) => key.toLowerCase()),
  );
  for (const [key, value] of Object.entries(base ?? {})) {
    if (!extraLowerKeys.has(key.toLowerCase())) {
      result[key] = value;
    }
  }
  for (const [key, value] of Object.entries(extra ?? {})) {
    result[key] = value;
  }
  return result;
}

/** Converts from CDP Fetch domain headers to BiDi network headers. */
export function bidiNetworkHeadersFromCdpNetworkHeadersEntries(
  headers?: Protocol.Fetch.HeaderEntry[],
): Network.Header[] {
  if (!headers) {
    return [];
  }

  return headers.map(({name, value}) => ({
    name,
    value: {
      type: 'string',
      value,
    },
  }));
}

/** Converts from Bidi network headers to CDP Network domain headers. */
export function cdpNetworkHeadersFromBidiNetworkHeaders(
  headers?: Network.Header[],
): Protocol.Network.Headers | undefined {
  if (headers === undefined) {
    return undefined;
  }

  return headers.reduce((result, header) => {
    // TODO: Distinguish between string and bytes?
    result[header.name] = header.value.value;
    return result;
  }, {} as Protocol.Network.Headers);
}

/** Converts from CDP Fetch domain header entries to Bidi network headers. */
export function bidiNetworkHeadersFromCdpFetchHeaders(
  headers?: Protocol.Fetch.HeaderEntry[],
): Network.Header[] {
  if (!headers) {
    return [];
  }

  return headers.map(({name, value}) => ({
    name,
    value: {
      type: 'string',
      value,
    },
  }));
}

/** Converts from Bidi network headers to CDP Fetch domain header entries. */
export function cdpFetchHeadersFromBidiNetworkHeaders(
  headers?: Network.Header[],
): Protocol.Fetch.HeaderEntry[] | undefined {
  if (headers === undefined) {
    return undefined;
  }

  return headers.map(({name, value}) => ({
    name,
    value: value.value,
  }));
}

export function networkHeaderFromCookieHeaders(
  headers?: Network.CookieHeader[],
): Network.Header | undefined {
  if (headers === undefined) {
    return undefined;
  }

  const value = headers
    .map((cookie) => `${cookie.name}=${deserializeByteValue(cookie.value)}`)
    .join(';');

  return {
    name: 'Cookie',
    value: {
      type: 'string',
      value,
    },
  };
}

const SAME_SITE_HEADER_VALUES: Record<string, string> = {
  strict: 'Strict',
  lax: 'Lax',
  none: 'None',
};

/** Converts a BiDi SetCookieHeader into a `Set-Cookie` response header. */
export function setCookieHeaderFromBidiSetCookieHeader(
  cookie: Network.SetCookieHeader,
): Network.Header {
  const parts = [`${cookie.name}=${deserializeByteValue(cookie.value)}`];
  if (cookie.domain !== undefined) {
    parts.push(`Domain=${cookie.domain}`);
  }
  if (cookie.path !== undefined) {
    parts.push(`Path=${cookie.path}`);
  }
  if (cookie.expiry !== undefined) {
    parts.push(`Expires=${cookie.expiry}`);
  }
  if (cookie.maxAge !== undefined) {
    parts.push(`Max-Age=${cookie.maxAge}`);
  }
  if (cookie.secure) {
    parts.push('Secure');
  }
  if (cookie.httpOnly) {
    parts.push('HttpOnly');
  }
  if (cookie.sameSite !== undefined) {
    const sameSiteValue = SAME_SITE_HEADER_VALUES[cookie.sameSite];
    if (sameSiteValue !== undefined) {
      parts.push(`SameSite=${sameSiteValue}`);
    }
  }
  return {
    name: 'Set-Cookie',
    value: {
      type: 'string',
      value: parts.join(';'),
    },
  };
}

/** Converts from Bidi auth action to CDP auth challenge response. */
export function cdpAuthChallengeResponseFromBidiAuthContinueWithAuthAction(
  action: 'default' | 'cancel' | 'provideCredentials',
): 'Default' | 'CancelAuth' | 'ProvideCredentials' {
  switch (action) {
    case 'default':
      return 'Default';
    case 'cancel':
      return 'CancelAuth';
    case 'provideCredentials':
      return 'ProvideCredentials';
  }
}

/**
 * Converts from CDP Network domain cookie to BiDi network cookie.
 * * https://chromedevtools.github.io/devtools-protocol/tot/Network/#type-Cookie
 * * https://w3c.github.io/webdriver-bidi/#type-network-Cookie
 */
export function cdpToBiDiCookie(
  cookie: Protocol.Network.Cookie,
): GoogNetwork.Cookie {
  const result: GoogNetwork.Cookie = {
    name: cookie.name,
    value: {type: 'string', value: cookie.value},
    domain: cookie.domain,
    path: cookie.path,
    size: cookie.size,
    httpOnly: cookie.httpOnly,
    secure: cookie.secure,
    sameSite:
      cookie.sameSite === undefined
        ? Network.SameSite.Default
        : sameSiteCdpToBiDi(cookie.sameSite),
    ...(cookie.expires >= 0 ? {expiry: Math.round(cookie.expires)} : undefined),
  };

  // Extending with CDP-specific properties with `goog:` prefix.
  result[`goog:session`] = cookie.session;
  result[`goog:priority`] = cookie.priority;
  result[`goog:sourceScheme`] = cookie.sourceScheme;
  result[`goog:sourcePort`] = cookie.sourcePort;
  if (cookie.partitionKey !== undefined) {
    result[`goog:partitionKey`] = cookie.partitionKey;
  }
  if (cookie.partitionKeyOpaque !== undefined) {
    result[`goog:partitionKeyOpaque`] = cookie.partitionKeyOpaque;
  }
  return result;
}

/**
 * Decodes a byte value to a string.
 * @param {Network.BytesValue} value
 * @return {string}
 */
export function deserializeByteValue(value: Network.BytesValue): string {
  if (value.type === 'base64') {
    return base64ToString(value.value);
  }
  return value.value;
}

/**
 * Converts from BiDi set network cookie params to CDP Network domain cookie.
 * * https://w3c.github.io/webdriver-bidi/#type-network-Cookie
 * * https://chromedevtools.github.io/devtools-protocol/tot/Network/#type-CookieParam
 */
export function bidiToCdpCookie(
  params: GoogStorage.SetCookieParameters,
  partitionKey: GoogStorage.PartitionKey,
): Protocol.Network.CookieParam {
  if (
    partitionKey['goog:hasCrossSiteAncestor'] !== undefined &&
    partitionKey.sourceOrigin === undefined &&
    params.cookie['goog:partitionKey'] === undefined
  ) {
    // CDP requires `topLevelSite` whenever `partitionKey` is set.
    throw new UnableToSetCookieException(
      'Cannot set goog:hasCrossSiteAncestor without sourceOrigin.',
    );
  }

  const deserializedValue = deserializeByteValue(params.cookie.value);
  const sameSite =
    params.cookie.sameSite === undefined
      ? undefined
      : sameSiteBiDiToCdp(params.cookie.sameSite);
  const result: Protocol.Network.CookieParam = {
    name: params.cookie.name,
    value: deserializedValue,
    domain: params.cookie.domain,
    path: params.cookie.path ?? '/',
    secure: params.cookie.secure ?? false,
    httpOnly: params.cookie.httpOnly ?? false,
    ...(partitionKey.sourceOrigin !== undefined && {
      partitionKey: {
        // Default to same-site ancestor unless overridden by BiDi+ extension.
        hasCrossSiteAncestor:
          partitionKey['goog:hasCrossSiteAncestor'] ?? false,
        // CDP's `partitionKey.topLevelSite` is the BiDi's `partition.sourceOrigin`.
        topLevelSite: partitionKey.sourceOrigin,
      },
    }),
    ...(params.cookie.expiry !== undefined && {
      expires: params.cookie.expiry,
    }),
    ...(sameSite === undefined ? {} : {sameSite}),
  };

  // Extending with CDP-specific properties with `goog:` prefix.
  if (params.cookie[`goog:url`] !== undefined) {
    result.url = params.cookie[`goog:url`];
  }
  if (params.cookie[`goog:priority`] !== undefined) {
    result.priority = params.cookie[`goog:priority`];
  }
  if (params.cookie[`goog:sourceScheme`] !== undefined) {
    result.sourceScheme = params.cookie[`goog:sourceScheme`];
  }
  if (params.cookie[`goog:sourcePort`] !== undefined) {
    result.sourcePort = params.cookie[`goog:sourcePort`];
  }
  if (params.cookie[`goog:partitionKey`] !== undefined) {
    result.partitionKey = params.cookie[`goog:partitionKey`];
  }

  return result;
}

function sameSiteCdpToBiDi(
  sameSite: Protocol.Network.CookieSameSite,
): Network.SameSite {
  switch (sameSite) {
    case 'Strict':
      return Network.SameSite.Strict;
    case 'None':
      return Network.SameSite.None;
    case 'Lax':
      return Network.SameSite.Lax;
    default:
      return Network.SameSite.Default;
  }
}

export function sameSiteBiDiToCdp(
  sameSite: Network.SameSite,
): Protocol.Network.CookieSameSite | undefined {
  switch (sameSite) {
    case Network.SameSite.None:
      return 'None';
    case Network.SameSite.Strict:
      return 'Strict';
    case Network.SameSite.Default:
      // Omit `sameSite` so CDP stores an unspecified (browser-default) cookie.
      return undefined;
    case Network.SameSite.Lax:
      return 'Lax';
  }
  throw new InvalidArgumentException(`Unknown 'sameSite' value ${sameSite}`);
}
/**
 * Returns true if the given protocol is special.
 * Special protocols are those that have a default port.
 *
 * Example inputs: 'http', 'http:'
 *
 * @see https://url.spec.whatwg.org/#special-scheme
 */
export function isSpecialScheme(protocol: string): boolean {
  return ['ftp', 'file', 'http', 'https', 'ws', 'wss'].includes(
    protocol.replace(/:$/, ''),
  );
}

export interface ParsedUrlPattern {
  protocol?: string;
  hostname?: string;
  port?: string;
  pathname?: string;
  search?: string;
}

function getScheme(url: URL) {
  return url.protocol.replace(/:$/, '');
}

/** Matches the given URLPattern against the given URL. */
export function matchUrlPattern(
  pattern: ParsedUrlPattern,
  url: string,
): boolean {
  // Roughly https://w3c.github.io/webdriver-bidi/#match-url-pattern
  // plus some differences based on the URL parsing methods.
  const parsedUrl = new URL(url);

  if (
    pattern.protocol !== undefined &&
    pattern.protocol !== getScheme(parsedUrl)
  ) {
    return false;
  }

  if (
    pattern.hostname !== undefined &&
    pattern.hostname !== parsedUrl.hostname
  ) {
    return false;
  }

  if (pattern.port !== undefined && pattern.port !== parsedUrl.port) {
    return false;
  }

  if (
    pattern.pathname !== undefined &&
    pattern.pathname !== parsedUrl.pathname
  ) {
    return false;
  }

  if (pattern.search !== undefined && pattern.search !== parsedUrl.search) {
    return false;
  }

  return true;
}

export function bidiBodySizeFromCdpPostDataEntries(
  entries: Protocol.Network.PostDataEntry[],
): number {
  let size = 0;
  for (const entry of entries) {
    size += atob(entry.bytes ?? '').length;
  }

  return size;
}

export function getTiming(
  timing: number | undefined,
  offset: number = 0,
): number {
  if (!timing) {
    return 0;
  }
  if (timing <= 0 || timing + offset <= 0) {
    return 0;
  }

  return timing + offset;
}
