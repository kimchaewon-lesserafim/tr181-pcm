#!/bin/sh

# PreHook for PersistentConfiguration.Backup
# Script installed by pcm-manager

BA_CLI="/usr/bin/ba-cli"
alias_inst=$1

echo "[PreHook] Backing up user settings..."

output=$("$BA_CLI" 'PersistentConfiguration.Backup(Type = export)')
BA_CLI_STATUS=$?

if [ $BA_CLI_STATUS -ne 0 ]; then
    echo "[PreHook][ERROR] ba-cli failed with status $BA_CLI_STATUS"
    exit $BA_CLI_STATUS
fi
filename=$(echo "$output" | grep 'FileName' | sed -E 's/.*FileName *= *"([^"]+)".*/\1/')
filepath=$(echo "$output" | grep 'FilePath' | sed -E 's/.*FilePath *= *"([^"]+)".*/\1/')
echo protected\; DeviceInfo.VendorConfigFile.${alias_inst}.Name=${filename}\; DeviceInfo.VendorConfigFile.${alias_inst}.DirectoryPath=${filepath} | xargs "$BA_CLI"
echo "[PreHook] Backup completed successfully."
exit $BA_CLI_STATUS
