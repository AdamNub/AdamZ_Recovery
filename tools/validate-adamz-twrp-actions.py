#!/usr/bin/env python3
"""Static regression checks for Adamz' fail-closed TWRP native action boundary."""
from pathlib import Path
import re
import sys

ROOT = Path("bootable/recovery")
action_path = ROOT / "gui/action.cpp"
twrp_path = ROOT / "twrp.cpp"
ors_path = ROOT / "openrecoveryscript.cpp"

for path in (action_path, twrp_path, ors_path):
    if not path.is_file():
        raise SystemExit(f"Missing pinned TWRP source file: {path}")

action = action_path.read_text()
twrp = twrp_path.read_text()
ors = ors_path.read_text()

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
overlap = sorted(allowed & dangerous)
if overlap:
    raise SystemExit("Dangerous native actions are allowlisted: " + ", ".join(overlap))
required_allowed = {
    "adamz_workflow", "adamz_submit", "adamz_blocked",
    "page", "home", "set", "reload",
}
if not required_allowed.issubset(allowed):
    raise SystemExit("Adamz UI allowlist is missing required safe actions")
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
}
if not required_set_variables.issubset(safe_set_variables):
    raise SystemExit("Dashboard appearance or selection variables are missing")
if {"tw_gui_done", "tw_reboot_arg", "tw_mtp_enabled", "tw_action_busy"} & safe_set_variables:
    raise SystemExit("Privileged TWRP state variable is allowlisted")
if 'const bool safe_state_write = function != "set" ||' not in action or "kAdamzSafeSetVariables.find(variable_name)" not in action:
    raise SystemExit("TWRP set action is not constrained by its variable allowlist")

print(
    "PASS: GUI native actions default-deny; mutating actions are not allowlisted; "
    "startup ORS and mutating CLI/script commands are blocked."
)
