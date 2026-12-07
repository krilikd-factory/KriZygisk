# Only this device's ABI in zn_modules.txt: KriZygisk would try every 64-bit line.
case "$ARCH" in
  arm64) abi=arm64-v8a ;;
  x64) abi=x86_64 ;;
  *) abort "! arm64 or x86_64 only" ;;
esac
echo "name=zygote zn/$abi.so" > "$MODPATH/zn_modules.txt"
