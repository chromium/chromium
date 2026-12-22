# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import dataclasses
import functools
import gc
import multiprocessing
import os
import sys
import typing

from .package_initializer import package_initializer


class TaskQueue(object):
    """
    Represents a task queue to run tasks with using a worker pool.  Scheduled
    tasks will be executed in parallel.
    """

    @dataclasses.dataclass
    class _Task(object):
        workload: int
        func: callable
        args: typing.List[typing.Any]
        kwargs: typing.Dict[str, typing.Any]

    # Cap the worker pool size to avoid excessive fork, IPC, and futex
    # contention on high-core-count machines while keeping worker counts
    # modest when multiple bindings targets run concurrently (and staying
    # below the Windows 56-core limit in crbug.com/1190269).
    _MAX_WORKERS = 16

    def __init__(self, single_process=False):
        """
        Args:
            single_process: True makes the instance will not create nor use a
                child process so that error messages will be easier to read.
                This is useful for debugging.
        """
        assert isinstance(single_process, bool)
        self._single_process = single_process
        self._requested_tasks = []  # List of _Task
        self._did_run = False

    def post_task(self, func, *args, **kwargs):
        """
        Schedules a new task to be executed when |run| method is invoked. This
        method does not kick any execution, only puts a new task in the queue.
        This task will be scheduled without any workload hint, therefore will be
        queued in an arbitrary order. Use |post_task_with_workload| to influence
        the order this task is scheduled in.
        """
        self.post_task_with_workload(0, func, *args, **kwargs)

    def post_task_with_workload(self, workload, func, *args, **kwargs):
        """
        Schedules a new task to be executed when |run| method is invoked,
        including a hint regarding how long this task is expected to take. This
        method does not kick any execution, only puts a new task in the queue.
        Tasks with higher workload values will be run first. This tries to
        reduce the impact of long-running tasks on total wall time on
        multiprocessor systems.
        """
        assert not self._did_run
        self._requested_tasks.append(self._Task(workload, func, args, kwargs))

    def run(self, report_progress=None):
        """
        Executes all scheduled tasks.

        Args:
            report_progress: A callable that takes two arguments, total number
                of worker tasks and number of completed worker tasks.
        """
        assert report_progress is None or callable(report_progress)
        assert not self._did_run
        self._did_run = True

        self._requested_tasks = sorted(
            self._requested_tasks, key=lambda task: task.workload, reverse=True
        )

        if self._single_process or len(self._requested_tasks) <= 1:
            self._run_in_sequence(report_progress)
            return

        try:
            cpu_count = len(os.sched_getaffinity(0))
        except (AttributeError, OSError):
            cpu_count = os.cpu_count() or 1
        pool_size = min(
            cpu_count, self._MAX_WORKERS, len(self._requested_tasks)
        )
        if pool_size == 1:
            self._run_in_sequence(report_progress)
        else:
            self._run_in_parallel(report_progress, pool_size)

    def _run_in_sequence(self, report_progress):
        for index, task in enumerate(self._requested_tasks):
            if report_progress:
                report_progress(len(self._requested_tasks), index)
            task.func(*task.args, **task.kwargs)
        if report_progress:
            report_progress(
                len(self._requested_tasks), len(self._requested_tasks)
            )

    def _run_in_parallel(self, report_progress, pool_size):
        # Use "fork" on macOS (default "spawn", bpo-33725) and Linux (default
        # "forkserver" in Python 3.14) so workers share the loaded Web IDL
        # database copy-on-write instead of re-importing modules and re-reading
        # the pickle. Assumes a single-threaded caller that does not use
        # fork-unsafe macOS frameworks (as in mojom_parser.py).
        mp_context = multiprocessing.get_context(
            'fork' if sys.platform in ('darwin', 'linux') else None
        )
        if mp_context.get_start_method() == 'fork':
            # Freeze live objects (including the loaded Web IDL database)
            # before forking so workers share copy-on-write pages without
            # cyclic GC dirtying them.
            if gc.isenabled():
                gc.collect()
            gc.freeze()

        with mp_context.Pool(pool_size, package_initializer().init) as pool:
            worker_tasks = []  # List of multiprocessing.pool.AsyncResult
            for task in self._requested_tasks:
                worker_tasks.append(
                    pool.apply_async(task.func, task.args, task.kwargs)
                )
            pool.close()

            def report_worker_task_progress():
                if not report_progress:
                    return
                done_count = functools.reduce(
                    lambda count, worker_task: (
                        count + bool(worker_task.ready())
                    ),
                    worker_tasks,
                    0,
                )
                report_progress(len(worker_tasks), done_count)

            timeout_in_sec = 1
            while True:
                report_worker_task_progress()
                for worker_task in worker_tasks:
                    if not worker_task.ready():
                        worker_task.wait(timeout_in_sec)
                        break
                    if not worker_task.successful():
                        worker_task.get()  # Let |get()| raise an exception.
                        assert False
                else:
                    break

            pool.join()
