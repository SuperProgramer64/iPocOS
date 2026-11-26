#!/usr/bin/env python3
"""Teach OrangeFox Recovery to detect iPocOS (HackiOS iOS 16) on slot B cleanly and without 'System partition is empty'."""
from copy import deepcopy
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def add_condition_front(element, var1, var2, op=None):
    attrs = {"var1": var1, "var2": var2}
    if op is not None:
        attrs["op"] = op
    element.insert(0, ET.Element("condition", attrs))


source, output, reboot_input, reboot_output = map(Path, sys.argv[1:5])

# 1. Patch universal.xml
text = source.read_text()
needle = '<page name="rebootcheck">'
assert text.count(needle) == 1
router = """
        <page name="rebootcheck">
            <action>
                <condition var1="tw_active_slot" var2="B"/>
                <condition var1="tw_action_param" var2="system"/>
                <action function="page">hakios_check_boot</action>
            </action>
            <action>
                <condition var1="tw_active_slot" op="!=" var2="B"/>
                <action function="page">hakios_stock_rebootcheck</action>
            </action>
            <action>
                <condition var1="tw_active_slot" var2="B"/>
                <condition var1="tw_action_param" op="!=" var2="system"/>
                <action function="page">hakios_stock_rebootcheck</action>
            </action>
        </page>
"""

patch = router + """
        <page name="hakios_check_boot">
            <action>
                <action function="set">tw_operation_state=0</action>
                <action function="cmd">/system/bin/sh /hakios-recovery-check.sh</action>
            </action>
            <action>
                <condition var1="tw_operation_state" var2="1"/>
                <condition var1="tw_operation_status" var2="0"/>
                <action function="set">tw_hakios_detected=1</action>
                <action function="page">hakios_found</action>
            </action>
            <action>
                <condition var1="tw_operation_state" var2="1"/>
                <condition var1="tw_operation_status" op="!=" var2="0"/>
                <action function="page">hakios_not_found</action>
            </action>
        </page>

        <page name="hakios_found">
            <template name="base_ex"/>
            <text style="text_ab_title">
                <placement x="%col1_x%" y="%row1_2_y%" placement="2"/>
                <text>iPocOS detected</text>
            </text>
            <text style="text_ab_subtitle">
                <placement x="%col1_x%" y="%row2_1a_y%" placement="2"/>
                <text>iOS 16 · HackiOS ready on Slot B</text>
            </text>
            <text style="caption">
                <placement x="%center_x%" y="%slider_text_y%" placement="5"/>
                <text>Swipe to open iPocOS Boot Menu</text>
            </text>
            <slider style="slider_action">
                <placement x="%center_x%" y="%slider_y%" placement="5"/>
                <action function="set">need_reboot=1</action>
                <action function="set">tw_reboot_param=system</action>
                <action function="reboot">system</action>
            </slider>
            <template name="gestures"/>
            <action>
                <touch key="home"/>
                <action function="page">main</action>
            </action>
            <action>
                <touch key="back"/>
                <action function="page">main</action>
            </action>
        </page>

        <page name="hakios_not_found">
            <template name="base_ex"/>
            <text style="text_ab_title">
                <placement x="%col1_x%" y="%row1_2_y%" placement="2"/>
                <text>iPocOS Slot B</text>
            </text>
            <text style="text_ab_subtitle">
                <placement x="%col1_x%" y="%row2_1a_y%" placement="2"/>
                <text>Decrypt Data to verify iOS 16, or swipe to open Boot Menu.</text>
            </text>
            <text style="caption">
                <placement x="%center_x%" y="%slider_text_y%" placement="5"/>
                <text>Swipe to open iPocOS Boot Menu</text>
            </text>
            <slider style="slider_action">
                <placement x="%center_x%" y="%slider_y%" placement="5"/>
                <action function="set">need_reboot=1</action>
                <action function="set">tw_reboot_param=system</action>
                <action function="reboot">system</action>
            </slider>
            <template name="gestures"/>
            <action>
                <touch key="home"/>
                <action function="page">main</action>
            </action>
            <action>
                <touch key="back"/>
                <action function="page">main</action>
            </action>
        </page>
"""

result = text.replace(needle, patch + '\n\t\t<page name="hakios_stock_rebootcheck">')
root = ET.fromstring(result)
warning = root.find("./pages/page[@name='no_os_warning']")
assert warning is not None

for element in list(warning):
    line = element.find("text") if element.tag == "text" else None
    if line is None or line.text not in ("{@no_os_subtitle}", "{@no_os1}"):
        continue
    index = list(warning).index(element)
    label = line.text
    add_condition_front(element, "tw_active_slot", "B", op="!=")
    for detected in ("1", "0"):
        clone = deepcopy(element)
        clone.remove(clone.find("condition"))
        add_condition_front(clone, "tw_hakios_detected", "1", op="!=" if detected == "0" else None)
        add_condition_front(clone, "tw_active_slot", "B")
        clone.find("text").text = (
            "iPocOS detected" if detected == "1" else "iPocOS boot slot"
        ) if label == "{@no_os_subtitle}" else (
            "iOS 16 · HackiOS verified. Do you" if detected == "1" else "iPocOS · iOS 16 boot menu on Slot B."
        )
        warning.insert(index + 1, clone)

result = ET.tostring(root, encoding="unicode")
pages = [p.get("name") for p in root.findall("./pages/page")]
assert len(pages) == len(set(pages))
assert all(
    pages.count(name) == 1
    for name in (
        "rebootcheck", "no_os_warning", "rebootcheckoverlay",
        "hakios_check_boot", "hakios_found", "hakios_not_found", "hakios_stock_rebootcheck",
    )
)
output.write_text(result)

# 2. Patch reboot.xml: fix 7-tap overlay bug, remove Slot B "System partition is empty" warning, add 1-tap iPocOS Boot Selector item
reboot = reboot_input.read_text()
needle = '\t<action function="set">tw_action_param=system</action>'
assert reboot.count(needle) == 1
start = reboot.index(needle)
old = '<action function="page">rebootcheckoverlay</action>'
at = reboot.index(old, start)
reboot = reboot[:at] + '<action function="page">hakios_system_button</action>' + reboot[at + len(old):]
reboot = reboot.replace("</pages>", """
        <page name="hakios_system_button">
            <action>
                <condition var1="tw_active_slot" var2="B"/>
                <condition var1="tw_hakios_detected" var2="1"/>
                <action function="overlay"/>
                <action function="page">hakios_found</action>
            </action>
            <action>
                <condition var1="tw_active_slot" var2="B"/>
                <condition var1="tw_hakios_detected" op="!=" var2="1"/>
                <action function="overlay"/>
                <action function="page">hakios_check_boot</action>
            </action>
            <action>
                <condition var1="tw_active_slot" op="!=" var2="B"/>
                <action function="overlay"/>
                <action function="page">rebootcheckoverlay</action>
            </action>
        </page>
    </pages>""", 1)

reboot_root = ET.fromstring(reboot)
reboot_page = reboot_root.find("./pages/page[@name='reboot']")
assert reboot_page is not None

# Add a dedicated 1-tap "iPocOS Boot Selector" entry to the top reboot listbox (always works on Slot A & Slot B)
first_listbox = reboot_page.find("./listbox")
assert first_listbox is not None
selector_item = ET.Element("listitem", {"name": "iPocOS Boot Selector"})
ET.SubElement(selector_item, "icon", {"res": "reboot_fastboot"})
a1 = ET.SubElement(selector_item, "action", {"function": "overlay"})
a2 = ET.SubElement(selector_item, "action", {"function": "set"})
a2.text = "need_reboot=1"
a3 = ET.SubElement(selector_item, "action", {"function": "set"})
a3.text = "tw_reboot_param=system"
a4 = ET.SubElement(selector_item, "action", {"function": "reboot"})
a4.text = "system"
first_listbox.append(selector_item)

# Guard ALL warning elements in <page name="reboot"> so "System partition is empty" NEVER shows on Slot B
removed_warn_count = 0
for elem in list(reboot_page):
    if elem.tag == "image":
        img = elem.find("image")
        conds = [c.attrib for c in elem.findall("condition")]
        if img is not None and img.get("resource") == "icon_warning" and any(c.get("var1") == "tw_backup_system_size" for c in conds):
            add_condition_front(elem, "tw_active_slot", "B", op="!=")
            removed_warn_count += 1
    elif elem.tag == "text":
        txt = elem.find("text")
        conds = [c.attrib for c in elem.findall("condition")]
        if txt is not None and txt.text == "{@no_os_subtitle}" and any(c.get("var1") == "tw_backup_system_size" for c in conds):
            add_condition_front(elem, "tw_active_slot", "B", op="!=")
            removed_warn_count += 1
assert removed_warn_count == 4, f"Expected 4 empty-system warning elements in reboot.xml, got {removed_warn_count}"

# Show a clean neutral iPocOS Slot B notice in place of the hidden warning when on Slot B
for detected, message in (("1", "Slot B: iPocOS (iOS 16 · HackiOS)"), ("0", "Slot B: iPocOS boot slot")):
    note = ET.Element("text", {"style": "caption"})
    add_condition_front(note, "tw_hakios_detected", "1", op="!=" if detected == "0" else None)
    add_condition_front(note, "tw_active_slot", "B")
    add_condition_front(note, "tw_busy", "1", op="!=")
    add_condition_front(note, "tw_back", "fastboot", op="!=")
    pl = ET.SubElement(note, "placement", {"x": "%center_x%", "y": "%warn_center2_y%", "placement": "5"})
    t = ET.SubElement(note, "text")
    t.text = message
    reboot_page.append(note)

# Update Slot B active label in slot selector listbox
slot_b = reboot_root.find(".//listitem[@name='{@slot_active_b}']")
assert slot_b is not None
parent = next(element for element in reboot_root.iter() if slot_b in list(element))
detected_b = deepcopy(slot_b)
detected_b.set("name", "Slot B: iPocOS detected")
add_condition_front(slot_b, "tw_hakios_detected", "1", op="!=")
add_condition_front(detected_b, "tw_hakios_detected", "1")
parent.insert(list(parent).index(slot_b) + 1, detected_b)

reboot_output.write_text(ET.tostring(reboot_root, encoding="unicode"))
