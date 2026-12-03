#!/bin/bash
# Builds QRLogin.apk with the plain Android SDK tools (no Gradle).
set -e
cd "$(dirname "$0")"
J=/usr/lib/android-sdk/platforms/android-23/android.jar
B=/tmp/qa_build
rm -rf "$B" && mkdir -p "$B/stubs" "$B/classes" out
javac -encoding UTF-8 --release 8 -nowarn -cp $J -d $B/stubs stubs/android/hardware/biometrics/BiometricPrompt.java
# ZXing (QR decoder, Apache 2.0): only the QR code parts go into the app
mkdir -p $B/zx && (cd $B/zx && unzip -q -o "$OLDPWD/libs/zxing-core-3.4.1.jar" 'com/google/zxing/*.class' 'com/google/zxing/common/*' 'com/google/zxing/qrcode/*')
javac -encoding UTF-8 --release 8 -nowarn -cp $J:$B/stubs:$B/zx -d $B/classes src/com/qrlogin/app/*.java
cp -r $B/zx/com/google $B/classes/com/
aapt package -f -M AndroidManifest.xml -S res -I $J -F $B/app.apk
dalvik-exchange --dex --output=$B/classes.dex $B/classes          # stubs are NOT included
(cd $B && zip -q app.apk classes.dex)
zipalign -f 4 $B/app.apk $B/aligned.apk
apksigner sign --ks release.jks --ks-pass file:release.pass --out out/QRLogin.apk $B/aligned.apk
apksigner verify out/QRLogin.apk && echo "built out/QRLogin.apk"
