# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Please see the comments section at the top of the `run_performance_tests.py`.

import io
import json
import os
import pathlib
import shutil
import sys
import tempfile
import unittest
from unittest import mock

# //testing/scripts imports.
import run_performance_tests
from run_performance_tests import TelemetryCommandGenerator

# Protected access is allowed for unittests.

# The path where the output of a wpt run was written. This is the file that
# gets processed by BaseWptScriptAdapter.
OUTPUT_JSON_FILENAME = 'out.json'


class TelemetryCommandGeneratorTest(unittest.TestCase):
  def setUp(self):
    fake_args = ['./run_benchmark', '--isolated-script-test-output=output.json']
    self._fake_options = run_performance_tests.parse_arguments(fake_args)

  def testStorySelectionBeginEnd(self):
    story_selection_config = json.loads(
      '{"begin": 11, "end": 21, "abridged": false}'
    )
    generator = TelemetryCommandGenerator(
      'benchmark_name', self._fake_options, story_selection_config
    )
    command = generator.generate('output_dir')
    self.assertIn('--story-shard-begin-index=11', command)
    self.assertIn('--story-shard-end-index=21', command)
    self.assertNotIn('--run-abridged-story-set', command)

  def testStorySelectionAbridgedDefault(self):
    story_selection_config = json.loads('{"begin": 11, "end": 21}')
    generator = TelemetryCommandGenerator(
      'benchmark_name', self._fake_options, story_selection_config
    )
    command = generator.generate('output_dir')
    self.assertIn('--run-abridged-story-set', command)

  def testStorySelectionIndexSectionsSingleIndex(self):
    story_selection_config = json.loads(
      '{"sections": [{"begin": 11, "end": 21}, {"begin": 25, "end": 26}]}'
    )
    generator = TelemetryCommandGenerator(
      'benchmark_name', self._fake_options, story_selection_config
    )
    command = generator.generate('output_dir')
    self.assertIn('--story-shard-indexes=11-21,25', command)

  def testStorySelectionIndexSectionsOpenEnds(self):
    story_selection_config = json.loads(
      '{"sections": [{"end": 10}, {"begin": 15, "end": 16}, {"begin": 20}]}'
    )
    generator = TelemetryCommandGenerator(
      'benchmark_name', self._fake_options, story_selection_config
    )
    command = generator.generate('output_dir')
    self.assertIn('--story-shard-indexes=-10,15,20-', command)

  def testStorySelectionIndexSectionsIllegalRange(self):
    with self.assertRaises(ValueError):
      story_selection_config = json.loads(
        '{"sections": [{"begin": 15, "end": 16}, {"foo": "bar"}]}'
      )
      generator = TelemetryCommandGenerator(
        'benchmark_name', self._fake_options, story_selection_config
      )
      generator.generate('output_dir')

  def testStorySelectionIndexSectionsEmpty(self):
    story_selection_config = json.loads('{"sections": []}')
    generator = TelemetryCommandGenerator(
      'benchmark_name', self._fake_options, story_selection_config
    )
    command = generator.generate('output_dir')
    self.assertNotIn('--story-shard-indexes=', command)

  @mock.patch.object(os.path, 'exists')
  @mock.patch.object(run_performance_tests, 'copy_map_file_to_out_dir')
  @mock.patch(
    'builtins.open', new_callable=mock.mock_open, read_data='{"foo": 1}'
  )
  def testLoadMapFileSuccess(
    self, mock_open, mock_copy_map_file_to_out_dir, mock_exists
  ):
    del mock_open, mock_exists
    content = run_performance_tests.load_map_file('file', 'dir')

    self.assertTrue(isinstance(content, dict))
    self.assertEqual(content['foo'], 1)
    mock_copy_map_file_to_out_dir.assert_called_with('file', 'dir')

  @mock.patch.object(os.path, 'exists')
  @mock.patch.object(pathlib.Path, 'exists')
  @mock.patch.object(run_performance_tests, 'copy_map_file_to_out_dir')
  @mock.patch(
    'builtins.open', new_callable=mock.mock_open, read_data='{"foo": 1}'
  )
  def testLoadMapFileShardMapDirectory(
    self,
    mock_open,
    mock_copy_map_file_to_out_dir,
    mock_pathlib_exists,
    mock_exists,
  ):
    del mock_open
    mock_exists.return_value = False
    mock_pathlib_exists.return_value = True
    expected_file = str(run_performance_tests.SHARD_MAPS_DIR / 'file')

    content = run_performance_tests.load_map_file('file', 'dir')

    self.assertIsInstance(content, dict)
    self.assertEqual(content['foo'], 1)
    mock_copy_map_file_to_out_dir.assert_called_with(expected_file, 'dir')

  @mock.patch.object(os.path, 'exists')
  @mock.patch.object(run_performance_tests, 'copy_map_file_to_out_dir')
  @mock.patch(
    'builtins.open', new_callable=mock.mock_open, read_data='{"foo": 1}'
  )
  def testLoadMapFileException(
    self, mock_open, mock_copy_map_file_to_out_dir, mock_exists
  ):
    del mock_open, mock_copy_map_file_to_out_dir
    mock_exists.side_effect = [False, False]

    with self.assertRaises(Exception):
      run_performance_tests.load_map_file('file', 'dir')

  @mock.patch.object(run_performance_tests, 'copy_map_file_to_out_dir')
  @mock.patch.object(tempfile, 'NamedTemporaryFile')
  def testLoadMapStringSuccess(
    self, mock_named_temporary_file, mock_copy_map_file_to_out_dir
  ):
    del mock_named_temporary_file
    content = run_performance_tests.load_map_string('{"foo": 1}', 'dir')

    self.assertTrue(isinstance(content, dict))
    self.assertEqual(content['foo'], 1)
    mock_copy_map_file_to_out_dir.assert_called_with(mock.ANY, 'dir')

  @mock.patch.object(os.path, 'exists')
  @mock.patch.object(shutil, 'copyfile')
  def testCopyMapFileToOutDirSuccess(self, mock_copyfile, mock_exists):
    del mock_exists
    run_performance_tests.copy_map_file_to_out_dir('file', 'dir')

    mock_copyfile.assert_called_with(
      'file', str(pathlib.Path('dir/benchmarks_shard_map.json'))
    )

  @mock.patch.object(
    run_performance_tests.CrossbenchTest, 'execute_benchmark', return_value=0
  )
  def testCrossbenchTestBenchmarksArg(self, mock_execute_benchmark):
    fake_args = _create_crossbench_args()
    options = run_performance_tests.parse_arguments(fake_args)

    rc = run_performance_tests.CrossbenchTest(options, 'dir').execute()

    self.assertEqual(rc, 0)
    mock_execute_benchmark.assert_called_with(
      'speedometer_3.0', 'speedometer3.crossbench', []
    )

  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=3,
  )
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(run_performance_tests.OutputFilePaths, 'SetUp')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(os.path, 'exists', return_value=False)
  @mock.patch('builtins.open', new_callable=mock.mock_open)
  def testCrossbenchTestIgnoreBenchmarkExitCode(
    self,
    mock_open,
    mock_exists,
    mock_upload,
    mock_setup,
    mock_convert,
    mock_run_command,
  ):
    del mock_open, mock_exists, mock_setup, mock_run_command
    fake_args = _create_crossbench_args() + ['--ignore-benchmark-exit-code']
    options = run_performance_tests.parse_arguments(fake_args)

    rc = run_performance_tests.CrossbenchTest(options, 'dir').execute()

    self.assertEqual(rc, 0)
    mock_convert.assert_called()
    mock_upload.assert_called_once_with(
      3, 'speedometer3.crossbench', duration=mock.ANY
    )
    self.assertIsInstance(mock_upload.call_args.kwargs['duration'], float)

  def testCrossbenchTestBenchmarksException(self):
    fake_args = ['./cb.py', '--isolated-script-test-output=output']
    options = run_performance_tests.parse_arguments(fake_args)

    with self.assertRaises(Exception):
      run_performance_tests.CrossbenchTest(options, 'dir').execute()

  def testCrossbenchTestMultiBenchmarksException(self):
    fake_args = [
      './cb.py',
      '--isolated-script-test-output=output',
      '--benchmarks=speedometer_3.0,speedometer_2.0',
    ]
    options = run_performance_tests.parse_arguments(fake_args)

    with self.assertRaises(Exception):
      run_performance_tests.CrossbenchTest(options, 'dir').execute()

  @mock.patch.object(
    run_performance_tests, '_run_benchmarks_on_shardmap', return_value=0
  )
  @mock.patch.object(os.path, 'dirname')
  @mock.patch.object(run_performance_tests, 'load_map_file')
  def testCrossbenchTestShardMapFile(
    self, mock_load_map_file, mock_direname, mock_run_benchmarks_on_shardmap
  ):
    mock_load_map_file.return_value = 'map_file'
    mock_direname.return_value = 'dir'
    fake_args = [
      'skip',
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--test-shard-map-filename=foo',
    ]
    expected_options = run_performance_tests.parse_arguments(fake_args[1:])

    rc = run_performance_tests.main(fake_args)

    self.assertEqual(rc, 0)
    mock_load_map_file.assert_called_with('foo', 'dir')
    mock_run_benchmarks_on_shardmap.assert_called_with(
      'map_file', expected_options, 'dir', []
    )

  @mock.patch.object(
    run_performance_tests, '_run_benchmarks_on_shardmap', return_value=0
  )
  @mock.patch.object(os.path, 'dirname')
  @mock.patch.object(run_performance_tests, 'load_map_string')
  def testCrossbenchTestShardMapString(
    self, mock_load_map_string, mock_direname, mock_run_benchmarks_on_shardmap
  ):
    mock_load_map_string.return_value = 'map_string'
    mock_direname.return_value = 'dir'
    fake_args = [
      'skip',
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--use-dynamic-shards',
      '--dynamic-shardmap=json',
    ]
    expected_options = run_performance_tests.parse_arguments(fake_args[1:])

    rc = run_performance_tests.main(fake_args)

    self.assertEqual(rc, 0)
    mock_load_map_string.assert_called_with('json', 'dir')
    mock_run_benchmarks_on_shardmap.assert_called_with(
      'map_string', expected_options, 'dir', []
    )

  @mock.patch.object(run_performance_tests.CrossbenchTest, 'execute_benchmark')
  @mock.patch.dict(os.environ, {'GTEST_SHARD_INDEX': '0'})
  def testCrossbenchTestRunBenchmarkOnShardMap(self, mock_execute_benchmark):
    fake_args = [
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--test-shard-map-filename=foo',
      '--browser=./chrome',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    shard_map = {
      '0': {
        'crossbench': {
          'my_display': {'crossbench_name': 'my_benchmark', 'arguments': []}
        }
      }
    }
    mock_execute_benchmark.return_value = 0

    return_code = run_performance_tests._run_benchmarks_on_shardmap(
      shard_map, options, 'dir', []
    )

    self.assertEqual(return_code, 0)
    mock_execute_benchmark.assert_called_with('my_benchmark', 'my_display', [])

  @mock.patch.object(run_performance_tests.CrossbenchTest, 'execute_benchmark')
  def testCrossbenchTestMissingShardIndex(self, mock_execute_benchmark):
    del mock_execute_benchmark
    fake_args = [
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--test-shard-map-filename=foo',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    shard_map = {'0': {'crossbench': {'my_benchmark': []}}}

    with self.assertRaises(Exception):
      run_performance_tests._run_benchmarks_on_shardmap(
        shard_map, options, 'dir', []
      )

  @mock.patch.object(run_performance_tests.CrossbenchTest, 'execute_benchmark')
  @mock.patch.dict(os.environ, {'GTEST_SHARD_INDEX': '0'})
  def testCrossbenchTestMissingBenchmark(self, mock_execute_benchmark):
    fake_args = [
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--test-shard-map-filename=foo',
      '--browser=./chrome',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    shard_map = {'0': {'crossbench': {}}}

    return_code = run_performance_tests._run_benchmarks_on_shardmap(
      shard_map, options, 'dir', []
    )
    self.assertEqual(return_code, 0)
    mock_execute_benchmark.assert_not_called()

  @mock.patch.object(run_performance_tests.CrossbenchTest, 'execute_benchmark')
  @mock.patch.dict(os.environ, {'GTEST_SHARD_INDEX': '0'})
  def testCrossbenchTestRunMultiBenchmarkOnShardMap(
    self, mock_execute_benchmark
  ):
    fake_args = [
      'run_benchmark',
      '--isolated-script-test-output=output',
      '--test-shard-map-filename=foo',
      '--browser=./chrome',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    shard_map = {
      '0': {
        'crossbench': {
          'b1.crossbench': {'crossbench_name': 'b1', 'arguments': []},
          'b2.crossbench': {'crossbench_name': 'b2', 'arguments': []},
        }
      }
    }
    mock_execute_benchmark.return_value = 1

    return_code = run_performance_tests._run_benchmarks_on_shardmap(
      shard_map, options, 'dir', []
    )

    self.assertEqual(return_code, 1)
    mock_execute_benchmark.assert_has_calls(
      [
        mock.call('b1', 'b1.crossbench', []),
        mock.call('b2', 'b2.crossbench', []),
      ]
    )

  def testCrossbenchGetNetworkArgWithNetwork(self):
    fake_args = _create_crossbench_args() + ['--network=foo']
    options = run_performance_tests.parse_arguments(fake_args)
    expected_network = ['--network=foo']

    crosebench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    self.assertEqual(crosebench_test.network, expected_network)

  def testCrossbenchGetDefaultFileServer(self):
    fake_args = _create_crossbench_args() + ['--fileserver']
    options = run_performance_tests.parse_arguments(fake_args)
    src_dir = run_performance_tests.CHROMIUM_SRC_DIR
    local_fileserver = str(src_dir / 'third_party/speedometer/v3.0')
    expected_dict = {
      'type': 'local',
      'path': local_fileserver,
      'url': 'http://localhost:0',
    }

    crosebench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crosebench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testCrossbenchJetStream3UsesLocalFileServer(self, _):
    src_dir = run_performance_tests.CHROMIUM_SRC_DIR
    expected_dict = {
      'type': 'local',
      'path': str(src_dir / 'third_party/jetstream/v3.0'),
      'url': 'http://localhost:0',
    }
    for benchmark in ('jetstream_3', 'jetstream_3.0'):
      with self.subTest(benchmark=benchmark):
        fake_args = _create_crossbench_args(
          'android-chrome-bundle', benchmarks=benchmark
        )
        options = run_performance_tests.parse_arguments(fake_args)

        crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

        network_dict = json.loads(crossbench_test.network[0].split('=', 1)[1])
        self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchGetImplicitFileServerOnDarwin(self):
    fake_args = _create_crossbench_args()
    options = run_performance_tests.parse_arguments(fake_args)
    src_dir = run_performance_tests.CHROMIUM_SRC_DIR
    local_fileserver = str(src_dir / 'third_party/speedometer/v3.0')
    expected_dict = {
      'type': 'local',
      'path': local_fileserver,
      'url': 'http://localhost:0',
    }

    with mock.patch.object(sys, 'platform', 'darwin'):
      crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crossbench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchGetTargetFileServer(self):
    fake_args = _create_crossbench_args() + ['--fileserver=foo']
    options = run_performance_tests.parse_arguments(fake_args)
    src_dir = run_performance_tests.CHROMIUM_SRC_DIR
    local_fileserver = str(src_dir / 'foo')
    expected_dict = {
      'type': 'local',
      'path': local_fileserver,
      'url': 'http://localhost:0',
    }

    crosebench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crosebench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchGetDefaultWpr(self):
    fake_args = _create_crossbench_args() + ['--wpr=fake.wprgo']
    options = run_performance_tests.parse_arguments(fake_args)
    data_dir = run_performance_tests.PAGE_SETS_DATA
    archive = str(data_dir / 'fake.wprgo')
    expected_dict = {'type': 'wpr', 'path': archive}

    crosebench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crosebench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchSkipInjectionWpr(self):
    fake_args = _create_crossbench_args() + [
      '--wpr=fake.wprgo',
      '--skip-wpr-script-injection',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    data_dir = run_performance_tests.PAGE_SETS_DATA
    archive = str(data_dir / 'fake.wprgo')
    expected_dict = {
      'type': 'wpr',
      'path': archive,
      'skip_deterministic_script_injection': True,
    }

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crossbench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchGetTargetWpr(self):
    fake_args = _create_crossbench_args() + ['--wpr=foo']
    options = run_performance_tests.parse_arguments(fake_args)
    data_dir = run_performance_tests.PAGE_SETS_DATA
    archive = str(data_dir / 'foo')
    expected_dict = {'type': 'wpr', 'path': archive}

    crosebench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crosebench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchWprCustomPorts(self):
    fake_args = _create_crossbench_args() + [
      '--wpr=fake.wprgo',
      '--wpr-http-port=8080',
      '--wpr-https-port=8081',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    data_dir = run_performance_tests.PAGE_SETS_DATA
    archive = str(data_dir / 'fake.wprgo')
    expected_dict = {
      'type': 'wpr',
      'path': archive,
      'http_port': 8080,
      'https_port': 8081,
    }

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crossbench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  def testCrossbenchWprNetworkSpeed(self):
    fake_args = _create_crossbench_args() + [
      '--wpr=fake.wprgo',
      '--wpr-network-speed=3G-slow',
    ]
    options = run_performance_tests.parse_arguments(fake_args)
    data_dir = run_performance_tests.PAGE_SETS_DATA
    archive = str(data_dir / 'fake.wprgo')
    expected_dict = {'type': 'wpr', 'path': archive, 'speed': '3G-slow'}

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    network_dict = json.loads(crossbench_test.network[0].split('=', 1)[1])
    self.assertDictEqual(network_dict, expected_dict)

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testCrossbenchFindBrowserFromEmbedder(self, _):
    fake_args = _create_crossbench_args(
      'android-webview-standalone-google-bundle'
    ) + ['--embedder=org.foo.bar']
    options = run_performance_tests.parse_arguments(fake_args)

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    expected_hjson = crossbench_test.ANDROID_HJSON % ('org.foo.bar', '')
    expected_browser = crossbench_test.CHROME_BROWSER % expected_hjson
    self.assertEqual(crossbench_test.browser, expected_browser)

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testCrossbenchAndroidDefaultPowerMode(self, _):
    fake_args = _create_crossbench_args('android-chrome-bundle')
    options = run_performance_tests.parse_arguments(fake_args)

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    self.assertEqual(
      crossbench_test.env, ['--env={"cpu_power_mode":"performance"}']
    )

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testCrossbenchAndroidWebPowerUsesSchedPixel(self, _):
    fake_args = _create_crossbench_args(
      'android-chrome-bundle', benchmarks='web-power'
    )
    options = run_performance_tests.parse_arguments(fake_args)

    crossbench_test = run_performance_tests.CrossbenchTest(options, 'dir')

    self.assertEqual(
      crossbench_test.env, ['--env={"cpu_power_mode":"sched_pixel"}']
    )

  def testCrossbenchOfficialBrowser(self):
    fake_args = _create_crossbench_args()
    fake_args.append('--official-browser=chrome-stable-1.2.3.4')
    options = run_performance_tests.parse_arguments(fake_args)

    cb_test = run_performance_tests.CrossbenchTest(options, 'dir')
    command_list = cb_test._generate_command_list(
      cb_test.options.benchmarks, cb_test.options.passthrough_args, 'dir'
    )

    self.assertIn('--browser=chrome-stable-1.2.3.4', command_list)
    # The --official-browser arg should have been removed from command_list.
    self.assertFalse(
      [x for x in command_list if x.startswith('--official-browser')]
    )
    # Crossbench should find the official build of WebDriver, instead of using
    # a path from us.
    self.assertFalse([x for x in command_list if x.startswith('--driver-path')])

  def testCrossbenchExtraBrowserArgs(self):
    fake_args = _create_crossbench_args()
    fake_args.extend(
      ('--extra-browser-args=--a --b --c', '--extra-browser-args=--x')
    )
    options = run_performance_tests.parse_arguments(fake_args)

    cb_test = run_performance_tests.CrossbenchTest(options, 'dir')
    command_list = cb_test._generate_command_list(
      cb_test.options.benchmarks, cb_test.options.passthrough_args, 'dir'
    )

    pos = command_list.index('--')
    expected_list = ['--a', '--b', '--c', '--x']
    if sys.platform == 'darwin':
      expected_list += ['--disable-updater-scheduler']
    self.assertEqual(command_list[pos + 1 :], expected_list)


def _create_crossbench_args(browser='./chrome', benchmarks='speedometer_3.0'):
  return [
    './cb.py',
    '--isolated-script-test-output=output',
    f'--benchmarks={benchmarks}',
    '--benchmark-display-name=speedometer3.crossbench',
    f'--browser={browser}',
  ]


def _write_fake_shard_map(shard_maps_dir, bot, display_name, shard_args):
  shard_map = {
    '0': {
      'crossbench': {
        display_name: {
          'crossbench_name': 'embedder',
          'arguments': shard_args,
        },
      },
    },
  }
  map_path = pathlib.Path(shard_maps_dir) / f'{bot}_map.json'
  map_path.write_text(json.dumps(shard_map), encoding='utf-8')


class CrossbenchShardMapArgsMergeTest(unittest.TestCase):
  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testPreservesUnoverriddenShardFlagsIncludingRepeatedMultiUseFlags(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'gma.embedder.crossbench',
        [
          '--cuj-config=default_cuj.hjson',
          '--embedder-push-files=src1:dst1',
          '--embedder-push-files=src2:dst2',
          '--embedder-push-files=src3:dst3',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=gma.embedder.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--stories=story_a',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertEqual(
      executed_cmd[-5:],
      [
        '--cuj-config=default_cuj.hjson',
        '--embedder-push-files=src1:dst1',
        '--embedder-push-files=src2:dst2',
        '--embedder-push-files=src3:dst3',
        '--stories=story_a',
      ],
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testJobExtraArgsSupersedeShardSetupCommandConfig(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'android-pixel10_webview-perf-pgo',
        'embedder.crossbench',
        [
          '--cuj-config=agsa_cuj_config.hjson',
          '--embedder-setup-command-config=agsa_setup_config.hjson',
          '--embedder-teardown-command-config=agsa_teardown_config.hjson',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=embedder.crossbench',
        '--bot=android-pixel10_webview-perf-pgo',
        '--browser=./chrome',
        '--embedder-setup-command-config=agsa_p90_setup_config.hjson',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertNotIn(
      '--embedder-setup-command-config=agsa_setup_config.hjson', executed_cmd
    )
    self.assertEqual(
      executed_cmd[-3:],
      [
        '--cuj-config=agsa_cuj_config.hjson',
        '--embedder-teardown-command-config=agsa_teardown_config.hjson',
        '--embedder-setup-command-config=agsa_p90_setup_config.hjson',
      ],
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testSpaceSeparatedJobFlagsSupersedeShardEqualsFlags(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'embedder.crossbench',
        [
          '--repetitions=10',
          '--wpr=shard_archive.wprgo',
          '--skip-wpr-script-injection',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=embedder.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--repetitions',
        '25',
        '--wpr',
        'override_archive.wprgo',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        cb_test = run_performance_tests.CrossbenchTest(options, tempdir)
        rc = cb_test.execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertNotIn('--repetitions=10', executed_cmd)
    self.assertEqual(executed_cmd[-2:], ['--repetitions', '25'])
    expected_wpr_path = str(
      run_performance_tests.PAGE_SETS_DATA / 'override_archive.wprgo'
    )
    network_dict = json.loads(cb_test.network[0].split('=', 1)[1])
    self.assertEqual(
      network_dict,
      {
        'type': 'wpr',
        'path': expected_wpr_path,
        'skip_deterministic_script_injection': True,
      },
    )

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testJobFlagsSupersedeSingleOccurrenceEmbedderAndFileserverFlags(
    self, mock_find_browser
  ):
    mock_find_browser.return_value = mock.Mock()
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'embedder.crossbench',
        [
          '--embedder=com.google.android.googlequicksearchbox',
          '--fileserver',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=embedder.crossbench',
        '--bot=fake-bot',
        '--browser=android-webview-standalone-google-bundle',
        '--embedder=org.chromium.webview_shell',
        '--fileserver=custom/www',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        cb_test = run_performance_tests.CrossbenchTest(options, tempdir)

    expected_hjson = cb_test.ANDROID_HJSON % ('org.chromium.webview_shell', '')
    self.assertEqual(cb_test.browser, cb_test.CHROME_BROWSER % expected_hjson)
    network_dict = json.loads(cb_test.network[0].split('=', 1)[1])
    self.assertEqual(
      network_dict,
      {
        'type': 'local',
        'path': str(run_performance_tests.CHROMIUM_SRC_DIR / 'custom/www'),
        'url': 'http://localhost:0',
      },
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testRepeatedJobFlagsSupersedeAllMatchingShardFlags(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'gma.embedder.crossbench',
        [
          '--embedder-push-files=shard1:dst1',
          '--embedder-push-files=shard2:dst2',
          '--stories=default',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=gma.embedder.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--embedder-push-files=job1:dst1',
        '--embedder-push-files=job2:dst2',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertNotIn('--embedder-push-files=shard1:dst1', executed_cmd)
    self.assertNotIn('--embedder-push-files=shard2:dst2', executed_cmd)
    self.assertEqual(
      executed_cmd[-3:],
      [
        '--stories=default',
        '--embedder-push-files=job1:dst1',
        '--embedder-push-files=job2:dst2',
      ],
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testExtraBrowserArgsExtendShardArgsBeforeJobArgs(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'speedometer3.a11y.crossbench',
        ['--extra-browser-args=--force-renderer-accessibility'],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=speedometer_3.0',
        '--benchmark-display-name=speedometer3.a11y.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--extra-browser-args=--disable-features=SessionRestoreInfobar',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    separator_index = executed_cmd.index('--')
    self.assertEqual(
      executed_cmd[separator_index + 1 :],
      [
        '--force-renderer-accessibility',
        '--disable-features=SessionRestoreInfobar',
      ],
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testRawBrowserArgsAfterDoubleDashDoNotSupersedeShardFlags(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'embedder.crossbench',
        ['--enable-features=ShardFeature'],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=embedder.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--',
        '--enable-features=RawBrowserFeature',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertEqual(
      executed_cmd[-3:],
      [
        '--enable-features=ShardFeature',
        '--',
        '--enable-features=RawBrowserFeature',
      ],
    )

  def testJobWprSupersedesShardNetworkAndFileserver(self):
    for shard_network_flag in ('--network=live', '--fileserver'):
      with self.subTest(shard_network_flag=shard_network_flag):
        with tempfile.TemporaryDirectory() as tempdir:
          _write_fake_shard_map(
            tempdir,
            'fake-bot',
            'speedometer3.crossbench',
            [shard_network_flag, '--debug'],
          )
          cli_args = [
            './cb.py',
            f'--isolated-script-test-output={tempdir}/output.json',
            '--benchmarks=speedometer_3.0',
            '--benchmark-display-name=speedometer3.crossbench',
            '--bot=fake-bot',
            '--browser=./chrome',
            '--wpr=override.wprgo',
          ]
          options = run_performance_tests.parse_arguments(cli_args)

          with mock.patch.object(
            run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
          ):
            cb_test = run_performance_tests.CrossbenchTest(options, tempdir)

        network_dict = json.loads(cb_test.network[0].split('=', 1)[1])
        self.assertEqual(
          network_dict,
          {
            'type': 'wpr',
            'path': str(
              run_performance_tests.PAGE_SETS_DATA / 'override.wprgo'
            ),
          },
        )
        self.assertEqual(cb_test.options.passthrough_args, ['--debug'])

  def testJobNetworkSupersedesShardFileserverAndWpr(self):
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'speedometer3.crossbench',
        ['--fileserver', '--debug'],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=speedometer_3.0',
        '--benchmark-display-name=speedometer3.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--network',
        'live',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        cb_test = run_performance_tests.CrossbenchTest(options, tempdir)

    self.assertEqual(cb_test.network, ['--network', 'live'])
    self.assertEqual(cb_test.options.passthrough_args, ['--debug'])

  @mock.patch.object(run_performance_tests.browser_finder, 'FindBrowser')
  def testSpaceSeparatedEmbedderAndFileserverOverrides(self, mock_find_browser):
    mock_find_browser.return_value = mock.Mock()
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'embedder.crossbench',
        [
          '--embedder=com.google.android.googlequicksearchbox',
          '--wpr=shard_archive.wprgo',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=embedder',
        '--benchmark-display-name=embedder.crossbench',
        '--bot=fake-bot',
        '--browser=android-webview-standalone-google-bundle',
        '--embedder',
        'org.chromium.webview_shell',
        '--fileserver',
        'custom/www',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        cb_test = run_performance_tests.CrossbenchTest(options, tempdir)

    expected_hjson = cb_test.ANDROID_HJSON % ('org.chromium.webview_shell', '')
    self.assertEqual(cb_test.browser, cb_test.CHROME_BROWSER % expected_hjson)
    network_dict = json.loads(cb_test.network[0].split('=', 1)[1])
    self.assertEqual(
      network_dict,
      {
        'type': 'local',
        'path': str(run_performance_tests.CHROMIUM_SRC_DIR / 'custom/www'),
        'url': 'http://localhost:0',
      },
    )
    self.assertEqual(cb_test.options.passthrough_args, [])

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testMutuallyExclusiveAndAliasFlagsSupersedeShardCounterparts(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'loading.crossbench',
        [
          '--enable-field-trials=benchmarking',
          '--cool-down-threshold=moderate',
          '--splashscreen=skip',
          '--repetitions=50',
          '--stories=cnn',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=loading',
        '--benchmark-display-name=loading.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--disable-field-trials',
        '--no-cool-down',
        '--no-splash',
        '--repeat=5',
        '--stories',
        '-cnn',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    for superseded in (
      '--enable-field-trials=benchmarking',
      '--cool-down-threshold=moderate',
      '--splashscreen=skip',
      '--repetitions=50',
      '--stories=cnn',
    ):
      self.assertNotIn(superseded, executed_cmd)
    self.assertEqual(
      executed_cmd[-6:],
      [
        '--disable-field-trials',
        '--no-cool-down',
        '--no-splash',
        '--repeat=5',
        '--stories',
        '-cnn',
      ],
    )

  @mock.patch.object(sys, 'platform', 'linux')
  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testProfileSeedAndBrowserCacheConflictGroups(
    self, mock_run_command, mock_convert, mock_upload
  ):
    del mock_convert, mock_upload
    with tempfile.TemporaryDirectory() as tempdir:
      _write_fake_shard_map(
        tempdir,
        'fake-bot',
        'loading.crossbench',
        [
          '--browser-cache-dir=/tmp/bc',
          '--keep-browser-cache',
          '--repeat=5',
        ],
      )
      cli_args = [
        './cb.py',
        f'--isolated-script-test-output={tempdir}/output.json',
        '--benchmarks=loading',
        '--benchmark-display-name=loading.crossbench',
        '--bot=fake-bot',
        '--browser=./chrome',
        '--profile-seed=../../seeded_profile',
        '--clear-browser-cache',
      ]
      options = run_performance_tests.parse_arguments(cli_args)

      with mock.patch.object(
        run_performance_tests, 'SHARD_MAPS_DIR', pathlib.Path(tempdir)
      ):
        rc = run_performance_tests.CrossbenchTest(options, tempdir).execute()

    self.assertEqual(rc, 0)
    executed_cmd = mock_run_command.call_args.args[0]
    self.assertNotIn('--browser-cache-dir=/tmp/bc', executed_cmd)
    self.assertNotIn('--keep-browser-cache', executed_cmd)
    self.assertEqual(
      executed_cmd[-3:],
      [
        '--repeat=5',
        '--profile-seed=../../seeded_profile',
        '--clear-browser-cache',
      ],
    )

    for shard_args, job_args, expected in (
      (
        ['--profile-seed=../../a'],
        ['--user-data-dir=/tmp/ud'],
        ['--user-data-dir=/tmp/ud'],
      ),
      (
        ['--browser-cache-dir', '/tmp/bc'],
        ['--profile-seed', '../../b'],
        ['--profile-seed', '../../b'],
      ),
      (
        ['--browser-cache=/tmp/bc', '--keep-browser-cache'],
        ['--user-data-dir=/tmp/ud'],
        ['--keep-browser-cache', '--user-data-dir=/tmp/ud'],
      ),
      (
        ['--browser-cache=/tmp/bc', '--no-clear-browser-cache'],
        ['--clear-browser-cache-dir'],
        ['--browser-cache=/tmp/bc', '--clear-browser-cache-dir'],
      ),
    ):
      with self.subTest(shard_args=shard_args, job_args=job_args):
        self.assertEqual(
          run_performance_tests._merge_shard_and_passthrough_args(
            shard_args, job_args
          ),
          expected,
        )

  def testBoundaryInputsAndMultiValueFlagGroups(self):
    self.assertEqual(
      run_performance_tests._merge_shard_and_passthrough_args(
        None, ['--stories=cnn']
      ),
      ['--stories=cnn'],
    )
    self.assertEqual(
      run_performance_tests._merge_shard_and_passthrough_args(
        ['--some-list', 'v1', 'v2', '--keep=1'],
        ['--some-list=v3'],
      ),
      ['--keep=1', '--some-list=v3'],
    )


class ArgumentParserTest(unittest.TestCase):
  def testIsolatedScriptTestLauncherRetryLimitNotPassed(self):
    fake_args = ['./run_benchmark', '--isolated-script-test-output=output.json']
    options = run_performance_tests.parse_arguments(fake_args)
    self.assertIsNone(options.isolated_script_test_launcher_retry_limit)

  def testIsolatedScriptTestLauncherRetryLimitZero(self):
    fake_args = [
      './run_benchmark',
      '--isolated-script-test-output=output.json',
      '--isolated-script-test-launcher-retry-limit=0',
    ]
    with mock.patch('logging.warning') as mock_warn:
      options = run_performance_tests.parse_arguments(fake_args)
      self.assertEqual(options.isolated_script_test_launcher_retry_limit, 0)
      mock_warn.assert_not_called()

  def testIsolatedScriptTestLauncherRetryLimitPositive(self):
    fake_args = [
      './run_benchmark',
      '--isolated-script-test-output=output.json',
      '--isolated-script-test-launcher-retry-limit=3',
    ]
    with mock.patch('logging.warning') as mock_warn:
      options = run_performance_tests.parse_arguments(fake_args)
      self.assertEqual(options.isolated_script_test_launcher_retry_limit, 0)
      mock_warn.assert_called_once_with(
        'Ignoring non-zero retry limit %d: '
        'performance tests do not support retries.',
        3,
      )

  def testIsolatedScriptTestLauncherRetryLimitNegative(self):
    fake_args = [
      './run_benchmark',
      '--isolated-script-test-output=output.json',
      '--isolated-script-test-launcher-retry-limit=-2',
    ]
    with mock.patch('logging.warning') as mock_warn:
      options = run_performance_tests.parse_arguments(fake_args)
      self.assertEqual(options.isolated_script_test_launcher_retry_limit, 0)
      mock_warn.assert_called_once_with(
        'Ignoring non-zero retry limit %d: '
        'performance tests do not support retries.',
        -2,
      )

  def testIsolatedScriptTestLauncherRetryLimitInvalidType(self):
    fake_args = [
      './run_benchmark',
      '--isolated-script-test-output=output.json',
      '--isolated-script-test-launcher-retry-limit=abc',
    ]
    with mock.patch('sys.stderr', new_callable=io.StringIO):
      with self.assertRaises(SystemExit):
        run_performance_tests.parse_arguments(fake_args)


class UploadSimpleTestResultsTest(unittest.TestCase):
  _FAKE_LUCI_CONTEXT = (
    '{"result_sink": {"address": "localhost:1234", "auth_token": "tok"}}'
  )

  @mock.patch.object(run_performance_tests.requests, 'post')
  @mock.patch.dict(os.environ, {'LUCI_CONTEXT': '/fake/luci_context.json'})
  @mock.patch(
    'builtins.open',
    new_callable=mock.mock_open,
    read_data=_FAKE_LUCI_CONTEXT,
  )
  def testUploadSimpleTestResultsWithDuration(self, mock_open, mock_post):
    del mock_open
    run_performance_tests.upload_simple_test_results(
      0, 'speedometer3.crossbench', duration=42.125
    )

    mock_post.assert_called_once()
    payload = json.loads(mock_post.call_args.kwargs['data'])
    self.assertEqual(len(payload['testResults']), 1)
    test_result = payload['testResults'][0]
    self.assertEqual(test_result['testId'], 'speedometer3.crossbench')
    self.assertEqual(test_result['status'], 'PASS')
    self.assertTrue(test_result['expected'])
    self.assertEqual(test_result['duration'], '42.125000000s')

  @mock.patch.object(run_performance_tests.requests, 'post')
  @mock.patch.dict(os.environ, {'LUCI_CONTEXT': '/fake/luci_context.json'})
  @mock.patch(
    'builtins.open',
    new_callable=mock.mock_open,
    read_data=_FAKE_LUCI_CONTEXT,
  )
  def testUploadSimpleTestResultsWithoutDuration(self, mock_open, mock_post):
    del mock_open
    run_performance_tests.upload_simple_test_results(1, 'base_perftests')

    mock_post.assert_called_once()
    payload = json.loads(mock_post.call_args.kwargs['data'])
    self.assertEqual(len(payload['testResults']), 1)
    test_result = payload['testResults'][0]
    self.assertEqual(test_result['testId'], 'base_perftests')
    self.assertEqual(test_result['status'], 'FAIL')
    self.assertFalse(test_result['expected'])
    self.assertNotIn('duration', test_result)

  @mock.patch.object(run_performance_tests.requests, 'post')
  @mock.patch.dict(os.environ, {'LUCI_CONTEXT': '/fake/luci_context.json'})
  @mock.patch(
    'builtins.open',
    new_callable=mock.mock_open,
    read_data=_FAKE_LUCI_CONTEXT,
  )
  def testUploadSimpleTestResultsClampsNegativeDuration(
    self, mock_open, mock_post
  ):
    del mock_open
    # Simulate a negative duration caused by a non-monotonic clock adjustment.
    run_performance_tests.upload_simple_test_results(
      0, 'speedometer3.crossbench', duration=-5.25
    )

    mock_post.assert_called_once()
    payload = json.loads(mock_post.call_args.kwargs['data'])
    self.assertEqual(len(payload['testResults']), 1)
    test_result = payload['testResults'][0]
    self.assertEqual(test_result['duration'], '0.000000000s')

  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(run_performance_tests, 'write_simple_test_results')
  @mock.patch.object(
    run_performance_tests.test_env,
    'run_command_output_to_handle',
    return_value=0,
  )
  def testExecuteGtestPerfTestPassesDurationToUpload(
    self, mock_run_command, mock_write_results, mock_upload
  ):
    del mock_run_command, mock_write_results

    class FakeCommandGenerator(object):
      def __init__(self):
        self.executable_name = 'fake_perftests'
        self.ignore_shard_env_vars = False

      def generate(self, unused_path):
        return [self.executable_name]

    tempdir = tempfile.mkdtemp()
    try:
      output_paths = run_performance_tests.OutputFilePaths(
        tempdir, 'fake_perftests'
      ).SetUp()
      with open(output_paths.perf_results, 'w') as fh:
        fh.write('[]')
      # Simulate a non-monotonic time.time() clock stepping backward from
      # 100.0s to 95.0s during execution to verify duration is clamped to 0.0.
      with mock.patch.object(
        run_performance_tests.time, 'time', side_effect=[100.0, 95.0, 95.0]
      ):
        rc = run_performance_tests.execute_gtest_perf_test(
          FakeCommandGenerator(), output_paths, is_unittest=False
        )
      self.assertEqual(rc, 0)
      mock_upload.assert_called_once_with(0, 'fake_perftests', duration=0.0)
    finally:
      shutil.rmtree(tempdir)

  @mock.patch.object(run_performance_tests, 'upload_simple_test_results')
  @mock.patch.object(run_performance_tests, 'write_simple_test_results')
  @mock.patch.object(
    run_performance_tests.crossbench_result_converter, 'convert'
  )
  def testCrossbenchTestFailureWithNonAsciiLogsOnLegacyEncoding(
    self, mock_convert, mock_write_results, mock_upload
  ):
    del mock_convert, mock_write_results, mock_upload
    tempdir = tempfile.mkdtemp()
    try:

      def write_utf8_log(unused_cmd, handle, env=None):
        del env
        # Write raw UTF-8 bytes directly to the file descriptor (matching
        # subprocess stdout in production) containing bytes 0x90 (in U+1F310
        # GLOBE WITH MERIDIANS) and 0x9d (in U+274C CROSS MARK) that are
        # undefined in Windows cp1252. Note: on Linux bots (where the default
        # locale is UTF-8), the read-side open(..., encoding='utf-8') fix is a
        # no-op and primarily exercised on Windows bots, while cp1252_stdout
        # below exercises the stdout reconfigure(..., errors='backslashreplace')
        # path across all platforms.
        os.write(
          handle.fileno(),
          (
            '🌐 STARTING BROWSER Binary: chrome.exe\n'
            '❌ BROWSER FAILED: cb.results\n'
          ).encode('utf-8'),
        )
        return 3

      output_path = os.path.join(tempdir, 'output.json')
      fake_args = (
        ['run_performance_tests.py']
        + _create_crossbench_args()
        + [
          f'--isolated-script-test-output={output_path}',
          '--ignore-benchmark-exit-code',
        ]
      )
      raw_stdout = io.BytesIO()
      cp1252_stdout = io.TextIOWrapper(
        raw_stdout, encoding='cp1252', errors='strict'
      )
      with (
        mock.patch.object(
          run_performance_tests.test_env,
          'run_command_output_to_handle',
          side_effect=write_utf8_log,
        ),
        mock.patch.object(run_performance_tests.sys, 'stdout', cp1252_stdout),
      ):
        rc = run_performance_tests.main(fake_args)

      cp1252_stdout.flush()
      printed = raw_stdout.getvalue().decode('cp1252')
      self.assertEqual(rc, 0)
      self.assertIn(r'\U0001f310 STARTING BROWSER Binary: chrome.exe', printed)
      self.assertIn(r'\u274c BROWSER FAILED: cb.results', printed)
      self.assertNotIn('infrastructure error', printed)
    finally:
      shutil.rmtree(tempdir)


if __name__ == '__main__':
  unittest.main()
