# SWITCH-LOG

Append-only record of driver-state switches on this host. `dualcard-switch` writes one line per step (`- <UTC> ok [n] <step>` or `- <UTC> FAIL: ...`). Operators add a heading per window.

**Never record credentials or where they are kept** (tokens, vault exports, secret file paths). Record that a credential was used, not where it lives.

## <UTC> — window <name>: <purpose>
- operator: <name>; approval: <who, when>
- pre-state: `dualcard-switch status` output; snapshot sha (from the tool)
- plan: `dualcard-switch plan patched-open --with-strata-stop` table attached
- result: tool log lines; health gate verdict
- restore: `dualcard-switch restore` log lines; health gate verdict; engine pid
- open items:
