#!/usr/bin/env python3
#
# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import logging
import os
import sys

from util import build_utils
from util import resource_utils

import action_helpers  # build_utils adds //build to sys.path.

# Flags that only affect binary resources.arsc output (bundles enable the
# equivalents in create_app_bundle.py). --enable-sparse-encoding is a no-op
# when minSdkVersion < 32.
_BINARY_OPTIMIZE_FLAGS = (
    '--deduplicate-entry-values',
    '--enable-sparse-encoding',
)


def _ParseArgs(args):
    """Parses command line options.

    Returns:
      An options object as from argparse.ArgumentParser.parse_args()
    """
    parser = argparse.ArgumentParser()
    parser.add_argument(
        '--aapt2-path', required=True, help='Path to the Android aapt2 tool.'
    )

    parser.add_argument(
        '--input-path',
        required=True,
        help='Input resources APK in proto format.',
    )

    parser.add_argument(
        '--resources-config-paths',
        default='[]',
        help='GN list of paths to aapt2 resources config files.',
    )
    parser.add_argument(
        '--r-text-in',
        help='Path to R.txt. Used to exclude id/ resources.',
    )
    parser.add_argument(
        '--skip-optimize',
        action='store_true',
        help='Skip `aapt2 optimize` and only run `aapt2 convert`.',
    )
    parser.add_argument(
        '--resources-path-map-out-path',
        help='Path to file produced by aapt2 that maps original resource paths '
        'to shortened resource paths inside the apk or module.',
    )
    parser.add_argument(
        '--optimized-output-path',
        required=True,
        help='Output for `aapt2 optimize` (or `aapt2 convert` with '
        '--skip-optimize).',
    )
    options = parser.parse_args(args)

    options.resources_config_paths = action_helpers.parse_gn_list(
        options.resources_config_paths
    )

    return options


def _CombineResourceConfigs(resources_config_paths, out_config_path):
    with open(out_config_path, 'w', encoding='utf-8') as out_config:
        for config_path in resources_config_paths:
            with open(config_path, encoding='utf-8') as config:
                out_config.write(config.read())
                out_config.write('\n')


def _ExtractNonCollapsableResources(rtxt_path):
    """Extract resources that should not be collapsed from the R.txt file

    Resources of type ID are references to UI elements/views. They are used by
    UI automation testing frameworks. They are kept in so that they don't break
    tests, even though they may not actually be used during runtime. See
    https://crbug.com/900993
    App icons (aka mipmaps) are sometimes referenced by other apps by name so must
    be keps as well. See https://b/161564466

    Args:
      rtxt_path: Path to R.txt file with all the resources
    Returns:
      List of resources in the form of <resource_type>/<resource_name>
    """
    resources = []
    _NO_COLLAPSE_TYPES = ['id', 'mipmap']
    with open(rtxt_path, encoding='utf-8') as rtxt:
        for line in rtxt:
            for resource_type in _NO_COLLAPSE_TYPES:
                if ' {} '.format(resource_type) in line:
                    resource_name = line.split()[2]
                    resources.append(
                        '{}/{}'.format(resource_type, resource_name)
                    )
    return resources


def _ConvertApk(
    aapt2_path,
    input_path,
    output_path,
    current_format,
    output_format,
    *,
    optimize_binary,
):
    logging.debug(
        'Running aapt2 convert (%s -> %s)', current_format, output_format
    )
    convert_command = [
        aapt2_path,
        'convert',
        # Use faster (level 1) compression. Shipped artifacts are built
        # from app bundles, where bundletool handles compression.
        '-Othroughput',
        '--output-format',
        output_format,
    ]
    if optimize_binary:
        convert_command += _BINARY_OPTIMIZE_FLAGS
    convert_command += [
        '-o',
        output_path,
        input_path,
    ]
    build_utils.CheckOutput(
        convert_command,
        env=resource_utils.Aapt2Env(),
        print_stdout=False,
        print_stderr=False,
    )


def _OptimizeApk(output, options, temp_dir, unoptimized_path, r_txt_path):
    """Optimize and/or convert intermediate .ap_ file with aapt2.

    Args:
      output: Path to write to.
      options: The command-line options.
      temp_dir: A temporary directory.
      unoptimized_path: path of the apk to optimize.
      r_txt_path: path to the R.txt file of the unoptimized apk.
    """
    # aapt2 optimize does not support an output format flag. If the output
    # format does not match what was requested, use aapt2 convert.
    output_format = 'proto' if '.proto' in output else 'binary'
    # We assume aapt2 optimize output matches its input format.
    current_format = 'proto' if '.proto' in unoptimized_path else 'binary'

    if options.skip_optimize:
        assert output_format != current_format, (
            '--skip-optimize requires input and output formats to differ'
        )
        assert not options.resources_config_paths
        assert not options.resources_path_map_out_path
        _ConvertApk(
            options.aapt2_path,
            unoptimized_path,
            output,
            current_format,
            output_format,
            optimize_binary=False,
        )
        return

    assert r_txt_path, '--r-text-in is required unless --skip-optimize'
    if output_format != current_format:
        # We will need to aapt convert to the final output location.
        optimize_output = os.path.join(
            temp_dir, f'optimized_res.{current_format}'
        )
    else:
        optimize_output = output

    # -Othroughput is not needed here: "aapt2 optimize" copies entries without
    # recompressing them, and its inputs already use level 1 compression.
    optimize_command = [
        options.aapt2_path,
        'optimize',
        unoptimized_path,
        '-o',
        optimize_output,
    ]

    # Optimize the resources.pb file by obfuscating resource names and only
    # allow usage via R.java constant.
    no_collapse_resources = _ExtractNonCollapsableResources(r_txt_path)
    gen_config_path = os.path.join(temp_dir, 'aapt2.config')
    if options.resources_config_paths:
        _CombineResourceConfigs(options.resources_config_paths, gen_config_path)
    with open(gen_config_path, 'a', encoding='utf-8') as config:
        for resource in no_collapse_resources:
            config.write('{}#no_collapse\n'.format(resource))

    optimize_command += [
        '--collapse-resource-names',
        '--resources-config-path',
        gen_config_path,
    ]
    if current_format == 'binary' and output_format == 'binary':
        optimize_command += _BINARY_OPTIMIZE_FLAGS

    optimize_command += ['--shorten-resource-paths']
    if options.resources_path_map_out_path:
        optimize_command += [
            '--resource-path-shortening-map',
            options.resources_path_map_out_path,
        ]

    logging.info('Optimize command: %s', ' '.join(optimize_command))
    build_utils.CheckOutput(
        optimize_command,
        env=resource_utils.Aapt2Env(),
        print_stdout=False,
        print_stderr=False,
    )

    if output_format != current_format:
        _ConvertApk(
            options.aapt2_path,
            optimize_output,
            output,
            current_format,
            output_format,
            optimize_binary=output_format == 'binary',
        )


def main(args):
    options = _ParseArgs(args)

    with build_utils.TempDir() as temp_dir:
        _OptimizeApk(
            options.optimized_output_path,
            options,
            temp_dir,
            options.input_path,
            options.r_text_in,
        )


if __name__ == '__main__':
    main(sys.argv[1:])
