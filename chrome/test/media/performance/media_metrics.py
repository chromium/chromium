# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Computes and records media perf metrics."""

import csv
import logging
import os
import re
import subprocess

import perf_config
import video_quality

# perf_config puts build/util (home of lib/) and fuchsia_web/av_testing on
# sys.path.
from lib.proto import measures
from lib.results import result_sink
import video_analyzer


def calculate_psnr_ssim(
    video_file: str, recorded_path: str, original_path: str
):
    """Records frame-aligned PSNR and SSIM of a capture against its reference.

    Uses the barcode stats that video_analyzer.from_original_video() wrote
    for `recorded_path`, so call it first. Records nothing if the frames
    cannot be aligned, rather than a misleading value.
    """
    logging.info("Calculating frame-aligned PSNR and SSIM...")
    stats_dir = os.path.join(
        video_analyzer.LOG_DIR, os.path.basename(recorded_path)
    )
    try:
        quality = video_quality.measure(recorded_path, original_path, stats_dir)
    except (RuntimeError, OSError, subprocess.SubprocessError) as e:
        logging.error("Failed to calculate PSNR and SSIM: %s", e)
        return
    if not quality:
        return
    measures.average(video_file, 'video_perf', 'psnr').record(quality['psnr'])
    measures.average(video_file, 'video_perf', 'ssim').record(quality['ssim'])
    logging.info(
        "PSNR: %.2f dB, SSIM: %.4f over %d frame pairs (video area %s)",
        quality['psnr'],
        quality['ssim'],
        quality['frames'],
        quality['crop'],
    )


def finalize_results(chrome_version=None):
    """Dumps metrics and uploads to ResultDB if available."""
    if chrome_version:
        # Tag results with the chrome version for easier tracking in dashboards.
        measures.tag(chrome_version)

    # Dump metrics to the expected location for the result_adapter or
    # other infra tools to find.
    logging.info("Dumping metrics to: %s", perf_config.INVOCATIONS_DIR)
    measures.dump(perf_config.INVOCATIONS_DIR)

    # If running in a LUCI environment, upload immediately. Upload errors
    # propagate: a run that loses its metrics should not look green.
    client = result_sink.TryInitClient()
    if client:
        logging.info("LUCI ResultSink detected. Uploading extended properties.")
        records = {measures.TEST_SCRIPT_METRICS_KEY: measures.to_dict()}
        client.UpdateInvocationExtendedProperties(records)
        logging.info("Metrics uploaded successfully.")


def _parse_float(val):
    """Parses a float value from a string, ignoring formatting."""
    if not val:
        return None
    match = re.search(r'[-+]?\d+(?:\.\d+)?', val)
    return float(match.group(0)) if match else None


def _record_cros_power(video_file, csv_local_path):
    """Records the average of a ChromeOS SoC power log.

    The log has one value per line, in microwatts, from the RAPL package
    energy counter (see senders.CrosSender.start_monitoring). It measures
    the SoC package, not the whole device, so it gets its own metric.
    """
    power_draws = []
    with open(csv_local_path, mode='r', encoding='utf-8') as f:
        for line in f:
            val = line.strip()
            if val:
                power_draws.append(float(val))

    if not power_draws:
        logging.warning("No ChromeOS SoC power samples were logged.")
        return
    avg_power = sum(power_draws) / len(power_draws) / 1e6
    measures.average(video_file, 'video_perf', 'soc_power_watts').record(
        avg_power
    )
    logging.info("ChromeOS average SoC package power: %.2f W", avg_power)


def _first_float(row, *keys):
    """Returns the first parseable float among `keys` in `row`, or None."""
    for key in keys:
        if key in row:
            val = _parse_float(row[key])
            if val is not None:
                return val
    return None


def _record_glances_csv(video_file, csv_local_path):
    """Records average CPU and battery power from a glances CSV export."""
    cpu_usages = []
    power_draws = []
    with open(csv_local_path, mode='r', encoding='utf-8') as f:
        reader = csv.DictReader(f)
        for row in reader:
            cpu_val = _first_float(row, 'cpu_total', 'cpu.total')
            if cpu_val is not None:
                cpu_usages.append(cpu_val)

            power_val = _first_float(
                row, 'sensors_Battery_value', 'sensors.Battery.value'
            )
            power_unit = (
                row.get('sensors_Battery_unit')
                or row.get('sensors.Battery.unit')
                or ''
            ).strip()
            if power_val is not None and power_unit != '%':
                power_draws.append(power_val)

    if cpu_usages:
        avg_cpu = sum(cpu_usages) / len(cpu_usages)
        measures.average(video_file, 'video_perf', 'cpu_utilization').record(
            avg_cpu
        )
        logging.info("Average CPU utilization: %.2f%%", avg_cpu)

    if power_draws:
        avg_power = sum(power_draws) / len(power_draws)
        measures.average(
            video_file, 'video_perf', 'power_consumption_watts'
        ).record(avg_power)
        logging.info("Average Power Draw: %.2f W", avg_power)


def parse_glances_csv_and_record(video_file, csv_local_path, sender_os):
    """Parses the glances/power log and records metrics.

    Args:
        video_file: The name of the video file.
        csv_local_path: The local path to the CSV/log file.
        sender_os: The OS of the sender device.
    """
    if not os.path.exists(csv_local_path):
        logging.warning(
            "Monitoring log file not found at %s. Skipping metric parsing.",
            csv_local_path,
        )
        return

    try:
        if sender_os == 'cros':
            _record_cros_power(video_file, csv_local_path)
        else:
            _record_glances_csv(video_file, csv_local_path)
    except (OSError, ValueError, csv.Error) as e:
        # ValueError includes bad numbers and UnicodeDecodeError.
        logging.error("Failed to parse monitoring log: %s", e)
