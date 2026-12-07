#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

r"""Exports Chromium Network Traffic Annotations across Linux, Windows,
Android, and macOS to a CSV file based on canonical annotations.xml.

Prerequisites (from inside chromium/src, with depot_tools on PATH):
  Only a single default host-OS out/ directory is needed to cover annotations
  across all OSes -- no per-OS out/ directories, cross-compile args.gn flags,
  multi-OS .gclient target_os entries, compile_commands.json, or C++ browser
  build are required. This script only reads the generated Python protobuf
  bindings (*_pb2.py), where chrome_settings_pb2.py includes all non-device
  user policies across every platform and chrome_device_policy_pb2.py is
  included statically; source files are parsed directly via extractor.py.

  Any non-iOS host platform (linux, win, mac, android, chromeos) works:

    # 1. (Optional, after syncing/rebasing) update DEPS, hooks, and protoc:
    gclient sync -D

    # 2. Generate a minimal host GN build dir (empty default args.gn suffices):
    gn gen out/Default

    # 3. Compile only the Python protobuf bindings:
    autoninja -C out/Default chrome/browser/privacy:traffic_annotation_proto

    # 4. Run the exporter (auto-discovers newest out/{Default,linux,android,
    #    win,mac,Debug,Release}, or pass --build-path explicitly):
    vpython3 tools/traffic_annotation/scripts/export_annotations_csv.py \
      --build-path=out/Default \
      -o network_traffic_annotations_all_platforms.csv

  Re-run step 3 after pulling changes to
  chrome/browser/privacy/traffic_annotation.proto or policy templates under
  components/policy/resources/templates/.

  For a zero-build fallback, pass
  --build-path=tools/traffic_annotation/scripts/test_data/out/Debug (checked-in
  test bindings may lag behind newly added proto fields or policies).

  Note: annotations.xml tracks linux, windows, android, chromeos, and mac,
  while this script defaults target_platforms to {"linux", "windows",
  "android", "mac"} regardless of out/. Updating annotations.xml hashes via
  auditor.py still requires per-OS out/ directories with compile_commands.json.
"""

import argparse
import csv
from itertools import chain
from pathlib import Path
import sys
from typing import Dict, Iterable, List, Optional
import xml.etree.ElementTree as ET

from google.protobuf import text_format
from google.protobuf.descriptor import FieldDescriptor
from google.protobuf.message import Message

SCRIPT_DIR = Path(__file__).resolve().parent
SRC_DIR = SCRIPT_DIR.parent.parent.parent

# Add traffic_annotation scripts and auditor directories to python path.
sys.path.insert(0, str(SCRIPT_DIR))
sys.path.insert(0, str(SCRIPT_DIR / "auditor"))

import extractor


# Locate compiled protobuf definition (pyproto).
def import_traffic_annotation_proto(
  src_dir: Path, build_path: Optional[Path] = None
):
  if build_path:
    explicit_path = build_path / "pyproto/chrome/browser/privacy"
    if (explicit_path / "traffic_annotation_pb2.py").exists():
      sys.path.insert(0, str(explicit_path))
      import traffic_annotation_pb2

      return traffic_annotation_pb2
    raise FileNotFoundError(
      f"Could not find traffic_annotation_pb2.py under {explicit_path}."
    )

  candidate_paths = []
  for base_dir in dict.fromkeys([src_dir, SRC_DIR]):
    candidate_paths.extend(
      [
        base_dir / "out/Default/pyproto/chrome/browser/privacy",
        base_dir / "out/linux/pyproto/chrome/browser/privacy",
        base_dir / "out/android/pyproto/chrome/browser/privacy",
        base_dir / "out/win/pyproto/chrome/browser/privacy",
        base_dir / "out/mac/pyproto/chrome/browser/privacy",
        base_dir / "out/Debug/pyproto/chrome/browser/privacy",
        base_dir / "out/Release/pyproto/chrome/browser/privacy",
      ]
    )

  existing_paths = [
    path
    for path in candidate_paths
    if (path / "traffic_annotation_pb2.py").exists()
  ]
  if existing_paths:
    # Prefer the most recently built pyproto to avoid stale build dirs
    # silently dropping newer proto fields under allow_unknown_field=True.
    newest_path = max(
      existing_paths,
      key=lambda p: (p / "traffic_annotation_pb2.py").stat().st_mtime,
    )
    sys.path.insert(0, str(newest_path))
    import traffic_annotation_pb2

    return traffic_annotation_pb2

  raise FileNotFoundError(
    "Could not find traffic_annotation_pb2.py. Please compile the "
    "traffic_annotation_proto target in your build directory "
    "(e.g. out/Default)."
  )


def policy_to_text(chrome_policy: Iterable[Message]) -> str:
  """Formats Chrome policy definitions into human-readable string."""
  items = []
  for policy in chrome_policy:
    for field, value in policy.ListFields():
      for subfield, subvalue in value.ListFields():
        if subfield.name == "policy_options":
          continue
        writer = text_format.TextWriter(as_utf8=True)
        subfield_repeated = (
          subfield.is_repeated
          if hasattr(subfield, "is_repeated")
          else (subfield.label == FieldDescriptor.LABEL_REPEATED)
        )
        if subfield_repeated:
          for repeated_value in subvalue:
            text_format.PrintField(
              subfield,
              repeated_value,
              writer,
              as_one_line=True,
              use_short_repeated_primitives=True,
            )
        else:
          text_format.PrintField(
            subfield,
            subvalue,
            writer,
            as_one_line=True,
            use_short_repeated_primitives=True,
          )
        items.append(writer.getvalue().strip())
  return ", ".join(items)


def format_destination(semantics, traffic_annotation_pb2) -> str:
  """Formats the destination field matching the Google Sheet format."""
  Destination = (
    traffic_annotation_pb2.NetworkTrafficAnnotation.TrafficSemantics.Destination
  )
  destination_names = {
    Destination.WEBSITE: "Website",
    Destination.GOOGLE_OWNED_SERVICE: "Google",
    Destination.LOCAL: "Local",
    Destination.PROXIED_GOOGLE_OWNED_SERVICE: "Proxied to Google",
    Destination.OTHER: "Other",
  }
  if semantics.destination == Destination.OTHER and semantics.destination_other:
    return f"Other: {semantics.destination_other}"
  if semantics.destination in destination_names:
    return destination_names[semantics.destination]
  return ""


def format_cookies_allowed(policy, traffic_annotation_pb2) -> str:
  """Formats cookies allowed status."""
  CookiesAllowed = (
    traffic_annotation_pb2.NetworkTrafficAnnotation.TrafficPolicy.CookiesAllowed
  )
  if policy.cookies_allowed == CookiesAllowed.YES:
    return "Yes"
  elif policy.cookies_allowed == CookiesAllowed.NO:
    return "No"
  return ""


def format_policy(policy) -> str:
  """Formats policy string or policy exception justification."""
  policies = list(chain(policy.chrome_policy, policy.chrome_device_policy))
  if policies:
    return policy_to_text(policies)
  return policy.policy_exception_justification or ""


def _parse_semantics_api_identifier_fallback(raw_text: str) -> Dict[str, str]:
  """Extracts api_identifier fields directly from textproto semantics block.

  Used as a fallback when a compiled traffic_annotation_pb2.py predates
  api_service_name, legacy_api_url, or static_content.
  """
  result: Dict[str, str] = {}
  tokenizer = text_format.Tokenizer(raw_text.splitlines(True))
  depth = 0
  in_semantics = False
  while not tokenizer.AtEnd():
    tok = tokenizer.token
    if tok in ("{", "<"):
      depth += 1
      tokenizer.NextToken()
    elif tok in ("}", ">"):
      if in_semantics and depth == 1:
        in_semantics = False
      depth = max(0, depth - 1)
      tokenizer.NextToken()
    elif depth == 0 and tok == "semantics":
      tokenizer.NextToken()
      tokenizer.TryConsume(":")
      if tokenizer.TryConsume("{") or tokenizer.TryConsume("<"):
        depth += 1
        in_semantics = True
    elif (
      in_semantics
      and depth == 1
      and tok
      in (
        "api_service_name",
        "legacy_api_url",
        "static_content",
      )
    ):
      field_name = tok
      tokenizer.NextToken()
      if tokenizer.TryConsume(":"):
        try:
          if field_name == "static_content":
            result[field_name] = "true" if tokenizer.ConsumeBool() else ""
          else:
            result[field_name] = tokenizer.ConsumeString()
        except text_format.ParseError:
          pass
    else:
      tokenizer.NextToken()
  return result


def extract_api_identifier_fields(
  semantics, raw_text: str = ""
) -> Dict[str, str]:
  """Extracts api_identifier columns for an annotation's semantics message.

  Reads from the parsed protobuf message when the compiled pyproto includes
  the field, and falls back to tokenizing raw_text for fields missing from
  an older compiled pyproto.

  Returns a dict with keys:
    - api_identifier: "true" if any api_identifier value is set, else "false".
    - service_name: semantics.api_service_name or "".
    - legacy_api_url: semantics.legacy_api_url or "".
    - static_content: "true" if semantics.static_content is True, else "".
  """
  fields_by_name = semantics.DESCRIPTOR.fields_by_name
  missing_fields = []
  raw_values = {
    "api_service_name": "",
    "legacy_api_url": "",
    "static_content": "",
  }

  for str_field in ("api_service_name", "legacy_api_url"):
    if str_field in fields_by_name:
      raw_values[str_field] = getattr(semantics, str_field)
    else:
      missing_fields.append(str_field)

  if "static_content" in fields_by_name:
    if semantics.static_content:
      raw_values["static_content"] = "true"
  else:
    missing_fields.append("static_content")

  if missing_fields and raw_text:
    fallback = _parse_semantics_api_identifier_fallback(raw_text)
    for field_name in missing_fields:
      if field_name in fallback:
        raw_values[field_name] = fallback[field_name]

  has_api_identifier = bool(
    raw_values["api_service_name"]
    or raw_values["legacy_api_url"]
    or raw_values["static_content"]
  )
  return {
    "api_identifier": "true" if has_api_identifier else "false",
    "service_name": raw_values["api_service_name"],
    "legacy_api_url": raw_values["legacy_api_url"],
    "static_content": raw_values["static_content"],
  }


def export_traffic_annotations_to_csv(
  annotations_xml_path: Path,
  output_csv_path: Path,
  src_dir: Path,
  build_path: Optional[Path] = None,
  target_platforms: Optional[set] = None,
) -> int:
  if target_platforms is None:
    target_platforms = {"linux", "windows", "android", "mac"}

  traffic_annotation_pb2 = import_traffic_annotation_proto(src_dir, build_path)
  tree = ET.parse(annotations_xml_path)
  root = tree.getroot()

  # Cache extracted annotations per source file to avoid redundant re-parsing.
  file_annotation_cache: Dict[Path, List[extractor.Annotation]] = {}

  csv_headers = [
    "Unique ID",
    "OS List",
    "Last Update",
    "Sender",
    "Description",
    "Trigger",
    "Data",
    "Destination",
    "Cookies Allowed",
    "Cookies Store",
    "Setting",
    "Chrome Policy",
    "Comments",
    "Source File",
    "API Identifier",
    "Service Name",
    "Legacy API URL",
    "Static Content",
  ]

  rows = []
  extracted_count = 0

  for item in root.findall("item"):
    unique_id = item.get("id", "")
    os_list_str = item.get("os_list", "")
    os_list = {x.strip() for x in os_list_str.split(",") if x.strip()}

    # Filter for target platforms.
    if not (os_list & target_platforms):
      continue

    file_rel = item.get("file_path", "")
    reserved = item.get("reserved", "0") == "1"

    row = {
      "Unique ID": unique_id,
      "OS List": os_list_str,
      "Last Update": "",
      "Sender": "",
      "Description": "",
      "Trigger": "",
      "Data": "",
      "Destination": "",
      "Cookies Allowed": "",
      "Cookies Store": "",
      "Setting": "",
      "Chrome Policy": "",
      "Comments": "",
      "Source File": "",
      "API Identifier": "",
      "Service Name": "",
      "Legacy API URL": "",
      "Static Content": "",
    }

    if not file_rel or reserved:
      rows.append(row)
      continue

    source_path = src_dir / file_rel
    if not source_path.exists():
      rows.append(row)
      continue

    if source_path not in file_annotation_cache:
      try:
        contents = source_path.read_text(encoding="utf-8")
        file_annotation_cache[source_path] = extractor.extract_annotations(
          source_path, contents
        )
      except Exception as e:
        print(
          f"Warning: Failed to extract from {file_rel}: {e}", file=sys.stderr
        )
        file_annotation_cache[source_path] = []

    extracted_defs = file_annotation_cache[source_path]
    matching_defs = [
      d
      for d in extracted_defs
      if d.unique_id == unique_id or d.extra_id == unique_id
    ]

    if matching_defs:
      d = matching_defs[0]
      proto = traffic_annotation_pb2.NetworkTrafficAnnotation()
      try:
        text_format.Parse(
          d.text,
          proto,
          allow_unknown_field=True,
          allow_unknown_extension=True,
        )
        extracted_count += 1

        semantics = proto.semantics
        policy = proto.policy
        api_fields = extract_api_identifier_fields(semantics, d.text)

        row["Sender"] = semantics.sender
        row["Description"] = semantics.description
        row["Trigger"] = semantics.trigger
        row["Data"] = semantics.data
        row["Destination"] = format_destination(
          semantics, traffic_annotation_pb2
        )
        row["Cookies Allowed"] = format_cookies_allowed(
          policy, traffic_annotation_pb2
        )
        row["Cookies Store"] = policy.cookies_store
        row["Setting"] = policy.setting
        row["Chrome Policy"] = format_policy(policy)
        row["Comments"] = proto.comments
        row["Source File"] = (
          f"https://cs.chromium.org/chromium/src/{file_rel}?l={d.line_number}"
        )
        row["API Identifier"] = api_fields["api_identifier"]
        row["Service Name"] = api_fields["service_name"]
        row["Legacy API URL"] = api_fields["legacy_api_url"]
        row["Static Content"] = api_fields["static_content"]
      except Exception as e:
        print(
          f"Warning: Failed to parse proto for {unique_id}: {e}",
          file=sys.stderr,
        )

    rows.append(row)

  # Write CSV file.
  with open(output_csv_path, mode="w", newline="", encoding="utf-8") as f:
    writer = csv.DictWriter(
      f, fieldnames=csv_headers, quoting=csv.QUOTE_MINIMAL
    )
    writer.writeheader()
    writer.writerows(rows)

  print(
    f"Exported {len(rows)} traffic annotations "
    f"({extracted_count} extracted from source) to {output_csv_path}"
  )
  return 0


def main():
  parser = argparse.ArgumentParser(
    description=(
      "Export Chromium Traffic Annotations across Linux, Windows, "
      "Android, and macOS to CSV."
    )
  )
  parser.add_argument(
    "--annotations-xml-file",
    type=Path,
    default=SRC_DIR / "tools/traffic_annotation/summary/annotations.xml",
    help=(
      "Path to annotations.xml (default: "
      "tools/traffic_annotation/summary/annotations.xml)"
    ),
  )
  parser.add_argument(
    "--output-file",
    "-o",
    type=Path,
    default=SRC_DIR / "network_traffic_annotations_all_platforms.csv",
    help=(
      "Path to output CSV file (default: "
      "network_traffic_annotations_all_platforms.csv)"
    ),
  )
  parser.add_argument(
    "--build-path",
    type=Path,
    help="Optional build path where pyproto is located (e.g. out/Default).",
  )
  args = parser.parse_args()

  return export_traffic_annotations_to_csv(
    annotations_xml_path=args.annotations_xml_file,
    output_csv_path=args.output_file,
    src_dir=SRC_DIR,
    build_path=args.build_path,
  )


if __name__ == "__main__":
  sys.exit(main())
