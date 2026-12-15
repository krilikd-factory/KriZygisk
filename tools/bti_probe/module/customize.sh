SKIPUNZIP=0
[ "$ARCH" = arm64 ] || abort "! arm64 only"
set_perm "$MODPATH/kz_bti_probe" 0 0 0755
set_perm "$MODPATH/action.sh" 0 0 0755
ui_print "- KriZygisk BTI probe: open the module and press Action once."
