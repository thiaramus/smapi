/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: message open, close, read, and read-only link helpers.
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

static int sq3_col_dup_blob(sqlite3_stmt * stmt, int col, byte ** dst, dword * dst_len)
{
    const void * ptr;
    int n;

    pfree(*dst);
    *dst_len = 0;

    if(sqlite3_column_type(stmt, col) == SQLITE_NULL)
    {
        return 0;
    }

    n    = sqlite3_column_bytes(stmt, col);
    ptr  = sqlite3_column_blob(stmt, col);
    *dst = (byte *)palloc((size_t)n + 1);

    if(!*dst)
    {
        msgapierr = MERR_NOMEM;
        return -1;
    }

    if(n > 0 && ptr)
    {
        memcpy(*dst, ptr, (size_t)n);
    }

    (*dst)[n] = '\0';
    *dst_len  = (dword)n;
    return 0;
}

static void sq3_free_msgh_fields(struct _msgh * msgh)
{
    sq3_subf_free(&msgh->subf);
    pfree(msgh->sender_name);
    pfree(msgh->receiver_name);
    pfree(msgh->subject);
    pfree(msgh->orig_addr);
    pfree(msgh->dest_addr);
    pfree(msgh->body);
    pfree(msgh->ctrl);
    pfree(msgh->lctrl);
}

static int sq3_load_message(SQLITEBASE * sb, struct _msgh * msgh)
{
    static const char * msg_sql =
        "SELECT user_crc, revision, reserved_word, times_read, msgid_crc, "
        "       reply_crc, reply_to, reply_1st, reply_next, date_written, "
        "       date_received, date_processed, attribute, attribute2, "
        "       password_crc, cost, sender_name, receiver_name, subject, "
        "       orig_addr, dest_addr, body "
        "FROM messages WHERE msg_num = ? AND is_deleted = 0;";
    static const char * sf_sql =
        "SELECT lo_id, hi_id, data FROM message_subfields "
        "WHERE msg_num = ? ORDER BY seq ASC;";
    int rc;

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_msg, msg_sql) != 0)
    {
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_get_msg, 1, (sqlite3_int64)msgh->uid);

    if(sqlite3_step(sb->stmt_get_msg) != SQLITE_ROW)
    {
        sqlite3_reset(sb->stmt_get_msg);
        msgapierr = MERR_NOENT;
        return -1;
    }

    strcpy((char *)msgh->hdr.Signature, HEADERSIGNATURE);
    msgh->hdr.MsgNum        = msgh->uid;
    msgh->user_crc          = (dword)sqlite3_column_int64(sb->stmt_get_msg, 0);
    msgh->hdr.Revision      = (word)sqlite3_column_int64(sb->stmt_get_msg, 1);
    msgh->hdr.ReservedWord  = (word)sqlite3_column_int64(sb->stmt_get_msg, 2);
    msgh->hdr.TimesRead     = (dword)sqlite3_column_int64(sb->stmt_get_msg, 3);
    msgh->hdr.MsgIdCRC      = (dword)sqlite3_column_int64(sb->stmt_get_msg, 4);
    msgh->hdr.ReplyCRC      = (dword)sqlite3_column_int64(sb->stmt_get_msg, 5);
    msgh->hdr.ReplyTo       = (dword)sqlite3_column_int64(sb->stmt_get_msg, 6);
    msgh->hdr.Reply1st      = (dword)sqlite3_column_int64(sb->stmt_get_msg, 7);
    msgh->hdr.ReplyNext     = (dword)sqlite3_column_int64(sb->stmt_get_msg, 8);
    msgh->hdr.DateWritten   = (dword)sqlite3_column_int64(sb->stmt_get_msg, 9);
    msgh->hdr.DateReceived  = (dword)sqlite3_column_int64(sb->stmt_get_msg, 10);
    msgh->hdr.DateProcessed = (dword)sqlite3_column_int64(sb->stmt_get_msg, 11);
    msgh->hdr.Attribute     = (dword)sqlite3_column_int64(sb->stmt_get_msg, 12);
    msgh->hdr.Attribute2    = (dword)sqlite3_column_int64(sb->stmt_get_msg, 13);
    msgh->hdr.PasswordCRC   = (dword)sqlite3_column_int64(sb->stmt_get_msg, 14);
    msgh->hdr.Cost          = (dword)sqlite3_column_int64(sb->stmt_get_msg, 15);

    if(sq3_col_dup_blob(sb->stmt_get_msg, 16, &msgh->sender_name, &msgh->sender_len) != 0 ||
       sq3_col_dup_blob(sb->stmt_get_msg, 17, &msgh->receiver_name, &msgh->receiver_len) != 0 ||
       sq3_col_dup_blob(sb->stmt_get_msg, 18, &msgh->subject, &msgh->subject_len) != 0 ||
       sq3_col_dup_blob(sb->stmt_get_msg, 19, &msgh->orig_addr, &msgh->orig_len) != 0 ||
       sq3_col_dup_blob(sb->stmt_get_msg, 20, &msgh->dest_addr, &msgh->dest_len) != 0 ||
       sq3_col_dup_blob(sb->stmt_get_msg, 21, &msgh->body, &msgh->body_len) != 0)
    {
        sqlite3_reset(sb->stmt_get_msg);
        return -1;
    }

    msgh->hdr.TxtLen = msgh->body_len;
    sqlite3_reset(sb->stmt_get_msg);

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_subf, sf_sql) != 0)
    {
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_get_subf, 1, (sqlite3_int64)msgh->uid);

    while((rc = sqlite3_step(sb->stmt_get_subf)) == SQLITE_ROW)
    {
        word lo_id        = (word)sqlite3_column_int64(sb->stmt_get_subf, 0);
        word hi_id        = (word)sqlite3_column_int64(sb->stmt_get_subf, 1);
        const byte * data = (const byte *)sqlite3_column_blob(sb->stmt_get_subf, 2);
        dword dlen        = (dword)sqlite3_column_bytes(sb->stmt_get_subf, 2);

        if(sq3_subf_add(&msgh->subf, lo_id, hi_id, data, dlen) != 0)
        {
            sqlite3_reset(sb->stmt_get_subf);
            return -1;
        }
    }

    sqlite3_reset(sb->stmt_get_subf);

    if(rc != SQLITE_DONE)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    return sq3_decode_subf(msgh);
}

dword sq3_resolve_msgnum(MSGA * mh, dword msgnum)
{
    if(msgnum == MSGNUM_CUR)
    {
        msgnum = mh->cur_msg;
    }
    else if(msgnum == MSGNUM_NEXT)
    {
        if(mh->cur_msg >= mh->num_msg)
        {
            msgapierr = MERR_NOENT;
            return 0;
        }

        msgnum      = mh->cur_msg + 1;
        mh->cur_msg = msgnum;
    }
    else if(msgnum == MSGNUM_PREV)
    {
        if(mh->cur_msg <= 1)
        {
            msgapierr = MERR_NOENT;
            return 0;
        }

        msgnum      = mh->cur_msg - 1;
        mh->cur_msg = msgnum;
    }

    if(msgnum == 0 || msgnum > mh->num_msg)
    {
        msgapierr = MERR_NOENT;
        return 0;
    }

    return msgnum;
}

MSGH * _XPENTRY SqliteOpenMsg(MSGA * mh, word mode, dword msgnum)
{
    SQLITEBASE * sb;
    struct _msgh * msgh;

    if(InvalidMh(mh))
    {
        return NULL;
    }

    sb = Sqd(mh);

    if(mode == MOPEN_CREATE && msgnum == 0)
    {
        msgh = (struct _msgh *)palloc(sizeof(struct _msgh));
        if(!msgh)
        {
            msgapierr = MERR_NOMEM;
            return NULL;
        }

        memset(msgh, 0, sizeof(struct _msgh));
        msgh->sq   = mh;
        msgh->id   = MSGH_ID;
        msgh->mode = mode;
        sq3_subf_init(&msgh->subf);
        sb->msgs_open++;
        msgapierr = MERR_NONE;
        return (MSGH *)msgh;
    }

    msgnum = sq3_resolve_msgnum(mh, msgnum);

    if(msgnum == 0 || !sb->active_uids || msgnum > sb->active_msgs)
    {
        msgapierr = MERR_NOENT;
        return NULL;
    }

    msgh = (struct _msgh *)palloc(sizeof(struct _msgh));
    if(!msgh)
    {
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    memset(msgh, 0, sizeof(struct _msgh));
    msgh->sq     = mh;
    msgh->id     = MSGH_ID;
    msgh->mode   = mode;
    msgh->msgnum = msgnum;
    msgh->uid    = sb->active_uids[msgnum - 1];
    sq3_subf_init(&msgh->subf);

    if(sq3_load_message(sb, msgh) != 0)
    {
        sq3_free_msgh_fields(msgh);
        pfree(msgh);
        return NULL;
    }

    sb->msgs_open++;
    msgapierr = MERR_NONE;
    return (MSGH *)msgh;
}

sword _XPENTRY SqliteCloseMsg(MSGH * msgh)
{
    if(InvalidMsgh(msgh))
    {
        return -1;
    }

    MsghSq(msgh)->msgs_open--;
    msgh->id = 0L;
    sq3_free_msgh_fields(msgh);
    pfree(msgh);
    msgapierr = MERR_NONE;
    return 0;
}

dword _XPENTRY SqliteReadMsg(MSGH * msgh,
                             XMSG * msg,
                             dword offset,
                             dword bytes,
                             byte * text,
                             dword clen,
                             byte * ctxt)
{
    dword total;
    dword to_read;
    dword copied = 0;

    if(InvalidMsgh(msgh))
    {
        return (dword)-1L;
    }

    if(msgh->hdr.Attribute & JMSG_DELETED)
    {
        msgapierr = MERR_NOENT;
        return (dword)-1L;
    }

    if(msg)
    {
        sq3_msgh_to_xmsg(msgh, msg);
    }

    if(bytes > 0 && text)
    {
        total = msgh->body_len + msgh->lclen;

        if(offset > total)
        {
            offset = total;
        }

        to_read       = min(bytes, total - offset);
        msgh->cur_pos = offset;

        if(to_read > 0 && offset < msgh->body_len)
        {
            dword n = min(to_read, msgh->body_len - offset);
            memcpy(text, msgh->body + offset, n);
            copied += n;
            offset += n;
        }

        if(copied < to_read && offset >= msgh->body_len)
        {
            dword loff = offset - msgh->body_len;
            dword n    = to_read - copied;

            if(msgh->lctrl && loff + n <= msgh->lclen)
            {
                memcpy(text + copied, msgh->lctrl + loff, n);
                copied += n;
            }
        }

        text[copied]   = '\0';
        msgh->cur_pos += copied;
    }

    if(clen > 0 && ctxt)
    {
        dword n = min(clen, msgh->clen);

        if(n > 0 && msgh->ctrl)
        {
            memcpy(ctxt, msgh->ctrl, n);
        }

        ctxt[n] = '\0';
    }

    msgapierr = MERR_NONE;
    return copied;
}

sword _XPENTRY SqliteSetCurPos(MSGH * msgh, dword pos)
{
    if(InvalidMsgh(msgh))
    {
        return -1;
    }

    msgh->cur_pos = pos;
    return 0;
}

dword _XPENTRY SqliteGetCurPos(MSGH * msgh)
{
    return InvalidMsgh(msgh) ? (dword)-1L : msgh->cur_pos;
}

dword _XPENTRY SqliteGetTextLen(MSGH * msgh)
{
    return InvalidMsgh(msgh) ? 0L : (msgh->body_len + msgh->lclen);
}

dword _XPENTRY SqliteGetCtrlLen(MSGH * msgh)
{
    return InvalidMsgh(msgh) ? 0L : msgh->clen;
}

#else
extern int sq3_read_sqlite_disabled(void);
#endif /* HAS_SQLITE */
