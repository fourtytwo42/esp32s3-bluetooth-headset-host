// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hfp_ag.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct counts {unsigned ok,error,status,features,indicators;};
static bool collect(void *ctx,const char *p){
    if(!ctx)return false;
    struct counts *c=ctx;
    if(!strcmp(p,"\r\nERROR\r\n"))c->error++;
    else{
        assert(strstr(p,"\r\nOK\r\n"));
        c->ok++;
        if(strstr(p,"+CIND: ("))c->indicators++;
        if(strstr(p,"+CIND: 0,"))c->status++;
        if(strstr(p,"+BRSF: 0"))c->features++;
    }
    return true;
}
static const uint8_t init[]="AT+BRSF=191\r\nAT+CIND=?\rAT+CIND?\rAT+CMER=3,0,0,1\r";
int main(void){
    struct hfp_ag a;
    for(unsigned i=0;i<7;i++){
        assert(!ag_open(&a,i&1,i&2,i&4));
        assert(!ag_feed(&a,init,sizeof(init)-1,collect,NULL));
    }
    for(unsigned split=0;split<sizeof(init);split++){
        struct counts c={0};
        assert(ag_open(&a,true,true,true));
        assert(ag_feed(&a,init,split,collect,&c));
        assert(ag_feed(&a,init+split,sizeof(init)-1-split,collect,&c));
        assert(a.stage==AG_READY && a.events && a.hf_features==191);
        assert(c.ok==4 && !c.error && c.status==1 && c.indicators==1 && c.features==1);
        const uint8_t extra[]="at+vgs=13\rat+vgm=6\rAT+VGS=16\rAT+VGM=-1\rATD123;\r";
        assert(ag_feed(&a,extra,sizeof(extra)-1,collect,&c));
        assert(a.speaker==13 && a.mic==6 && c.error==3);
        uint8_t overflow[250];
        memset(overflow,'A',sizeof overflow);
        overflow[249]='\r';
        assert(ag_feed(&a,overflow,sizeof overflow,collect,&c) && c.error==4);
        assert(!ag_feed(&a,extra,sizeof(extra)-1,collect,NULL) && a.stage==AG_LOCKED);
    }
    printf("HFP narrowband SLC: %u split positions, security, volume and framing tests passed\n",(unsigned)sizeof init);
}
