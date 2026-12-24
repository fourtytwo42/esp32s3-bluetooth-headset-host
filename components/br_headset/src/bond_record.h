// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ssp.h"
#include "tinycrypt/aes.h"
#include "tinycrypt/ccm_mode.h"
#include <string.h>

struct bond_blob { uint8_t nonce[13],sealed[22+16]; };
struct bond_data { uint8_t address[6],key[16]; };
_Static_assert(sizeof(struct bond_data)==22,"unexpected packing");
static inline bool bond_crypt(bool seal,struct bond_blob *b,struct bond_data *plain,
                              const uint8_t wrapping[16],const uint8_t local[6]){
    uint8_t aad[10]={'B','R',1,0};
    memcpy(aad+4,local,6);
    struct tc_aes_key_sched_struct sched={0};
    struct tc_ccm_mode_struct mode={0};
    bool ok=tc_aes128_set_encrypt_key(&sched,wrapping)==1 &&
        tc_ccm_config(&mode,&sched,b->nonce,sizeof b->nonce,16)==1;
    if(ok && seal)ok=tc_ccm_generation_encryption(b->sealed,sizeof b->sealed,
        aad,sizeof aad,(const uint8_t *)plain,sizeof *plain,&mode)==1;
    else if(ok)ok=tc_ccm_decryption_verification((uint8_t *)plain,sizeof *plain,
        aad,sizeof aad,b->sealed,sizeof b->sealed,&mode)==1;
    if(!ok && !seal)ssp_clear(plain,sizeof *plain);
    ssp_clear(&sched,sizeof sched);
    ssp_clear(&mode,sizeof mode);
    return ok;
}
