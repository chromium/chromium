# Copyright 2015 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import collections
import contextlib
import hashlib
import json
import logging
import os
import pickle
import posixpath
import re
import shutil
import sys
import tempfile
import time

from devil import base_error
from devil.android import apk_helper
from devil.android import device_errors
from devil.android import device_temp_file
from devil.android import flag_changer
from devil.android.sdk import version_codes
from devil.android import logcat_monitor
from devil.android.tools import system_app
from devil.android.tools import webview_app
from devil.android import device_utils
from devil.utils import cmd_helper
from devil.utils import reraiser_thread
from lib.proto import exception_recorder
from lib.proto import measures
from pylib.base import base_test_result
from pylib.base import output_manager
from pylib.base import test_exception
from pylib.constants import host_paths
from pylib.instrumentation import instrumentation_parser
from pylib.instrumentation import instrumentation_test_instance
from pylib.local.device import local_device_environment
from pylib.local.device import local_device_test_run
from pylib.output import remote_output_manager
from pylib.symbols import stack_symbolizer
from pylib.utils import code_coverage_utils
from pylib.utils import device_dependencies
from pylib.utils import gold_utils
from pylib.utils import instrumentation_tracing
from pylib.utils import test_data_sync
from py_trace_event import trace_event
from py_trace_event import trace_time
from py_utils import contextlib_ext
from py_utils import tempfile_ext
import tombstones

with host_paths.SysPath(
    os.path.join(host_paths.DIR_SOURCE_ROOT, 'third_party'), 0
):
    import jinja2
    import markupsafe  # noqa: F401

_CHROMIUM_TESTS_ROOT = 'chromium_tests_root'
_DEVICE_TEMP_DIR_DATA_ROOT = posixpath.join(
    '/data/local/tmp', _CHROMIUM_TESTS_ROOT
)
_JINJA_TEMPLATE_DIR = os.path.join(
    host_paths.DIR_SOURCE_ROOT, 'build', 'android', 'pylib', 'instrumentation'
)
_JINJA_TEMPLATE_FILENAME = 'render_test.html.jinja'

_TAG = 'test_runner_py'

TIMEOUT_ANNOTATIONS = [
    ('Manual', 1000 * 60 * 60),
    ('IntegrationTest', 10 * 60),
    ('External', 10 * 60),
    ('EnormousTest', 5 * 60),
    ('LargeTest', 2 * 60),
    ('MediumTest', 30),
    ('SmallTest', 10),
]

# Account for Instrumentation and process init overhead.
FIXED_TEST_TIMEOUT_OVERHEAD = 60

# In-process unit test batches (Batch.UNIT_TESTS) often launch
# BlankUiTestActivity but have much smaller overhead than normal tests.
_ESTIMATED_RUNTIME_PER_CLASS_UNIT_TESTS = 1.0
_ESTIMATED_RUNTIME_PER_TEST_UNIT_TESTS = 0.05

# Additional tests in a non-unit batch reuse the first test's activity launch
# (~8 s); on android-x64-rel chrome_public_test_apk leave-one-out replay picks
# ~3 s per additional test.
_ESTIMATED_RUNTIME_PER_BATCHED_TEST = 3.0

# 30 minute max timeout for an instrumentation invocation to avoid shard
# timeouts when tests never finish. The shard timeout is currently 60 minutes,
# so this needs to be less than that.
MAX_BATCH_TEST_TIMEOUT = 30 * 60

LOGCAT_FILTERS = [
    '*:e',
    'chromium:v',
    'cr_*:v',
    'DEBUG:I',
    'StrictMode:D',
    '%s:I' % _TAG,
]

EXTRA_CLANG_COVERAGE_DEVICE_FILE = (
    'BaseChromiumAndroidJUnitRunner.ClangCoverageDeviceFile'
)

EXTRA_SCREENSHOT_FILE = (
    'org.chromium.base.test.ScreenshotOnFailureStatement.ScreenshotFile'
)

EXTRA_TIMEOUT_SCALE = 'BaseChromiumAndroidJUnitRunner.TimeoutScale'

EXTRA_UI_CAPTURE_DIR = 'org.chromium.base.test.util.Screenshooter.ScreenshotDir'

EXTRA_TRACE_FILE = 'BaseChromiumAndroidJUnitRunner.TraceFile'

_EXTRA_RUN_DISABLED_TEST = (
    'org.chromium.base.test.util.DisableIfSkipCheck.RunDisabledTest'
)

_EXTRA_TEST_IS_UNIT = 'BaseChromiumAndroidJUnitRunner.IsUnitTest'

_EXTRA_SKIP_AFTER_CASCADING_FAILURE = (
    'org.chromium.base.test.BaseJUnit4ClassRunner.SkipAfterCascadingFailure'
)

_EXTRA_PACKAGE_UNDER_TEST = (
    'org.chromium.chrome.test.pagecontroller.rules.'
    'ChromeUiApplicationTestRule.PackageUnderTest'
)

_EXTRA_WEBVIEW_PROCESS_MODE = 'AwJUnit4ClassRunner.ProcessMode'

# Tests are hermetic; don't let AndroidJUnitRunner upload usage analytics.
_EXTRA_DISABLE_ANALYTICS = 'disableAnalytics'

# IME id prefix of the CTS MockIme (CtsMockInputMethod.apk).
_CTS_MOCK_IME_ID_PREFIX = 'com.android.cts.mockime/'

# Packages whose soft keyboard gets in the way of tests on desktop devices:
# Gboard, and Speech Services by Google, whose voice keyboard shows as the
# fallback when Gboard is disabled. Gboard is first so that it is enabled first
# after the tests and becomes the default keyboard again.
_DESKTOP_SOFT_KEYBOARD_PACKAGES = (
    device_utils.GBOARD_PKG,
    'com.google.android.tts',
)

# LINT.IfChange
_EXTRA_WEBVIEW_REBASELINE_MODE = (
    'org.chromium.android_webview.test.RebaselineMode'
)
_VALUE_WEBVIEW_REBASELINE_MODE = 'rebaseline'
# LINT.ThenChange(//android_webview/tools/system_webview_shell/layout_tests/src/org/chromium/webview_shell/test/WebViewLayoutTest.java)

FEATURE_ANNOTATION = 'Feature'
RENDER_TEST_FEATURE_ANNOTATION = 'RenderTest'
UI_CAPTURE_FEATURE_ANNOTATION = 'UiCatalogue'

_DEVICE_GOLD_DIR = 'skia_gold'
# A map of Android product models to SDK ints. The keys can be found via `adb
# shell getprop ro.product.model`.
RENDER_TEST_MODEL_SDK_CONFIGS = {
    # Android x64 emulator.
    'sdk_gphone64_x86_64': [32],
    'sdk_gphone16k_x86_64': [37],
}

_BATCH_SUFFIX = '_batch'
# If the batch is too big it starts to fail for command line length reasons.
_UNIT_TEST_MAX_GROUP_SIZE = 200
# With sharding, large batches can unbalance the shards, so break down batches
# of slow tests to a size that should not take more than a couple of minutes to
# run.
_NON_UNIT_TEST_MAX_GROUP_SIZE = 30

# What BaseJUnit4ClassRunner throws when a test fails after another test of its
# class failed in the same batch.
_CASCADING_FAILURE = (
    'org.chromium.base.test.BaseJUnit4ClassRunner$CascadingFailureException'
)
# How many times each try reruns a batch because of cascading failures. When a
# bug makes all of its tests fail, one rerun per test would take too long.
_MAX_CASCADING_RERUNS = 2

_PICKLE_FORMAT_VERSION = 13


class _SkippedWhenListedTests(list):
    """Tests run in one invocation since SkipChecks skipped them when listed."""


class _TestsToRerun(list):
    """Tests of a batch to rerun in a new process, in the same try.

    Each try starts from plain lists, which resets cascading_reruns.
    """

    def __init__(self, tests, cascading_reruns):
        super().__init__(tests)
        self.cascading_reruns = cascading_reruns


def _dict2list(d):
    if isinstance(d, dict):
        return sorted([(k, _dict2list(v)) for k, v in d.items()])
    if isinstance(d, list):
        return [_dict2list(v) for v in d]
    if isinstance(d, tuple):
        return tuple(_dict2list(v) for v in d)
    return d


def _IsSafeDownloadsDir(path):
    """Returns whether |path| is safe to empty with "rm -rf <path>/*".

    Only accepts an absolute, already-normalized path to a "Download" directory
    at least two levels below "/" (e.g. /sdcard/Download or
    /data/media/10/Download). Anything else, such as "", a relative path,
    "/Download" or a path containing "..", is rejected.
    """
    if not path or not posixpath.isabs(path):
        return False
    if posixpath.normpath(path) != path:
        return False
    if posixpath.basename(path) != 'Download':
        return False
    return posixpath.dirname(path) not in ('', '/')


def _UpdateExtrasListener(extras, new_listener):
    existing_listeners = extras.get('listener')
    if existing_listeners:
        # Comma is used to specify multiple listeners. See AndroidJUnitRunner.java
        # in androidx code.
        extras['listener'] = ','.join([existing_listeners, new_listener])
    else:
        extras['listener'] = new_listener


class _TestListPickleException(Exception):
    pass


def _LoadTestsFromPickle(pickle_path, test_mtime, pickle_extras):
    if not os.path.exists(pickle_path):
        raise _TestListPickleException('%s does not exist.' % pickle_path)
    if os.path.getmtime(pickle_path) <= test_mtime:
        raise _TestListPickleException('File is stale: %s' % pickle_path)

    with open(pickle_path, 'rb') as f:
        pickle_data = pickle.load(f)
    if pickle_data['VERSION'] != _PICKLE_FORMAT_VERSION:
        raise _TestListPickleException('PICKLE_FORMAT_VERSION has changed.')
    if pickle_data.get('EXTRAS') != pickle_extras:
        raise _TestListPickleException('PICKLE EXTRAS has changed.')
    return pickle_data['TEST_METHODS']


def _SaveTestsToPickle(pickle_path, tests, pickle_extras):
    pickle_data = {
        'VERSION': _PICKLE_FORMAT_VERSION,
        'EXTRAS': pickle_extras,
        'TEST_METHODS': tests,
    }
    with open(pickle_path, 'wb') as pickle_file:
        pickle.dump(pickle_data, pickle_file)


@contextlib.contextmanager
def _LogTestEndpoints(device, test_name):
    device.RunShellCommand(
        ['log', '-p', 'i', '-t', _TAG, 'START %s' % test_name],
        check_return=True,
    )
    try:
        yield
    finally:
        device.RunShellCommand(
            ['log', '-p', 'i', '-t', _TAG, 'END %s' % test_name],
            check_return=True,
        )


@contextlib.contextmanager
def _VoiceInteractionService(device, use_voice_interaction_service):
    def set_voice_interaction_service(service):
        device.RunShellCommand(
            ['settings', 'put', 'secure', 'voice_interaction_service', service]
        )

    default_voice_interaction_service = None
    try:
        default_voice_interaction_service = device.RunShellCommand(
            ['settings', 'get', 'secure', 'voice_interaction_service'],
            single_line=True,
        )

        set_voice_interaction_service(use_voice_interaction_service)
        yield
    finally:
        set_voice_interaction_service(default_voice_interaction_service)


def DismissCrashDialogs(device):
    # Dismiss any error dialogs. Limit the number in case we have an error
    # loop or we are failing to dismiss.
    packages = set()
    try:
        for _ in range(10):
            package = device.DismissCrashDialogIfNeeded(timeout=10, retries=1)
            if not package:
                break
            packages.add(package)
    except device_errors.CommandFailedError:
        logging.exception('Error while attempting to dismiss crash dialog.')
    return packages


_USAGE_REPORTING_COMPONENT_PREFIX = 'com.google.android.gms/.usagereporting.'


def _HasUsageReportingActivity(device):
    output = device.RunShellCommand(
        ['dumpsys', 'activity', 'activities'],
        check_return=False,
        large_output=True,
    )
    return any(_USAGE_REPORTING_COMPONENT_PREFIX in line for line in output)


def _CloseLeftoverUsageReportingWindow(device):
    """Closes the GMS "Usage & diagnostics" window left by bot provisioning.

    Otherwise it steals focus from the first test (https://crbug.com/496912352).
    """
    if not _HasUsageReportingActivity(device):
        return
    logging.info(
        'Removing desks to close leftover "Usage & diagnostics" window'
    )
    device.RunShellCommand(
        [
            'dumpsys',
            'activity',
            'service',
            'SystemUIService',
            'WMShell',
            'desktopmode',
            'removeAllDesks',
        ],
        check_return=False,
    )
    for _ in range(10):
        time.sleep(0.5)
        if not _HasUsageReportingActivity(device):
            return
    logging.warning('Failed to close leftover "Usage & diagnostics" window')


_CURRENT_FOCUS_CRASH_RE = re.compile(
    r'\s*mCurrentFocus.*Application (Error|Not Responding): (\S+)}'
)


def _ParseTestListOutputFromChromiumListener(output):
    parser = instrumentation_parser.InstrumentationParser(output)
    tests_by_class = collections.defaultdict(list)
    annotations_by_class = {}
    for code, bundle in parser.IterStatus():
        # Code used only by TestListInstrumentationRunListener.
        if code == 5:
            if 'class' in bundle:
                cur_class = bundle['class']
                annotations_by_class[cur_class] = json.loads(
                    bundle['class_annotations']
                )
            tests_by_class[cur_class].append(
                {
                    'method': bundle['method'],
                    'annotations': json.loads(bundle['method_annotations']),
                    'ignored': bundle.get('ignored') == 'true',
                }
            )
        elif 'class' in bundle and 'current' in bundle:
            # From AndroidX Listener.
            # Both listeners are active for APKs built in chromium that do not use
            # BaseChromiumAndroidJUnitRunner for instrumentation (e.g. to be
            # compatible with other build systems).
            continue
        elif code == -1:
            # RESULT_OK
            continue
        else:
            logging.warning('Unexpected code=%s output: %r', code, bundle)

    # GetResult() cannot be called before IterStatus().
    code, result = parser.GetResult()
    if code != instrumentation_parser.RESULT_CODE_OK:
        raise Exception(
            'Test listing failed: %s' % result.get('stream', result)
        )
    return [
        {
            'class': class_name,
            'methods': methods,
            'annotations': annotations_by_class[class_name],
        }
        for class_name, methods in tests_by_class.items()
    ]


def _ParseTestListOutputFromAndroidxListener(output):
    parser = instrumentation_parser.InstrumentationParser(output)
    tests_by_class = collections.defaultdict(list)
    for code, bundle in parser.IterStatus():
        if 'class' in bundle and 'current' in bundle:
            # AndroidX's InstrumentationResultPrinter uses:
            # code=0 for start
            # code=1 for finished
            # code=-3 for ignored.
            if code == 1:
                class_name = bundle.get('class')
                method_name = bundle.get('test')
                # TODO(crbug.com/326260748): Handle spaces in names.
                if any(c in method_name for c in ' *-:'):
                    logging.warning(
                        'Ignoring method with invalid chars: %s.%s',
                        class_name,
                        method_name,
                    )
                    continue
                if class_name and method_name:
                    tests_by_class[class_name].append(
                        {
                            'method': method_name,
                            'annotations': {},
                        }
                    )
        elif code == -1:
            # RESULT_OK
            continue
        else:
            logging.warning('Unexpected code=%s output: %r', code, bundle)
    # GetResult() cannot be called before IterStatus().
    code, result = parser.GetResult()
    if code != instrumentation_parser.RESULT_CODE_OK:
        raise Exception(
            'Test listing failed: %s' % result.get('stream', result)
        )
    return [
        {'class': class_name, 'methods': methods, 'annotations': {}}
        for class_name, methods in tests_by_class.items()
    ]


class LocalDeviceInstrumentationTestRun(
    local_device_test_run.LocalDeviceTestRun
):
    def __init__(self, env, test_instance):
        super().__init__(env, test_instance)
        self._context_managers = collections.defaultdict(list)
        self._flag_changers = {}
        self._webview_flag_changers = {}
        # Per device, the packages that setup disabled and teardown enables
        # again.
        self._packages_disabled_for_test = collections.defaultdict(list)
        self._render_tests_device_output_dir = None
        self._skia_gold_session_manager = None
        self._skia_gold_work_dir = None

    # override
    def TestPackage(self):
        return self._test_instance.suite

    # override
    def SetUp(self):
        @local_device_environment.handle_shard_failures_with(
            self._env.DenylistDevice
        )
        @measures.timed_func('device_setup')
        @trace_event.traced
        def individual_device_set_up(device, host_device_tuples):
            # Functions to run concurrerntly when --concurrent-adb is enabled.
            install_steps = []
            post_install_steps = []

            test_data_root_dir = posixpath.join(
                device.GetExternalStoragePath(), _CHROMIUM_TESTS_ROOT
            )
            if self._test_instance.store_data_dependencies_in_temp:
                test_data_root_dir = _DEVICE_TEMP_DIR_DATA_ROOT

            if self._test_instance.replace_system_package:

                @measures.timed_func('device_setup', 'replace_package')
                @trace_event.traced
                def replace_package(dev):
                    # We need the context manager to be applied before modifying any
                    # shared preference files in case the replacement APK needs to be
                    # set up, and it needs to be applied while the test is running.
                    # Thus, it needs to be applied early during setup, but must still be
                    # applied during _RunTest, which isn't possible using 'with' without
                    # applying the context manager up in test_runner. Instead, we
                    # manually invoke its __enter__ and __exit__ methods in setup and
                    # teardown.
                    system_app_context = system_app.ReplaceSystemApp(
                        dev, self._test_instance.replace_system_package
                    )
                    system_app_context.__enter__()
                    self._context_managers[str(dev)].append(system_app_context)

                install_steps.append(replace_package)

            if self._test_instance.system_packages_to_remove:

                @measures.timed_func('device_setup', 'remove_packages')
                @trace_event.traced
                def remove_packages(dev):
                    logging.info(
                        'Attempting to remove system packages %s',
                        self._test_instance.system_packages_to_remove,
                    )
                    system_app.RemoveSystemApps(
                        dev, self._test_instance.system_packages_to_remove
                    )
                    logging.info('Done removing system packages')

                # This should be at the front in case we're removing the package to make
                # room for another APK installation later on. Since we disallow
                # concurrent adb with this option specified, this should be safe.
                install_steps.insert(0, remove_packages)

            def install_helper(
                apk,
                modules=None,
                fake_modules=None,
                permissions=None,
                additional_locales=None,
            ):

                @instrumentation_tracing.no_tracing
                @measures.timed_func('device_setup', 'install_apk')
                @trace_event.traced
                def install_helper_internal(d, apk_path=None):
                    try:
                        d.Install(
                            apk,
                            modules=modules,
                            fake_modules=fake_modules,
                            permissions=permissions,
                            additional_locales=additional_locales,
                            force_queryable=self._test_instance.IsApkForceQueryable(
                                apk
                            ),
                        )
                    except device_errors.CommandFailedError as e:
                        exception_recorder.register(
                            test_exception.InstallationFailedError(e)
                        )
                        raise
                    except device_errors.CommandTimeoutError as e:
                        exception_recorder.register(
                            test_exception.InstallationTimeoutError(e)
                        )
                        raise
                    except base_error.BaseError as e:
                        exception_recorder.register(
                            test_exception.InstallationError(e)
                        )
                        raise

                return install_helper_internal

            def install_apex_helper(apex):
                @instrumentation_tracing.no_tracing
                @measures.timed_func('device_setup', 'install_apex')
                @trace_event.traced
                def install_helper_internal(d, apk_path=None):
                    d.InstallApex(apex)

                return install_helper_internal

            install_steps.extend(
                install_apex_helper(apex)
                for apex in self._test_instance.additional_apexs
            )

            install_steps.extend(
                install_helper(apk)
                for apk in self._test_instance.additional_apks
            )

            permissions = self._test_instance.test_apk.GetPermissions()
            install_steps.append(
                install_helper(
                    self._test_instance.test_apk,
                    permissions=permissions,
                )
            )

            # We'll potentially need the package names later for setting app
            # compatibility workarounds.
            for apk in self._test_instance.additional_apks + [
                self._test_instance.test_apk
            ]:
                self._installed_packages.append(apk_helper.GetPackageName(apk))

            if self._test_instance.use_webview_provider:

                @measures.timed_func('device_setup', 'use_webview_provider')
                @trace_event.traced
                def use_webview_provider(dev):
                    # We need the context manager to be applied before modifying any
                    # shared preference files in case the replacement APK needs to be
                    # set up, and it needs to be applied while the test is running.
                    # Thus, it needs to be applied early during setup, but must still be
                    # applied during _RunTest, which isn't possible using 'with' without
                    # applying the context manager up in test_runner. Instead, we
                    # manually invoke its __enter__ and __exit__ methods in setup and
                    # teardown.
                    webview_context = webview_app.UseWebViewProvider(
                        dev, self._test_instance.use_webview_provider
                    )
                    webview_context.__enter__()
                    self._context_managers[str(dev)].append(webview_context)

                install_steps.append(use_webview_provider)

            if self._test_instance.use_voice_interaction_service:

                @measures.timed_func(
                    'device_setup', 'use_voice_interaction_service'
                )
                @trace_event.traced
                def use_voice_interaction_service(device):
                    voice_interaction_service_context = (
                        _VoiceInteractionService(
                            device,
                            self._test_instance.use_voice_interaction_service,
                        )
                    )
                    voice_interaction_service_context.__enter__()
                    self._context_managers[str(device)].append(
                        voice_interaction_service_context
                    )

                post_install_steps.append(use_voice_interaction_service)

            # The apk under test needs to be installed last since installing other
            # apks after will unintentionally clear the fake module directory.
            # TODO(wnwen): Make this more robust, fix crbug.com/1010954.
            if self._test_instance.apk_under_test:
                self._installed_packages.append(
                    apk_helper.GetPackageName(
                        self._test_instance.apk_under_test
                    )
                )
                permissions = (
                    self._test_instance.apk_under_test.GetPermissions()
                )
                install_steps.append(
                    install_helper(
                        self._test_instance.apk_under_test,
                        self._test_instance.modules,
                        self._test_instance.fake_modules,
                        permissions,
                        self._test_instance.additional_locales,
                    )
                )

            # Execute any custom setup shell commands
            if self._test_instance.run_setup_commands:

                @measures.timed_func('device_setup', 'run_setup_commands')
                @trace_event.traced
                def run_setup_commands(dev):
                    for cmd in self._test_instance.run_setup_commands:
                        logging.info(
                            'Running custom setup shell command: %s', cmd
                        )
                        dev.RunShellCommand(cmd, shell=True, check_return=True)

                post_install_steps.append(run_setup_commands)

            @measures.timed_func('device_setup', 'set_debug_app')
            @trace_event.traced
            def set_debug_app(dev):
                # Set debug app in order to enable reading command line flags on user
                # builds
                cmd = ['am', 'set-debug-app', '--persistent']
                if self._test_instance.wait_for_java_debugger:
                    cmd.append('-w')
                cmd.append(self._test_instance.target_package)
                dev.RunShellCommand(cmd, check_return=True)

            @measures.timed_func('device_setup', 'approve_app_links')
            @trace_event.traced
            def approve_app_links(dev):
                self._ToggleAppLinks(dev, 'STATE_APPROVED')

            @trace_event.traced
            def disable_system_modals(dev):
                # Disable "Swipe down to exit fullscreen" modal.
                # Disable notification permission dialog in Android T+.
                cmd = (
                    'settings put secure immersive_mode_confirmations confirmed && '
                    'settings put secure notification_permission_enabled 0'
                )
                dev.RunShellCommand(cmd, shell=True, check_return=True)
                # Disable the letterbox education popup in Android T+. It shows
                # the first time an app is letterboxed (e.g. when a test
                # requests portrait on a landscape tablet or desktop) and
                # swallows input meant for the app.
                if dev.build_version_sdk >= version_codes.TIRAMISU:
                    dev.RunShellCommand(
                        [
                            'wm',
                            'set-letterbox-style',
                            '--isEducationEnabled',
                            'false',
                        ],
                        check_return=False,
                    )

            @trace_event.traced
            def close_leftover_system_windows(dev):
                if dev.is_desktop:
                    _CloseLeftoverUsageReportingWindow(dev)

            @trace_event.traced
            def set_vega_permissions(dev):
                # Normally, installation of VrCore automatically grants storage
                # permissions. However, since VrCore is part of the system image on
                # the Vega standalone headset, we don't install the APK as part of test
                # setup. Instead, grant the permissions here so that it can take
                # screenshots.
                if dev.product_name == 'vega':
                    dev.GrantPermissions(
                        'com.google.vr.vrcore',
                        [
                            'android.permission.WRITE_EXTERNAL_STORAGE',
                            'android.permission.READ_EXTERNAL_STORAGE',
                        ],
                    )

            @measures.timed_func('device_setup', 'push_test_data')
            @instrumentation_tracing.no_tracing
            def push_test_data(dev):
                device_root = test_data_root_dir
                # Resolve the path only when need to manipulate data through adb shell
                # commands. Don't resolve if the path is passed to app through flags.
                if self._env.force_main_user:
                    device_root = device.ResolveSpecialPath(device_root)
                resolved_host_device_tuples = (
                    device_dependencies.SubstituteDeviceRoot(
                        host_device_tuples, device_root
                    )
                )
                logging.info('Pushing data dependencies.')
                for h, d in resolved_host_device_tuples:
                    logging.debug('  %r -> %r', h, d)
                test_data_sync.InvalidateMarker(
                    dev, device_root, as_root=self._env.force_main_user
                )
                dev.PlaceNomediaFile(device_root)
                dev.PushChangedFiles(
                    resolved_host_device_tuples,
                    delete_device_stale=True,
                    as_root=self._env.force_main_user,
                )
                if not resolved_host_device_tuples:
                    dev.RunShellCommand(
                        ['rm', '-rf', device_root],
                        check_return=True,
                        as_root=self._env.force_main_user,
                    )
                    dev.RunShellCommand(
                        ['mkdir', '-p', device_root],
                        check_return=True,
                        as_root=self._env.force_main_user,
                    )
                if self._env.force_main_user:
                    # Pushing directly to /data/media/<user> bypasses the
                    # /storage/emulated/<user> FUSE mount, leaving stale
                    # dentries, inode sizes, and page-cache pages in the kernel
                    # VFS cache when tests read via /sdcard.
                    dev.RunShellCommand(
                        'sync && echo 3 > /proc/sys/vm/drop_caches',
                        shell=True,
                        check_return=True,
                        as_root=True,
                    )

            @measures.timed_func('device_setup', 'create_flag_changer')
            @trace_event.traced
            def create_flag_changer(dev):
                flags = self._test_instance.flags
                webview_flags = self._test_instance.webview_flags

                if '--webview-verbose-logging' not in webview_flags:
                    webview_flags.append('--webview-verbose-logging')

                def _get_variations_seed_path_arg(seed_path):
                    seed_path_on_device = device_dependencies.DevicePathFor(
                        seed_path
                    )
                    test_seed_path = (
                        device_dependencies.SubstituteDeviceRootSingle(
                            seed_path_on_device, test_data_root_dir
                        )
                    )
                    return '--variations-test-seed-path={0}'.format(
                        test_seed_path
                    )

                if self._test_instance.variations_test_seed_path:
                    flags.append(
                        _get_variations_seed_path_arg(
                            self._test_instance.variations_test_seed_path
                        )
                    )

                if self._test_instance.webview_variations_test_seed_path:
                    webview_flags.append(
                        _get_variations_seed_path_arg(
                            self._test_instance.webview_variations_test_seed_path
                        )
                    )

                if flags or webview_flags:
                    self._CreateFlagChangersIfNeeded(dev)

                if flags:
                    logging.debug('Attempting to set flags: %r', flags)
                    self._flag_changers[str(dev)].AddFlags(flags)

                if webview_flags:
                    logging.debug(
                        'Attempting to set WebView flags: %r', webview_flags
                    )
                    self._webview_flag_changers[str(dev)].AddFlags(
                        webview_flags
                    )

            @measures.timed_func('device_setup', 'setup_soft_keyboard')
            @trace_event.traced
            def setup_soft_keyboard(dev):
                self._ResetLeftoverCtsMockIme(dev)
                flags = self._test_instance.flags
                # Treat as desktop if the flag is present.
                is_desktop = dev.is_desktop or any(
                    '--force-desktop-android' in f for f in flags
                )

                if not dev.IsApplicationInstalled(device_utils.GBOARD_PKG):
                    pass
                elif is_desktop:
                    self._DisableDesktopSoftKeyboards(dev)
                elif dev.build_version_sdk >= version_codes.BAKLAVA:
                    logging.info(
                        'Enabling Gboard and setting preferences for '
                        'non-desktop Baklava+'
                    )
                    try:
                        dev.SetAppEnabled(device_utils.GBOARD_PKG, True)
                    except device_errors.CommandFailedError as e:
                        logging.warning('Failed to enable Gboard: %s', e)

                    # Writing Gboard's private prefs requires root; skip on non-rooted
                    # devices.
                    if dev.HasRoot():
                        try:
                            with dev.GboardPreferences() as gboard_prefs:
                                # Disable the stylus.
                                gboard_prefs.SetBoolean('enable_scribe', False)
                                # Always show the soft keyboard.
                                gboard_prefs.SetBoolean(
                                    'pk_always_show_vk', True
                                )
                        except device_errors.CommandFailedError as e:
                            logging.warning(
                                'Failed to set Gboard preferences: %s', e
                            )

                    # Enable Voice IME for non-desktop to restore it if previously
                    # disabled.
                    try:
                        logging.info(
                            'Enabling com.google.android.tts package for non-desktop'
                        )
                        dev.SetAppEnabled('com.google.android.tts', True)
                    except device_errors.CommandFailedError as e:
                        logging.warning(
                            'Failed to enable com.google.android.tts '
                            '(expected if not present): %s',
                            e,
                        )

            install_steps += [
                push_test_data,
                create_flag_changer,
                setup_soft_keyboard,
            ]
            post_install_steps += [
                self._SetDefaultBrowserApp,
                set_debug_app,
                approve_app_links,
                disable_system_modals,
                close_leftover_system_windows,
                set_vega_permissions,
                DismissCrashDialogs,
            ]

            def bind_crash_handler(step, dev):
                return lambda: self._RetryOnSystemCrash(step, dev)

            install_steps = [
                bind_crash_handler(s, device) for s in install_steps
            ]
            post_install_steps = [
                bind_crash_handler(s, device) for s in post_install_steps
            ]

            try:
                if self._env.concurrent_adb:
                    reraiser_thread.RunAsync(install_steps)
                    reraiser_thread.RunAsync(post_install_steps)
                else:
                    for step in install_steps + post_install_steps:
                        step()
                if self._test_instance.store_tombstones:
                    tombstones.ClearAllTombstones(device)
            except device_errors.CommandFailedError:
                if not device.IsOnline():
                    raise

                # A bugreport can be large and take a while to generate, so only capture
                # one if we're using a remote manager.
                if isinstance(
                    self._env.output_manager,
                    remote_output_manager.RemoteOutputManager,
                ):
                    logging.error(
                        'Error when setting up device for tests. Taking a bugreport for '
                        'investigation. This may take a while...'
                    )
                    report_name = '%s.bugreport' % device.serial
                    with self._env.output_manager.ArchivedTempfile(
                        report_name, 'bug_reports'
                    ) as report_file:
                        device.TakeBugReport(report_file.name)
                    logging.error('Bug report saved to %s', report_file.Link())
                raise

        self._env.parallel_devices.pMap(
            individual_device_set_up, self._test_instance.GetDataDependencies()
        )
        # Created here instead of on a per-test basis so that the downloaded
        # expectations can be re-used between tests, saving a significant amount
        # of time.
        self._skia_gold_work_dir = tempfile.mkdtemp()
        self._skia_gold_session_manager = (
            gold_utils.AndroidSkiaGoldSessionManager(
                self._skia_gold_work_dir,
                self._test_instance.skia_gold_properties,
            )
        )
        if self._test_instance.wait_for_java_debugger:
            logging.warning('*' * 80)
            logging.warning(
                'Waiting for debugger to attach to process: %s',
                self._test_instance.target_package,
            )
            logging.warning('*' * 80)

    # override
    def TearDown(self):
        shutil.rmtree(self._skia_gold_work_dir)
        self._skia_gold_work_dir = None
        self._skia_gold_session_manager = None
        # By default, teardown will invoke ADB. When receiving SIGTERM due to a
        # timeout, there's a high probability that ADB is non-responsive. In these
        # cases, sending an ADB command will potentially take a long time to time
        # out. Before this happens, the process will be hard-killed for not
        # responding to SIGTERM fast enough.
        if self._received_sigterm:
            return

        @local_device_environment.handle_shard_failures_with(
            self._env.DenylistDevice
        )
        @trace_event.traced
        def individual_device_tear_down(dev):
            if str(dev) in self._flag_changers:
                self._flag_changers[str(dev)].Restore()

            if self._webview_flag_changers[str(dev)].GetCurrentFlags():
                self._webview_flag_changers[str(dev)].Restore()

            self._ClearDefaultBrowserApp(dev)

            # Don't leave CTS MockIme as the default IME for the next task.
            self._ResetLeftoverCtsMockIme(dev)

            # Don't leave a desktop device without its keyboards.
            self._RestoreDesktopSoftKeyboards(dev)

            # Don't leave files published to Downloads for the next task.
            self._CleanDownloads(dev)

            # Remove package-specific configuration
            dev.RunShellCommand(['am', 'clear-debug-app'], check_return=True)

            # Execute any custom teardown shell commands
            for cmd in self._test_instance.run_teardown_commands:
                logging.info('Running custom teardown shell command: %s', cmd)
                dev.RunShellCommand(cmd, shell=True, check_return=True)

            # If we've force approved app links for a package, undo that now.
            self._ToggleAppLinks(dev, 'STATE_NO_RESPONSE')

            # Context manager exit handlers are applied in reverse order
            # of the enter handlers.
            for context in reversed(self._context_managers[str(dev)]):
                context.__exit__(*sys.exc_info())

        self._env.parallel_devices.pMap(individual_device_tear_down)

    def _DisableDesktopSoftKeyboards(self, dev):
        """Disables the packages that show a soft keyboard on desktop devices.

        Remembers the ones that were enabled, so that
        _RestoreDesktopSoftKeyboards() can enable them again. A package that
        was already disabled is left that way after the tests.
        """
        user_id = dev.GetCurrentUser()
        for package in _DESKTOP_SOFT_KEYBOARD_PACKAGES:
            # The filter of `pm list packages` matches substrings.
            was_enabled = f'package:{package}' in dev.RunShellCommand(
                [
                    'pm',
                    'list',
                    'packages',
                    '-e',
                    '--user',
                    str(user_id),
                    package,
                ],
                check_return=True,
            )
            if not was_enabled:
                continue
            logging.info('Disabling %s for desktop environment', package)
            dev.SetAppEnabled(package, False, user_id=user_id)
            self._packages_disabled_for_test[str(dev)].append(
                (package, user_id)
            )

    def _RestoreDesktopSoftKeyboards(self, dev):
        """Enables the packages that _DisableDesktopSoftKeyboards() disabled.

        Otherwise a developer's device is left without Gboard and without
        Speech Services by Google, which also provides speech recognition.
        """
        for package, user_id in self._packages_disabled_for_test.pop(
            str(dev), []
        ):
            try:
                logging.info('Enabling %s again', package)
                dev.SetAppEnabled(package, True, user_id=user_id)
            except device_errors.CommandFailedError as e:
                logging.warning('Failed to enable %s again: %s', package, e)

    def _ResetLeftoverCtsMockIme(self, dev):
        """Resets the default IME if it was left as the CTS MockIme.

        Prior tasks on shared Swarming devices can leave
        com.android.cts.mockime/.MockIme as Settings.Secure.DEFAULT_INPUT_METHOD
        without an active MockImeSession. MockIme then crashes in onCreate()
        whenever an input field is focused, so the soft keyboard never shows
        (https://crbug.com/567650995).

        This only resets the IME settings; it does not uninstall MockIme, since
        CTS suites install it as an additional APK and set it up themselves via
        MockImeSession (https://crrev.com/c/8494669).
        """
        try:
            default_ime = dev.RunShellCommand(
                ['settings', 'get', 'secure', 'default_input_method'],
                single_line=True,
                check_return=True,
            )
            if not default_ime.startswith(_CTS_MOCK_IME_ID_PREFIX):
                return
            logging.warning(
                'Resetting leftover CTS MockIme default IME: %s', default_ime
            )
            dev.RunShellCommand(['ime', 'reset'], check_return=True)
        except device_errors.CommandFailedError as e:
            logging.warning('Failed to reset CTS MockIme default IME: %s', e)

    def _CleanDownloads(self, dev):
        """Removes files that tests left in the shared Downloads directory.

        Tests that publish to Downloads (e.g. offline pages) leave files behind
        on reused Swarming devices. On Android Q+ these are also tracked by
        MediaStore, and stale entries make later publishes under the same name
        fail with a UNIQUE constraint error on files._data. Deleting through
        MediaStore removes both the files and their database rows; a plain rm
        only removes the files.
        """
        if dev.build_version_sdk >= version_codes.Q:
            try:
                dev.RunShellCommand(
                    [
                        'content',
                        'delete',
                        '--uri',
                        'content://media/external/downloads',
                    ],
                    check_return=True,
                )
            except device_errors.CommandFailedError as e:
                logging.warning(
                    'Failed to clean Downloads in MediaStore: %s', e
                )

        try:
            downloads_dir = posixpath.join(
                dev.GetExternalStoragePath(), 'Download'
            )
            if self._env.force_main_user:
                downloads_dir = dev.ResolveSpecialPath(downloads_dir)
        except device_errors.CommandFailedError as e:
            logging.warning('Failed to resolve the Downloads directory: %s', e)
            return

        if not _IsSafeDownloadsDir(downloads_dir):
            # Never let an empty, relative or root-level path turn this into
            # a recursive delete of something else (e.g. "rm -rf /*").
            logging.warning(
                'Not cleaning unexpected Downloads path: %r', downloads_dir
            )
            return

        try:
            dev.RunShellCommand(
                'rm -rf %s/*' % cmd_helper.SingleQuote(downloads_dir),
                shell=True,
                check_return=True,
                as_root=self._env.force_main_user,
            )
        except device_errors.CommandFailedError as e:
            logging.warning('Failed to clean the Downloads directory: %s', e)

    def _SetDefaultBrowserApp(self, dev):
        # Safely granting the browser role requires the
        # "set-bypassing-role-qualification" ADB command, which was introduced in
        # Android 13 (API 33).
        if dev.build_version_sdk < version_codes.TIRAMISU:
            return

        browser_activity_names = (
            self._test_instance.test_apk.GetActivityNamesWithCategory(
                'android.intent.category.APP_BROWSER'
            )
        )
        if browser_activity_names:
            # By default, the add-role-holder command targets the system user
            # (User 0).
            #
            # However, some bots (such as automotive bots) run in the Headless System
            # User Mode, where User 0 runs in the background, while the actual
            # "driver" user is usually User 10 (or higher).
            #
            # Therefore, we must specify the current user ID when running the
            # add-role-holder command as the test APK may not be installed for
            # User 0.
            #
            # Additionally, we should bypass role qualification in case the test APK
            # doesn't meet Android requirements for the browser role (such as
            # declaring specific Intent filters in its manifest to handle web links).
            user_id = dev.GetCurrentUser()
            dev.RunShellCommand(
                ['cmd', 'role', 'set-bypassing-role-qualification', 'true'],
                check_return=True,
            )
            dev.RunShellCommand(
                [
                    'cmd',
                    'role',
                    'add-role-holder',
                    '--user',
                    str(user_id),
                    'android.app.role.BROWSER',
                    self._test_instance.test_apk.GetPackageName(),
                ],
                check_return=True,
            )

    def _ClearDefaultBrowserApp(self, dev):
        # We only set the test APK as the default browser app for Android 13+.
        # See _SetDefaultBrowserApp().
        if dev.build_version_sdk < version_codes.TIRAMISU:
            return

        browser_activity_names = (
            self._test_instance.test_apk.GetActivityNamesWithCategory(
                'android.intent.category.APP_BROWSER'
            )
        )
        if browser_activity_names:
            user_id = dev.GetCurrentUser()
            dev.RunShellCommand(
                [
                    'cmd',
                    'role',
                    'remove-role-holder',
                    '--user',
                    str(user_id),
                    'android.app.role.BROWSER',
                    self._test_instance.test_apk.GetPackageName(),
                ],
                check_return=True,
            )
            dev.RunShellCommand(
                ['cmd', 'role', 'set-bypassing-role-qualification', 'false'],
                check_return=True,
            )

    def _ToggleAppLinks(self, dev, state):
        # The set-app-links command was added in Android 12 (sdk = 31). The
        # restrictions that require us to set the app links were also added in
        # Android 12, so doing nothing on earlier Android versions is fine.
        if dev.build_version_sdk < version_codes.S:
            return

        package = self._test_instance.approve_app_links_package
        domain = self._test_instance.approve_app_links_domain

        if not package or not domain:
            return

        cmd = ['pm', 'set-app-links', '--package', package, state, domain]
        dev.RunShellCommand(cmd, check_return=True)

    def _CreateFlagChangersIfNeeded(self, device):
        self._webview_flag_changers.setdefault(
            str(device),
            flag_changer.FlagChanger(device, 'webview-command-line'),
        )

        if str(device) not in self._flag_changers:
            cmdline_file = 'test-cmdline-file'
            if self._test_instance.use_apk_under_test_flags_file:
                if self._test_instance.package_info:
                    cmdline_file = self._test_instance.package_info.cmdline_file
                else:
                    raise Exception(
                        'No PackageInfo found but'
                        '--use-apk-under-test-flags-file is specified.'
                    )
            changer = flag_changer.FlagChanger(device, cmdline_file)
            # Ensure that any existing flags are cleared so that there cannot be any
            # conflicts with added flags.
            changer.RemoveFlags(changer.GetCurrentFlags())
            self._flag_changers[str(device)] = changer

    # override
    def _CreateShardsForDevices(self, tests):
        """Create shards of tests to run on devices.

        Args:
          tests: List containing tests or test groups.

        Returns:
          List of tests or groups.
        """
        # Each test or test group will be a single shard.
        return tests

    def _GetTestsFromPickle(self, pickle_extras):
        test_apk_path = self._test_instance.test_apk.path
        pickle_path = '%s-testlist.pickle' % test_apk_path
        test_mtime = os.path.getmtime(test_apk_path)

        try:
            raw_tests = _LoadTestsFromPickle(
                pickle_path, test_mtime, pickle_extras
            )
            logging.info('Using cached test list.')
        except _TestListPickleException as e:
            logging.info('Not using cached test list: %s', e)
            raw_tests = None
        return raw_tests, pickle_path

    # override
    def _GetTests(self):
        ti = self._test_instance
        use_dexdump = (
            not ti.has_chromium_test_listener
            and ti.has_external_annotation_filters
        )
        run_disabled = ti.GetRunDisabledFlag()
        # run_disabled effects test listing only when using AndroidJUnitRunner.
        use_androidx_runner = (
            not use_dexdump and not ti.has_chromium_test_listener
        )
        pickle_extras = (
            use_dexdump,
            use_androidx_runner and run_disabled,
            # Listed tests note which tests the device skips.
            sorted(d.build_fingerprint for d in self._env.devices),
            list(ti.flags),
        )
        raw_tests, pickle_path = self._GetTestsFromPickle(pickle_extras)

        if raw_tests is None:
            if use_dexdump:
                # This path is hit by CTS tests.
                # The androidx test runner does not surface annotations, and
                # dexdump does not handle parameterized tests. Combine the two
                # to capture both parameterization and annotations.
                logging.info(
                    'Getting tests from runner and annotations from dexdump'
                )
                dex_tests = instrumentation_test_instance.GetTestsFromDexdump(
                    ti.test_apk.path
                )
                dex_by_class = {
                    c['class']: (
                        c['annotations'],
                        {m['method']: m['annotations'] for m in c['methods']},
                    )
                    for c in dex_tests
                }
                no_annotations = ({}, {})
                default_method_annotations = {'MediumTest': None}
                raw_tests = self._GetTestsFromRunner(run_disabled=run_disabled)
                for clazz in raw_tests:
                    class_ann, method_anns = dex_by_class.get(
                        clazz['class'], no_annotations
                    )
                    clazz['annotations'] = class_ann
                    for method in clazz['methods']:
                        base_method = method['method'].split('[')[0]
                        method['annotations'] = method_anns.get(
                            base_method, default_method_annotations
                        )
            else:
                logging.info(
                    'Getting tests by having %s list them.',
                    ti.junit4_runner_class,
                )
                raw_tests = self._GetTestsFromRunner(run_disabled=run_disabled)
            _SaveTestsToPickle(pickle_path, raw_tests, pickle_extras)

        tests = ti.ProcessRawTests(raw_tests)
        tests = self._ApplyExternalSharding(
            tests, ti.external_shard_index, ti.total_external_shards
        )
        return self._PackSkippedWhenListedTests(tests)

    def _PackSkippedWhenListedTests(self, tests):
        """Packs invocations whose tests were all skipped when listed.

        Each `am instrument` costs ~1s even when SkipChecks skip all of its
        tests. The runner's SkipChecks reported these tests as skipped when
        listing them. This runs after sharding, so each shard runs the same
        tests.
        """
        if self._test_instance.GetRunDisabledFlag():
            # Listing does not pass --run-disabled, so DisableIf answers differ.
            return tests
        # Invocations that are not packed, and packs as
        # (invocations, their tests).
        unpacked, packs = [], []
        for t in tests:
            group = t if isinstance(t, list) else [t]
            # Parameterized flags are set per invocation (see _RunTest), and
            # listing did not see them.
            if not all(
                x.get('ignored_when_listed') and 'flags' not in x for x in group
            ):
                unpacked.append(t)
            elif (
                packs
                and len(packs[-1][1]) + len(group)
                <= _NON_UNIT_TEST_MAX_GROUP_SIZE
            ):
                packs[-1][0].append(t)
                packs[-1][1].extend(group)
            else:
                packs.append(([t], _SkippedWhenListedTests(group)))
        # Packing a single invocation would not save anything.
        return unpacked + [p if len(o) > 1 else o[0] for o, p in packs]

    # override
    def GetTestsForListing(self):
        # Parent class implementation assumes _GetTests() returns strings rather
        # than dicts.
        test_dicts = self._GetTests()
        test_dicts = local_device_test_run.FlattenTestList(test_dicts)
        return sorted(
            '{}#{}'.format(d['class'], d['method']) for d in test_dicts
        )

    # override
    def _GroupTests(self, tests):
        batched_tests, other_tests = self._GroupTestsIntoBatchesAndOthers(tests)
        batched_tests_split = self._SplitBatchesAboveMaxSize(batched_tests)
        all_tests = batched_tests_split + other_tests

        return all_tests

    def _GroupTestsIntoBatchesAndOthers(self, tests):
        batched_tests = dict()
        other_tests = []
        for test in tests:
            annotations = test['annotations']
            if 'Batch' in annotations and 'RequiresRestart' not in annotations:
                batch_name = annotations['Batch']['value']
                if not batch_name:
                    batch_name = test['class']

                # Feature flags won't work in instrumentation tests unless the activity
                # is restarted.
                # Tests with identical features are grouped to minimize restarts.
                # UnitTests that specify flags always use Features.JUnitProcessor, so
                # they don't need to be split.
                if batch_name != 'UnitTests':
                    if 'Features$EnableFeatures' in annotations:
                        batch_name += '|enabled:' + ','.join(
                            sorted(
                                annotations['Features$EnableFeatures']['value']
                            )
                        )
                    if 'Features$DisableFeatures' in annotations:
                        batch_name += '|disabled:' + ','.join(
                            sorted(
                                annotations['Features$DisableFeatures']['value']
                            )
                        )
                    if 'CommandLineFlags$Add' in annotations:
                        batch_name += '|cmd_line_add:' + ','.join(
                            sorted(annotations['CommandLineFlags$Add']['value'])
                        )
                    if 'CommandLineFlags$Remove' in annotations:
                        batch_name += '|cmd_line_remove:' + ','.join(
                            sorted(
                                annotations['CommandLineFlags$Remove']['value']
                            )
                        )

                # WebView tests run in 2 process modes (single and multi). We must
                # restart the process for each mode, so this means singleprocess tests
                # and multiprocess tests must not be in the same batch.
                webview_multiprocess_mode = (
                    base_test_result.MULTIPROCESS_SUFFIX in test['method']
                )
                if webview_multiprocess_mode:
                    batch_name += '|multiprocess_mode'
                batched_tests.setdefault(batch_name, []).append(test)
            else:
                other_tests.append(test)
        for tests_in_batch in batched_tests.values():
            tests_in_batch.sort(key=_dict2list)
        return batched_tests, other_tests

    def _SplitBatchesAboveMaxSize(self, batched_tests):
        batched_tests_split = []
        for batch_name, tests_in_batch in batched_tests.items():
            if batch_name.startswith('UnitTests'):
                max_group_size = _UNIT_TEST_MAX_GROUP_SIZE
            else:
                max_group_size = _NON_UNIT_TEST_MAX_GROUP_SIZE
            for i in range(0, len(tests_in_batch), max_group_size):
                batched_tests_split.append(
                    tests_in_batch[i : i + max_group_size]
                )
        return batched_tests_split

    # override
    def _GetUniqueTestName(self, test):
        if isinstance(test, list):
            test = test[-1]
        return instrumentation_test_instance.GetUniqueTestName(test)

    # override
    def _GetTestsToRetry(self, tests, try_results):
        # Retry tests of a pack one by one, in their own invocations.
        tests = [
            x
            for t in tests
            for x in (t if isinstance(t, _SkippedWhenListedTests) else [t])
        ]
        return super()._GetTestsToRetry(tests, try_results)

    def _RunSkippedWhenListedTests(self, device, tests):
        """Runs a pack of tests in one invocation.

        The tests still run so that the device reports them as skipped, as it
        does when they run in separate invocations. SkipChecks skip them
        without running any test code. Listing is only a hint, so any test
        that the device does not skip by a SkipCheck is rerun alone, and only
        that result is kept.
        """
        results, _ = self._RunTest(device, list(tests))
        # Only keep skips by SkipChecks: they happen before any test code runs,
        # so they cannot depend on earlier tests in the pack. Assume skips
        # happen after the test's rules and @Before ran here.
        skipped = set(
            r.GetName()
            for r in results
            if r.GetType() == base_test_result.ResultType.SKIP
            and not r.skipped_by_assumption
        )
        results = [r for r in results if r.GetName() in skipped]
        tests_to_rerun = []
        for t in tests:
            name = self._GetUniqueTestName(t)
            if name not in skipped:
                # E.g. a @Restriction(INTERNET) test listed while offline.
                logging.warning('Rerunning not skipped test %s alone.', name)
                solo_results, solo_rerun = self._RunTest(device, t)
                results += solo_results
                tests_to_rerun += solo_rerun or []
        return results, tests_to_rerun or None

    # override
    def _RunTest(self, device, test):
        if isinstance(test, _SkippedWhenListedTests):
            return self._RunSkippedWhenListedTests(device, test)
        extras = {_EXTRA_DISABLE_ANALYTICS: 'true'}

        if self._test_instance.GetRunDisabledFlag():
            extras[_EXTRA_RUN_DISABLED_TEST] = 'true'

        if self._test_instance.is_unit_test:
            extras[_EXTRA_TEST_IS_UNIT] = 'true'

        cascading_reruns = getattr(test, 'cascading_reruns', 0)
        rerun_cascading_failures = cascading_reruns < _MAX_CASCADING_RERUNS
        if rerun_cascading_failures:
            extras[_EXTRA_SKIP_AFTER_CASCADING_FAILURE] = 'true'

        # Provide package name under test for apk_under_test.
        if self._test_instance.apk_under_test:
            package_name = self._test_instance.apk_under_test.GetPackageName()
            extras[_EXTRA_PACKAGE_UNDER_TEST] = package_name

        flags_to_add = []
        if self._test_instance.coverage_directory:
            coverage_basename = '%s' % (
                '%s_%s_group' % (test[0]['class'], test[0]['method'])
                if isinstance(test, list)
                else '%s_%s' % (test['class'], test['method'])
            )
            # Note for multi-user: when the main user is a secondary user, the path
            # like "/sdcard/chrome" can be still used as it is when used by commands
            # like "am instrument". But it needs to be converted when used by commands
            # like "mkdir", "ls", "rm", with the method ResolveSpecialPath, and root
            # permission.
            coverage_directory = os.path.join(
                device.GetExternalStoragePath(), 'chrome', 'test', 'coverage'
            )
            # Setting up for jacoco coverage.
            extras['coverage'] = 'true'
            jacoco_coverage_device_file = os.path.join(
                coverage_directory, coverage_basename
            )
            jacoco_coverage_device_file += '.exec'
            extras['coverageFile'] = jacoco_coverage_device_file

            if self._env.force_main_user:
                coverage_directory = device.ResolveSpecialPath(
                    coverage_directory
                )
            if not device.PathExists(
                coverage_directory, as_root=self._env.force_main_user
            ):
                # Root permission is needed when accessing a secondary user's path.
                device.RunShellCommand(
                    ['mkdir', '-p', coverage_directory],
                    check_return=True,
                    as_root=self._env.force_main_user,
                )

            # Setting up for clang coverage.
            device_clang_profile_dir = (
                code_coverage_utils.GetDeviceClangCoverageDir(device)
            )
            # "%2m" is used to expand to 2 raw profiles at runtime. "%p" writes
            # process ID.
            # "%c" enables continuous mode. See crbug.com/1468343, crbug.com/1518474
            # For more details, refer to:
            #   https://clang.llvm.org/docs/SourceBasedCodeCoverage.html
            clang_profile_filename = '%s_%s.profraw' % (
                coverage_basename,
                '%2m_%p%c',
            )
            extras[EXTRA_CLANG_COVERAGE_DEVICE_FILE] = posixpath.join(
                device_clang_profile_dir, clang_profile_filename
            )
            if self._test_instance.use_native_coverage_listener:
                _UpdateExtrasListener(
                    extras,
                    'org.chromium.base.test.NativeCoverageInstrumentationRunListener',
                )

        if self._test_instance.enable_breakpad_dump:
            # Use external storage directory so that the breakpad dump can be accessed
            # by the test APK in addition to the apk_under_test.
            breakpad_dump_directory = os.path.join(
                device.GetExternalStoragePath(), 'chromium_dumps'
            )
            flags_to_add.append(
                '--breakpad-dump-location=' + breakpad_dump_directory
            )
            if self._env.force_main_user:
                breakpad_dump_directory = device.ResolveSpecialPath(
                    breakpad_dump_directory
                )
            if device.PathExists(
                breakpad_dump_directory, as_root=self._env.force_main_user
            ):
                device.RemovePath(
                    breakpad_dump_directory,
                    recursive=True,
                    as_root=self._env.force_main_user,
                )

        # Save screenshot if screenshot dir is specified (save locally) or if
        # a GS bucket is passed (save in cloud).
        screenshot_device_file = device_temp_file.DeviceTempFile(
            device.adb,
            suffix='.png',
            dir=device.GetExternalStoragePath(),
            device_utils=device,
        )
        extras[EXTRA_SCREENSHOT_FILE] = screenshot_device_file.name

        # Set up the screenshot directory. This needs to be done for each test so
        # that we only get screenshots created by that test. It has to be on
        # external storage since the default location doesn't allow file creation
        # from the instrumentation test app on Android L and M.
        if _IsUiCaptureTest(test):
            ui_capture_dir = device_temp_file.NamedDeviceTemporaryDirectory(
                device.adb,
                dir=device.GetExternalStoragePath(),
                device_utils=device,
            )
            extras[EXTRA_UI_CAPTURE_DIR] = ui_capture_dir.name
        else:
            ui_capture_dir = contextlib.nullcontext()

        if self._env.trace_output:
            trace_device_file = device_temp_file.DeviceTempFile(
                device.adb,
                suffix='.json',
                dir=device.GetExternalStoragePath(),
                device_utils=device,
            )
            extras[EXTRA_TRACE_FILE] = trace_device_file.name

        target = '%s/%s' % (
            self._test_instance.test_package,
            self._test_instance.junit4_runner_class,
        )
        if isinstance(test, list):

            def name_and_timeout(t):
                n = instrumentation_test_instance.GetTestName(t)
                i = self._GetTimeoutFromAnnotations(t['annotations'], n)
                return (n, i)

            test_names, timeouts = list(
                zip(*(name_and_timeout(t) for t in test))
            )

            test_method_name = instrumentation_test_instance.GetTestName(
                test[0]
            )
            test_name = test_method_name + _BATCH_SUFFIX
            test_display_name = test_name
            extras['testMethodName'] = test_method_name
            extras['class'] = ','.join(test_names)
            timeout = min(
                MAX_BATCH_TEST_TIMEOUT,
                FIXED_TEST_TIMEOUT_OVERHEAD + sum(timeouts),
            )
        else:
            test_name = instrumentation_test_instance.GetTestName(test)
            test_display_name = self._GetUniqueTestName(test)

            extras['testMethodName'] = test_name
            extras['class'] = test_name
            if 'flags' in test and test['flags']:
                flags_to_add.extend(test['flags'])
            timeout = (
                FIXED_TEST_TIMEOUT_OVERHEAD
                + self._GetTimeoutFromAnnotations(
                    test['annotations'], test_display_name
                )
            )

            timeout_scale = self._test_instance.timeout_scale * (
                self.GetTimeoutScaleFromAnnotations(test['annotations'])
            )
            if timeout_scale != 1:
                extras[EXTRA_TIMEOUT_SCALE] = str(
                    self._test_instance.timeout_scale
                )

        if self._test_instance.wait_for_java_debugger:
            timeout = None
        logging.info('preparing to run %s: %s', test_display_name, test)

        if _IsRenderTest(test):
            self._render_tests_device_output_dir = (
                device_temp_file.NamedDeviceTemporaryDirectory(
                    device.adb,
                    dir=device.GetExternalStoragePath(),
                    device_utils=device,
                )
            )
            flags_to_add.append(
                '--render-test-output-dir=%s'
                % self._render_tests_device_output_dir.name
            )

        if self._test_instance.webview_rebaseline_mode:
            extras[_EXTRA_WEBVIEW_REBASELINE_MODE] = (
                _VALUE_WEBVIEW_REBASELINE_MODE
            )

        if flags_to_add:
            self._CreateFlagChangersIfNeeded(device)
            self._flag_changers[str(device)].PushFlags(add=flags_to_add)

        time_ms = lambda: int(time.time() * 1e3)  # noqa: E731
        start_ms = time_ms()

        with ui_capture_dir:
            with self._ArchiveLogcat(device, test_name) as logcat_file:
                try:
                    output = device.StartInstrumentation(
                        target,
                        raw=True,
                        extras=extras,
                        timeout=timeout,
                        retries=0,
                    )
                except device_errors.CommandFailedError as e:
                    exception_recorder.register(
                        test_exception.StartInstrumentationFailedError(e)
                    )
                    raise
                except device_errors.CommandTimeoutError as e:
                    exception_recorder.register(
                        test_exception.StartInstrumentationTimeoutError(e)
                    )
                    raise
                except base_error.BaseError as e:
                    exception_recorder.register(
                        test_exception.StartInstrumentationError(e)
                    )
                    raise

            duration_ms = time_ms() - start_ms

            with contextlib_ext.Optional(
                trace_event.trace('ProcessResults'), self._env.trace_output
            ):
                output = self._test_instance.MaybeDeobfuscateLines(output)
                # TODO(jbudorick): Make instrumentation tests output a JSON so this
                # doesn't have to parse the output.
                parser = instrumentation_parser.InstrumentationParser(output)
                statuses = list(parser.IterStatus())
                result_code, result_bundle = parser.GetResult()
                results = self._test_instance.GenerateTestResults(
                    result_code,
                    result_bundle,
                    statuses,
                    duration_ms,
                    device.product_cpu_abi,
                    self._test_instance.symbolizer,
                )

            if self._env.trace_output:
                self._SaveTraceData(trace_device_file, device, test['class'])

            def restore_flags():
                if flags_to_add:
                    self._flag_changers[str(device)].Restore()

            def handle_coverage_data():
                if self._test_instance.coverage_directory:
                    try:
                        if not os.path.exists(
                            self._test_instance.coverage_directory
                        ):
                            os.makedirs(self._test_instance.coverage_directory)

                        # Handling Jacoco coverage data.
                        # Retries add time to test execution.
                        jacoco_device_file = jacoco_coverage_device_file
                        if self._env.force_main_user:
                            jacoco_device_file = device.ResolveSpecialPath(
                                jacoco_device_file
                            )
                        if device.PathExists(
                            jacoco_device_file,
                            as_root=self._env.force_main_user,
                            retries=0,
                        ):
                            device.PullFile(
                                jacoco_device_file,
                                self._test_instance.coverage_directory,
                                as_root=self._env.force_main_user,
                            )
                            device.RemovePath(
                                jacoco_device_file,
                                force=True,
                                as_root=self._env.force_main_user,
                            )
                        else:
                            logging.warning(
                                'Jacoco coverage file does not exist: %s',
                                jacoco_device_file,
                            )

                        # Handling Clang coverage data.
                        clang_profile_dir = device_clang_profile_dir
                        if self._env.force_main_user:
                            clang_profile_dir = device.ResolveSpecialPath(
                                clang_profile_dir
                            )
                        code_coverage_utils.PullAndMaybeMergeClangCoverageFiles(
                            device,
                            clang_profile_dir,
                            self._test_instance.coverage_directory,
                            coverage_basename,
                            as_root=self._env.force_main_user,
                        )

                    except (OSError, base_error.BaseError) as e:
                        logging.warning(
                            'Failed to handle coverage data after tests: %s', e
                        )

            def handle_render_test_data():
                if _IsRenderTest(test):
                    # Render tests do not cause test failure by default. So we have to
                    # check to see if any failure images were generated even if the test
                    # does not fail.
                    try:
                        self._ProcessRenderTestResults(device, results)
                    finally:
                        device_output_dir_path = (
                            self._render_tests_device_output_dir.name
                        )
                        if self._env.force_main_user:
                            device_output_dir_path = device.ResolveSpecialPath(
                                device_output_dir_path
                            )
                        device.RemovePath(
                            device_output_dir_path,
                            recursive=True,
                            force=True,
                            as_root=self._env.force_main_user,
                        )
                        self._render_tests_device_output_dir = None

            def pull_ui_screen_captures():
                if not _IsUiCaptureTest(test):
                    return
                screenshots = []
                source_dir = ui_capture_dir.name
                if self._env.force_main_user:
                    source_dir = device.ResolveSpecialPath(source_dir)
                for filename in device.ListDirectory(
                    source_dir, as_root=self._env.force_main_user
                ):
                    if filename.endswith('.json'):
                        screenshots.append(pull_ui_screenshot(filename))
                if screenshots:
                    json_archive_name = 'ui_capture_%s_%s.json' % (
                        test_name.replace('#', '.'),
                        time.strftime('%Y%m%dT%H%M%S-UTC', time.gmtime()),
                    )
                    with self._env.output_manager.ArchivedTempfile(
                        json_archive_name,
                        'ui_capture',
                        output_manager.Datatype.JSON,
                    ) as json_archive:
                        json.dump(screenshots, json_archive)
                    _SetLinkOnResults(
                        results, test_name, 'ui screenshot', json_archive.Link()
                    )

            def pull_ui_screenshot(filename):
                source_dir = ui_capture_dir.name
                if self._env.force_main_user:
                    source_dir = device.ResolveSpecialPath(source_dir)
                json_path = posixpath.join(source_dir, filename)
                json_data = json.loads(
                    device.ReadFile(
                        json_path, as_root=self._env.force_main_user
                    )
                )
                image_file_path = posixpath.join(
                    source_dir, json_data['location']
                )
                with self._env.output_manager.ArchivedTempfile(
                    json_data['location'],
                    'ui_capture',
                    output_manager.Datatype.PNG,
                ) as image_archive:
                    device.PullFile(
                        image_file_path,
                        image_archive.name,
                        as_root=self._env.force_main_user,
                    )
                json_data['image_link'] = image_archive.Link()
                return json_data

            def pull_baseline_profile():
                # Search though status responses for the one with the key we are
                # looking for.
                for _, bundle in statuses:
                    baseline_profile_path = bundle.get(
                        'additionalTestOutputFile_baseline-profile-ts'
                    )
                    if baseline_profile_path:
                        # Found it.
                        break
                else:
                    # This test does not generate a baseline profile.
                    return
                with self._env.output_manager.ArchivedTempfile(
                    'baseline_profile.txt', 'baseline_profile'
                ) as baseline_profile:
                    device.PullFile(
                        baseline_profile_path, baseline_profile.name
                    )
                _SetLinkOnResults(
                    results,
                    test_name,
                    'baseline_profile',
                    baseline_profile.Link(),
                )
                logging.warning(
                    'Baseline Profile Location %s', baseline_profile.Link()
                )

            # While constructing the TestResult objects, we can parallelize several
            # steps that involve ADB. These steps should NOT depend on any info in
            # the results! Things such as whether the test CRASHED have not yet been
            # determined.
            post_test_steps = [
                restore_flags,
                handle_coverage_data,
                handle_render_test_data,
                pull_ui_screen_captures,
                pull_baseline_profile,
            ]
            if self._env.concurrent_adb:
                reraiser_thread.RunAsync(post_test_steps)
            else:
                for step in post_test_steps:
                    step()

        if logcat_file:
            _SetLinkOnResults(results, test_name, 'logcat', logcat_file.Link())

        # Update the result name if the test used flags.
        if flags_to_add:
            for r in results:
                if r.GetName() == test_name:
                    r.SetName(test_display_name)

        # Add NOTRUN results for any missing tests.
        iterable_test = test if isinstance(test, list) else [test]
        test_names = set(self._GetUniqueTestName(t) for t in iterable_test)
        results_names = set(r.GetName() for r in results)
        results.extend(
            base_test_result.BaseTestResult(
                u, base_test_result.ResultType.NOTRUN
            )
            for u in test_names.difference(results_names)
        )

        # Update the result type if we detect a crash.
        try:
            crashed_packages = DismissCrashDialogs(device)
            # Assume test package convention of ".test" suffix
            if any(
                p in self._test_instance.test_package for p in crashed_packages
            ):
                for r in results:
                    if r.GetType() == base_test_result.ResultType.UNKNOWN:
                        r.SetType(base_test_result.ResultType.CRASH)
            elif (
                crashed_packages
                and len(results) == 1
                and results[0].GetType() != base_test_result.ResultType.PASS
            ):
                # Add log message and set failure reason if:
                #   1) The app crash was likely not caused by the test.
                #   AND
                #   2) The app crash possibly caused the test to fail.
                # Crashes of the package under test are assumed to be the test's fault.
                _AppendToLogForResult(
                    results[0],
                    'OS displayed error dialogs for {}'.format(
                        ', '.join(crashed_packages)
                    ),
                )
                results[0].SetFailureReason(
                    '{} Crashed'.format(','.join(crashed_packages))
                )
        except device_errors.CommandTimeoutError:
            logging.warning('timed out when detecting/dismissing error dialogs')
            # Attach screenshot to the test to help with debugging the dialog boxes.
            self._SaveScreenshot(
                device,
                screenshot_device_file,
                test_display_name,
                results,
                'dialog_box_screenshot',
            )

        # The crash result can be set above or in
        # InstrumentationTestRun.GenerateTestResults. If a test crashes,
        # subprocesses such as the one used by EmbeddedTestServerRule can be left
        # alive in a bad state, so kill them now.
        for r in results:
            if r.GetType() == base_test_result.ResultType.CRASH:
                for apk in self._test_instance.additional_apks:
                    device.ForceStop(apk.GetPackageName())

        # Handle failures by:
        #   - optionally taking a screenshot
        #   - logging the raw output at ERROR level
        #   - clearing the application state while persisting permissions
        if any(
            r.GetType()
            not in (
                base_test_result.ResultType.PASS,
                base_test_result.ResultType.SKIP,
            )
            for r in results
        ):
            self._SaveScreenshot(
                device,
                screenshot_device_file,
                test_display_name,
                results,
                'post_test_screenshot',
            )

            logging.error(
                'detected failure in %s. raw output:', test_display_name
            )
            for l in output:  # noqa: E741
                logging.error('  %s', l)
            if not self._env.skip_clear_data:
                if self._test_instance.package_info:
                    permissions = (
                        self._test_instance.apk_under_test.GetPermissions()
                        if self._test_instance.apk_under_test
                        else None
                    )
                    device.ClearApplicationState(
                        self._test_instance.package_info.package,
                        permissions=permissions,
                    )
                if self._test_instance.enable_breakpad_dump:
                    device.RemovePath(
                        breakpad_dump_directory,
                        recursive=True,
                        as_root=self._env.force_main_user,
                    )
        else:
            logging.debug('raw output from %s:', test_display_name)
            for l in output:  # noqa: E741
                logging.debug('  %s', l)

        if self._test_instance.store_tombstones:
            resolved_tombstones = tombstones.ResolveTombstones(
                device,
                resolve_all_tombstones=True,
                include_stack_symbols=False,
                wipe_tombstones=True,
                tombstone_symbolizer=self._test_instance.symbolizer,
            )
            if resolved_tombstones:
                tombstone_filename = 'tombstones_%s_%s' % (
                    time.strftime('%Y%m%dT%H%M%S-UTC', time.gmtime()),
                    device.serial,
                )
                with self._env.output_manager.ArchivedTempfile(
                    tombstone_filename, 'tombstones'
                ) as tombstone_file:
                    tombstone_file.write('\n'.join(resolved_tombstones))

                # Associate tombstones with first crashing test.
                for result in results:
                    if result.GetType() == base_test_result.ResultType.CRASH:
                        result.SetLink('tombstones', tombstone_file.Link())
                        break
                else:
                    # We don't always detect crashes correctly. In this case,
                    # associate with the first test.
                    results[0].SetLink('tombstones', tombstone_file.Link())

        notrun_tests = set(
            r.GetName()
            for r in results
            if r.GetType() == base_test_result.ResultType.NOTRUN
        )

        # A test that failed after another test of its class failed may only
        # have failed because of the state that test left behind. Rerun it in
        # a new process to see if it fails on its own, along with the tests
        # that were skipped after it.
        cascading_failures = set(
            r.GetName()
            for r in results
            if (r.GetFailureReason() or '').startswith(_CASCADING_FAILURE)
        )
        if cascading_failures and rerun_cascading_failures:
            names = cascading_failures | notrun_tests
            rerun = [
                t for t in iterable_test if self._GetUniqueTestName(t) in names
            ]
            return results, _TestsToRerun(rerun, cascading_reruns + 1)

        # If a test that is batched crashes, the rest of the tests in that batch
        # won't be ran and will have their status left as NOTRUN in results,
        # so rerun the tests. (see crbug/1127935)
        # Need to "unbatch" the tests, so that on subsequent tries, the tests can
        # get ran individually. This prevents an unrecognized crash from preventing
        # the tests in the batch from being ran. Running the test as unbatched does
        # not happen until a retry happens at the local_device_test_run/environment
        # level.
        tests_to_rerun = _TestsToRerun([], cascading_reruns)
        for t in iterable_test:
            if self._GetUniqueTestName(t) in notrun_tests:
                prior_attempts = t.get('run_attempts', 0)
                t['run_attempts'] = prior_attempts + 1
                # It's possible every test in the batch could crash, so need to
                # try up to as many times as tests that there are.
                if prior_attempts < len(results):
                    if t['annotations']:
                        t['annotations'].pop('Batch', None)
                    tests_to_rerun.append(t)

        # If we have a crash that isn't recognized as a crash in a batch, the tests
        # will be marked as NOTRUN. Sometimes a test failure causes a crash, but
        # the crash isn't recorded because the failure was detected first.
        # To avoid useless reruns, don't try rerunning. They will
        # get rerun individually at the local_device_test_run/environment level.
        # as the "Batch" annotation was removed.
        found_crash_or_fail = False
        for r in results:
            if (
                r.GetType() == base_test_result.ResultType.CRASH
                or r.GetType() == base_test_result.ResultType.FAIL
            ):
                found_crash_or_fail = True
                break
        if not found_crash_or_fail:
            # Don't bother rerunning since the unrecognized crashes in
            # the batch will keep failing.
            tests_to_rerun = None

        return results, tests_to_rerun if tests_to_rerun else None

    def _GetTestsFromRunner(self, run_disabled):
        def list_tests(d):
            def _run(dev):
                junit4_runner_class = self._test_instance.junit4_runner_class
                test_package = self._test_instance.test_package
                extras = {
                    _EXTRA_DISABLE_ANALYTICS: 'true',
                    'log': 'true',
                    # Workaround for https://github.com/mockito/mockito/issues/922
                    'notPackage': 'net.bytebuddy',
                }
                if self._test_instance.webview_process_mode:
                    extras[_EXTRA_WEBVIEW_PROCESS_MODE] = (
                        self._test_instance.webview_process_mode
                    )
                if self._test_instance.timeout_scale != 1:
                    extras[EXTRA_TIMEOUT_SCALE] = str(
                        self._test_instance.timeout_scale
                    )

                # BaseChromiumAndroidJUnitRunner ignores this bundle value (and always
                # adds the listener). This is needed to enable the the listener when
                # using AndroidJUnitRunner directly.
                if self._test_instance.has_chromium_test_listener:
                    _UpdateExtrasListener(
                        extras,
                        'org.chromium.testing.TestListInstrumentationRunListener',
                    )
                elif not run_disabled:
                    extras['notAnnotation'] = 'androidx.test.filters.FlakyTest'

                target = '%s/%s' % (test_package, junit4_runner_class)
                timeout = 240
                if self._test_instance.wait_for_java_debugger:
                    timeout = None
                with self._ArchiveLogcat(dev, 'list_tests'):
                    test_list_run_output = dev.StartInstrumentation(
                        target,
                        raw=True,
                        extras=extras,
                        retries=0,
                        timeout=timeout,
                    )
                if (
                    'INSTRUMENTATION_RESULT: shortMsg=Process crashed.'
                    in test_list_run_output
                ):
                    # Message output by ActivityManagerService when app crashes.
                    logging.error(
                        'Crashed detected. Output was: \n%s',
                        test_list_run_output,
                    )
                    return None
                if self._test_instance.has_chromium_test_listener:
                    logging.info(
                        'Parsing tests from TestListInstrumentationRunListener'
                    )
                    return _ParseTestListOutputFromChromiumListener(
                        test_list_run_output
                    )
                logging.info(
                    'Parsing tests from androidx InstrumentationResultPrinter'
                )
                return _ParseTestListOutputFromAndroidxListener(
                    test_list_run_output
                )

            return self._RetryOnSystemCrash(_run, d)

        raw_test_lists = self._env.parallel_devices.pMap(list_tests).pGet(None)

        # If all devices failed to list tests, raise an exception.
        # Check that tl is not None and is not empty.
        if all(not tl for tl in raw_test_lists):
            raise device_errors.CommandFailedError(
                'Failed to list tests on any device'
            )

        # Get the first viable list of raw tests
        raw_tests = [tl for tl in raw_test_lists if tl][0]

        return raw_tests

    @contextlib.contextmanager
    def _ArchiveLogcat(self, device, test_name):
        stream_name = 'logcat_%s_shard%s_%s_%s' % (
            test_name.replace('#', '.'),
            self._test_instance.external_shard_index,
            time.strftime('%Y%m%dT%H%M%S-UTC', time.gmtime()),
            device.serial,
        )

        logcat_file = None
        logmon = None
        try:
            with self._env.output_manager.ArchivedTempfile(
                stream_name,
                'logcat',
                output_manager.Datatype.TEXT,
                self._test_instance.GetLogcatPackageNames(),
            ) as logcat_file:
                symbolizer = stack_symbolizer.PassThroughSymbolizerPool(
                    device.product_cpu_abi,
                    os.path.dirname(self._test_instance.apk_under_test.path)
                    if self._test_instance.apk_under_test
                    else None,
                )
                with symbolizer:
                    with logcat_monitor.LogcatMonitor(
                        device.adb,
                        filter_specs=local_device_environment.LOGCAT_FILTERS,
                        output_file=logcat_file.name,
                        transform_func=lambda lines: symbolizer.TransformLines(
                            self._test_instance.MaybeDeobfuscateLines(lines)
                        ),
                        check_error=False,
                    ) as logmon:
                        with contextlib_ext.Optional(
                            trace_event.trace(test_name), self._env.trace_output
                        ):
                            yield logcat_file
        finally:
            if logmon:
                logmon.Close()
            if logcat_file and logcat_file.Link():
                logging.critical('Logcat saved to %s', logcat_file.Link())

    def _SaveTraceData(self, trace_device_file, device, test_class):
        trace_host_file = self._env.trace_output

        device_file_path = trace_device_file.name
        if self._env.force_main_user:
            device_file_path = device.ResolveSpecialPath(device_file_path)
        if device.PathExists(
            device_file_path, as_root=self._env.force_main_user
        ):
            try:
                java_trace_json = device.ReadFile(
                    device_file_path, as_root=self._env.force_main_user
                )
            except IOError as e:
                raise Exception('error pulling trace file from device') from e
            finally:
                trace_device_file.close()

            process_name = '%s (device %s)' % (test_class, device.serial)
            process_hash = int(hashlib.md5(process_name).hexdigest()[:6], 16)

            java_trace = json.loads(java_trace_json)
            java_trace.sort(key=lambda event: event['ts'])

            get_date_command = 'echo $EPOCHREALTIME'
            device_time = device.RunShellCommand(
                get_date_command, single_line=True
            )
            device_time = float(device_time) * 1e6
            system_time = trace_time.Now()
            time_difference = system_time - device_time

            threads_to_add = set()
            for event in java_trace:
                # Ensure thread ID and thread name will be linked in the metadata.
                threads_to_add.add((event['tid'], event['name']))

                event['pid'] = process_hash

                # Adjust time stamp to align with Python trace times (from
                # trace_time.Now()).
                event['ts'] += time_difference

            for tid, thread_name in threads_to_add:
                thread_name_metadata = {
                    'pid': process_hash,
                    'tid': tid,
                    'ts': 0,
                    'ph': 'M',
                    'cat': '__metadata',
                    'name': 'thread_name',
                    'args': {'name': thread_name},
                }
                java_trace.append(thread_name_metadata)

            process_name_metadata = {
                'pid': process_hash,
                'tid': 0,
                'ts': 0,
                'ph': 'M',
                'cat': '__metadata',
                'name': 'process_name',
                'args': {'name': process_name},
            }
            java_trace.append(process_name_metadata)

            java_trace_json = json.dumps(java_trace)
            java_trace_json = java_trace_json.rstrip(' ]')

            with open(trace_host_file, 'r') as host_handle:
                host_contents = host_handle.readline()

            if host_contents:
                java_trace_json = ',%s' % java_trace_json.lstrip(' [')

            with open(trace_host_file, 'a') as host_handle:
                host_handle.write(java_trace_json)

    def _SaveScreenshot(
        self, device, screenshot_device_file, test_name, results, link_name
    ):
        screenshot_filename = '%s-%s.png' % (
            test_name,
            time.strftime('%Y%m%dT%H%M%S-UTC', time.gmtime()),
        )
        device_file_path = screenshot_device_file.name
        if self._env.force_main_user:
            device_file_path = device.ResolveSpecialPath(device_file_path)
        if device.PathExists(
            device_file_path, as_root=self._env.force_main_user
        ):
            with self._env.output_manager.ArchivedTempfile(
                screenshot_filename, 'screenshot', output_manager.Datatype.PNG
            ) as screenshot_host_file:
                try:
                    device.PullFile(
                        device_file_path,
                        screenshot_host_file.name,
                        as_root=self._env.force_main_user,
                    )
                finally:
                    screenshot_device_file.close()
            _SetLinkOnResults(
                results, test_name, link_name, screenshot_host_file.Link()
            )

    def _ProcessRenderTestResults(self, device, results):
        if not self._render_tests_device_output_dir:
            return
        # TODO(b/295350872): Remove this and other timestamp logging in Gold-related
        # code once the source of flaky slowness is tracked down.
        logging.info('Starting render test result processing')
        start_time = time.time()
        self._ProcessSkiaGoldRenderTestResults(device, results)
        logging.info(
            'Render test result processing took %fs', time.time() - start_time
        )

    def _ProcessSkiaGoldRenderTestResults(self, device, results):
        gold_dir = posixpath.join(
            self._render_tests_device_output_dir.name, _DEVICE_GOLD_DIR
        )
        logging.info('Starting Gold directory existence check')
        start_time = time.time()
        try:
            if not device.PathExists(gold_dir):
                return
        finally:
            logging.info(
                'Gold directory existence check took %fs',
                time.time() - start_time,
            )

        gold_properties = self._test_instance.skia_gold_properties
        with tempfile_ext.NamedTemporaryDirectory() as host_dir:
            use_luci = not (
                gold_properties.local_pixel_tests
                or gold_properties.no_luci_auth
            )

            # Pull everything at once instead of pulling individually, as it's
            # slightly faster since each command over adb has some overhead compared
            # to doing the same thing locally.
            host_dir = os.path.join(host_dir, _DEVICE_GOLD_DIR)

            logging.info('Starting Gold directory pull')
            start_time = time.time()
            device.PullFile(gold_dir, host_dir)
            logging.info(
                'Gold directory pull took %fs', time.time() - start_time
            )

            for image_name in os.listdir(host_dir):
                if not image_name.endswith('.png'):
                    continue

                render_name = image_name[:-4]
                json_name = render_name + '.json'
                json_path = os.path.join(host_dir, json_name)
                image_path = os.path.join(host_dir, image_name)
                full_test_name = None
                if not os.path.exists(json_path):
                    _FailTestIfNecessary(results, full_test_name)
                    _AppendToLog(
                        results,
                        full_test_name,
                        'Unable to find corresponding JSON file for image %s '
                        'when doing Skia Gold comparison.' % image_name,
                    )
                    continue

                # Add 'ignore': '1' if a comparison failure would not be surfaced, as
                # that implies that we aren't actively maintaining baselines for the
                # test. This helps prevent unrelated CLs from getting comments posted to
                # them.
                should_rewrite = False
                with open(json_path) as infile:
                    # All the key/value pairs in the JSON file are strings, so convert
                    # to a bool.
                    json_dict = json.load(infile)
                    optional_dict = json_dict.get('optional_keys', {})
                    if 'optional_keys' in json_dict:
                        should_rewrite = True
                        del json_dict['optional_keys']
                    fail_on_unsupported = optional_dict.get(
                        'fail_on_unsupported_configs', 'false'
                    )
                    fail_on_unsupported = fail_on_unsupported.lower() == 'true'
                    # Grab the full test name so we can associate the comparison with a
                    # particular test, which is necessary if tests are batched together.
                    # Remove the key/value pair from the JSON since we don't need/want to
                    # upload it to Gold.
                    full_test_name = json_dict.get('full_test_name')
                    if 'full_test_name' in json_dict:
                        should_rewrite = True
                        del json_dict['full_test_name']

                supported_sdks_for_device = RENDER_TEST_MODEL_SDK_CONFIGS.get(
                    device.product_model, []
                )
                is_unsupported_config = (
                    device.build_version_sdk not in supported_sdks_for_device
                    or self._env.skia_gold_consider_unsupported
                )
                running_on_unsupported = (
                    is_unsupported_config and not fail_on_unsupported
                )
                should_ignore_in_gold = running_on_unsupported
                # We still want to fail the test even if we're ignoring the image in
                # Gold if we're running on a supported configuration, so
                # should_ignore_in_gold != should_hide_failure.
                should_hide_failure = running_on_unsupported
                if should_ignore_in_gold:
                    # This is put in the regular keys dict instead of the optional one
                    # because ignore rules do not apply to optional keys.
                    json_dict['ignore'] = '1'
                if should_rewrite:
                    with open(json_path, 'w') as outfile:
                        json.dump(json_dict, outfile)

                gold_session = (
                    self._skia_gold_session_manager.GetSkiaGoldSession(
                        keys_input=json_path
                    )
                )

                logging.info('Starting Gold comparison')
                start_time = time.time()
                try:
                    status, error = gold_session.RunComparison(
                        name=render_name,
                        png_file=image_path,
                        output_manager=self._env.output_manager,
                        use_luci=use_luci,
                        optional_keys=optional_dict,
                    )
                except Exception as e:
                    _FailTestIfNecessary(results, full_test_name)
                    _AppendToLog(
                        results,
                        full_test_name,
                        'Skia Gold comparison raised exception: %s' % e,
                    )
                    continue
                finally:
                    logging.info(
                        'Gold comparison took %fs', time.time() - start_time
                    )

                if not status:
                    continue

                # Don't fail the test if we ran on an unsupported configuration unless
                # the test has explicitly opted in, as it's likely that baselines
                # aren't maintained for that configuration.
                if should_hide_failure:
                    message = (
                        'Gold comparison for %s failed, but ' % render_name
                    )
                    if self._env.skia_gold_consider_unsupported:
                        message += 'the --skia-gold-consider-unsupported flag was passed'
                    else:
                        message += (
                            'model %s with SDK %d is not a supported configuration'
                            % (device.product_model, device.build_version_sdk)
                        )

                    if self._test_instance.skia_gold_properties.local_pixel_tests:
                        message += (
                            '. This failure would be ignored on the bots, but failing '
                            'since tests are being run locally.'
                        )
                        _AppendToLog(results, full_test_name, message)
                    else:
                        message += ', so ignoring failure.'
                        _AppendToLog(results, full_test_name, message)
                        continue

                _FailTestIfNecessary(results, full_test_name)
                failure_log = (
                    'Skia Gold reported failure for RenderTest %s. See '
                    'RENDER_TESTS.md for how to fix this failure.' % render_name
                )
                status_codes = self._skia_gold_session_manager.GetSessionClass().StatusCodes
                if status == status_codes.AUTH_FAILURE:
                    _AppendToLog(
                        results,
                        full_test_name,
                        'Gold authentication failed with output %s' % error,
                    )
                elif status == status_codes.INIT_FAILURE:
                    _AppendToLog(
                        results,
                        full_test_name,
                        'Gold initialization failed with output %s' % error,
                    )
                elif status == status_codes.COMPARISON_FAILURE_REMOTE:
                    public_triage_link, internal_triage_link = (
                        gold_session.GetTriageLinks(render_name)
                    )
                    if not public_triage_link:
                        _AppendToLog(
                            results,
                            full_test_name,
                            'Failed to get triage link for %s, raw output: %s'
                            % (render_name, error),
                        )
                        _AppendToLog(
                            results,
                            full_test_name,
                            'Reason for no triage link: %s'
                            % gold_session.GetTriageLinkOmissionReason(
                                render_name
                            ),
                        )
                        continue
                    if gold_properties.IsTryjobRun():
                        _SetLinkOnResults(
                            results,
                            full_test_name,
                            'Public Skia Gold triage link for entire CL',
                            public_triage_link,
                        )
                        _SetLinkOnResults(
                            results,
                            full_test_name,
                            'Internal Skia Gold triage link for entire CL',
                            internal_triage_link,
                        )
                    else:
                        _SetLinkOnResults(
                            results,
                            full_test_name,
                            'Public Skia Gold triage link for %s' % render_name,
                            public_triage_link,
                        )
                        _SetLinkOnResults(
                            results,
                            full_test_name,
                            'Internal Skia Gold triage link for %s'
                            % render_name,
                            internal_triage_link,
                        )
                    _AppendToLog(results, full_test_name, failure_log)

                elif status == status_codes.COMPARISON_FAILURE_LOCAL:
                    given_link = gold_session.GetGivenImageLink(render_name)
                    closest_link = gold_session.GetClosestImageLink(render_name)
                    diff_link = gold_session.GetDiffImageLink(render_name)

                    processed_template_output = _GenerateRenderTestHtml(
                        render_name, given_link, closest_link, diff_link
                    )
                    # We include the timestamp in the HTML results filename so that
                    # multiple tries from the same run do not clobber each other.
                    timestamp = time.strftime(
                        '%Y%m%dT%H%M%S-UTC', time.gmtime()
                    )
                    html_results_name = f'{render_name}_{timestamp}.html'
                    with self._env.output_manager.ArchivedTempfile(
                        html_results_name,
                        'gold_local_diffs',
                        output_manager.Datatype.HTML,
                    ) as html_results:
                        html_results.write(processed_template_output)
                    _SetLinkOnResults(
                        results,
                        full_test_name,
                        render_name,
                        html_results.Link(),
                    )
                    _AppendToLog(
                        results,
                        full_test_name,
                        'See %s link for diff image with closest positive.'
                        % render_name,
                    )
                elif status == status_codes.LOCAL_DIFF_FAILURE:
                    _AppendToLog(
                        results,
                        full_test_name,
                        'Failed to generate diffs from Gold: %s' % error,
                    )
                else:
                    logging.error(
                        'Given unhandled SkiaGoldSession StatusCode %s with error %s',
                        status,
                        error,
                    )

    @classmethod
    def _IsUnitTestBatch(cls, test):
        if isinstance(test, list):
            test = test[0]
        return test['annotations'].get('Batch', {}).get('value') == 'UnitTests'

    # override
    def _ShouldRetry(self, test, result):
        # We've tried to disable retries in the past with mixed results.
        # See crbug.com/619055 for historical context and crbug.com/797002
        # for ongoing efforts.
        if self._IsUnitTestBatch(test):
            return False
        del test, result
        return True

    # override
    def _ShouldShardTestsForDevices(self):
        """Shard tests across several devices.

        Returns:
          True if tests should be sharded across several devices,
          False otherwise.
        """
        return True

    # override
    def _EstimateTestGroupRuntime(self, test):
        tests_in_group = test if isinstance(test, (list, tuple)) else [test]
        assert tests_in_group, 'Empty test group'

        # TimeoutScale is reused here only as a relative multiplier for the
        # estimate, not as a timeout setting.
        scaled_test_count = sum(
            self.GetTimeoutScaleFromAnnotations(t['annotations'])
            for t in tests_in_group
        )

        # Unit test batches (Batch.UNIT_TESTS) have much smaller overhead
        # (~1.0s base, ~0.05s per test, although they often launch
        # BlankUiTestActivity).
        if self._IsUnitTestBatch(test):
            return (
                _ESTIMATED_RUNTIME_PER_CLASS_UNIT_TESTS
                + _ESTIMATED_RUNTIME_PER_TEST_UNIT_TESTS * scaled_test_count
            )

        # The first test pays the activity launch (~8 s); each further test in a
        # batch reuses it (~3 s).
        return (
            local_device_test_run.ESTIMATED_RUNTIME_PER_CLASS_DEFAULT
            + _ESTIMATED_RUNTIME_PER_BATCHED_TEST * (scaled_test_count - 1)
        )

    @classmethod
    def GetTimeoutScaleFromAnnotations(cls, annotations):
        try:
            return int(annotations.get('TimeoutScale', {}).get('value', 1))
        except ValueError as e:
            logging.warning(
                "Non-integer value of TimeoutScale ignored. (%s)", str(e)
            )
            return 1

    @classmethod
    def _GetTimeoutFromAnnotations(cls, annotations, test_name):
        for k, v in TIMEOUT_ANNOTATIONS:
            if k in annotations:
                timeout = v
                break
        else:
            logging.warning('Using default 1 minute timeout for %s', test_name)
            timeout = 60

        timeout *= cls.GetTimeoutScaleFromAnnotations(annotations)

        return timeout


def _ReplaceUncommonChars(original):
    """Replaces uncommon characters with __."""
    if not original:
        raise ValueError('parameter should not be empty')

    uncommon_chars = ['#']
    for char in uncommon_chars:
        original = original.replace(char, '__')
    return original


def _IsRenderTest(test):
    """Determines if a test or list of tests has a RenderTest amongst them."""
    if not isinstance(test, list):
        test = [test]
    return any(
        RENDER_TEST_FEATURE_ANNOTATION
        in t['annotations'].get(FEATURE_ANNOTATION, {}).get('value', ())
        for t in test
    )


def _IsUiCaptureTest(test):
    """Determines if any test in the given list is a UiCatalogue test."""
    if not isinstance(test, list):
        test = [test]
    return any(
        UI_CAPTURE_FEATURE_ANNOTATION
        in t['annotations'].get(FEATURE_ANNOTATION, {}).get('value', ())
        for t in test
    )


def _GenerateRenderTestHtml(image_name, failure_link, golden_link, diff_link):
    """Generates a RenderTest results page.

    Displays the generated (failure) image, the golden image, and the diff
    between them.

    Args:
      image_name: The name of the image whose comparison failed.
      failure_link: The URL to the generated/failure image.
      golden_link: The URL to the golden image.
      diff_link: The URL to the diff image between the failure and golden images.

    Returns:
      A string containing the generated HTML.
    """
    jinja2_env = jinja2.Environment(
        loader=jinja2.FileSystemLoader(_JINJA_TEMPLATE_DIR), trim_blocks=True
    )
    template = jinja2_env.get_template(_JINJA_TEMPLATE_FILENAME)
    return template.render(
        test_name=image_name,
        failure_link=failure_link,
        golden_link=golden_link,
        diff_link=diff_link,
    )


def _FailTestIfNecessary(results, full_test_name):
    """Marks the given results as failed if it wasn't already.

    Marks the result types as ResultType.FAIL unless they were already some sort
    of failure type, e.g. ResultType.CRASH.

    Args:
      results: A list of base_test_result.BaseTestResult objects.
      full_test_name: A string containing the full name of the test, e.g.
          org.chromium.chrome.SomeTestClass#someTestMethod.
    """
    found_matching_test = _MatchingTestInResults(results, full_test_name)
    if not found_matching_test and _ShouldReportNoMatchingResult(
        full_test_name
    ):
        logging.error(
            'Could not find result specific to %s, failing all tests in the batch.',
            full_test_name,
        )
    for result in results:
        if found_matching_test and result.GetName() != full_test_name:
            continue
        if result.GetType() not in [
            base_test_result.ResultType.FAIL,
            base_test_result.ResultType.CRASH,
            base_test_result.ResultType.TIMEOUT,
            base_test_result.ResultType.UNKNOWN,
        ]:
            result.SetType(base_test_result.ResultType.FAIL)


def _AppendToLog(results, full_test_name, line):
    """Appends the given line to the end of the logs of the given results.

    Args:
      results: A list of base_test_result.BaseTestResult objects.
      full_test_name: A string containing the full name of the test, e.g.
          org.chromium.chrome.SomeTestClass#someTestMethod.
      line: A string to be appended as a neww line to the log of |result|.
    """
    found_matching_test = _MatchingTestInResults(results, full_test_name)
    if not found_matching_test and _ShouldReportNoMatchingResult(
        full_test_name
    ):
        logging.error(
            'Could not find result specific to %s, appending to log of all tests '
            'in the batch.',
            full_test_name,
        )
    for result in results:
        if found_matching_test and result.GetName() != full_test_name:
            continue
        _AppendToLogForResult(result, line)


def _AppendToLogForResult(result, line):
    result.SetLog(result.GetLog() + '\n' + line)


def _SetLinkOnResults(results, full_test_name, link_name, link):
    """Sets the given link on the given results.

    Args:
      results: A list of base_test_result.BaseTestResult objects.
      full_test_name: A string containing the full name of the test, e.g.
          org.chromium.chrome.SomeTestClass#someTestMethod.
      link_name: A string containing the name of the link being set.
      link: A string containing the link being set.
    """
    found_matching_test = _MatchingTestInResults(results, full_test_name)
    if not found_matching_test and _ShouldReportNoMatchingResult(
        full_test_name
    ):
        logging.error(
            'Could not find result specific to %s, adding link to results of all '
            'tests in the batch.',
            full_test_name,
        )
    for result in results:
        if found_matching_test and result.GetName() != full_test_name:
            continue
        result.SetLink(link_name, link)


def _MatchingTestInResults(results, full_test_name):
    """Checks if any tests named |full_test_name| are in |results|.

    Args:
      results: A list of base_test_result.BaseTestResult objects.
      full_test_name: A string containing the full name of the test, e.g.
          org.chromium.chrome.Some

    Returns:
      True if one of the results in |results| has the same name as
      |full_test_name|, otherwise False.
    """
    return any(r for r in results if r.GetName() == full_test_name)


def _ShouldReportNoMatchingResult(full_test_name):
    """Determines whether a failure to find a matching result is actually bad.

    Args:
      full_test_name: A string containing the full name of the test, e.g.
          org.chromium.chrome.Some

    Returns:
      False if the failure to find a matching result is expected and should not
      be reported, otherwise True.
    """
    if full_test_name is not None and full_test_name.endswith(_BATCH_SUFFIX):
        # Handle batched tests, whose reported name is the first test's name +
        # "_batch".
        return False
    return True
