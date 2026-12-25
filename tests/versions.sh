#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Everything that is downloaded together has one version. A mix would build, and then fail on the air.
set -euo pipefail
cd "$(dirname "$0")/.."
version="$(sed -n 's/^version: "\(.*\)"$/\1/p' components/br_headset/idf_component.yml)"
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "br_headset has no version"; exit 1; }
for part in bt_br esp_sdr sdr_os; do
  grep -qx "version: \"$version\"" "components/$part/idf_component.yml" || { echo "$part has another version than $version"; exit 1; }
done
wrong="$(grep -nE '^ *version: v' components/*/idf_component.yml examples/*/main/idf_component.yml README.md docs/*.md | grep -vE "version: v${version//./\\.}\$" || true)"
[[ -z $wrong ]] || { echo "Another version than v$version:"; echo "$wrong"; exit 1; }
echo "Versions: all $version"
