#!/usr/bin/env python3
"""Static regression checks for Adamz' fail-closed TWRP native action boundary."""
from pathlib import Path
import re

ROOT = Path("bootable/recovery")
action_path = ROOT / "gui/action.cpp"
twrp_path = ROOT / "twrp.cpp"
ors_path = ROOT / "openrecoveryscript.cpp"
init_path = ROOT / "etc/init.rc"
theme_path = ROOT / "gui/theme/common/portrait.xml"
board_config_path = Path("devices/realme/nashc/twrp/BoardConfig.mk")
readme_path = Path("devices/realme/nashc/twrp/README.md")

for path in (action_path, twrp_path, ors_path, init_path, theme_path, board_config_path):
    if not path.is_file():
        raise SystemExit(f"Missing pinned TWRP source file: {path}")

action = action_path.read_text()
twrp = twrp_path.read_text()
ors = ors_path.read_text()
init_rc = init_path.read_text()
theme = theme_path.read_text()
board_config = board_config_path.read_text()
readme = readme_path.read_text()

match = re.search(
    r"kAdamzAllowedActions\s*=\s*\{(.*?)\};", action, re.DOTALL
)
if not match:
    raise SystemExit("TWRP action dispatcher has no explicit Adamz allowlist")
allowed = set(re.findall(r'"([A-Za-z0-9_]+)"', match.group(1)))

do_action_start = action.find("int GUIAction::doAction(Action action)")
if do_action_start < 0:
    raise SystemExit("GUIAction::doAction was not found")
do_action_end = action.find("\nvoid GUIAction::operation_start", do_action_start)
if do_action_end < 0:
    raise SystemExit("Could not isolate GUIAction::doAction")
do_action = action[do_action_start:do_action_end]
gate = do_action.find("kAdamzAllowedActions.find(function)")
dispatch = do_action.find("mapFunc::const_iterator funcitr = mf.find(function)")
if gate < 0 or dispatch < 0 or gate > dispatch:
    raise SystemExit("Default-deny gate must run before native action dispatch")
if "return -1;" not in do_action[gate:dispatch]:
    raise SystemExit("Denied native action does not return failure")

# TWRP action_page substitutes tw_action into a second native dispatch.
# That dynamic dispatch must still pass through GUIAction::doAction above.
action_page_start = theme.find('<page name="action_page">')
action_page_end = theme.find("</page>", action_page_start)
if action_page_start < 0 or action_page_end < 0:
    raise SystemExit("Stock TWRP action_page is missing")
action_page = theme[action_page_start:action_page_end]
if '<action function="%tw_action%">%tw_action_param%</action>' not in action_page:
    raise SystemExit("TWRP dynamic action_page dispatch shape changed; review required")

# Validate the complete native action registry, not only a hand-picked danger list.
registration_matches = re.findall(
    r'ADD_ACTION(?:_EX)?\s*\(\s*(?:"([A-Za-z0-9_]+)"|([A-Za-z0-9_]+))',
    action,
)
registered_actions = {named or bare for named, bare in registration_matches}
expected_allowed = {
    "adamz_workflow", "adamz_submit", "adamz_blocked",
    "page", "home", "key", "set", "adbsideload", "adbsideloadcancel",
    "overlay", "reload", "sleep", "sleepcounter",
    "readBackup", "checkpartitionlist", "getpartitiondetails",
    "fileexists", "checkbackupname", "checkpartitionlifetimewrites",
    "checkforapp", "generatebackupname", "appenddatetobackupname",
    "queuezip", "queueclear", "cancelzip",
}
if allowed != expected_allowed:
    added = sorted(allowed - expected_allowed)
    missing = sorted(expected_allowed - allowed)
    raise SystemExit(
        "Native action allowlist differs from the exact reviewed policy; "
        f"unexpected={added}, missing={missing}"
    )
if not expected_allowed.issubset(registered_actions):
    raise SystemExit("Reviewed safe/operator actions are not all registered natively")
for blocked_name in ("flash", "wipe", "nandroid", "fixcontexts"):
    if not re.search(
        rf'ADD_ACTION_EX\s*\(\s*"{blocked_name}"\s*,\s*adamzblocked\s*\)',
        action,
    ):
        raise SystemExit(f"Legacy mutating action is not routed to adamzblocked: {blocked_name}")
dangerous = {
    "reboot", "mount", "unmount", "umount", "flash", "wipe", "nandroid",
    "fixcontexts", "fixpermissions", "dd", "partitionsd", "cmd",
    "terminalcommand", "twcmd", "reinjecttwrp", "decrypt", "adbsideload",
    "openrecoveryscript", "installsu", "decrypt_backup", "repair", "resize",
    "changefilesystem", "flashimage", "setbootslot", "installapp",
    "uninstalltwrpsystemapp", "repackimage", "reflashtwrp",
    "fixabrecoverybootloop", "applycustomtwrpfolder", "editfile",
    "mergesnapshots", "startmtp", "stopmtp", "enableadb", "enablefastboot",
    "fixsu", "cancelbackup", "mountsystemtoggle", "unmapsuperdevices",
    "screenshot", "copylog", "savesettings", "setguitimezone",
}
# ADB sideload is the one explicit operator-confirmed installation exception.
# Root ADB is already a privileged maintenance channel; the GUI action still
# requires the stock sideload page's deliberate swipe and is not Core-authorized.
operator_actions = {"adbsideload"}
overlap = sorted((allowed & dangerous) - operator_actions)
if overlap:
    raise SystemExit("Unqualified dangerous native actions are allowlisted: " + ", ".join(overlap))
required_allowed = {
    "adamz_workflow", "adamz_submit", "adamz_blocked",
    "page", "home", "set", "reload", "adbsideload", "adbsideloadcancel",
}
if not required_allowed.issubset(allowed):
    raise SystemExit("Adamz UI allowlist is missing required safe/operator actions")
if {"clear", "compute", "addsubtract"} & allowed:
    raise SystemExit("Unrestricted state mutation actions must remain blocked")

startup_call = "OpenRecoveryScript::Run_OpenRecoveryScript();"
if startup_call in twrp:
    raise SystemExit("Automatic startup OpenRecoveryScript execution remains enabled")
if "blocked automatic OpenRecoveryScript execution" not in twrp:
    raise SystemExit("Startup OpenRecoveryScript block is not auditable")

startup_hooks = (
    'TWFunc::check_and_run_script("/system/bin/runatboot.sh"',
    'TWFunc::check_and_run_script("/system/bin/postfastboot.sh"',
    'TWFunc::check_and_run_script("/system/bin/postrecoveryboot.sh"',
)
if any(hook in twrp for hook in startup_hooks):
    raise SystemExit("External TWRP startup script hook remains executable")
if "PartitionManager.Enable_MTP()" in twrp:
    raise SystemExit("Automatic MTP enable remains reachable during recovery startup")
if "blocked automatic MTP enable" not in twrp:
    raise SystemExit("Automatic MTP block is not auditable")

cli_start = ors.find("void OpenRecoveryScript::Run_CLI_Command")
cli_end = ors.find("\nint OpenRecoveryScript::remountrw", cli_start)
if cli_start < 0 or cli_end < 0:
    raise SystemExit("Could not isolate OpenRecoveryScript CLI dispatcher")
cli = ors[cli_start:cli_end]
cli_guard = cli.find('if (cmd_str != "get")')
if cli_guard < 0:
    raise SystemExit("Recovery CLI is not restricted to read-only get commands")
for bypass in ('cmd_str == "runscript"', 'cmd_str == "decrypt"', "Insert_ORS_Command"):
    pos = cli.find(bypass)
    if pos >= 0 and cli_guard > pos:
        raise SystemExit(f"CLI authorization guard appears after bypass: {bypass}")
if "openrecoveryscript" in allowed:
    raise SystemExit("GUI action allowlist exposes OpenRecoveryScript")

set_match = re.search(
    r"kAdamzSafeSetVariables\s*=\s*\{(.*?)\};", action, re.DOTALL
)
if not set_match:
    raise SystemExit("TWRP set action has no variable allowlist")
safe_set_variables = set(re.findall(r'"([A-Za-z0-9_]+)"', set_match.group(1)))
required_set_variables = {
    "tw_selectimage", "tw_adamz_mode", "tw_adamz_high_contrast",
    "tw_adamz_reduce_motion", "background_color", "accent_color",
    "accent_color_semitransparent", "text_color", "text_button_color",
    "text_success_color", "text_fail_color", "highlight_color",
    "caps_highlight_color", "warning", "error", "highlight",
    "fileselector_linecolor", "fileselector_highlight_color",
    "tw_back", "tw_action", "tw_action_text1", "tw_action_text2",
    "tw_complete_text1", "tw_has_cancel", "tw_show_reboot", "tw_cancel_action",
}
if not required_set_variables.issubset(safe_set_variables):
    raise SystemExit("Dashboard or explicit ADB sideload state variables are missing")
if {
    "tw_gui_done", "tw_reboot_arg", "tw_mtp_enabled", "tw_action_busy",
    "tw_action2", "tw_action2_param", "tw_action_param",
    "tw_reboot_param", "tw_enable_adb", "tw_enable_fastboot",
} & safe_set_variables:
    raise SystemExit("Privileged TWRP state variable is allowlisted")
if 'const bool safe_state_write = function != "set" ||' not in action or "kAdamzSafeSetVariables.find(variable_name)" not in action:
    raise SystemExit("TWRP set action is not constrained by its variable allowlist")

# Keep the stock, deliberate ADB sideload user flow working. Its tw_action
# dispatch is still covered by the default-deny native action gate above.
if '<page name="sideload">' not in theme:
    raise SystemExit("Stock TWRP ADB sideload page is missing")
if '<text>{@swipe_to_sideload=Swipe to Start Sideload}</text>' not in theme:
    raise SystemExit("ADB sideload no longer requires its explicit swipe")
if '<action function="set">tw_action=adbsideload</action>' not in theme:
    raise SystemExit("ADB sideload page does not dispatch the approved sideload action")
if '<action function="set">tw_cancel_action=adbsideloadcancel</action>' not in theme:
    raise SystemExit("ADB sideload cancel path is missing")
if "int GUIAction::adbsideload(" not in action or "twrp_sideload(" not in action:
    raise SystemExit("Native ADB sideload implementation is missing")
if "int GUIAction::adbsideloadcancel(" not in action:
    raise SystemExit("Native ADB sideload cancellation implementation is missing")

# Full root ADB is an explicit product requirement. Keep the upstream eng
# recovery service intact and make its privileged trust boundary auditable.
required_root_adb = (
    "service adbd /system/bin/adbd --root_seclabel=u:r:su:s0 --device_banner=recovery",
    "on property:ro.debuggable=1",
    "setprop service.adb.root 1",
    "on property:service.adb.root=1",
    "restart adbd",
    "on property:sys.usb.config=adb",
    "start adbd",
)
missing_root_adb = [line for line in required_root_adb if line not in init_rc]
if missing_root_adb:
    raise SystemExit("Full root ADB support is missing required init rules: " + ", ".join(missing_root_adb))
if "setprop service.adb.root 0" in init_rc:
    raise SystemExit("TWRP init rules explicitly disable root ADB")

# Keep the privileged ADB boundary explicit in the device-port documentation.
for statement in (
    "retains full root ADB access",
    "Root ADB and ADB sideload are privileged operator interfaces.",
    "GUI action gate still blocks unqualified",
    "Automatic TWRP reinjection after ZIP installation or ADB sideload is disabled",
):
    if statement not in readme:
        raise SystemExit("nashc README is missing required ADB/sideload security boundary: " + statement)

# Fastbootd exposes a separate privileged flashing interface and stays off
# until the nashc device port has passed its hardware validation.
if not re.search(r"^\s*TW_INCLUDE_FASTBOOTD\s*:=\s*false\s*$", board_config, re.MULTILINE):
    raise SystemExit("nashc fastbootd must remain disabled during initial bring-up")
if not re.search(r"^\s*TW_INCLUDE_INJECTTWRP\s*:=\s*false\s*$", board_config, re.MULTILINE):
    raise SystemExit("automatic TWRP reinjection after ZIP/sideload must remain disabled")

print(
    "PASS: GUI native actions default-deny except the explicit ADB sideload "
    "operator flow; automatic scripts and unqualified ORS commands are blocked; "
    "full root ADB remains enabled as a privileged maintenance interface."
)
