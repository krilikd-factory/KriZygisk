#!/system/bin/sh
# The module's Action button: current status and the Zygisk modules (no log; the report has it).
MODDIR=${0%/*}
# Debug builds: the autodiag status first (and its A/B switch on a second press).
[ -f "$MODDIR/autodiag.sh" ] && { sh "$MODDIR/autodiag.sh" action; echo; }  # @debug
sh "$MODDIR/diagnostics.sh" status
# The exit status is the real result: 1 when something is broken (see the Result line).
exit $?
