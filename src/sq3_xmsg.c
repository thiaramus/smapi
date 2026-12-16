/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: XMSG <-> JAMHDR metadata conversion and subfield list ops.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#include <huskylib/cvtdate.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

typedef struct
{
    dword xmsg_bit;
    dword jam_bit;
} sq3_attr_map_t;

static const sq3_attr_map_t sq3_attr_table[] = {
    { MSGLOCAL,   JMSG_LOCAL       },
    { MSGPRIVATE, JMSG_PRIVATE     },
    { MSGREAD,    JMSG_READ        },
    { MSGSENT,    JMSG_SENT        },
    { MSGKILL,    JMSG_KILLSENT    },
    { MSGHOLD,    JMSG_HOLD        },
    { MSGCRASH,   JMSG_CRASH       },
    { MSGFRQ,     JMSG_FILEREQUEST },
    { MSGFILE,    JMSG_FILEATTACH  },
    { MSGFWD,     JMSG_INTRANSIT   },
    { MSGRRQ,     JMSG_RECEIPTREQ  },
    { MSGORPHAN,  JMSG_ORPHAN      },
    { MSGLOCKED,  JMSG_LOCKED      },
    { MSGXX2,     JMSG_DIRECT      },
    { MSGIMM,     JMSG_IMMEDIATE   }
};

void sq3_subf_init(SQ3SUBFIELDLIST * list)
{
    if(list)
    {
        list->count    = 0;
        list->capacity = 0;
        list->items    = NULL;
    }
}

void sq3_subf_free(SQ3SUBFIELDLIST * list)
{
    dword i;

    if(!list)
    {
        return;
    }

    if(list->items)
    {
        for(i = 0; i < list->count; i++)
        {
            pfree(list->items[i].Buffer);
        }

        pfree(list->items);
    }

    list->count    = 0;
    list->capacity = 0;
}

int sq3_subf_add(SQ3SUBFIELDLIST * list, word lo_id, word hi_id, const byte * data, dword len)
{
    SQ3SUBFIELD * grown;
    dword new_cap;
    byte * copy;

    if(!list)
    {
        return -1;
    }

    if(list->count >= list->capacity)
    {
        size_t grow_cap;

        if(list->capacity == 0)
        {
            grow_cap = 16;
        }
        else if(list->capacity > ((dword)-1) / 2 ||
                (size_t)list->capacity > ((size_t)-1) / (2 * sizeof(SQ3SUBFIELD)))
        {
            msgapierr = MERR_NOMEM;
            return -1;
        }
        else
        {
            grow_cap = (size_t)list->capacity * 2;
        }

        new_cap = (dword)grow_cap;
        grown   = (SQ3SUBFIELD *)realloc(list->items, sizeof(SQ3SUBFIELD) * grow_cap);

        if(!grown)
        {
            msgapierr = MERR_NOMEM;
            return -1;
        }

        list->items    = grown;
        list->capacity = new_cap;
    }

    copy = (byte *)palloc((size_t)len + 1);

    if(!copy)
    {
        msgapierr = MERR_NOMEM;
        return -1;
    }

    if(data && len > 0)
    {
        memcpy(copy, data, len);
    }

    copy[len]                       = '\0';
    list->items[list->count].LoID   = lo_id;
    list->items[list->count].HiID   = hi_id;
    list->items[list->count].DatLen = len;
    list->items[list->count].Buffer = copy;
    list->count++;
    return 0;
}

int sq3_dup_blob(const byte * src, dword len, byte ** dst, dword * dst_len)
{
    byte * buf;

    pfree(*dst);
    *dst_len = 0;

    if(!src || len == 0)
    {
        return 0;
    }

    buf = (byte *)palloc((size_t)len + 1);

    if(!buf)
    {
        msgapierr = MERR_NOMEM;
        return -1;
    }

    memcpy(buf, src, len);
    buf[len] = '\0';
    *dst     = buf;
    *dst_len = len;
    return 0;
}

static dword sq3_msg_attr_to_jam(const XMSG * msg)
{
    dword attr = 0;
    size_t i;

    for(i = 0; i < sizeof(sq3_attr_table) / sizeof(sq3_attr_table[0]); i++)
    {
        if(msg->attr & sq3_attr_table[i].xmsg_bit)
        {
            attr |= sq3_attr_table[i].jam_bit;
        }
    }

    return attr;
}

static dword sq3_jam_attr_to_msg(const JAMHDR * hdr)
{
    dword attr = 0;
    size_t i;

    for(i = 0; i < sizeof(sq3_attr_table) / sizeof(sq3_attr_table[0]); i++)
    {
        if(hdr->Attribute & sq3_attr_table[i].jam_bit)
        {
            attr |= sq3_attr_table[i].xmsg_bit;
        }
    }

    if(hdr->Attribute2 & 0x00000800UL)
    {
        attr |= MSGREADTMR;
    }

    return attr;
}

static dword sq3_bounded_strlen(const byte * s, size_t max_len)
{
    size_t n = 0;

    if(!s)
    {
        return 0;
    }

    while(n < max_len && s[n] != '\0')
    {
        n++;
    }

    return (dword)n;
}

dword sq3_xmsg_attr_mask(int isecho)
{
    dword mask = JMSG_DELETED;
    size_t i;

    for(i = 0; i < sizeof(sq3_attr_table) / sizeof(sq3_attr_table[0]); i++)
    {
        mask |= sq3_attr_table[i].jam_bit;
    }

    if(isecho != SQ3_NOTH)
    {
        mask |= (JMSG_TYPEECHO | JMSG_TYPENET);
    }

    return mask;
}

static int sq3_fmt_netaddr(NETADDR addr, byte ** dst, dword * dst_len)
{
    char buf[48];

    pfree(*dst);
    *dst_len = 0;

    if(addr.zone == 0 && addr.net == 0 && addr.node == 0 && addr.point == 0)
    {
        return 0;
    }

    if(addr.point)
    {
        sprintf(buf, "%u:%u/%u.%u",
                (unsigned)addr.zone, (unsigned)addr.net,
                (unsigned)addr.node, (unsigned)addr.point);
    }
    else
    {
        sprintf(buf, "%u:%u/%u",
                (unsigned)addr.zone, (unsigned)addr.net, (unsigned)addr.node);
    }

    return sq3_dup_blob((const byte *)buf, (dword)strlen(buf), dst, dst_len);
}

int sq3_xmsg_to_msgh(struct _msgh * msgh, XMSG * msg)
{
    struct tm stm;
    struct tm * ptm;
    dword from_len;
    dword to_len;
    dword subj_len;

    memset(&msgh->hdr, 0, sizeof(msgh->hdr));
    strcpy((char *)msgh->hdr.Signature, HEADERSIGNATURE);
    msgh->hdr.Revision   = CURRENTREVLEV;
    msgh->hdr.Attribute  = sq3_msg_attr_to_jam(msg);
    msgh->hdr.Attribute2 = (msg->attr & MSGREADTMR) ? 0x00000800UL : 0UL;

    if(msgh->sq->isecho != SQ3_NOTH)
    {
        msgh->hdr.Attribute |= msgh->sq->isecho ? JMSG_TYPEECHO : JMSG_TYPENET;
    }

    if(((SCOMBO *)&(msg->date_arrived))->ldate)
    {
        ptm = DosDate_to_TmDate((SCOMBO *)(&(msg->date_arrived)), &stm);
        msgh->hdr.DateProcessed = (dword)(mktime(ptm) + gettz());
    }
    else
    {
        msgh->hdr.DateProcessed = (dword)(time(NULL) + gettz());
    }

    ptm = DosDate_to_TmDate((SCOMBO *)(&(msg->date_written)), &stm);
    msgh->hdr.DateWritten = (dword)(mktime(ptm) + gettz());
    msgh->hdr.PasswordCRC = 0xFFFFFFFFUL;
    msgh->hdr.MsgIdCRC    = 0xFFFFFFFFUL;
    msgh->hdr.ReplyCRC    = 0xFFFFFFFFUL;
    msgh->hdr.ReplyTo     = msg->replyto;
    msgh->hdr.Reply1st    = msg->xmreply1st;
    msgh->hdr.ReplyNext   = msg->xmreplynext;
    msgh->hdr.TimesRead   = msg->xmtimesread;
    msgh->hdr.Cost        = msg->xmcost;

    from_len = sq3_bounded_strlen(msg->from, sizeof(msg->from));
    to_len   = sq3_bounded_strlen(msg->to, sizeof(msg->to));
    subj_len = sq3_bounded_strlen(msg->subj, sizeof(msg->subj));

    if(sq3_dup_blob(msg->from, from_len, &msgh->sender_name, &msgh->sender_len) != 0 ||
       sq3_dup_blob(msg->to, to_len, &msgh->receiver_name, &msgh->receiver_len) != 0 ||
       sq3_dup_blob(msg->subj, subj_len, &msgh->subject, &msgh->subject_len) != 0)
    {
        return -1;
    }

    msgh->user_crc = Jam_Crc32(msg->to, msgh->receiver_len);

    if(!msgh->sq->isecho)
    {
        if(sq3_fmt_netaddr(msg->orig, &msgh->orig_addr, &msgh->orig_len) != 0 ||
           sq3_fmt_netaddr(msg->dest, &msgh->dest_addr, &msgh->dest_len) != 0)
        {
            return -1;
        }
    }
    else if(msgh->mode == MOPEN_CREATE)
    {
        pfree(msgh->orig_addr);
        pfree(msgh->dest_addr);
        msgh->orig_len = 0;
        msgh->dest_len = 0;
    }

    return 0;
}

void sq3_msgh_to_xmsg(struct _msgh * msgh, XMSG * msg)
{
    struct tm * s_time;
    SCOMBO * scombo;
    time_t c_time;
    dword i;

    memset(msg, 0, sizeof(*msg));
    msg->attr = sq3_jam_attr_to_msg(&msgh->hdr);

    if(msgh->sender_name && msgh->sender_len > 0)
    {
        memcpy(msg->from, msgh->sender_name, min(msgh->sender_len, sizeof(msg->from) - 1));
    }

    if(msgh->receiver_name && msgh->receiver_len > 0)
    {
        memcpy(msg->to, msgh->receiver_name, min(msgh->receiver_len, sizeof(msg->to) - 1));
    }

    if(msgh->subject && msgh->subject_len > 0)
    {
        memcpy(msg->subj, msgh->subject, min(msgh->subject_len, sizeof(msg->subj) - 1));
    }

    if(msgh->orig_addr && msgh->orig_len > 0)
    {
        parseFtnAddrS((char *)msgh->orig_addr, &(msg->orig), msgh->orig_len);
    }

    if(msgh->dest_addr && msgh->dest_len > 0)
    {
        parseFtnAddrS((char *)msgh->dest_addr, &(msg->dest), msgh->dest_len);
    }

    if(!(msg->orig.zone || msg->orig.net || msg->orig.node))
    {
        for(i = 0; i < msgh->subf.count; i++)
        {
            if(msgh->subf.items[i].LoID == JAMSFLD_MSGID)
            {
                parseFtnAddrS((char *)msgh->subf.items[i].Buffer, &(msg->dest),
                              msgh->subf.items[i].DatLen);
                break;
            }
        }
    }

    c_time = (time_t)msgh->hdr.DateWritten;
    s_time = gmtime(&c_time);

    if(s_time)
    {
        scombo = (SCOMBO *)(&(msg->date_written));
        scombo = TmDate_to_DosDate(s_time, scombo);
        sc_time(scombo, (char *)(msg->__ftsc_date));
    }

    if(msgh->hdr.DateProcessed)
    {
        c_time = (time_t)msgh->hdr.DateProcessed;
        s_time = gmtime(&c_time);

        if(s_time)
        {
            scombo = (SCOMBO *)(&(msg->date_arrived));
            TmDate_to_DosDate(s_time, scombo);
        }
    }

    msg->replyto     = msgh->hdr.ReplyTo;
    msg->xmreply1st  = msgh->hdr.Reply1st;
    msg->replies[1]  = 0;
    msg->xmreplynext = msgh->hdr.ReplyNext;
    msg->xmtimesread = msgh->hdr.TimesRead;
    msg->xmcost      = msgh->hdr.Cost;
}

#else
extern int sq3_xmsg_sqlite_disabled(void);
#endif /* HAS_SQLITE */
