/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: kludge/subfield encoding and decoding (1:1 JAM parity).
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#ifdef HAS_STRINGS_H
#include <strings.h>
#endif

#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

typedef struct
{
    const char * prefix;
    dword        plen;
    word         lo_id;
    int          is_lctrl;
} sq3_kludge_map_t;

static const sq3_kludge_map_t sq3_kludge_table[] = {
    { "MSGID: ",   7, JAMSFLD_MSGID,     0 },
    { "REPLY: ",   7, JAMSFLD_REPLYID,   0 },
    { "PID: ",     5, JAMSFLD_PID,       0 },
    { "FLAGS ",    6, JAMSFLD_FLAGS,     0 },
    { "TZUTC: ",   7, JAMSFLD_TZUTCINFO, 0 },
    { "PATH: ",    6, JAMSFLD_PATH2D,    1 },
    { "SEEN-BY: ", 9, JAMSFLD_SEENBY2D,  1 },
    { "Via ",      4, JAMSFLD_TRACE,     1 }
};

static int sq3_str_to_subf(struct _msgh * msgh, const byte * str, dword lstr)
{
    const byte * kludge = str;
    word lo_id          = JAMSFLD_FTSKLUDGE;
    dword klen;
    size_t i;

    while(lstr > 0 && str[lstr - 1] == '\r')
    {
        lstr--;
    }

    if(lstr == 0)
    {
        return 0;
    }

    if((lstr > 5 && memcmp(str, "FMPT ", 5) == 0) ||
       (lstr > 4 && memcmp(str, "INTL ", 4) == 0) ||
       (lstr > 5 && memcmp(str, "TOPT ", 5) == 0))
    {
        return 0;
    }

    for(i = 0; i < sizeof(sq3_kludge_table) / sizeof(sq3_kludge_table[0]); i++)
    {
        if(lstr > sq3_kludge_table[i].plen &&
           memcmp(str, sq3_kludge_table[i].prefix, sq3_kludge_table[i].plen) == 0)
        {
            kludge = str + sq3_kludge_table[i].plen;
            lo_id  = sq3_kludge_table[i].lo_id;
            break;
        }
    }

    klen = lstr - (dword)(kludge - str);

    if(sq3_subf_add(&msgh->subf, lo_id, 0, kludge, klen) != 0)
    {
        return -1;
    }

    if(lo_id == JAMSFLD_MSGID)
    {
        msgh->hdr.MsgIdCRC = Jam_Crc32((unsigned char *)kludge, klen);
    }
    else if(lo_id == JAMSFLD_REPLYID)
    {
        msgh->hdr.ReplyCRC = Jam_Crc32((unsigned char *)kludge, klen);
    }

    return 0;
}

int sq3_ctrl_to_subf(struct _msgh * msgh, dword clen, const byte * ctxt)
{
    dword i;
    const byte * seg;

    if(!ctxt || clen == 0)
    {
        return 0;
    }

    seg = ctxt;

    for(i = 0; i <= clen; i++)
    {
        if(i == clen || ctxt[i] == '\0' || ctxt[i] == '\001')
        {
            if(seg < ctxt + i && *seg != '\0' && *seg != '\001')
            {
                if(sq3_str_to_subf(msgh, seg, (dword)((ctxt + i) - seg)) != 0)
                {
                    return -1;
                }
            }

            if(i == clen || ctxt[i] == '\0')
            {
                break;
            }

            seg = ctxt + i + 1;
        }
    }

    return 0;
}

byte * sq3_delim_text(struct _msgh * msgh, const byte * text, dword textlen, dword * out_len)
{
    byte * onlytext;
    dword pos  = 0;
    dword wpos = 0;

    *out_len = 0;

    while(text && textlen > 0 && text[textlen - 1] == '\0')
    {
        textlen--;
    }

    if(!text || textlen == 0)
    {
        onlytext = (byte *)palloc(1);

        if(onlytext)
        {
            onlytext[0] = '\0';
        }

        return onlytext;
    }

    onlytext = (byte *)palloc((size_t)textlen + 2);

    if(!onlytext)
    {
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    while(pos < textlen)
    {
        const byte * line = text + pos;
        const byte * cr   = (const byte *)memchr(line, '\r', (size_t)(textlen - pos));
        dword linelen     = cr ? (dword)(cr - line) : (textlen - pos);

        if(linelen == 0 && !cr)
        {
            break;
        }

        if((linelen > 9 && memcmp(line, "SEEN-BY: ", 9) == 0) ||
           (linelen > 0 && *line == '\001'))
        {
            const byte * kptr = (*line == '\001') ? (line + 1) : line;
            dword klen        = (*line == '\001') ? (linelen - 1) : linelen;

            if(klen > 0 && sq3_str_to_subf(msgh, kptr, klen) != 0)
            {
                pfree(onlytext);
                return NULL;
            }
        }
        else
        {
            if(linelen > 0)
            {
                memcpy(onlytext + wpos, line, linelen);
                wpos += linelen;
            }

            onlytext[wpos++] = '\r';
        }

        pos += linelen + (cr ? 1 : 0);
    }

    onlytext[wpos] = '\0';
    *out_len       = wpos;
    return onlytext;
}

static int sq3_buf_append(byte ** buf, dword * len, dword * cap, const char * prefix,
                          const byte * data, dword dlen, const char * suffix)
{
    dword plen = prefix ? (dword)strlen(prefix) : 0;
    dword slen = suffix ? (dword)strlen(suffix) : 0;
    dword need = *len + plen + dlen + slen + 1;
    byte * grown;

    if(need > *cap)
    {
        dword new_cap = (*cap == 0) ? 256 : *cap;

        while(new_cap < need)
        {
            new_cap *= 2;
        }

        grown = (byte *)realloc(*buf, new_cap);

        if(!grown)
        {
            msgapierr = MERR_NOMEM;
            return -1;
        }

        *buf = grown;
        *cap = new_cap;
    }

    if(plen)
    {
        memcpy(*buf + *len, prefix, plen);
        *len += plen;
    }

    if(dlen && data)
    {
        memcpy(*buf + *len, data, dlen);
        *len += dlen;
    }

    if(slen)
    {
        memcpy(*buf + *len, suffix, slen);
        *len += slen;
    }

    (*buf)[*len] = '\0';
    return 0;
}

static char * sq3_split_2d_pt(char * buf, const byte * src, dword slen, dword cap)
{
    dword n    = min(slen, cap - 1);
    char * ptr;

    memcpy(buf, src, n);
    buf[n] = '\0';
    ptr    = strchr(buf, '@');

    if(ptr)
    {
        *ptr = '\0';
    }

    ptr = strchr(buf, '.');

    if(ptr)
    {
        *ptr++ = '\0';

        if(atoi(ptr) != 0)
        {
            return ptr;
        }
    }

    return NULL;
}

static int sq3_append_net_kludges(struct _msgh * msgh, byte ** ctrl, dword * clen, dword * ccap)
{
    char orig[101];
    char dest[101];
    char * fmpt = NULL;
    char * topt = NULL;

    if(msgh->sq->isecho || (!msgh->orig_len && !msgh->dest_len))
    {
        return 0;
    }

    orig[0] = dest[0] = '\0';

    if(msgh->orig_addr && msgh->orig_len > 0)
    {
        fmpt = sq3_split_2d_pt(orig, msgh->orig_addr, msgh->orig_len, (dword)sizeof(orig));
    }

    if(msgh->dest_addr && msgh->dest_len > 0)
    {
        topt = sq3_split_2d_pt(dest, msgh->dest_addr, msgh->dest_len, (dword)sizeof(dest));
    }

    if(orig[0] && dest[0])
    {
        if(sq3_buf_append(ctrl, clen, ccap, "\001INTL ", (const byte *)dest, (dword)strlen(dest), " ") != 0 ||
           sq3_buf_append(ctrl, clen, ccap, NULL, (const byte *)orig, (dword)strlen(orig), NULL) != 0)
        {
            return -1;
        }
    }

    if(fmpt && sq3_buf_append(ctrl, clen, ccap, "\001FMPT ", (const byte *)fmpt, (dword)strlen(fmpt), NULL) != 0)
    {
        return -1;
    }

    if(topt && sq3_buf_append(ctrl, clen, ccap, "\001TOPT ", (const byte *)topt, (dword)strlen(topt), NULL) != 0)
    {
        return -1;
    }

    return 0;
}

int sq3_decode_subf(struct _msgh * msgh)
{
    dword clen  = 0;
    dword ccap  = 0;
    dword lclen = 0;
    dword lccap = 0;
    dword i;
    size_t k;
    byte * ctrl  = NULL;
    byte * lctrl = NULL;

    pfree(msgh->ctrl);
    pfree(msgh->lctrl);
    msgh->clen  = 0;
    msgh->lclen = 0;

    if(sq3_buf_append(&ctrl, &clen, &ccap, NULL, NULL, 0, NULL) != 0 ||
       sq3_buf_append(&lctrl, &lclen, &lccap, NULL, NULL, 0, NULL) != 0 ||
       sq3_append_net_kludges(msgh, &ctrl, &clen, &ccap) != 0)
    {
        pfree(ctrl);
        pfree(lctrl);
        return -1;
    }

    for(i = 0; i < msgh->subf.count; i++)
    {
        SQ3SUBFIELD * sf = &msgh->subf.items[i];
        int rc           = 0;
        int matched      = 0;

        for(k = 0; k < sizeof(sq3_kludge_table) / sizeof(sq3_kludge_table[0]); k++)
        {
            if(sf->LoID == sq3_kludge_table[k].lo_id)
            {
                char pfx[16];

                if(sf->LoID == JAMSFLD_SEENBY2D)
                {
                    snprintf(pfx, sizeof(pfx), "%s", sq3_kludge_table[k].prefix);
                }
                else
                {
                    snprintf(pfx, sizeof(pfx), "\001%s", sq3_kludge_table[k].prefix);
                }

                if(sq3_kludge_table[k].is_lctrl)
                {
                    rc = sq3_buf_append(&lctrl, &lclen, &lccap, pfx, sf->Buffer, sf->DatLen, "\r");
                }
                else
                {
                    rc = sq3_buf_append(&ctrl, &clen, &ccap, pfx, sf->Buffer, sf->DatLen, NULL);
                }

                matched = 1;
                break;
            }
        }

        if(!matched && sf->LoID == JAMSFLD_FTSKLUDGE)
        {
            if((sf->DatLen >= 3 && strncasecmp((char *)sf->Buffer, "Via", 3) == 0) ||
               (sf->DatLen >= 4 && strncasecmp((char *)sf->Buffer, "Recd", 4) == 0))
            {
                rc = sq3_buf_append(&lctrl, &lclen, &lccap, "\001", sf->Buffer, sf->DatLen, "\r");
            }
            else
            {
                rc = sq3_buf_append(&ctrl, &clen, &ccap, "\001", sf->Buffer, sf->DatLen, NULL);
            }
        }

        if(rc != 0)
        {
            pfree(ctrl);
            pfree(lctrl);
            return -1;
        }
    }

    msgh->ctrl  = ctrl;
    msgh->clen  = clen;
    msgh->lctrl = lctrl;
    msgh->lclen = lclen;
    return 0;
}

#else
extern int sq3_subf_sqlite_disabled(void);
#endif /* HAS_SQLITE */
