/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: JAM-equivalent header, kludge, reply-link, and lastread helpers.
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

int _XPENTRY Sqlite_GetHdr(HAREA mh, dword msgnum, JAMHDR * hdr)
{
    static const char * sql =
        "SELECT revision, reserved_word, times_read, msgid_crc, reply_crc, "
        "       reply_to, reply_1st, reply_next, date_written, date_received, "
        "       date_processed, attribute, attribute2, password_crc, cost, length(body) "
        "FROM messages WHERE msg_num = ? AND is_deleted = 0;";
    SQLITEBASE * sb;
    dword uid;

    if(InvalidMh(mh) || !hdr)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    msgnum = sq3_resolve_msgnum(mh, msgnum);

    if(msgnum == 0)
    {
        return -1;
    }

    sb = Sqd(mh);

    if(!sb->active_uids || msgnum > sb->active_msgs)
    {
        msgapierr = MERR_NOENT;
        return -1;
    }

    uid = sb->active_uids[msgnum - 1];

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_hdr, sql) != 0)
    {
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_get_hdr, 1, (sqlite3_int64)uid);

    if(sqlite3_step(sb->stmt_get_hdr) != SQLITE_ROW)
    {
        sqlite3_reset(sb->stmt_get_hdr);
        msgapierr = MERR_NOENT;
        return -1;
    }

    memset(hdr, 0, sizeof(*hdr));
    strcpy((char *)hdr->Signature, HEADERSIGNATURE);
    hdr->MsgNum        = uid;
    hdr->Revision      = (word)sqlite3_column_int64(sb->stmt_get_hdr, 0);
    hdr->ReservedWord  = (word)sqlite3_column_int64(sb->stmt_get_hdr, 1);
    hdr->TimesRead     = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 2);
    hdr->MsgIdCRC      = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 3);
    hdr->ReplyCRC      = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 4);
    hdr->ReplyTo       = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 5);
    hdr->Reply1st      = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 6);
    hdr->ReplyNext     = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 7);
    hdr->DateWritten   = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 8);
    hdr->DateReceived  = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 9);
    hdr->DateProcessed = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 10);
    hdr->Attribute     = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 11);
    hdr->Attribute2    = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 12);
    hdr->PasswordCRC   = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 13);
    hdr->Cost          = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 14);
    hdr->TxtLen        = (dword)sqlite3_column_int64(sb->stmt_get_hdr, 15);
    sqlite3_reset(sb->stmt_get_hdr);
    msgapierr = MERR_NONE;
    return 0;
}

int _XPENTRY Sqlite_WriteReplyLinks(HAREA mh,
                                    dword msgnum,
                                    dword reply_to,
                                    dword reply_1st,
                                    dword reply_next)
{
    static const char * sql =
        "UPDATE messages SET reply_to = ?, reply_1st = ?, reply_next = ? "
        "WHERE msg_num = ? AND is_deleted = 0;";
    SQLITEBASE * sb;
    dword uid;
    int did_txn;

    if(InvalidMh(mh) || msgnum == 0)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    sb = Sqd(mh);

    if(sq3_begin_write_txn(mh, &did_txn) != 0)
    {
        return -1;
    }

    if(msgnum > mh->num_msg || !sb->active_uids || msgnum > sb->active_msgs)
    {
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_NOENT;
        return -1;
    }

    uid = sb->active_uids[msgnum - 1];

    if(sq3_prepare_stmt(sb->db, &sb->stmt_upd_reply, sql) != 0)
    {
        if(did_txn) sq3_rollback(sb);
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_upd_reply, 1, (sqlite3_int64)reply_to);
    sqlite3_bind_int64(sb->stmt_upd_reply, 2, (sqlite3_int64)reply_1st);
    sqlite3_bind_int64(sb->stmt_upd_reply, 3, (sqlite3_int64)reply_next);
    sqlite3_bind_int64(sb->stmt_upd_reply, 4, (sqlite3_int64)uid);

    if(sqlite3_step(sb->stmt_upd_reply) != SQLITE_DONE)
    {
        sqlite3_reset(sb->stmt_upd_reply);
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_reset(sb->stmt_upd_reply);

    if(sqlite3_changes(sb->db) != 1)
    {
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_NOENT;
        return -1;
    }

    if(did_txn)
    {
        if(sq3_bump_mod_counter(sb) != 0 || sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        sb->mod_counter++;
        sb->cached_mod_counter = sb->mod_counter;
    }
    else
    {
        sb->dirty = 1;
    }

    msgapierr = MERR_NONE;
    return 0;
}

char * _XPENTRY Sqlite_GetKludge(HAREA mh, dword msgnum, word what)
{
    static const char * sql =
        "SELECT data FROM message_subfields "
        "WHERE msg_num = ? AND lo_id = ? ORDER BY seq ASC LIMIT 1;";
    SQLITEBASE * sb;
    dword uid;
    const void * ptr;
    int len;
    char * res;

    if(InvalidMh(mh))
    {
        return NULL;
    }

    msgnum = sq3_resolve_msgnum(mh, msgnum);

    if(msgnum == 0)
    {
        return NULL;
    }

    sb = Sqd(mh);

    if(!sb->active_uids || msgnum > sb->active_msgs)
    {
        msgapierr = MERR_NOENT;
        return NULL;
    }

    uid = sb->active_uids[msgnum - 1];

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_kludge, sql) != 0)
    {
        return NULL;
    }

    sqlite3_bind_int64(sb->stmt_get_kludge, 1, (sqlite3_int64)uid);
    sqlite3_bind_int64(sb->stmt_get_kludge, 2, (sqlite3_int64)what);

    if(sqlite3_step(sb->stmt_get_kludge) != SQLITE_ROW)
    {
        sqlite3_reset(sb->stmt_get_kludge);
        return NULL;
    }

    len = sqlite3_column_bytes(sb->stmt_get_kludge, 0);
    ptr = sqlite3_column_blob(sb->stmt_get_kludge, 0);
    res = (char *)palloc((size_t)len + 1);

    if(!res)
    {
        sqlite3_reset(sb->stmt_get_kludge);
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    if(len > 0 && ptr)
    {
        memcpy(res, ptr, (size_t)len);
    }

    res[len] = '\0';
    sqlite3_reset(sb->stmt_get_kludge);
    msgapierr = MERR_NONE;
    return res;
}

int _XPENTRY Sqlite_ReadLastread(HAREA mh, dword user_crc, JAMLREAD * lread)
{
    static const char * sql =
        "SELECT user_crc, user_id, last_read_msg, high_read_msg "
        "FROM lastreads WHERE user_crc = ?;";
    SQLITEBASE * sb;
    int rc;

    if(InvalidMh(mh) || !lread)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    sb = Sqd(mh);

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_lread, sql) != 0)
    {
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_get_lread, 1, (sqlite3_int64)user_crc);
    rc = sqlite3_step(sb->stmt_get_lread);

    if(rc == SQLITE_ROW)
    {
        lread->UserCRC     = (dword)sqlite3_column_int64(sb->stmt_get_lread, 0);
        lread->UserID      = (dword)sqlite3_column_int64(sb->stmt_get_lread, 1);
        lread->LastReadMsg = (dword)sqlite3_column_int64(sb->stmt_get_lread, 2);
        lread->HighReadMsg = (dword)sqlite3_column_int64(sb->stmt_get_lread, 3);
        sqlite3_reset(sb->stmt_get_lread);
        return 1;
    }

    sqlite3_reset(sb->stmt_get_lread);
    return (rc == SQLITE_DONE) ? 0 : -1;
}

int _XPENTRY Sqlite_WriteLastread(HAREA mh, const JAMLREAD * lread)
{
    static const char * sql =
        "INSERT INTO lastreads (user_crc, user_id, last_read_msg, high_read_msg) "
        "VALUES (?, ?, ?, ?) "
        "ON CONFLICT(user_crc) DO UPDATE SET "
        "  user_id = excluded.user_id, "
        "  last_read_msg = excluded.last_read_msg, "
        "  high_read_msg = excluded.high_read_msg;";
    SQLITEBASE * sb;
    int did_txn;
    int rc;

    if(InvalidMh(mh) || !lread)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    sb = Sqd(mh);

    if(sq3_begin_write_txn(mh, &did_txn) != 0)
    {
        return -1;
    }

    if(sq3_prepare_stmt(sb->db, &sb->stmt_put_lread, sql) != 0)
    {
        if(did_txn) sq3_rollback(sb);
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_put_lread, 1, (sqlite3_int64)lread->UserCRC);
    sqlite3_bind_int64(sb->stmt_put_lread, 2, (sqlite3_int64)lread->UserID);
    sqlite3_bind_int64(sb->stmt_put_lread, 3, (sqlite3_int64)lread->LastReadMsg);
    sqlite3_bind_int64(sb->stmt_put_lread, 4, (sqlite3_int64)lread->HighReadMsg);
    rc = sqlite3_step(sb->stmt_put_lread);
    sqlite3_reset(sb->stmt_put_lread);

    if(rc != SQLITE_DONE)
    {
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_BADF;
        return -1;
    }

    if(did_txn && sq3_commit(sb) != 0)
    {
        sq3_rollback(sb);
        return -1;
    }

    return 0;
}

int _XPENTRY Sqlite_EnumLastreads(HAREA mh, sq3_lread_cb cb, void * ctx)
{
    static const char * sql =
        "SELECT user_crc, user_id, last_read_msg, high_read_msg "
        "FROM lastreads ORDER BY user_crc ASC;";
    SQLITEBASE * sb;
    sqlite3_stmt * st = NULL;
    int rc;

    if(InvalidMh(mh) || !cb || (mh->type & MSGTYPE_STORAGES) != MSGTYPE_SQLITE)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    sb = Sqd(mh);

    if(sqlite3_prepare_v2(sb->db, sql, -1, &st, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    msgapierr = MERR_NONE;

    while((rc = sqlite3_step(st)) == SQLITE_ROW)
    {
        JAMLREAD lr;
        int cb_rc;

        lr.UserCRC     = (dword)sqlite3_column_int64(st, 0);
        lr.UserID      = (dword)sqlite3_column_int64(st, 1);
        lr.LastReadMsg = (dword)sqlite3_column_int64(st, 2);
        lr.HighReadMsg = (dword)sqlite3_column_int64(st, 3);

        cb_rc = cb(&lr, ctx);
        if(cb_rc != 0)
        {
            sqlite3_finalize(st);
            return cb_rc;
        }
    }

    sqlite3_finalize(st);

    if(rc != SQLITE_DONE)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    msgapierr = MERR_NONE;
    return 0;
}

#else
extern int sq3_link_sqlite_disabled(void);
#endif /* HAS_SQLITE */
