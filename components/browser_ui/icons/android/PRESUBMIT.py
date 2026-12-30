# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit checks for //components/browser_ui/icons/android.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

_DISALLOWED_IMAGE_EXTENSIONS = (
    '.png',
    '.webp',
    '.jpg',
    '.jpeg',
    '.gif',
    '.svg',
)


def CheckNoRasterDrawables(input_api, output_api):
    """Hard-bans raster/SVG images in //components/browser_ui/icons/android."""
    errors = []
    for f in input_api.AffectedFiles(include_deletes=False):
        if f.UnixLocalPath().lower().endswith(_DISALLOWED_IMAGE_EXTENSIONS):
            errors.append('  %s' % f.LocalPath())

    if errors:
        return [
            output_api.PresubmitError(
                'Raster and raw SVG image files are disallowed in '
                '//components/browser_ui/icons/android. Add a <vector> XML '
                'drawable instead (see '
                '//components/browser_ui/icons/android/README.md and '
                'tools/android/icons/normalize_icon.py).',
                errors,
            )
        ]
    return []


def CheckUnitTests(input_api, output_api):
    if not input_api.HasAffectedFiles(extensions=('.py',)):
        return []
    return input_api.canned_checks.RunUnitTests(
        input_api, output_api, ['./PRESUBMIT_test.py']
    )
