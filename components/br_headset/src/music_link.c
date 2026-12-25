// SPDX-License-Identifier: AGPL-3.0-or-later
// L2CAP channels of A2DP and AVRCP, AVDTP signalling up to an open stream, and the target side of AVRCP.
#include "headset_sdp.h"
#include <string.h>
enum { CONNECT_FIRST=0x71, CONFIG_FIRST=0x74, IDS_END=0x77 };       // our requests, one for each channel
enum { DISCOVER=1,CAPABILITIES=2,CONFIGURE=3,STREAM_OPEN=6,STREAM_START=7,STREAM_CLOSE=8,SUSPEND=9,ABORT=10,ALL_CAPABILITIES=12,DELAY=13 };
enum { ACCEPT=2,REJECT=3,OURS=1<<2, BAD_STATE=0x31 };
static unsigned le(const uint8_t *p){return p[0]|(p[1]<<8);}
static void put(uint8_t *p,unsigned n){p[0]=n;p[1]=n>>8;}
static void report(struct sdp_client *c,enum br_headset_sign_kind kind,unsigned value){
    struct hfp_ag *a=&c->rf.ag;
    if(a->noted<AG_NOTES)a->notes[a->noted++]=(struct br_headset_sign){.kind=kind,.value=value};
}
static bool open_now(const struct music_link *m,unsigned i){
    return m->channel[i].remote && m->channel[i].theirs && m->channel[i].ours;
}
static bool ask(struct sdp_client *c,unsigned i){
    uint8_t b[4]={i==MUSIC_REMOTE?REMOTE_PSM:MUSIC_PSM,0,MUSIC_CID+i,0};
    return c->music.channel[i].asked=sdp_signal(c,2,CONNECT_FIRST+i,b,4);
}
static bool command(struct sdp_client *c,unsigned what,const uint8_t *p,unsigned n){
    struct music_link *m=&c->music;
    uint8_t b[16]={(uint8_t)((m->label+1)<<4),(uint8_t)what};
    memcpy(b+2,p,n);
    if(!sdp_send(c,m->channel[MUSIC_CONTROL].remote,b,n+2))return false;
    m->label=(m->label+1)&15;
    return true;
}
bool music_choose(const uint8_t *theirs,uint8_t *out){
    static const uint8_t rate[]={0x20,0x10,0x40,0x80},mode[]={1,2,4,8},blocks[]={0x10,0x20,0x40,0x80},bands[]={4,8},share[]={1,2};
    const struct { const uint8_t *list; uint8_t n,byte; } part[]={{rate,4,0},{mode,4,0},{blocks,4,1},{bands,2,1},{share,2,1}};
    out[0]=out[1]=0;
    for(unsigned k=0;k<5;k++){
        unsigned i=0;
        while(i<part[k].n && !(theirs[part[k].byte]&part[k].list[i]))i++;
        if(i==part[k].n)return false;
        out[part[k].byte]|=part[k].list[i];
    }
    out[2]=theirs[2]<2?2:theirs[2];out[3]=theirs[3]>53?53:theirs[3];
    return out[2]<=out[3];
}
unsigned music_records(const uint8_t *search,size_t n,uint8_t *out){
    // Its class, its protocols (L2CAP and one on top) and its profile, with their versions.
    static const uint8_t record[]={0x35,42, 9,0,1,0x35,3,0x19,0x11,0, 9,0,4,0x35,16,0x35,6,0x19,1,0,9,0,0, 0x35,6,0x19,0,0,9,1,3,
                                   9,0,9,0x35,8,0x35,6,0x19,0x11,0,9,1,3};
    static const uint8_t kinds[2][4]={{0x0a,MUSIC_PSM,0x19,0x0d},{0x0c,REMOTE_PSM,0x17,0x0e}};     // class, PSM, protocol, profile
    _Static_assert(sizeof record==44,"two of them fit into an answer");
    if(n<2 || search[0]!=0x35 || search[1]>n-2)return 0;
    unsigned size=0;
    for(unsigned k=0;k<2;k++){
        bool hit=false;
        for(unsigned i=2;i+3<=2u+search[1];i+=3){
            if(search[i]!=0x19)return 0;
            const unsigned id=search[i+1]<<8|search[i+2];
            hit|=id==0x100 || id==0x1100u+kinds[k][0] || id==0x1100u+kinds[k][3] || id==kinds[k][2];
        }
        if(!hit)continue;
        uint8_t *r=out+size;
        memcpy(r,record,sizeof record);
        r[9]=kinds[k][0];r[22]=kinds[k][1];r[27]=kinds[k][2];r[40]=kinds[k][3];
        size+=sizeof record;
    }
    return size;
}
void music_poll(struct sdp_client *c){
    struct music_link *m=&c->music;
    if(m->how==BR_HEADSET_MUSIC_REFUSE)return;
    for(unsigned i=0;i<MUSIC_CHANNELS;i++)if(open_now(m,i) && !(m->ready&(1u<<i))){
        m->ready|=1u<<i;
        report(c,BR_HEADSET_SIGN_MUSIC,i);
    }
    // Everything else is moved on by the headset's answers. Without one the rest is left, and the call does not mind.
    switch(m->step){
    case MUSIC_OFF:
        if(m->channel[MUSIC_CONTROL].remote || m->channel[MUSIC_CONTROL].asked || ask(c,MUSIC_CONTROL))m->step=MUSIC_CONNECT;
        break;
    case MUSIC_CONNECT:
        if(m->channel[MUSIC_CONTROL].refused)m->step=MUSIC_GIVEN_UP;
        else if(open_now(m,MUSIC_CONTROL) && command(c,DISCOVER,NULL,0))m->step=MUSIC_DISCOVER;
        break;
    case MUSIC_READY:
        if(m->how==BR_HEADSET_MUSIC_OPEN && !m->channel[MUSIC_REMOTE].asked && !m->channel[MUSIC_REMOTE].remote)ask(c,MUSIC_REMOTE);
        break;
    default:
        if(m->channel[MUSIC_STREAM].refused)m->step=MUSIC_GIVEN_UP;
        else if(open_now(m,MUSIC_STREAM))m->step=MUSIC_READY;
    }
}
// Asks for the abilities of the next place for sound, or gives up after the last one.
static void next_end(struct sdp_client *c){
    struct music_link *m=&c->music;
    m->step=MUSIC_GIVEN_UP;
    if(m->end_at<m->end_n && command(c,CAPABILITIES,&m->ends[m->end_at],1))m->step=MUSIC_ASK;
}
static void answered(struct sdp_client *c,const uint8_t *p,size_t n){
    struct music_link *m=&c->music;
    const unsigned kind=p[0]&3,what=p[1]&63;
    if(p[0]>>4!=m->label || m->their_stream)return;
    if(m->step==MUSIC_DISCOVER && what==DISCOVER){
        m->end_n=m->end_at=0;
        for(size_t i=2;kind==ACCEPT && i+1<n && m->end_n<sizeof m->ends;i+=2)
            if(!(p[i]&2) && p[i+1]==8)m->ends[m->end_n++]=p[i]&0xfc;       // free, for sound, and a receiver
        next_end(c);
    }else if(m->step==MUSIC_ASK && what==CAPABILITIES){
        bool fits=false;
        for(size_t i=2;kind==ACCEPT && i+1<n && i+2+p[i+1]<=n;i+=2+p[i+1])
            if(p[i]==7 && p[i+1]==6 && !p[i+2] && !p[i+3])fits=music_choose(p+i+4,m->setting);        // sound, SBC
        if(!fits){m->end_at++;next_end(c);}
        else if(m->how==BR_HEADSET_MUSIC_LOOK)m->step=MUSIC_READY;
        else{
            uint8_t b[12]={m->ends[m->end_at],OURS,1,0,7,6,0,0};
            memcpy(b+8,m->setting,4);
            m->step=command(c,CONFIGURE,b,12)?MUSIC_SET:MUSIC_GIVEN_UP;
        }
    }else if(m->step==MUSIC_SET && what==CONFIGURE)
        m->step=kind==ACCEPT && command(c,STREAM_OPEN,&m->ends[m->end_at],1)?MUSIC_OPEN:MUSIC_GIVEN_UP;
    else if(m->step==MUSIC_OPEN && what==STREAM_OPEN)
        m->step=kind==ACCEPT && (m->channel[MUSIC_STREAM].remote || ask(c,MUSIC_STREAM))?MUSIC_DATA:MUSIC_GIVEN_UP;
}
static void asked(struct sdp_client *c,const uint8_t *p,size_t n){
    static const uint8_t able[]={1,0,7,6,0,0,0x3f,0xff,2,53};
    const uint8_t what=p[1]&63;
    uint8_t b[16]={(uint8_t)((p[0]&0xf0)|ACCEPT),what};
    unsigned size=2;
    switch(what){
    case DISCOVER:b[2]=OURS;b[3]=0;size=4;break;                        // one place, for sound, a sender
    case CAPABILITIES:
    case ALL_CAPABILITIES:memcpy(b+2,able,sizeof able);size+=sizeof able;break;
    case CONFIGURE:
        // The stream is set up by the one that asked first.
        if(c->music.step>=MUSIC_SET && c->music.step<=MUSIC_READY){b[0]|=REJECT;b[2]=0;b[3]=BAD_STATE;size=4;}
        else c->music.their_stream=true;
        break;
    case STREAM_START:b[0]|=REJECT;b[2]=OURS;b[3]=BAD_STATE;size=4;break;      // there is nothing to play
    case STREAM_OPEN:case STREAM_CLOSE:case SUSPEND:case ABORT:case DELAY:break;
    default:b[0]=(p[0]&0xf0)|1;
    }
    (void)n;
    sdp_send(c,c->music.channel[MUSIC_CONTROL].remote,b,size);
}
// The headset's remote control. It is told that nothing is playing.
static void remote(struct sdp_client *c,const uint8_t *p,size_t n){
    enum { STABLE=12,INTERIM=15,ACCEPTED=9,UNKNOWN=8, PANEL=0x48 };
    static const uint8_t bt[]={0,0x19,0x58};
    uint8_t b[48];
    if(n<3 || n>40 || p[0]&2 || p[0]&12)return;                         // an answer, or a piece of something long
    memcpy(b,p,n);
    unsigned size=n;
    b[0]=(p[0]&0xf0)|2;
    if(p[1]!=0x11 || p[2]!=0x0e){b[0]|=1;size=3;}
    else if(n<6)return;
    else{
        const uint8_t type=p[3]&15,what=p[5];
        b[3]=UNKNOWN;
        if(what==0x7c && !type && n>=8){
            b[3]=ACCEPTED;
            if(!(p[6]&0x80))report(c,BR_HEADSET_SIGN_KEY,p[6]&0x7f);
        }else if((what==0x30 || what==0x31) && type==1){
            memcpy(b+3,(uint8_t[]){STABLE,0xff,what,7,PANEL,0xff,0xff,0xff},8);size=11;
        }else if(!what && n>=13 && !memcmp(p+6,bt,3)){
            b[10]=0;b[11]=0;
            if(p[9]==0x10 && type==1 && n>=14 && p[13]==3){             // which events: a change of what plays
                b[3]=STABLE;b[12]=3;b[14]=1;b[15]=1;size=16;
            }else if(p[9]==0x10 && type==1 && n>=14 && p[13]==2){
                b[3]=STABLE;b[12]=5;b[14]=1;memcpy(b+15,bt,3);size=18;
            }else if(p[9]==0x31 && type==3 && n>=14 && p[13]==1){
                b[3]=INTERIM;b[12]=2;b[14]=0;size=15;
            }else if(p[9]==0x30 && type==1){
                b[3]=STABLE;b[12]=9;memset(b+13,0xff,8);b[21]=0;size=22;
            }else memcpy(b+10,p+10,2);
        }
    }
    sdp_send(c,c->music.channel[MUSIC_REMOTE].remote,b,size);
}
bool music_data(struct sdp_client *c,unsigned cid,const uint8_t *p,size_t n){
    if(cid<MUSIC_CID || cid>=MUSIC_CID+MUSIC_CHANNELS)return false;
    const unsigned i=cid-MUSIC_CID;
    if(!c->music.channel[i].remote)return true;
    if(i==MUSIC_REMOTE)remote(c,p,n);
    else if(i==MUSIC_CONTROL && n>=2 && !(p[0]&12)){                    // one whole message
        if(p[0]&3)answered(c,p,n);
        else asked(c,p,n);
    }
    return true;
}
static void configure(struct sdp_client *c,unsigned i){
    uint8_t b[4]={0};
    put(b,c->music.channel[i].remote);
    sdp_signal(c,4,CONFIG_FIRST+i,b,4);
}
bool music_control(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n){
    struct music_link *m=&c->music;
    uint8_t b[8]={0};
    if(code==2){
        if(n!=4 || m->how==BR_HEADSET_MUSIC_REFUSE || (le(p)!=MUSIC_PSM && le(p)!=REMOTE_PSM))return false;
        const unsigned i=le(p)==REMOTE_PSM?MUSIC_REMOTE:m->channel[MUSIC_CONTROL].remote?MUSIC_STREAM:MUSIC_CONTROL;
        put(b+2,le(p+2));
        if(m->channel[i].remote || m->channel[i].asked || le(p+2)<0x40){
            b[4]=4;                     // no room: ours is on its way
            sdp_signal(c,3,id,b,8);
            return true;
        }
        m->channel[i].remote=le(p+2);
        put(b,MUSIC_CID+i);
        sdp_signal(c,3,id,b,8);
        configure(c,i);
        return true;
    }
    if(code==1 || code==3 || code==5 || code==7){
        if(id<CONNECT_FIRST || id>=IDS_END)return false;
        const unsigned i=(id-CONNECT_FIRST)%3;
        if(id>=CONFIG_FIRST){
            if(code==5 && n>=6 && !le(p+4))m->channel[i].ours=true;
        }else if(code==1)m->channel[i].refused=true;
        else if(code==3 && n==8 && m->channel[i].asked && !m->channel[i].remote && le(p+4)!=1){
            if(le(p+4) || le(p)<0x40)m->channel[i].refused=true;
            else{m->channel[i].remote=le(p);configure(c,i);}
        }
        return true;
    }
    if((code!=4 && code!=6) || n<2 || le(p)<MUSIC_CID || le(p)>=MUSIC_CID+MUSIC_CHANNELS)return false;
    const unsigned i=le(p)-MUSIC_CID;
    if(!m->channel[i].remote || n<4)return true;
    if(code==4){
        put(b,m->channel[i].remote);
        if(sdp_signal(c,5,id,b,6))m->channel[i].theirs=true;
    }else if(le(p+2)==m->channel[i].remote){
        sdp_signal(c,7,id,p,4);
        memset(&m->channel[i],0,sizeof m->channel[i]);
        m->channel[i].asked=true;       // not again in this call
        m->ready&=~(1u<<i);
    }
    return true;
}
