# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for //chrome/android.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

_LEGACY_JAVA_ROOTS = (
  'chrome/android/java/src/org/chromium/chrome/browser/',
  'chrome/android/junit/src/org/chromium/chrome/browser/',
  'chrome/android/javatests/src/org/chromium/chrome/browser/',
)

# Packages modularized out of //chrome/android:chrome_java, mapping the legacy
# package path under org/chromium/chrome/browser/ (single segment or nested,
# e.g. 'history' or 'app/bookmarks') to its modularized directory.
_MODULARIZED_PACKAGES = {
  'app/bookmarks': 'chrome/browser/bookmarks/android/java/',
  'bookmarks': 'chrome/browser/bookmarks/android/java/',
  'bottombar': 'chrome/browser/ui/android/bottombar/java/',
  'browser_controls': 'chrome/browser/browser_controls/android/java/',
  'desktop_windowing': 'chrome/browser/ui/android/desktop_windowing/java/',
  'device_lock': 'chrome/browser/ui/android/device_lock/java/',
  'feed': 'chrome/browser/feed/android/java/',
  'history': 'chrome/browser/history/java/',
  'hub': 'chrome/browser/hub/',
  'night_mode': 'chrome/browser/ui/android/night_mode/java/',
  'omaha': 'chrome/browser/omaha/android/java/',
  'omnibox': 'chrome/browser/ui/android/omnibox/java/',
  'preferences': 'chrome/browser/preferences/android/java/',
  'profiles': 'chrome/browser/profiles/android/java/',
  'quick_delete': 'chrome/browser/quick_delete/android/java/',
  'safety_check': 'chrome/browser/safety_check/android/java/',
  'search_engines': 'chrome/browser/search_engines/android/java/',
  'supervised_user': 'chrome/browser/supervised_user/android/java/',
  'tips': 'chrome/browser/tips/android/java/',
  'toolbar': 'chrome/browser/ui/android/toolbar/java/',
}


def CheckNewFilesInModularizedPackages(input_api, output_api):
  """Warns when adding new files to legacy dirs of modularized packages."""
  prefixes = sorted(_MODULARIZED_PACKAGES, key=len, reverse=True)
  flagged = {}
  for f in input_api.AffectedFiles(include_deletes=False):
    if f.Action() != 'A':
      continue
    path = f.UnixLocalPath()
    for root in _LEGACY_JAVA_ROOTS:
      if not path.startswith(root):
        continue
      rel = path[len(root) :]
      for pkg in prefixes:
        if rel.startswith(pkg + '/'):
          flagged.setdefault(pkg, []).append(path)
          break
      break

  results = []
  for pkg, files in sorted(flagged.items()):
    target_dir = _MODULARIZED_PACKAGES[pkg]
    results.append(
      output_api.PresubmitPromptWarning(
        f'New files added under legacy //chrome/android directory for '
        f'modularized package "{pkg}". Prefer adding new code and tests '
        f'under //{target_dir} unless the file must remain in '
        f'chrome_java:',
        items=sorted(files),
      )
    )
  return results
