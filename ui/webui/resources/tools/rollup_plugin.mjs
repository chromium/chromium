// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Plugin for rollup to correctly resolve resources.
 */
import * as assert from 'node:assert';
import * as fs from 'node:fs';
import * as path from 'node:path';

function normalizeSlashes(filepath) {
  return filepath.replace(/\\/gi, '/');
}

function relativePath(from, to) {
  return normalizeSlashes(path.relative(from, to));
}

function joinPaths(a, b) {
  return normalizeSlashes(path.join(a, b));
}

function isBareModuleSpecifier(specifier) {
  return !specifier.startsWith('/') && !specifier.startsWith('./') &&
      !specifier.startsWith('../') && !specifier.includes('://');
}

/**
 * Determines the path to |source| from the root directory based on the origin
 * of the request for it. For example, if ../a/b.js is requested from
 * c/d/e/f.js, the returned path will be c/d/a/b.js.
 * @param {string} origin The origin of the request.
 * @param {string} source The requested resource
 * @return {string} Path to source from the root directory.
 */
function combinePaths(origin, source) {
  const originDir = origin ? path.dirname(origin) : '';
  return normalizeSlashes(path.normalize(path.join(originDir, source)));
}

/**
 * Returns true if an `external_paths` entry (`specifier|filePath`) maps an
 * exact file path rather than a directory/URL prefix.
 * @param {string} specifier
 * @param {string} filePath
 * @return {boolean}
 */
function isExactFilePath(specifier, filePath) {
  if (specifier.endsWith('/') || normalizeSlashes(filePath).endsWith('/')) {
    return false;
  }
  // Extract pathname for URLs so dots in hostnames (e.g.
  // 'chrome://webui-toolbar.top-chrome') are not treated as file extensions.
  let urlPath = specifier;
  if (specifier.includes('://')) {
    urlPath = new URL(specifier).pathname;
  } else if (specifier.startsWith('//')) {
    const slashIndex = specifier.indexOf('/', 2);
    urlPath = slashIndex === -1 ? '' : specifier.slice(slashIndex);
  }
  return path.extname(urlPath) !== '' && path.extname(filePath) !== '';
}

/**
 * @typedef {{
 *   urlPrefix: string,
 *   schemeRelativeUrl: string,
 *   urlSrcPath: string,
 * }} PrefixEntry
 */

/**
 * @typedef {{
 *   resolvedPath: (string|null),
 *   normalizedPath: string,
 *   getExternal: function(): {id: string, external: string},
 * }} ResolvedModule
 */

/**
 * If |specifier| starts with |entry|'s URL prefix or scheme-relative
 * equivalent, returns the relative path after the prefix; otherwise returns an
 * empty string.
 * @param {string} specifier
 * @param {!PrefixEntry} entry
 * @return {string}
 */
function matchUrlPrefix(specifier, entry) {
  if (specifier.startsWith(entry.urlPrefix)) {
    return specifier.slice(entry.urlPrefix.length);
  }
  if (specifier.startsWith(entry.schemeRelativeUrl)) {
    return specifier.slice(entry.schemeRelativeUrl.length);
  }
  return '';
}

/**
 * Resolves an `excludes` entry to a canonical normalized absolute file path
 * when it maps to a known external path or a root-relative path, or returns
 * null if it cannot be resolved (e.g. an unmapped URL).
 * @param {string} exclude Entry from `excludes`.
 * @param {string} rootPath Normalized absolute input root path.
 * @param {!Map<string, string>} exactPaths Map of exact specifiers/URLs to
 *     resolved absolute file paths.
 * @param {!Map<string, !PrefixEntry>} prefixPaths Map of URL/bare prefixes to
 *     precomputed entry metadata.
 * @return {string|null}
 */
function resolveExcludePath(exclude, rootPath, exactPaths, prefixPaths) {
  if (exactPaths.has(exclude)) {
    return normalizeSlashes(exactPaths.get(exclude));
  }
  for (const entry of prefixPaths.values()) {
    const pathFromUrl = matchUrlPrefix(exclude, entry);
    if (pathFromUrl) {
      return joinPaths(entry.urlSrcPath, pathFromUrl);
    }
  }
  if (!exclude.includes('://') && !exclude.startsWith('/')) {
    return joinPaths(rootPath, exclude);
  }
  return null;
}

/**
 * Attempts to resolve |source| against a single prefix mapping |entry|,
 * handling both prefixed imports and relative imports originating from a file
 * under |entry.urlSrcPath|.
 * @param {string} source Requested resource.
 * @param {string} origin The normalized origin of the request.
 * @param {!PrefixEntry} entry Precomputed URL/bare prefix mapping entry.
 * @param {string} rootPath The normalized absolute input root path.
 * @return {?ResolvedModule} The resolved module metadata for |source|, or null
 *     if |source| does not map to |entry|.
 */
function getPathForPrefix(source, origin, entry, rootPath) {
  const {urlPrefix, urlSrcPath} = entry;
  const isExternalOrigin = !!origin && !origin.startsWith(rootPath + '/') &&
      origin.startsWith(urlSrcPath + '/');
  assert.ok(
      !(source.startsWith('/') && !source.startsWith('//') && isExternalOrigin),
      `Root-relative import '${source}' in external path '${origin}' ` +
      `is not allowed.`);

  let pathFromUrl = matchUrlPrefix(source, entry);
  if (!pathFromUrl &&
      (source.startsWith('./') || source.startsWith('../')) &&
      isExternalOrigin) {
    // Relative import from a file that lives in urlSrcPath.
    pathFromUrl = combinePaths(relativePath(urlSrcPath, origin), source);
  }
  if (!pathFromUrl) {
    return null;
  }

  const resolvedPath = path.join(urlSrcPath, pathFromUrl);
  return {
    resolvedPath,
    normalizedPath: normalizeSlashes(resolvedPath),
    getExternal: () => ({id: urlPrefix + pathFromUrl, external: 'absolute'}),
  };
}

/**
 * @param rootPath Path to the root directory of the set of files being
 *     bundled.
 * @param bundlePath Path from the root directory to the bundled file(s)
 *     being generated. E.g. if the output bundle is ROOT/foo/bundle.js,
 *     this is "foo".
 * @param hostUrl The URL for the WebUI host, e.g. chrome://settings.
 *     Used to support absolute "/" style imports that are excluded from
 *     the bundle.
 * @param excludes Imports that should be excluded from the bundle.
 * @param externalPaths Array of mappings from URLs or bare module specifiers
 *     to paths where the imported files can be found, e.g.
 *     chrome://resources|gen/ui/webui/resources/tsc/
 * @param entryPoints Relative paths of bundle entry points
 *     (js_module_in_files) that must not be imported by bundled modules.
 */
export default function plugin(
    rootPath, bundlePath, hostUrl, excludes, externalPaths, entryPoints = []) {
  const entryPointPaths = new Map(entryPoints.map(
      p => [normalizeSlashes(path.resolve(rootPath, p)), p]));
  // Exact full-file mappings (e.g. from external_paths_manifests or exact
  // file URLs like 'chrome://resources/mojo/mojo/public/js/bindings.js') to
  // their resolved absolute file paths. Stored separately from `prefixPaths`
  // and checked first so exact mappings always take precedence over prefix
  // paths (such as '<self_repo_dir>/'), with O(1) lookup and conflict
  // detection.
  const exactPaths = new Map();
  // Prefix mappings (e.g. 'chrome://resources/', 'ui/webui/resources/',
  // '<self_repo_dir>/') to precomputed entry metadata.
  const prefixPaths = new Map();
  for (const externalPath of externalPaths) {
    const [url, filePath] = externalPath.split('|', 2);
    // Resolve all paths to absolute paths so `exactPaths`, `prefixPaths`,
    // and Rollup's built-in './' resolver produce identical module IDs (both
    // on Windows and when relative/absolute paths are mixed across flags and
    // manifests).
    const resolvedPath = path.resolve(filePath);
    if (isExactFilePath(url, filePath)) {
      if (exactPaths.has(url)) {
        assert.strictEqual(
            exactPaths.get(url), resolvedPath,
            `Conflicting external_paths entries for '${url}': ` +
                `'${exactPaths.get(url)}' vs '${resolvedPath}'.`);
      } else {
        exactPaths.set(url, resolvedPath);
      }
    } else {
      const urlPrefix = url.endsWith('/') ? url : url + '/';
      let schemeRelativeUrl = urlPrefix;
      if (urlPrefix.includes('://')) {
        const parsedUrl = new URL(urlPrefix);
        schemeRelativeUrl = '//' + parsedUrl.host + parsedUrl.pathname;
      }
      if (!prefixPaths.has(urlPrefix)) {
        prefixPaths.set(urlPrefix, {
          urlPrefix,
          schemeRelativeUrl,
          urlSrcPath: normalizeSlashes(resolvedPath),
        });
      }
    }
  }

  const excludedPaths = new Set();
  for (const exclude of excludes) {
    const resolvedExclude =
        resolveExcludePath(exclude, rootPath, exactPaths, prefixPaths);
    if (resolvedExclude) {
      excludedPaths.add(resolvedExclude);
    }
  }

  const parentPath = '../';
  const outputToRoot =
      bundlePath ? parentPath.repeat(bundlePath.split('/').length) : './';

  return {
    name: 'webui-path-resolver-plugin',

    resolveId(source, origin) {
      if (path.extname(source) === '') {
        this.error(
            `Invalid path (missing file extension) was found: ${source}`);
      }

      const isCss = path.extname(source) === '.css';

      // Normalize origin paths to use forward slashes.
      if (origin) {
        origin = normalizeSlashes(origin);
      }

      // Phase 1: Resolve |source| to a canonical disk path and external ID.
      let resolved = null;
      if (exactPaths.has(source)) {
        const mappedPath = exactPaths.get(source);
        resolved = {
          resolvedPath: mappedPath,
          normalizedPath: normalizeSlashes(mappedPath),
          getExternal: () => ({id: source, external: 'absolute'}),
        };
      } else {
        for (const entry of prefixPaths.values()) {
          resolved = getPathForPrefix(source, origin, entry, rootPath);
          if (resolved) {
            break;
          }
        }
      }

      if (!resolved) {
        // Unmapped URL or bare module specifier: has no disk path, so it must
        // be explicitly excluded (or CSS) to remain external.
        if (source.includes('://') || source.startsWith('//') ||
            (!!origin && isBareModuleSpecifier(source))) {
          if (isCss || excludes.includes(source)) {
            return {id: source, external: 'absolute'};
          }
          this.error(`Invalid absolute path: ${source} is not in |excludes| ` +
              `or |external_paths|`);
        }

        // Unmapped leading-'/' exclude (e.g. ChromeVox with host='_ignored_'):
        // keep verbatim instead of rewriting with hostUrl.
        if (source.startsWith('/') && !source.startsWith(rootPath + '/') &&
            excludes.includes(source)) {
          return {id: source, external: 'absolute'};
        }

        // Not in external_paths -> check if it resolves inside the root
        // directory. Check for a root-relative path before combining with
        // origin.
        const fullSourcePath =
            (source.startsWith('/') && !source.startsWith(rootPath + '/')) ?
            joinPaths(rootPath, source) :
            combinePaths(origin, source);
        if (fullSourcePath.startsWith(rootPath + '/')) {
          const pathFromRoot = relativePath(rootPath, fullSourcePath);
          resolved = {
            resolvedPath: null,
            normalizedPath: fullSourcePath,
            getExternal: () => source.startsWith('/') ?
                {id: new URL(pathFromRoot, hostUrl).href,
                 external: 'absolute'} :
                {id: outputToRoot + pathFromRoot, external: 'relative'},
          };
        }
      }

      if (!resolved) {
        return null;
      }

      // Phase 2: Single unified exclusion and entry-point check using the
      // canonical path.
      if (isCss || excludedPaths.has(resolved.normalizedPath)) {
        return resolved.getExternal();
      }
      if (origin && entryPointPaths.has(resolved.normalizedPath)) {
        const entryPoint = entryPointPaths.get(resolved.normalizedPath);
        const originPath = origin.startsWith(rootPath + '/') ?
            relativePath(rootPath, origin) :
            origin;
        this.error(
            `Invalid import of bundle entry point '${entryPoint}' from ` +
            `'${originPath}'. Import from the underlying module directly ` +
            `instead.`);
      }
      return resolved.resolvedPath;
    },

    load(id) {
      if (hostUrl.startsWith('chrome-untrusted://') && id.endsWith('.css.js')) {
        const code = fs.readFileSync(id, 'utf8');
        return code.replaceAll('url(chrome://resources/', 'url(//resources/');
      }
      return null;
    },
  };
}
