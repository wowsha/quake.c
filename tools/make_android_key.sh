#!/bin/sh
# Makes the key that signs the Android releases, as the two values to store in
# the repository's secrets. Run once, keep the output private and backed up:
# without this key, installed copies cannot be updated.
#   sh tools/make_android_key.sh <new folder>
set -eu
umask 077
out=$1
mkdir "$out"
PASSWORD=$(head -c 24 /dev/urandom | base64 | tr '+/' 'ab')
export PASSWORD
keytool -genkeypair -keystore "$out/quakec.keystore" -storetype PKCS12 -alias quakec \
    -keyalg RSA -keysize 4096 -validity 20000 -dname CN=quake.c \
    -storepass:env PASSWORD -keypass:env PASSWORD >/dev/null 2>&1
base64 "$out/quakec.keystore" | tr -d '\n' > "$out/ANDROID_KEYSTORE_BASE64.txt"
printf %s "$PASSWORD" > "$out/ANDROID_KEYSTORE_PASSWORD.txt"
rm "$out/quakec.keystore"
echo "wrote $out/ANDROID_KEYSTORE_BASE64.txt and $out/ANDROID_KEYSTORE_PASSWORD.txt"
