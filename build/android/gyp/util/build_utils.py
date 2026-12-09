# Copyright 2013 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Contains common helpers for GN action()s."""

import atexit
import contextlib
import fnmatch
import functools
import json
import logging
import os
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tempfile
import textwrap
import zipfile

sys.path.append(
    os.path.join(os.path.dirname(__file__), os.pardir, os.pardir, os.pardir)
)
import gn_helpers

# Use relative paths to improved hermetic property of build scripts.
DIR_SOURCE_ROOT = os.path.relpath(
    os.environ.get(
        'CHECKOUT_SOURCE_ROOT',
        os.path.join(
            os.path.dirname(__file__),
            os.pardir,
            os.pardir,
            os.pardir,
            os.pardir,
        ),
    )
)
sys.path.append(os.path.join(DIR_SOURCE_ROOT, 'build', 'android'))
import java_home  # noqa: E402

JAVA_HOME = os.path.relpath(java_home.JAVA_HOME)
JAVA_PATH = os.path.join(JAVA_HOME, 'bin', 'java')
JAVA_PATH_FOR_INPUTS = f'{JAVA_PATH}.chromium'
JAVAC_PATH = os.path.join(JAVA_HOME, 'bin', 'javac')
JDK_TOOLS_GRAALVM_PATH = os.path.join(JAVA_HOME, 'bin', 'jdk-tools-graalvm')
JAVAC_LAUNCHER_JAR_PATH = os.path.join(JAVA_HOME, 'lib', 'javac_launcher.jar')
IS_LINUX_X64 = java_home.IS_LINUX_X64
KOTLIN_HOME = os.path.join(DIR_SOURCE_ROOT, 'third_party', 'kotlinc', 'current')
KOTLINC_PATH = os.path.join(KOTLIN_HOME, 'bin', 'kotlinc')


def JdkToolCmd(tool):
    return java_home.ToolCmd(tool, java_home_dir=JAVA_HOME)


def JavaCmd(xmx='1G'):
    ret = [JAVA_PATH]
    # Limit heap to avoid Java not GC'ing when it should, and causing
    # bots to OOM when many java commands are runnig at the same time
    # https://crbug.com/1098333
    ret += ['-Xmx' + xmx]
    ret += ['--enable-native-access=ALL-UNNAMED']
    return ret


@contextlib.contextmanager
def TempDir(**kwargs):
    dirname = tempfile.mkdtemp(**kwargs)
    try:
        yield dirname
    finally:
        shutil.rmtree(dirname)


def MakeDirectory(dir_path):
    try:
        os.makedirs(dir_path)
    except OSError:
        pass


def DeleteDirectory(dir_path):
    if os.path.exists(dir_path):
        shutil.rmtree(dir_path)


def Touch(path, fail_if_missing=False):
    if fail_if_missing and not os.path.exists(path):
        raise Exception(path + ' doesn\'t exist.')

    MakeDirectory(os.path.dirname(path))
    with open(path, 'a', encoding='utf-8'):
        os.utime(path, None)


def FindInDirectory(directory, filename_filter='*'):
    files = []
    for root, _dirnames, filenames in os.walk(directory):
        matched_files = fnmatch.filter(filenames, filename_filter)
        files.extend((os.path.join(root, f) for f in matched_files))
    return files


def CheckOptions(options, parser, required=None):
    if not required:
        return
    for option_name in required:
        if getattr(options, option_name) is None:
            parser.error('--%s is required' % option_name.replace('_', '-'))


class CalledProcessError(Exception):
    """This exception is raised when the process run by CheckOutput
    exits with a non-zero exit code."""

    def __init__(self, cwd, args, output):
        super().__init__()
        self.cwd = cwd
        self.args = args
        self.output = output

    def __str__(self):
        # A user should be able to simply copy and paste the command that failed
        # into their shell (unless it is more than 200 chars).
        # User can set PRINT_FULL_COMMAND=1 to always print the full command.
        print_full = os.environ.get('PRINT_FULL_COMMAND', '0') != '0'
        full_cmd = shlex.join(self.args)
        short_cmd = textwrap.shorten(full_cmd, width=200)
        printed_cmd = full_cmd if print_full else short_cmd
        copyable_command = '( cd {}; {} )'.format(
            os.path.abspath(self.cwd), printed_cmd
        )
        return 'Command failed: {}\n{}'.format(copyable_command, self.output)


def FilterLines(output, filter_string):
    """Output filter from build_utils.CheckOutput.

    Args:
      output: Executable output as from build_utils.CheckOutput.
      filter_string: An RE string that will filter (remove) matching
          lines from |output|.

    Returns:
      The filtered output, as a single string.
    """
    re_filter = re.compile(filter_string)
    return '\n'.join(
        line for line in output.split('\n') if not re_filter.search(line)
    )


def FilterReflectiveAccessJavaWarnings(output):
    """Filters out warnings about illegal reflective access operation.

    These warnings were introduced in Java 9 and 25, and generally mean that
    dependencies need to be updated.
    """
    #  WARNING: An illegal reflective access operation has occurred
    #  WARNING: Illegal reflective access by ...
    #  WARNING: Please consider reporting this to the maintainers of ...
    #  WARNING: Use --illegal-access=warn to enable warnings of further ...
    #  WARNING: All illegal access operations will be denied in a future release
    return FilterLines(
        output,
        r'WARNING: ('
        'An illegal reflective|'
        'Illegal reflective access|'
        'Please consider reporting this to|'
        'Use --illegal-access=warn|'
        'All illegal access operations|'
        'A terminally deprecated method in sun.misc.Unsafe|'
        'sun.misc.Unsafe::.* has been called|'
        'sun.misc.Unsafe::.* will be removed)',
    )


# The JVM writes these lines to stderr when one of these environment variables
# is set, and there is no flag to silence them:
#   Picked up _JAVA_OPTIONS: -XX:UseAVX=2
#   Picked up JAVA_TOOL_OPTIONS: ...
#   NOTE: Picked up JDK_JAVA_OPTIONS: ...
_JVM_OPTIONS_NOTICE_RE = re.compile(
    r'^(?:NOTE: )?Picked up '
    r'(?:_JAVA_OPTIONS|JAVA_TOOL_OPTIONS|JDK_JAVA_OPTIONS):.*\n?',
    re.MULTILINE,
)


def FilterJvmOptionsNotice(output):
    """Removes the JVM's "Picked up _JAVA_OPTIONS" notices.

    They describe the machine's environment and not the command, so they
    should neither fail the build nor be printed for every Java step.
    """
    return _JVM_OPTIONS_NOTICE_RE.sub('', output)


# This filter applies globally to all CheckOutput calls. We use this to prevent
# messages from failing the build, without actually removing them.
def _FailureFilter(output):
    # This is a message that comes from the JDK which can't be disabled, which as
    # far as we can tell, doesn't cause any real issues. It only happens
    # occasionally on the bots. See crbug.com/1441023 for details.
    jdk_filter = (
        r'.*warning.*Cannot use file \S+ because'
        r' it is locked by another process'
    )
    output = FilterLines(output, jdk_filter)
    return output


# This can be used in most cases like subprocess.check_output(). The output,
# particularly when the command fails, better highlights the command's failure.
# If the command fails, raises a build_utils.CalledProcessError.
def CheckOutput(
    args,
    cwd=None,
    env=None,
    print_stdout=False,
    print_stderr=True,
    stdout_filter=None,
    stderr_filter=None,
    fail_on_output=True,
    before_join_callback=None,
    fail_func=lambda returncode, stderr: returncode != 0,
):
    if not cwd:
        cwd = os.getcwd()

    logging.info('CheckOutput: %s', ' '.join(args))
    with subprocess.Popen(
        args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        encoding='utf-8',
        cwd=cwd,
        env=env,
    ) as child:
        if before_join_callback:
            before_join_callback()
        stdout, stderr = child.communicate()

    stderr = FilterJvmOptionsNotice(stderr)

    if stdout_filter is not None:
        stdout = stdout_filter(stdout)

    if stderr_filter is not None:
        stderr = stderr_filter(stderr)

    if fail_func and fail_func(child.returncode, stderr):
        raise CalledProcessError(cwd, args, stdout + stderr)

    HandleCommandOutput(
        args,
        stdout,
        stderr,
        cwd=cwd,
        print_stdout=print_stdout,
        print_stderr=print_stderr,
        fail_on_output=fail_on_output,
    )
    return stdout


def HandleCommandOutput(
    args,
    stdout,
    stderr,
    cwd=None,
    print_stdout=False,
    print_stderr=True,
    fail_on_output=True,
):
    """Prints the output of a successful command, as CheckOutput() does.

    Raises a CalledProcessError if fail_on_output and output was printed.
    """
    if not cwd:
        cwd = os.getcwd()

    stderr = FilterJvmOptionsNotice(stderr)

    if print_stdout:
        sys.stdout.write(stdout)
    if print_stderr:
        sys.stderr.write(stderr)

    has_stdout = print_stdout and stdout
    has_stderr = print_stderr and stderr
    if has_stdout or has_stderr:
        if has_stdout and has_stderr:
            stream_name = 'stdout and stderr'
        elif has_stdout:
            stream_name = 'stdout'
        else:
            stream_name = 'stderr'

        if fail_on_output and _FailureFilter(stdout + stderr):
            MSG = """
Command failed because it wrote to {}.
You can often set treat_warnings_as_errors=false to not treat output as \
failure (useful when developing locally).
"""
            raise CalledProcessError(cwd, args, MSG.format(stream_name))

        short_cmd = textwrap.shorten(shlex.join(args), width=200)
        sys.stderr.write(
            f'\nThe above {stream_name} output was from: {short_cmd}\n'
        )


def GetModifiedTime(path):
    # For a symlink, the modified time should be the greater of the link's
    # modified time and the modified time of the target.
    return max(os.lstat(path).st_mtime, os.stat(path).st_mtime)


def IsTimeStale(output, inputs):
    if not os.path.exists(output):
        return True

    output_time = GetModifiedTime(output)
    for i in inputs:
        if GetModifiedTime(i) > output_time:
            return True
    return False


def _CheckZipPath(name):
    if os.path.normpath(name) != name:
        raise Exception('Non-canonical zip path: %s' % name)
    if os.path.isabs(name):
        raise Exception('Absolute zip path: %s' % name)


def _IsSymlink(zip_file, name):
    zi = zip_file.getinfo(name)

    # The two high-order bytes of ZipInfo.external_attr represent
    # UNIX permissions and file type bits.
    return stat.S_ISLNK(zi.external_attr >> 16)


def ExtractAll(
    zip_path, path=None, no_clobber=True, pattern=None, predicate=None
):
    if path is None:
        path = os.getcwd()
    elif not os.path.exists(path):
        MakeDirectory(path)

    if not zipfile.is_zipfile(zip_path):
        raise Exception('Invalid zip file: %s' % zip_path)

    extracted = []
    with zipfile.ZipFile(zip_path) as z:
        for name in z.namelist():
            if name.endswith('/'):
                MakeDirectory(os.path.join(path, name))
                continue
            if pattern is not None:
                if not fnmatch.fnmatch(name, pattern):
                    continue
            if predicate and not predicate(name):
                continue
            _CheckZipPath(name)
            if no_clobber:
                output_path = os.path.join(path, name)
                if os.path.exists(output_path):
                    raise Exception(
                        'Path already exists from zip: %s %s %s'
                        % (zip_path, name, output_path)
                    )
            if _IsSymlink(z, name):
                dest = os.path.join(path, name)
                MakeDirectory(os.path.dirname(dest))
                os.symlink(z.read(name), dest)
                extracted.append(dest)
            else:
                z.extract(name, path)
                extracted.append(os.path.join(path, name))

    return extracted


def MatchesGlob(path, filters):
    """Returns whether the given path matches any of the given glob patterns."""
    return filters and any(fnmatch.fnmatch(path, f) for f in filters)


def InitLogging(enabling_env):
    logging.basicConfig(
        level=logging.DEBUG
        if os.environ.get(enabling_env)
        else logging.WARNING,
        format='%(levelname).1s %(process)d %(relativeCreated)6d %(message)s',
    )
    script_name = os.path.basename(sys.argv[0])
    logging.info('Started (%s)', script_name)

    my_pid = os.getpid()

    def log_exit():
        # Do not log for fork'ed processes.
        if os.getpid() == my_pid:
            logging.info("Job's done (%s)", script_name)

    atexit.register(log_exit)


def ExpandFileArgs(args):
    """Replaces file-arg placeholders in args.

    These placeholders have the form:
      @FileArg(filename:key1:key2:...:keyn)

    The value of such a placeholder is calculated by reading 'filename' as json.
    And then extracting the value at [key1][key2]...[keyn]. If a key has a '[]'
    suffix the (intermediate) value will be interpreted as a single item list and
    the single item will be returned or used for further traversal.

    Note: This intentionally does not return the list of files that appear in such
    placeholders. An action that uses file-args *must* know the paths of those
    files prior to the parsing of the arguments (typically by explicitly listing
    them in the action's inputs in build files).
    """
    new_args = list(args)
    file_jsons = {}
    r = re.compile(r'@FileArg\((.*?)\)')
    for i, arg in enumerate(args):
        match = r.search(arg)
        if not match:
            continue

        def get_key(key):
            if key.endswith('[]'):
                return key[:-2], True
            return key, False

        lookup_path = match.group(1).split(':')
        file_path, _ = get_key(lookup_path[0])
        if file_path not in file_jsons:
            with open(file_path, encoding='utf-8') as f:
                file_jsons[file_path] = json.load(f)

        expansion = file_jsons
        for k in lookup_path:
            k, flatten = get_key(k)
            expansion = expansion[k]
            if flatten:
                if not isinstance(expansion, list) or not len(expansion) == 1:
                    raise Exception(
                        'Expected single item list but got %s' % expansion
                    )
                expansion = expansion[0]

        # This should match parse_gn_list. The output is either a GN-formatted list
        # or a literal (with no quotes).
        if isinstance(expansion, list):
            new_args[i] = (
                arg[: match.start()]
                + gn_helpers.ToGNString(expansion)
                + arg[match.end() :]
            )
        else:
            new_args[i] = (
                arg[: match.start()] + str(expansion) + arg[match.end() :]
            )

    return new_args


def ReadSourcesList(sources_list_file_name):
    """Reads a GN-written file containing list of file names and returns a list.

    Note that this function should not be used to parse response files.
    """
    with open(sources_list_file_name, encoding='utf-8') as f:
        return [file_name.strip() for file_name in f]


@functools.cache
def GetFileSizeCached(path):
    return os.path.getsize(path)


@functools.cache
def GetUsableCpuCount():
    """Returns the number of CPUs this process may use (e.g. with taskset)."""
    try:
        return len(os.sched_getaffinity(0))
    except (AttributeError, OSError):  # Not available on macOS, or sandboxed.
        return os.cpu_count() or 1


def ComputeNumShardsForCpus(paths, min_files, min_shard_size, max_shards):
    """Returns how many processes to split |paths| across on this machine.

    At most one per |min_shard_size| bytes, half of the usable CPUs (which
    bounds oversubscription on machines with few CPUs) and |max_shards|. Fewer
    than |min_files| paths are not split, and not stat()ed.
    """
    if len(paths) < min_files:
        return 1
    total_size = sum(GetFileSizeCached(p) for p in paths)
    num_shards = min(
        max_shards, total_size // min_shard_size, GetUsableCpuCount() // 2
    )
    return max(1, num_shards)


def ShardFilesBySize(paths, num_shards):
    """Splits |paths| into at most |num_shards| lists of similar total size.

    Files are kept in sorted order so that files within the same package
    (which are most likely to reference one another) end up in the same shard.
    """
    sizes = [(p, GetFileSizeCached(p)) for p in sorted(paths)]
    total_size = sum(s for _, s in sizes) or 1
    shards = [[] for _ in range(num_shards)]
    cumulative_size = 0
    for path, size in sizes:
        # Assign each file to the shard that contains its midpoint.
        idx = (cumulative_size + size // 2) * num_shards // total_size
        shards[min(idx, num_shards - 1)].append(path)
        cumulative_size += size
    return [s for s in shards if s]
