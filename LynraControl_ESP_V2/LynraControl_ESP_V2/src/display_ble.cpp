#include "display_ble.h"
#include "display_config.h"
#include "lynra_protocol.h"
#include <string.h>

namespace DisplayBle {
namespace {
constexpr uint32_t TimeoutMs = 30000;
constexpr uint16_t Size = static_cast<uint16_t>(DisplayConfig::RecordBytes);
static_assert(DisplayConfig::RecordBytes <= UINT16_MAX, "Display record too large");
static_assert(7 + MaxChunk <= 204, "Display response exceeds BLE payload");

struct ReadSession {
    bool active;
    uint32_t token, lastMs;
    uint8_t data[Size];
};
struct WriteSession {
    bool active;
    uint32_t id, revision, crc, lastMs;
    uint16_t received;
    uint8_t data[Size];
};
struct CommitReceipt {
    bool valid;
    uint32_t id, revision, lastMs;
};
ReadSession reading{};
WriteSession writing{};
CommitReceipt committed{};

uint16_t u16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t u32(const uint8_t *p) {
    uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) v |= uint32_t(p[i]) << (8*i);
    return v;
}
void put16(uint8_t *p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32(uint8_t *p, uint32_t v) { for (unsigned i=0;i<4;++i) p[i] = uint8_t(v >> (8*i)); }
void clearRead() { reading.active = false; }
void clearWrite() { writing.active = false; writing.received = 0; }
void replyInfo(Send send, uint32_t seq, Status status, uint32_t revision=0,
               uint32_t crc=0, uint32_t token=0) {
    uint8_t p[16] = {};
    p[0]=static_cast<uint8_t>(status); p[1]=DisplayConfig::Version;
    put16(p+2, Size); put32(p+4, crc); put32(p+8, revision); put32(p+12, token);
    send(InfoReply,seq,p,sizeof p);
}
void replyData(Send send, uint32_t seq, Status status, uint32_t token,
               uint16_t offset, const uint8_t *data=nullptr, uint16_t count=0) {
    uint8_t p[7+MaxChunk] = {};
    p[0]=static_cast<uint8_t>(status); put32(p+1,token); put16(p+5,offset);
    if (count) memcpy(p+7,data,count);
    send(DataReply,seq,p,uint16_t(7+count));
}
void replyWrite(Send send,uint8_t cmd,uint32_t seq,Status status,uint32_t id,
                uint16_t next=0,uint32_t revision=0) {
    uint8_t p[12]={};
    p[0]=cmd; p[1]=static_cast<uint8_t>(status);
    put32(p+2,id); put16(p+6,next); put32(p+8,revision);
    send(WriteReply,seq,p,sizeof p);
}
}
bool isCommand(uint8_t t) {
    return t==ReadInfo || t==ReadData || t==WriteBegin || t==WriteData ||
           t==WriteEnd || t==WriteCancel;
}
void expire(uint32_t now) {
    if (reading.active && uint32_t(now-reading.lastMs)>=TimeoutMs) clearRead();
    if (writing.active && uint32_t(now-writing.lastMs)>=TimeoutMs) clearWrite();
    if (committed.valid && uint32_t(now-committed.lastMs)>=TimeoutMs) committed.valid=false;
}
void reset() { clearRead(); clearWrite(); committed.valid=false; }

void handle(uint8_t cmd,uint32_t seq,const uint8_t *p,uint16_t len,
            uint32_t now,bool allowed,Send send) {
    if (!send || !isCommand(cmd)) return;
    expire(now);
    if (!allowed) {
        reset();
        if (cmd==ReadInfo) replyInfo(send,seq,Status::Busy);
        else if (cmd==ReadData) replyData(send,seq,Status::Busy,0,0);
        else replyWrite(send,cmd,seq,Status::Busy,cmd==WriteBegin?seq:0);
        return;
    }
    if (len && !p) {
        if(cmd==ReadInfo) replyInfo(send,seq,Status::Invalid);
        else if(cmd==ReadData) replyData(send,seq,Status::Invalid,0,0);
        else replyWrite(send,cmd,seq,Status::Invalid,0);
        return;
    }
    if (cmd==ReadInfo) {
        if (len) { replyInfo(send,seq,Status::Invalid); return; }
        DisplayConfig::Config config{};
        uint32_t revision=0;
        if (!DisplayConfig::read(config,revision)) { replyInfo(send,seq,Status::Busy); return; }
        if (!DisplayConfig::encode(config,reading.data,Size)) {
            clearRead(); replyInfo(send,seq,Status::Invalid); return;
        }
        reading.active=true; reading.token=seq; reading.lastMs=now;
        replyInfo(send,seq,Status::Ok,revision,
                  LynraProtocol::calculateCRC32(reading.data,Size),reading.token);
        return;
    }
    if (cmd==ReadData) {
        if (len!=7) { replyData(send,seq,Status::Invalid,0,0); return; }
        const uint32_t token=u32(p); const uint16_t offset=u16(p+4);
        const uint8_t requested=p[6];
        if (!reading.active || token!=reading.token) {
            replyData(send,seq,Status::NoSession,token,offset); return;
        }
        if (offset>=Size || requested==0 || requested>MaxChunk) {
            replyData(send,seq,Status::Offset,token,offset); return;
        }
        const uint16_t left=Size-offset;
        const uint16_t count=left<requested?left:requested;
        reading.lastMs=now;
        replyData(send,seq,Status::Ok,token,offset,reading.data+offset,count);
        return;
    }

    if (cmd==WriteBegin) {
        if (len!=10 || u16(p+4)!=Size) {
            replyWrite(send,cmd,seq,Status::Invalid,seq); return;
        }
        const uint32_t revision=u32(p), crc=u32(p+6);
        if (committed.valid && committed.id==seq) {
            replyWrite(send,cmd,seq,Status::Conflict,seq,Size,committed.revision); return;
        }
        if (writing.active) {
            const bool same=writing.id==seq && writing.revision==revision && writing.crc==crc;
            if (same) writing.lastMs=now;
            replyWrite(send,cmd,seq,same?Status::Ok:Status::Busy,seq,
                       same?writing.received:0,same?writing.revision:0); return;
        }
        DisplayConfig::Config c{};
        uint32_t current=0;
        if (!DisplayConfig::read(c,current)) {
            replyWrite(send,cmd,seq,Status::Busy,seq); return;
        }
        if (revision!=current) {
            replyWrite(send,cmd,seq,Status::Conflict,seq,0,current); return;
        }
        writing.active=true; writing.id=seq; writing.revision=revision;
        writing.crc=crc; writing.received=0; writing.lastMs=now;
        committed.valid=false;
        replyWrite(send,cmd,seq,Status::Ok,seq,0,revision);
        return;
    }
    if (len<4) { replyWrite(send,cmd,seq,Status::Invalid,0); return; }
    const uint32_t id=u32(p);
    if (cmd==WriteEnd && len==4 && committed.valid && committed.id==id) {
        replyWrite(send,cmd,seq,Status::Ok,id,Size,committed.revision); return;
    }
    if (!writing.active || writing.id!=id) {
        replyWrite(send,cmd,seq,Status::NoSession,id); return;
    }
    if (cmd==WriteCancel) {
        if (len!=4) { replyWrite(send,cmd,seq,Status::Invalid,id); return; }
        clearWrite(); replyWrite(send,cmd,seq,Status::Ok,id); return;
    }
    if (cmd==WriteData) {
        if (len<=6 || len>6+MaxChunk) {
            replyWrite(send,cmd,seq,Status::Invalid,id,writing.received,writing.revision); return;
        }
        const uint16_t offset=u16(p+4), count=len-6;
        if (uint32_t(offset)+count>Size) {
            replyWrite(send,cmd,seq,Status::Offset,id,writing.received,writing.revision); return;
        }
        if (offset==writing.received) {
            memcpy(writing.data+offset,p+6,count);
            writing.received+=count;
        } else if (uint32_t(offset)+count>writing.received ||
                   memcmp(writing.data+offset,p+6,count)) {
            replyWrite(send,cmd,seq,Status::Offset,id,writing.received,writing.revision); return;
        }
        writing.lastMs=now;
        replyWrite(send,cmd,seq,Status::Ok,id,writing.received,writing.revision);
        return;
    }
    if (cmd!=WriteEnd || len!=4) {
        replyWrite(send,cmd,seq,Status::Invalid,id,writing.received,writing.revision); return;
    }
    if (writing.received!=Size) {
        replyWrite(send,cmd,seq,Status::Offset,id,writing.received,writing.revision); return;
    }
    if (LynraProtocol::calculateCRC32(writing.data,Size)!=writing.crc) {
        clearWrite(); replyWrite(send,cmd,seq,Status::Crc,id); return;
    }
    DisplayConfig::Config c{};
    if (!DisplayConfig::decode(writing.data,Size,c)) {
        clearWrite(); replyWrite(send,cmd,seq,Status::Invalid,id); return;
    }
    uint32_t revision=0;
    const auto result=DisplayConfig::saveIfRevision(c,writing.revision,revision);
    using Result=DisplayConfig::SaveResult;
    if (result==Result::Ok) {
        clearWrite();
        committed.valid=true; committed.id=id; committed.revision=revision; committed.lastMs=now;
        replyWrite(send,cmd,seq,Status::Ok,id,Size,revision);
    } else {
        Status status=Status::Storage;
        if (result==Result::Busy) status=Status::Busy;
        if (result==Result::Conflict) status=Status::Conflict;
        if (result==Result::Invalid) status=Status::Invalid;
        if (result==Result::Conflict || result==Result::Invalid) clearWrite();
        else writing.lastMs=now; // retry END after transient storage/busy error
        replyWrite(send,cmd,seq,status,id,writing.received,revision);
    }
}
}
