#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
bash tests/versions.sh
work="$(mktemp -d)"
trap 'rm -f "$work"/{voice,central,hfp,security,sdkconfig.h,private_wrap.h,soc/soc_caps.h}; rmdir "$work/soc" "$work"' EXIT
mkdir "$work/soc"
flags=(-O2 -std=c11 -Wall -Wextra -Werror -Icomponents/br_headset/src -Icomponents/br_headset/include -Itests -Icomponents/bt_br/include)
bb=components/bt_br/src
"${CC:-cc}" "${flags[@]}" components/br_headset/src/{voice_packet,voice_pcm,cvsd}.c tests/loopback.c \
  "$bb"/{bt_bb,bt_rx,bt_gfsk}.c -lm -o "$work/voice"
"$work/voice"
"${CC:-cc}" "${flags[@]}" components/br_headset/src/central.c tests/central_{trial,test}.c "$bb/bt_bb.c" -o "$work/central"
"$work/central"
"${CC:-cc}" "${flags[@]}" components/br_headset/src/hfp_ag.c tests/hfp_test.c -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/trace_test.c -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/echo_test.c -lm -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" -D_GNU_SOURCE tests/edr_test.c "$bb"/{bt_bb,bt_gfsk}.c -lm -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" -D_GNU_SOURCE components/br_headset/src/msbc.c tests/msbc_test.c -lm -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" -D_GNU_SOURCE components/br_headset/src/msbc.c tests/msbc_link_test.c -lm -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/turn_test.c -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/live_test.c -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/air_test.c -o "$work/hfp"
"$work/hfp"
"${CC:-cc}" "${flags[@]}" tests/channel_map_test.c "$bb/bt_bb.c" -o "$work/hfp"
"$work/hfp"
if [[ -z "${IDF_PATH:-}" ]]; then
    if [[ "${BTBB_CHECK:-0}" == 1 ]]; then
        echo 'Activate ESP-IDF before requesting BTBB_CHECK.' >&2
        exit 1
    fi
    echo 'ESP-IDF not active. Skipping the TinyCrypt-dependent suite.'
    exit 0
fi
tc="$IDF_PATH/components/bt/common/tinycrypt"
touch "$work/sdkconfig.h"
echo 'static const uint8_t bond_wrap[16]={1,2,3};' > "$work/private_wrap.h"          # for tests only
echo '#define SOC_ECC_SUPPORTED 0' > "$work/soc/soc_caps.h"
"${CC:-cc}" "${flags[@]}" -DBRLAB_SSP_TRIAL=1 -DuECC_SUPPORTS_secp192r1=1 \
  -I"$work" -I"$tc/port" -I"$tc/include" components/br_headset/src/{ssp,br_auth,br_cipher}.c tests/{ssp,br_auth}_test.c \
  "$tc"/src/{hmac,sha256,utils,ecc,ecc_dh,aes_encrypt,ccm_mode}.c "$bb/bt_bb.c" \
  components/br_headset/src/{headset_sdp,headset_rf,music_link,hfp_ag,cvsd,msbc}.c -o "$work/security"
"$work/security"
"${CC:-cc}" "${flags[@]}" -D_GNU_SOURCE -DBRLAB_SSP_TRIAL=1 -Itests/idf -Icomponents/br_headset/lab \
  -I"$work" -I"$tc/port" -I"$tc/include" components/br_headset/src/{ssp,br_auth,br_cipher,bond_store}.c tests/bond_test.c \
  "$tc"/src/{hmac,sha256,utils,aes_encrypt,ccm_mode}.c "$bb/bt_bb.c" -o "$work/security"
"$work/security"
if [[ "${BTBB_CHECK:-0}" == 1 ]]; then
    "${CC:-cc}" "${flags[@]}" -I"$work" -I"$tc/port" -I"$tc/include" \
      components/br_headset/src/{ssp,br_cipher,cvsd}.c tests/btbb_reference.c "$bb/bt_bb.c" \
      "$tc"/src/{hmac,sha256,utils}.c -lbtbb -o "$work/voice"
    "$work/voice"
fi
