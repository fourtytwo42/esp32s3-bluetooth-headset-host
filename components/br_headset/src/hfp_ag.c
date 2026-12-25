// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hfp_ag.h"
#include <string.h>
#define OK "\r\nOK\r\n"
#define ERROR "\r\nERROR\r\n"

void ag_close(struct hfp_ag *a){memset(a,0,sizeof *a);}
bool ag_open(struct hfp_ag *a,bool authenticated,bool encrypted,bool owner_approved){
    ag_close(a);
    if(!authenticated || !encrypted || !owner_approved)return false;
    a->stage=AG_FEATURES;
    a->speaker=a->mic=8;
    return true;
}
static bool decimal(const char *v,unsigned limit,unsigned *out){
    unsigned x=0;
    if(!*v)return false;
    for(;*v;v++){
        if(*v<'0'||*v>'9')return false;
        x=x*10+(*v-'0');
        if(x>limit)return false;
    }
    *out=x;
    return true;
}
// Sending an indication is not a report from the headset. Keep the last
// peer value separate so the caller can request restoration after a test.
bool ag_set_speaker(struct hfp_ag *a,unsigned value,ag_emit emit,void *ctx){
    if(!a || a->stage!=AG_READY || !(a->hf_features&16) || !a->speaker_known ||
       !a->local_call || a->call_step!=4 || a->hangup || !emit || value>15)return false;
    char line[]="\r\n+VGS: 00\r\n";
    if(value<10)memmove(line+8,line+9,4);
    else line[8]='1';
    line[8+(value>=10)]='0'+value%10;
    return emit(ctx,line);
}
// Synthetic outgoing call indicators for a local audio test only.
bool ag_local_event(struct hfp_ag *a,bool end,ag_emit emit,void *ctx){
    static const char *const event[]={"\r\n+CIEV: 3,2\r\n","\r\n+CIEV: 3,3\r\n",
                                     "\r\n+CIEV: 2,1\r\n","\r\n+CIEV: 3,0\r\n"};
    if(a->stage!=AG_READY || !a->local_call || !emit)return false;
    if(a->as){
        if(end || a->as!=BR_HEADSET_AS_ASSISTANT || !emit(ctx,"\r\n+BVRA: 1\r\n"))return false;
        a->again=false;
        return true;
    }
    if(!a->events)return false;
    if(end){
        if(a->call_step!=4 || !emit(ctx,"\r\n+CIEV: 2,0\r\n"))return false;
        a->call_step=0;
    }else{
        if(a->call_step>=4 || a->hangup || !emit(ctx,event[a->call_step]))return false;
        if(++a->call_step==4)a->again=false;
    }
    return true;
}
const char *ag_choose(struct hfp_ag *a,bool wideband){
    a->codec=wideband && (a->codecs&2)?2:1;
    a->selecting=true;a->selected=false;
    return a->codec==2?"\r\n+BCS: 2\r\n":"\r\n+BCS: 1\r\n";
}
// What the headset asks for once it is ready. Never a dialled number, and of an unknown command only its name.
static void note(struct hfp_ag *a){
    const char *s=a->line;
    struct br_headset_sign n={.kind=BR_HEADSET_SIGN_OTHER};
    if(a->stage!=AG_READY || a->noted>=AG_NOTES || s[0]!='A' || s[1]!='T' || !s[2] ||
       !strncmp(s,"AT+BCS=",7) || !strncmp(s,"AT+CMER=",8))return;
    if(!strcmp(s,"AT+CHUP"))n.kind=BR_HEADSET_SIGN_HANGUP;
    else if(!strcmp(s,"ATA"))n.kind=BR_HEADSET_SIGN_ANSWER;
    else if(!strcmp(s,"AT+BLDN") || !strncmp(s,"ATD",3))n.kind=BR_HEADSET_SIGN_REDIAL;
    else if(!strncmp(s,"AT+CKPD=",8))n.kind=BR_HEADSET_SIGN_BUTTON;
    else if(!strncmp(s,"AT+BVRA=",8) && decimal(s+8,2,&n.value))n.kind=BR_HEADSET_SIGN_ASSISTANT;
    else if(!strncmp(s,"AT+VGS=",7) && decimal(s+7,15,&n.value))n.kind=BR_HEADSET_SIGN_SPEAKER;
    else if(!strncmp(s,"AT+VGM=",7) && decimal(s+7,15,&n.value))n.kind=BR_HEADSET_SIGN_MIC;
    else for(unsigned i=0;i<sizeof n.name-1 && (s[2+i]=='+' || (s[2+i]>='A' && s[2+i]<='Z'));i++)n.name[i]=s[2+i];
    a->notes[a->noted++]=n;
}
static const char *command(struct hfp_ag *a){
    const char *s=a->line;
    unsigned v;
    note(a);
    // Only count known command classes after codec confirmation. No arguments or AT text in logs.
    if(a->selected){
        a->requests|=!strncmp(s,"AT+VGS=",7)?1:!strncmp(s,"AT+VGM=",7)?2:
            !strcmp(s,"AT+CLCC")?4:!strcmp(s,"AT+BCC")?8:!strcmp(s,"AT+CHUP")?16:32;
    }
    if(!strcmp(s,"AT"))return OK;
    if(!strncmp(s,"AT+BRSF=",8) && decimal(s+8,65535,&v)){
        a->hf_features=v;
        a->events=false;
        a->codecs=0;
        a->negotiate=(a->assistant || a->local_call) && (v&128);
        a->cvsd=a->selecting=a->selected=false;
        a->stage=AG_INDICATORS;
        // 4: a voice assistant, or many headsets would not send its button. 512: codec negotiation.
        if(a->negotiate)return "\r\n+BRSF: 516\r\n" OK;
        return a->assistant || a->local_call?"\r\n+BRSF: 4\r\n" OK:"\r\n+BRSF: 0\r\n" OK;
    }
    if(a->stage<AG_INDICATORS)return ERROR;
    if(a->negotiate && !strncmp(s,"AT+BAC=",7)){
        a->cvsd=a->selecting=a->selected=false;
        a->codecs=0;
        bool found=false;
        uint16_t codecs=0;
        for(const char *p=s+7;;){
            unsigned id=0;
            if(*p<'1'||*p>'9')return ERROR;
            while(*p>='0' && *p<='9'){
                id=10*id+(*p++-'0');
                if(id>255)return ERROR;
            }
            found|=id==1;
            if(id && id<=16)codecs|=(uint16_t)(1u<<(id-1));
            if(!*p)break;
            if(*p++!=',')return ERROR;
        }
        a->cvsd=found;
        a->codecs=codecs;
        return found?OK:ERROR;
    }
    if(!strcmp(s,"AT+CIND=?")){
        if(a->stage==AG_INDICATORS)a->stage=AG_STATUS;
        return "\r\n+CIND: (\"service\",(0,1)),(\"call\",(0,1)),(\"callsetup\",(0-3)),"
          "(\"callheld\",(0-2)),(\"signal\",(0-5)),(\"roam\",(0,1)),(\"battchg\",(0-5))\r\n" OK;
    }
    if(a->stage>=AG_STATUS && !strcmp(s,"AT+CIND?")){
        if(a->stage==AG_STATUS)a->stage=AG_EVENTS;
        if(a->local_call){
            static const char *const status[]={"\r\n+CIND: 1,0,0,0,0,0,0\r\n" OK,
              "\r\n+CIND: 1,0,2,0,0,0,0\r\n" OK,"\r\n+CIND: 1,0,3,0,0,0,0\r\n" OK,
              "\r\n+CIND: 1,1,3,0,0,0,0\r\n" OK,"\r\n+CIND: 1,1,0,0,0,0,0\r\n" OK};
            return status[a->call_step];
        }
        return "\r\n+CIND: 0,0,0,0,0,0,0\r\n" OK;
    }
    if(a->stage>=AG_EVENTS && (!strcmp(s,"AT+CMER=3,0,0,1") ||
        !strcmp(s,"AT+CMER=3,0,0,1,0"))){
        a->events=true;
        a->stage=AG_READY;
        return OK;
    }
    if(a->stage!=AG_READY)return ERROR;
    if(a->selecting && a->cvsd && !strcmp(s,a->codec==2?"AT+BCS=2":"AT+BCS=1")){
        a->selecting=false;a->selected=true;
        return OK;
    }
    if(!strcmp(s,"AT+CMER=3,0,0,0")){
        a->events=false;
        return OK;
    }
    if(!strncmp(s,"AT+VGS=",7) && decimal(s+7,15,&v)){
        a->speaker=v;a->speaker_known=true;return OK;
    }
    if(!strncmp(s,"AT+VGM=",7) && decimal(s+7,15,&v)){
        a->mic=v;return OK;
    }
    if(a->local_call && a->as && (!strcmp(s,"AT+CHUP") || !strcmp(s,"AT+BVRA=0"))){
        if(a->stay)a->again=a->as==BR_HEADSET_AS_ASSISTANT;
        else a->hangup=true;
        return OK;
    }
    if(!strcmp(s,"AT+BVRA=0") || !strcmp(s,"AT+BVRA=1"))return a->assistant || a->local_call?OK:ERROR;
    if(a->local_call && a->call_step){
        if(!strcmp(s,"AT+CHUP")){
            if(a->stay && !a->again && a->call_step==4){
                // Told nothing, a headset takes the call for over and stays silent.
                a->again=true;a->call_step=0;
                return OK "\r\n+CIEV: 2,0\r\n";
            }
            a->hangup=!a->stay;
            return OK;
        }
        if(!strcmp(s,"AT+CLCC")){
            if(a->call_step==1)return "\r\n+CLCC: 1,0,2,0,0\r\n" OK;
            if(a->call_step==2)return "\r\n+CLCC: 1,0,3,0,0\r\n" OK;
            return "\r\n+CLCC: 1,0,0,0,0\r\n" OK;
        }
    }
    if(!strcmp(s,"AT+CLCC") || (a->again && !strcmp(s,"AT+CHUP")))return OK;
    return ERROR;
}
bool ag_feed(struct hfp_ag *a,const uint8_t *p,size_t n,ag_emit emit,void *ctx){
    if(a->stage==AG_LOCKED || !p || !emit)return false;
    while(n--){
        unsigned ch=*p++;
        if(ch=='\n' && !a->used)continue;
        if(ch=='\r'){
            if(!a->used && !a->discard)continue;
            a->line[a->used]=0;
            const char *response=a->discard?ERROR:command(a);
            a->used=0;a->discard=false;
            if(!emit(ctx,response)){ag_close(a);return false;}
        }else if(ch<32 || ch>126 || a->used>=sizeof(a->line)-1){
            a->discard=true;
        }else if(!a->discard){
            a->line[a->used++]=ch>='a' && ch<='z'?ch-32:ch;
        }
    }
    return true;
}
