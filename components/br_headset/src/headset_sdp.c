// SPDX-License-Identifier: AGPL-3.0-or-later
#include "headset_sdp.h"
#include <string.h>
enum { LOCAL=0x40, SERVER=0x41, CONNECT_ID=0x62, CONFIG_ID=0x63, SERVER_ID=0x64 };
enum { RFC=0x42, CLOSE_ID=0x65, RFC_ID=0x66, RFC_CONF=0x67 };
static unsigned le(const uint8_t *p){return p[0]|(p[1]<<8);}
static unsigned be(const uint8_t *p){return (p[0]<<8)|p[1];}
static void put(uint8_t *p,unsigned n){p[0]=n;p[1]=n>>8;}
static bool send_frame(struct sdp_client *c,unsigned cid,const uint8_t *p,unsigned n){
    uint8_t frame[112];
    if(n>sizeof(frame)-4 || (n+20)/17+c->pending>SDP_QUEUE)return false;
    put(frame,n);put(frame+2,cid);memcpy(frame+4,p,n);
    for(unsigned offset=0;offset<n+4;offset+=17){
        unsigned i=(c->head+c->pending++)%SDP_QUEUE;
        unsigned part=n+4-offset;
        if(part>17)part=17;
        memcpy(c->queue[i].p,frame+offset,part);
        c->queue[i].n=part;c->llid[i]=offset?1:2;
    }
    return true;
}
bool rf_send(struct sdp_client *c,const uint8_t *p,unsigned n){
    return c->verified_resume && c->rf_conf && c->rf_req && c->rf_cid && send_frame(c,c->rf_cid,p,n);
}
unsigned sdp_next(struct sdp_client *c,struct lmp_packet *packet){
    if(!c->pending || c->failed)return 0;
    unsigned i=c->head;
    *packet=c->queue[i];
    c->head=(i+1)%SDP_QUEUE;c->pending--;
    return c->llid[i];
}
static bool sig(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n){
    uint8_t cmd[96]={code,id};
    if(n>92 || !id)return false;
    put(cmd+2,n);memcpy(cmd+4,p,n);
    return send_frame(c,1,cmd,n+4);
}
bool sdp_send(struct sdp_client *c,unsigned cid,const uint8_t *p,unsigned n){return send_frame(c,cid,p,n);}
bool sdp_signal(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n){return sig(c,code,id,p,n);}
static bool control(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n);
bool sdp_start(struct sdp_client *c){
    if(c->started)return false;
    c->started=true;
    if(!sig(c,10,29,(uint8_t[]){2,0},2))return false;
    return !c->early[0] || control(c,2,c->early[5],c->early+8,4);
}
// A peer may ask what we support as soon as the link is up, encrypted or not. The answer waits in
// the queue. A channel waits for the security checks, or is refused when asked for in the clear.
void sdp_early(struct sdp_client *c,bool secure,unsigned llid,const uint8_t *p,size_t n){
    if(c->started || llid!=2 || n<8 || le(p)!=n-4 || le(p+2)!=1 || le(p+6)!=n-8 || !p[5])return;
    if(p[4]==10 && n==10)control(c,10,p[5],p+8,2);
    else if(p[4]==2 && n==12){
        if(secure){
            if(!c->early[0])memcpy(c->early,p,12);
        }else{
            uint8_t b[8]={0};
            memcpy(b+2,p+10,2);b[4]=3;      // security block
            sig(c,3,p[5],b,8);
        }
    }
}
bool sdp_poll(struct sdp_client *c){
    if(c->service && c->verified_resume && !c->pending){
        if(!c->closing){
            uint8_t b[4]={0,0,LOCAL,0};
            put(b,c->cid);c->closing=true;
            return sig(c,6,CLOSE_ID,b,4);
        }
        if(c->closed && !c->rf_requested){
            c->rf_requested=true;
            return sig(c,2,RFC_ID,(uint8_t[]){3,0,RFC,0},4);
        }
        if(c->rf_req && c->rf_conf){
            if(!c->rf.step)return rf_open(c);
            if(!rf_drain(c))return false;
            if(c->rf.step==RF_DATA && c->rf.ag.stage==AG_READY && !c->pending && !c->rf.used){
                if(!c->rf.ag.again)c->again_wait=0;
                else if(++c->again_wait>=6){
                    c->again_wait=0;
                    if(!rf_local_event(c,false))c->rf.ag.again=false;        // it wants no news of calls
                }
                if(!c->rf.used)music_poll(c);
            }
            return true;
        }
    }
    if(c->cid || c->attempt || c->pending)return true;
    if(c->inbound && ++c->wait<100)return true;
    if(!c->inbound && ++c->wait<24)return true;
    c->attempt=1;
    return sig(c,2,CONNECT_ID,(uint8_t[]){1,0,LOCAL,0},4);
}
static bool control(struct sdp_client *c,unsigned code,unsigned id,const uint8_t *p,unsigned n){
    c->signal=code;
    uint8_t b[12]={0};
    if(!id)return false;
    if(code==2 && n==4 && c->incoming<sizeof c->peer_psm/sizeof *c->peer_psm)c->peer_psm[c->incoming++]=le(p);
    if(music_control(c,code,id,p,n))return true;
    switch(code){
    case 2:
        if(n!=4)return false;
        if(le(p)==1 && !c->inbound && le(p+2)>=0x40 && le(p+2)!=c->cid){
            c->inbound=le(p+2);c->inbound_stage=1;
            c->inbound_conf=false;c->inbound_req=false;
            put(b,SERVER);put(b+2,c->inbound);
            if(!sig(c,3,id,b,8))return false;
            put(b,c->inbound);put(b+2,0);
            return sig(c,4,SERVER_ID,b,4);
        }
        put(b+2,le(p+2));b[4]=2;
        return sig(c,3,id,b,8);
    case 3:
        if(n==8 && id==RFC_ID && c->rf_requested && !c->rf_cid && le(p+2)==RFC){
            c->reason=le(p+4);
            if(c->reason==1)return true;
            if(c->reason || le(p)<0x40 || le(p)==c->inbound)return false;
            c->rf_cid=le(p);put(b,c->rf_cid);
            return sig(c,4,RFC_CONF,b,4);
        }
        if(n!=8 || id!=CONNECT_ID || le(p+2)!=LOCAL)return false;
        c->reason=le(p+4);
        if(le(p+4)==1)return true;
        if(le(p+4) || le(p)<0x40 || c->cid)return false;
        c->cid=le(p);put(b,c->cid);
        return sig(c,4,CONFIG_ID,b,4);
    case 4:
        if(n<4 || le(p+2) || !((c->cid && !c->closed && le(p)==LOCAL) ||
           (c->inbound && le(p)==SERVER) || (c->rf_cid && le(p)==RFC)))return false;
        for(unsigned i=4;i<n;){
            if(i+2>n || i+2+p[i+1]>n)return false;
            if(p[i]==1){
                if(p[i+1]!=2 || le(p+i+2)<48)return false;
                if(le(p)==RFC && le(p+i+2)<101)return false;
            }else if(!(p[i]&128))return false;
            i+=2+p[i+1];
        }
        if(le(p)==RFC){
            put(b,c->rf_cid);c->rf_req=true;
        }else if(le(p)==SERVER){
            put(b,c->inbound);c->inbound_req=true;c->inbound_stage|=2;
        }else{put(b,c->cid);c->remote_ok=true;}
        return sig(c,5,id,b,6);
    case 5:
        if(n<6 || le(p+2))return false;
        if(id==RFC_CONF && le(p)==RFC && c->rf_cid){
            c->reason=le(p+4);
            if(c->reason==4)return true;
            return (c->rf_conf=c->reason==0);
        }
        if(id==SERVER_ID && le(p)==SERVER && c->inbound){
            if(le(p+4)==4)return true;
            c->inbound_conf=le(p+4)==0;c->inbound_stage|=4;
            return c->inbound_conf;
        }
        if(id!=CONFIG_ID || le(p)!=LOCAL)return false;
        c->reason=le(p+4);
        if(le(p+4)==4)return true;
        c->local_ok=le(p+4)==0;
        return c->local_ok;
    case 6:
        if(n==4 && le(p)==RFC && c->rf_cid && le(p+2)==c->rf_cid){
            ag_close(&c->rf.ag);c->rf_conf=false;c->rf_cid=0;
            return sig(c,7,id,p,4);
        }
        if(n==4 && le(p)==SERVER && c->inbound && le(p+2)==c->inbound){
            c->inbound=0;c->inbound_stage|=8;
            return sig(c,7,id,p,4);
        }
        if(n!=4 || le(p)!=LOCAL || le(p+2)!=c->cid)return false;
        c->local_ok=false;c->closing=c->closed=true;
        return sig(c,7,id,p,4);
    case 7:
        if(n!=4 || id!=CLOSE_ID || !c->closing || le(p)!=c->cid || le(p+2)!=LOCAL)return false;
        c->closed=true;return true;
    case 8:return sig(c,9,id,p,n);
    case 9:
        if(id!=0x70 || n!=2 || p[0]!=0x41 || p[1]!=0x47)return false;
        c->echo=true;
        return true;
    case 10:
        if(n!=2)return false;
        put(b,le(p));
        if(le(p)==2)return sig(c,11,id,b,8);
        b[2]=1;
        return sig(c,11,id,b,4);
    case 11:
        if(id!=29 || n<4 || le(p)!=2)return false;
        c->features=1;
        return true;
    case 1:
        return id==29 && n>=2;
    default:
        if(code==1)return false;
        return sig(c,1,id,b,2);
    }
}
// Checked data-element sequences for a single HFP ProtocolDescriptorList.
static bool sequence(const uint8_t **cursor,const uint8_t *end,const uint8_t **limit){
    const uint8_t *p=*cursor;
    if(end-p<2 || (*p!=0x35 && *p!=0x36))return false;
    unsigned n;
    if(*p==0x35){n=p[1];p+=2;}
    else{if(end-p<3)return false;n=be(p+1);p+=3;}
    if(n>(unsigned)(end-p))return false;
    *cursor=p;*limit=p+n;
    return true;
}
static const uint8_t request[]={6,0,1,0,13,0x35,3,0x19,0x11,0x1e,2,0,0x35,3,9,0,4,0};
static bool descriptors(struct sdp_client *c,const uint8_t *p,size_t n){
    if(n<8 || p[0]!=7 || be(p+1)!=1u+c->parts || be(p+3)!=n-5)return false;
    const unsigned size=be(p+5);
    if(size>n-8)return false;
    const uint8_t *more=p+7+size;
    if(more[0]>16 || n!=8u+size+more[0] || size>sizeof c->list-c->listed)return false;
    memcpy(c->list+c->listed,p+7,size);
    c->listed+=size;
    if(more[0]){
        // The peer sends long answers in pieces. Return its own marker to get the next one.
        uint8_t next[34];
        if(!size || ++c->parts>64)return false;
        memcpy(next,request,17);
        next[2]=1+c->parts;next[4]=13+more[0];
        memcpy(next+17,more,1+more[0]);
        return send_frame(c,c->cid,next,18+more[0]);
    }
    p=c->list;
    const uint8_t *end=p+c->listed,*list,*record,*protocols,*stop;
    if(!sequence(&p,end,&list) || list!=end || !sequence(&p,list,&record) ||
       record-p<3 || *p!=9 || be(p+1)!=4)return false;
    p+=3;
    if(!sequence(&p,record,&protocols) || protocols!=record)return false;
    unsigned channel=0;
    while(p<protocols){
        if(!sequence(&p,protocols,&stop) || stop-p<3 || *p!=0x19)return false;
        if(be(p+1)==3){
            if(stop-p!=5 || p[3]!=8 || p[4]<1 || p[4]>30 || channel)return false;
            channel=p[4];
        }
        p=stop;
    }
    c->service=channel;
    return channel!=0;
}
static bool complete(struct sdp_client *c,unsigned cid,const uint8_t *p,size_t n){
    c->frames++;
    if(cid==SERVER && c->inbound && c->inbound_conf && c->inbound_req){
        if(n<5 || be(p+3)!=n-5)return false;
        c->search_type=p[0];c->searches++;
        // The board has no open RFCOMM listener yet. Never advertise a channel we cannot accept: only the music
        // connection, if that is on offer.
        if(p[0]==6 && c->music.how==BR_HEADSET_MUSIC_OPEN){
            uint8_t b[108]={7,p[1],p[2]};
            const unsigned size=music_records(p+5,n-5,b+9);
            b[4]=size+5;b[6]=size+2;b[7]=0x35;b[8]=size;
            if(size)return send_frame(c,c->inbound,b,size+10);
        }
        if(p[0]==6)return send_frame(c,c->inbound,(uint8_t[]){7,p[1],p[2],0,5,0,2,0x35,0,0},10);
        if(p[0]==2)return send_frame(c,c->inbound,(uint8_t[]){3,p[1],p[2],0,5,0,0,0,0,0},10);
        return send_frame(c,c->inbound,(uint8_t[]){1,p[1],p[2],0,2,0,2},7);
    }
    if(cid==RFC && c->verified_resume && c->rf_conf && c->rf_req)return rf_input(c,p,n);
    if(cid==LOCAL && c->queried && !c->service)return descriptors(c,p,n);
    if(music_data(c,cid,p,n))return true;
    if(cid!=1)return false;
    while(n){
        if(n<4)return false;
        unsigned len=le(p+2);
        if(len>n-4 || !control(c,p[0],p[1],p+4,len))return false;
        n-=len+4;p+=len+4;
    }
    if(c->local_ok && c->remote_ok && !c->queried){
        c->queried=true;
        return send_frame(c,c->cid,request,sizeof request);
    }
    return true;
}
bool sdp_receive(struct sdp_client *c,unsigned llid,const uint8_t *data,size_t count){
    if(!c->started || !data || !count || count>27)return false;
    if(llid==2){
        if(c->received || count<4 || le(data)>sizeof(c->rx)-4)return false;
        c->needed=le(data)+4;
    }else if(llid!=1 || !c->received)return false;
    if(c->received+count>c->needed)return false;
    memcpy(c->rx+c->received,data,count);
    c->received+=count;
    if(c->received<c->needed)return true;
    c->received=0;
    return complete(c,le(c->rx+2),c->rx+4,c->needed-4);
}
