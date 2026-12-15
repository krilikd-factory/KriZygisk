#!/system/bin/sh
# The module's Action button: current status and the Zygisk modules (no log; the report has it).
MODDIR=${0%/*}
sh "$MODDIR/diagnostics.sh" status
# The exit status is the real result: 1 when something is broken (see the Result line).
exit $?
