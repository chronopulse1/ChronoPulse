#!/usr/bin/env python3
"""Verify the Settings / Advanced About tab and support-email contract."""

from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
UI_PATH = ROOT / "MainWindow.ui"
CPP_PATH = ROOT / "MainWindow.cpp"
VERSION_PATH = ROOT / "ChronoPulseVersion"

EXPECTED_EMAIL = "ChronoPulse1@gmail.com"


def fail(message: str) -> None:
    print(f"ERROR: {message}", file=sys.stderr)
    raise SystemExit(1)


def property_value(widget: ET.Element, name: str):
    for prop in widget.findall("property"):
        if prop.get("name") == name and len(prop):
            return prop[0].text
    return None


def main() -> None:
    root = ET.parse(UI_PATH).getroot()

    setup = next(
        (w for w in root.iter("widget") if w.get("name") == "SetupTabWidget"),
        None,
    )
    if setup is None:
        fail("SetupTabWidget was not found")

    tab_names = [w.get("name") for w in setup.findall("widget")]
    try:
        misc_index = tab_names.index("MiscSetupTab")
        about_index = tab_names.index("AboutSetupTab")
    except ValueError as exc:
        fail(f"required tab missing: {exc}")

    if about_index != misc_index + 1:
        fail("AboutSetupTab is not immediately after MiscSetupTab")

    about = setup.findall("widget")[about_index]
    title = next(
        (
            attr.findtext("string")
            for attr in about.findall("attribute")
            if attr.get("name") == "title"
        ),
        None,
    )
    if title != "About":
        fail(f"About tab title is {title!r}, expected 'About'")

    widgets = {w.get("name"): w for w in about.iter("widget")}
    email_label = widgets.get("AboutContactEmailLabel")
    if email_label is None:
        fail("AboutContactEmailLabel was not found")

    email_text = property_value(email_label, "text") or ""
    if EXPECTED_EMAIL not in email_text:
        fail("support email address is missing from AboutContactEmailLabel")
    if f"mailto:{EXPECTED_EMAIL}" not in email_text:
        fail("support email is not a mailto link")
    if property_value(email_label, "openExternalLinks") != "true":
        fail("support email link does not enable openExternalLinks")

    cpp = CPP_PATH.read_text(encoding="utf-8")
    required_cpp = (
        "ui->AboutVersionLabel->setText",
        "CHRONOPULSE_SPLASH_VERSION",
    )
    for token in required_cpp:
        if token not in cpp:
            fail(f"MainWindow.cpp is missing {token}")

    version = VERSION_PATH.read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+){0,2}(?:[A-Za-z][A-Za-z0-9]*)?", version):
        fail(f"ChronoPulseVersion contains an invalid release label: {version!r}")

    print("About tab verification passed.")


if __name__ == "__main__":
    main()
