#!/usr/bin/env python3
"""Structural validation for the device-independent universal platform manifest."""
import json, re, sys, xml.etree.ElementTree as ET
from pathlib import Path
root=Path(__file__).resolve().parents[1]
manifest=ET.parse(root/"manifests/adamz-platform.xml").getroot()
lock=json.loads((root/"manifests/platform-source-lock.json").read_text())
assert manifest.tag=="manifest"
assert not manifest.findall("project"), "universal overlay must not import device projects"
entries=manifest.findall("extend-project")
assert {x.get("name") for x in entries}=={"android_bootable_recovery","android_vendor_twrp"}
locked={x["name"]:x for x in lock["pinned_projects"]}
assert set(locked)=={x.get("name") for x in entries}
for node in entries:
    item=locked[node.get("name")]
    assert node.get("revision")==item["revision"]
    assert re.fullmatch(r"[0-9a-f]{40}",item["revision"])
assert lock["profile"]=="universal-platform-bootstrap"
assert lock["release_lock_complete"] is False
assert lock["upstream_manifest"]["commit"]=="6dc117d9cbd08430daa16db2013560e1c4017fa8"
print("Universal platform manifest validation: PASS (2 pinned TWRP extensions; zero device imports)")
