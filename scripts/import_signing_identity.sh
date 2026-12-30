#!/usr/bin/env bash
set -euo pipefail

decode() { printf '%s' "$1" | tr -d '\r\n \t' | base64 -d; }

certificate="$RUNNER_TEMP/developer-id.p12"
keychain="$RUNNER_TEMP/signing.keychain-db"
password="$(openssl rand -hex 32)"
echo "::add-mask::$password"

decode "$APPLE_DEVELOPER_ID_P12_B64" > "$certificate"
security create-keychain -p "$password" "$keychain"
security set-keychain-settings -lut 21600 "$keychain"
security unlock-keychain -p "$password" "$keychain"
security import "$certificate" -k "$keychain" -P "$APPLE_DEVELOPER_ID_P12_PASSWORD" -T /usr/bin/codesign
rm "$certificate"
curl --fail --silent --show-error --location https://www.apple.com/certificateauthority/DeveloperIDG2CA.cer \
  -o "$RUNNER_TEMP/DeveloperIDG2CA.cer"
security import "$RUNNER_TEMP/DeveloperIDG2CA.cer" -k "$keychain" || true
security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$password" "$keychain" > /dev/null
keychains=("$keychain")
while IFS= read -r existing; do
  [[ "$existing" == "$keychain" ]] || keychains+=("$existing")
done < <(security list-keychains -d user | sed -E 's/^ *"(.*)"$/\1/')
security list-keychains -d user -s "${keychains[@]}"

identity="$(security find-identity -v -p codesigning "$keychain" | awk '/"Developer ID Application: / {print $2; exit}')"
test -n "$identity" || { echo "::error::APPLE_DEVELOPER_ID_P12_B64 holds no valid Developer ID Application identity."; exit 1; }

key="$RUNNER_TEMP/AuthKey_$ASC_API_KEY_ID.p8"
decode "$ASC_API_KEY_P8_B64" > "$key"
chmod 600 "$key"
{
  echo "APPLE_SIGNING_IDENTITY=$identity"
  echo "APPLE_API_KEY=$ASC_API_KEY_ID"
  echo "APPLE_API_ISSUER=$ASC_API_ISSUER_ID"
  echo "APPLE_API_KEY_PATH=$key"
} >> "$GITHUB_ENV"
