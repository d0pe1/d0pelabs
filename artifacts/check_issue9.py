#!/usr/bin/env python3
"""Acceptance check for issue #9: RACKTRAVOX in the GitHub issue forms.

Run from the workspace root, with PyYAML on PYTHONPATH:

    set PYTHONPATH=<artifacts>\\pylibs && python artifacts\\check_issue9.py

All paths are resolved relative to the current working directory. Uses
PyYAML only. Exits 0 and prints PASS when every check holds; otherwise
prints one FAIL line per violation and exits 1.
"""

import sys
from pathlib import Path

import yaml

MANUAL_URL = "https://github.com/d0pe1/d0pelabs/blob/main/racktravox/README.md"
MANUAL_PATH = Path("racktravox") / "README.md"
BUG_REPORT = Path(".github") / "ISSUE_TEMPLATE" / "bug_report.yml"
IDEA = Path(".github") / "ISSUE_TEMPLATE" / "idea.yml"
CONFIG = Path(".github") / "ISSUE_TEMPLATE" / "config.yml"


def load_yaml(path, failures):
    try:
        with path.open(encoding="utf-8") as handle:
            data = yaml.safe_load(handle)
    except FileNotFoundError:
        failures.append(f"FAIL {path}: file not found")
        return None
    except yaml.YAMLError as exc:
        failures.append(f"FAIL {path}: invalid YAML: {exc}")
        return None
    if not isinstance(data, dict):
        failures.append(f"FAIL {path}: top level is not a mapping")
        return None
    return data


def find_module_dropdown(data, path, failures):
    body = data.get("body")
    if not isinstance(body, list):
        failures.append(f"FAIL {path}: 'body' is not a list")
        return None
    for field in body:
        if isinstance(field, dict) and field.get("id") == "module" and field.get("type") == "dropdown":
            return field
    failures.append(f"FAIL {path}: no dropdown with id 'module' found")
    return None


def check_form(path, require_required, failures):
    data = load_yaml(path, failures)
    if data is None:
        return
    field = find_module_dropdown(data, path, failures)
    if field is None:
        return
    attributes = field.get("attributes")
    if not isinstance(attributes, dict):
        failures.append(f"FAIL {path}: module dropdown has no 'attributes' mapping")
        return
    options = attributes.get("options")
    if not isinstance(options, list):
        failures.append(f"FAIL {path}: module dropdown 'options' is not a list")
    elif "RACKTRAVOX" not in options:
        failures.append(f"FAIL {path}: module dropdown options do not contain 'RACKTRAVOX'")
    if attributes.get("multiple") is not True:
        failures.append(f"FAIL {path}: module dropdown 'multiple' is not true")
    if require_required:
        validations = field.get("validations")
        if not isinstance(validations, dict) or validations.get("required") is not True:
            failures.append(f"FAIL {path}: module dropdown validations.required is not true")


def check_config(failures):
    data = load_yaml(CONFIG, failures)
    if data is None:
        return
    links = data.get("contact_links")
    if not isinstance(links, list):
        failures.append(f"FAIL {CONFIG}: 'contact_links' is not a list")
        return
    for entry in links:
        if isinstance(entry, dict) and entry.get("url") == MANUAL_URL:
            return
    failures.append(f"FAIL {CONFIG}: no contact_links entry with url {MANUAL_URL}")


def main():
    failures = []
    check_form(BUG_REPORT, require_required=True, failures=failures)
    check_form(IDEA, require_required=False, failures=failures)
    check_config(failures)
    if not MANUAL_PATH.is_file():
        failures.append(f"FAIL {MANUAL_PATH}: linked manual file does not exist")
    if failures:
        for line in failures:
            print(line)
        return 1
    print("PASS: all issue #9 checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
