/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: message write, kill, and reply-link update.
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

static void sq3_bind_opt_blob(sqlite3_stmt * stmt, int col, const byte * data, dword len)
{
    if(data && len > 0)
    {
        sqlite3_bind_blob(stmt, col, data, (int)len, SQLITE_STATIC);
    }
    else
    {
        sqlite3_bind_null(stmt, col);
    }
}

static int sq3_save_subfields(SQLITEBASE * sb, struct _msgh * msgh, int delete_first)
{
    static const char * del_sql = "DELETE FROM message_subfields WHERE msg_num = ?;";
    static const char * ins_sql =
        "INSERT INTO message_subfields (msg_num, seq, lo_id, hi_id, data) "
        "VALUES (?, ?, ?, ?, ?);";
    dword i;

    if(delete_first)
    {
        if(sq3_prepare_stmt(sb->db, &sb->stmt_del_subf, del_sql) != 0)
        {
            return -1;
        }

        sqlite3_bind_int64(sb->stmt_del_subf, 1, (sqlite3_int64)msgh->uid);

        if(sqlite3_step(sb->stmt_del_subf) != SQLITE_DONE)
        {
            sqlite3_reset(sb->stmt_del_subf);
            msgapierr = MERR_BADF;
            return -1;
        }

        sqlite3_reset(sb->stmt_del_subf);
    }

    for(i = 0; i < msgh->subf.count; i++)
    {
        SQ3SUBFIELD * sf = &msgh->subf.items[i];

        if(sq3_prepare_stmt(sb->db, &sb->stmt_ins_subf, ins_sql) != 0)
        {
            return -1;
        }

        sqlite3_bind_int64(sb->stmt_ins_subf, 1, (sqlite3_int64)msgh->uid);
        sqlite3_bind_int64(sb->stmt_ins_subf, 2, (sqlite3_int64)i);
        sqlite3_bind_int64(sb->stmt_ins_subf, 3, (sqlite3_int64)sf->LoID);
        sqlite3_bind_int64(sb->stmt_ins_subf, 4, (sqlite3_int64)sf->HiID);
        sqlite3_bind_blob(sb->stmt_ins_subf, 5,
                          (sf->Buffer && sf->DatLen > 0) ? (const void *)sf->Buffer : (const void *)"",
                          (int)sf->DatLen, SQLITE_STATIC);

        if(sqlite3_step(sb->stmt_ins_subf) != SQLITE_DONE)
        {
            sqlite3_reset(sb->stmt_ins_subf);
            msgapierr = MERR_BADF;
            return -1;
        }

        sqlite3_reset(sb->stmt_ins_subf);
    }

    return 0;
}

static void sq3_bind_msg_cols(sqlite3_stmt * stmt, struct _msgh * msgh, int idx_start)
{
    sqlite3_bind_int64(stmt, idx_start + 0,  (sqlite3_int64)msgh->user_crc);
    sqlite3_bind_int64(stmt, idx_start + 1,  (sqlite3_int64)msgh->hdr.Revision);
    sqlite3_bind_int64(stmt, idx_start + 2,  (sqlite3_int64)msgh->hdr.ReservedWord);
    sqlite3_bind_int64(stmt, idx_start + 3,  (sqlite3_int64)msgh->hdr.TimesRead);
    sqlite3_bind_int64(stmt, idx_start + 4,  (sqlite3_int64)msgh->hdr.MsgIdCRC);
    sqlite3_bind_int64(stmt, idx_start + 5,  (sqlite3_int64)msgh->hdr.ReplyCRC);
    sqlite3_bind_int64(stmt, idx_start + 6,  (sqlite3_int64)msgh->hdr.ReplyTo);
    sqlite3_bind_int64(stmt, idx_start + 7,  (sqlite3_int64)msgh->hdr.Reply1st);
    sqlite3_bind_int64(stmt, idx_start + 8,  (sqlite3_int64)msgh->hdr.ReplyNext);
    sqlite3_bind_int64(stmt, idx_start + 9,  (sqlite3_int64)msgh->hdr.DateWritten);
    sqlite3_bind_int64(stmt, idx_start + 10, (sqlite3_int64)msgh->hdr.DateReceived);
    sqlite3_bind_int64(stmt, idx_start + 11, (sqlite3_int64)msgh->hdr.DateProcessed);
    sqlite3_bind_int64(stmt, idx_start + 12, (sqlite3_int64)msgh->hdr.Attribute);
    sqlite3_bind_int64(stmt, idx_start + 13, (sqlite3_int64)msgh->hdr.Attribute2);
    sqlite3_bind_int64(stmt, idx_start + 14, (sqlite3_int64)msgh->hdr.PasswordCRC);
    sqlite3_bind_int64(stmt, idx_start + 15, (sqlite3_int64)msgh->hdr.Cost);
    sq3_bind_opt_blob(stmt,  idx_start + 16, msgh->sender_name, msgh->sender_len);
    sq3_bind_opt_blob(stmt,  idx_start + 17, msgh->receiver_name, msgh->receiver_len);
    sq3_bind_opt_blob(stmt,  idx_start + 18, msgh->subject, msgh->subject_len);
    sq3_bind_opt_blob(stmt,  idx_start + 19, msgh->orig_addr, msgh->orig_len);
    sq3_bind_opt_blob(stmt,  idx_start + 20, msgh->dest_addr, msgh->dest_len);
}

static int sq3_persist_msg(SQLITEBASE * sb, struct _msgh * msgh, int is_insert, int with_body)
{
    static const char * ins_sql =
        "INSERT INTO messages "
        "(msg_num, is_deleted, user_crc, revision, reserved_word, times_read, "
        " msgid_crc, reply_crc, reply_to, reply_1st, reply_next, date_written, "
        " date_received, date_processed, attribute, attribute2, password_crc, cost, "
        " sender_name, receiver_name, subject, orig_addr, dest_addr, body) "
        "VALUES (?, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    static const char * upd_sql =
        "UPDATE messages SET "
        " user_crc = ?, revision = ?, reserved_word = ?, times_read = ?, "
        " msgid_crc = ?, reply_crc = ?, reply_to = ?, reply_1st = ?, reply_next = ?, "
        " date_written = ?, date_received = ?, date_processed = ?, attribute = ?, "
        " attribute2 = ?, password_crc = ?, cost = ?, sender_name = ?, "
        " receiver_name = ?, subject = ?, orig_addr = ?, dest_addr = ?, body = ? "
        "WHERE msg_num = ? AND is_deleted = 0;";
    static const char * hdr_sql =
        "UPDATE messages SET "
        " user_crc = ?, revision = ?, reserved_word = ?, times_read = ?, "
        " msgid_crc = ?, reply_crc = ?, reply_to = ?, reply_1st = ?, reply_next = ?, "
        " date_written = ?, date_received = ?, date_processed = ?, attribute = ?, "
        " attribute2 = ?, password_crc = ?, cost = ?, sender_name = ?, "
        " receiver_name = ?, subject = ?, orig_addr = ?, dest_addr = ? "
        "WHERE msg_num = ? AND is_deleted = 0;";
    sqlite3_stmt ** slot = is_insert ? &sb->stmt_ins_msg :
                          (with_body ? &sb->stmt_upd_msg : &sb->stmt_upd_hdr);
    const char * sql     = is_insert ? ins_sql : (with_body ? upd_sql : hdr_sql);
    const void * body    = (msgh->body && msgh->body_len > 0) ? (const void *)msgh->body : (const void *)"";
    int rc;

    if(sq3_prepare_stmt(sb->db, slot, sql) != 0)
    {
        return -1;
    }

    if(is_insert)
    {
        sqlite3_bind_int64(*slot, 1, (sqlite3_int64)msgh->uid);
        sq3_bind_msg_cols(*slot, msgh, 2);
        sqlite3_bind_blob(*slot, 23, body, (int)msgh->body_len, SQLITE_STATIC);
    }
    else if(with_body)
    {
        sq3_bind_msg_cols(*slot, msgh, 1);
        sqlite3_bind_blob(*slot, 22, body, (int)msgh->body_len, SQLITE_STATIC);
        sqlite3_bind_int64(*slot, 23, (sqlite3_int64)msgh->uid);
    }
    else
    {
        sq3_bind_msg_cols(*slot, msgh, 1);
        sqlite3_bind_int64(*slot, 22, (sqlite3_int64)msgh->uid);
    }

    rc = sqlite3_step(*slot);
    sqlite3_reset(*slot);

    if(rc != SQLITE_DONE)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    if(!is_insert && sqlite3_changes(sb->db) != 1)
    {
        msgapierr = MERR_NOENT;
        return -1;
    }

    return 0;
}

static int sq3_is_kludge_subf(word lo_id)
{
    switch(lo_id)
    {
        case JAMSFLD_MSGID:
        case JAMSFLD_REPLYID:
        case JAMSFLD_PID:
        case JAMSFLD_TRACE:
        case JAMSFLD_FTSKLUDGE:
        case JAMSFLD_SEENBY2D:
        case JAMSFLD_PATH2D:
        case JAMSFLD_FLAGS:
        case JAMSFLD_TZUTCINFO:
            return 1;
        default:
            return 0;
    }
}

static int sq3_prepare_write_data(struct _msgh * msgh, XMSG * msg, byte * text,
                                  dword textlen, dword clen, byte * ctxt,
                                  int * is_insert, int * with_body)
{
    dword only_len = 0;
    byte * onlytext;

    if(msgh->mode == MOPEN_CREATE)
    {
        if(!msg)
        {
            msgapierr = MERR_BADA;
            return -1;
        }

        sq3_subf_free(&msgh->subf);
        sq3_subf_init(&msgh->subf);

        if(sq3_xmsg_to_msgh(msgh, msg) != 0)
        {
            return -1;
        }

        if(ctxt && sq3_ctrl_to_subf(msgh, clen, ctxt) != 0)
        {
            return -1;
        }

        onlytext = sq3_delim_text(msgh, text, textlen, &only_len);
        if(!onlytext)
        {
            return -1;
        }

        pfree(msgh->body);
        msgh->body       = onlytext;
        msgh->body_len   = only_len;
        msgh->hdr.TxtLen = only_len;
        *with_body       = 1;
        *is_insert       = (msgh->msgnum == 0);
        return 0;
    }

    if(msg)
    {
        JAMHDR old_hdr = msgh->hdr;

        if(sq3_xmsg_to_msgh(msgh, msg) != 0)
        {
            msgh->hdr = old_hdr;
            return -1;
        }

        msgh->hdr.MsgIdCRC     = old_hdr.MsgIdCRC;
        msgh->hdr.ReplyCRC     = old_hdr.ReplyCRC;
        msgh->hdr.MsgNum       = msgh->uid;
        msgh->hdr.TxtLen       = msgh->body_len;
        msgh->hdr.DateReceived = old_hdr.DateReceived;

        if(((SCOMBO *)&(msg->date_arrived))->ldate == 0)
        {
            msgh->hdr.DateProcessed = old_hdr.DateProcessed;
        }

        msgh->hdr.PasswordCRC  = old_hdr.PasswordCRC;
        msgh->hdr.ReservedWord = old_hdr.ReservedWord;
        msgh->hdr.Attribute   |= (old_hdr.Attribute & ~sq3_xmsg_attr_mask(msgh->sq->isecho));
        msgh->hdr.Attribute2   = (old_hdr.Attribute2 & ~0x00000800UL) |
                                 (msgh->hdr.Attribute2 & 0x00000800UL);
    }

    if(text && textlen > 0)
    {
        SQ3SUBFIELDLIST old_subf = msgh->subf;
        dword old_msgid_crc      = msgh->hdr.MsgIdCRC;
        dword old_reply_crc      = msgh->hdr.ReplyCRC;
        dword i;

        sq3_subf_init(&msgh->subf);
        msgh->hdr.MsgIdCRC = 0xFFFFFFFFUL;
        msgh->hdr.ReplyCRC = 0xFFFFFFFFUL;

        if(msgh->ctrl && msgh->clen > 0 &&
           sq3_ctrl_to_subf(msgh, msgh->clen, msgh->ctrl) != 0)
        {
            sq3_subf_free(&msgh->subf);
            msgh->subf         = old_subf;
            msgh->hdr.MsgIdCRC = old_msgid_crc;
            msgh->hdr.ReplyCRC = old_reply_crc;
            return -1;
        }

        onlytext = sq3_delim_text(msgh, text, textlen, &only_len);
        if(!onlytext)
        {
            sq3_subf_free(&msgh->subf);
            msgh->subf         = old_subf;
            msgh->hdr.MsgIdCRC = old_msgid_crc;
            msgh->hdr.ReplyCRC = old_reply_crc;
            return -1;
        }

        for(i = 0; i < old_subf.count; i++)
        {
            SQ3SUBFIELD * sf = &old_subf.items[i];

            if(!sq3_is_kludge_subf(sf->LoID))
            {
                if(sq3_subf_add(&msgh->subf, sf->LoID, sf->HiID, sf->Buffer, sf->DatLen) != 0)
                {
                    pfree(onlytext);
                    sq3_subf_free(&msgh->subf);
                    msgh->subf         = old_subf;
                    msgh->hdr.MsgIdCRC = old_msgid_crc;
                    msgh->hdr.ReplyCRC = old_reply_crc;
                    return -1;
                }
            }
        }

        sq3_subf_free(&old_subf);
        pfree(msgh->body);
        msgh->body       = onlytext;
        msgh->body_len   = only_len;
        msgh->hdr.TxtLen = only_len;
        *with_body       = 1;
    }

    return 0;
}

sword _XPENTRY SqliteWriteMsg(MSGH * msgh,
                              word append,
                              XMSG * msg,
                              byte * text,
                              dword textlen,
                              dword totlen,
                              dword clen,
                              byte * ctxt)
{
    MSGA * mh;
    SQLITEBASE * sb;
    int did_txn   = 0;
    int is_insert = 0;
    int with_body = 0;

    unused(totlen);

    if(InvalidMsgh(msgh) || append != 0)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    if(msgh->mode != MOPEN_CREATE && msgh->mode != MOPEN_WRITE && msgh->mode != MOPEN_RW)
    {
        msgapierr = MERR_EACCES;
        return -1;
    }

    mh = msgh->sq;
    sb = Sqd(mh);

    if(!text || textlen == 0)
    {
        text    = NULL;
        textlen = 0;
    }

    if(!ctxt || clen == 0 || msgh->mode != MOPEN_CREATE)
    {
        ctxt = NULL;
        clen = 0;
    }

    if(sq3_prepare_write_data(msgh, msg, text, textlen, clen, ctxt, &is_insert, &with_body) != 0)
    {
        return -1;
    }

    if(sq3_begin_write_txn(mh, &did_txn) != 0)
    {
        return -1;
    }

    if(is_insert)
    {
        msgh->uid        = (sb->max_msg_num < sb->base_msg_num) ? sb->base_msg_num : (sb->max_msg_num + 1);
        msgh->hdr.MsgNum = msgh->uid;
    }

    if(sq3_persist_msg(sb, msgh, is_insert, with_body) != 0 ||
       (with_body && sq3_save_subfields(sb, msgh, !is_insert) != 0))
    {
        if(did_txn) sq3_rollback(sb);
        return -1;
    }

    if(is_insert)
    {
        if(sq3_append_active_uid(sb, msgh->uid) != 0)
        {
            if(did_txn) sq3_rollback(sb);
            return -1;
        }

        sb->max_msg_num = msgh->uid;
        mh->num_msg     = sb->active_msgs;
        mh->high_msg    = sb->active_msgs;
        msgh->msgnum    = sb->active_msgs;
    }

    if(sq3_end_write_txn(sb, did_txn) != 0)
    {
        return -1;
    }

    if(with_body && sq3_decode_subf(msgh) != 0)
    {
        return -1;
    }

    msgh->bytes_written = msgh->body_len;
    msgapierr           = MERR_NONE;
    return 0;
}

sword _XPENTRY SqliteKillMsg(MSGA * mh, dword msgnum)
{
    static const char * kill_sql =
        "UPDATE messages SET is_deleted = 1, attribute = (attribute | 2147483648), body = X'' "
        "WHERE msg_num = ?;";
    static const char * del_sf_sql =
        "DELETE FROM message_subfields WHERE msg_num = ?;";
    SQLITEBASE * sb;
    dword uid;
    int did_txn;

    if(InvalidMh(mh))
    {
        return -1;
    }

    if(msgnum == 0 || msgnum > mh->num_msg)
    {
        msgapierr = MERR_NOENT;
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

    if(sq3_prepare_stmt(sb->db, &sb->stmt_kill_msg, kill_sql) != 0)
    {
        if(did_txn) sq3_rollback(sb);
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_kill_msg, 1, (sqlite3_int64)uid);

    if(sqlite3_step(sb->stmt_kill_msg) != SQLITE_DONE)
    {
        sqlite3_reset(sb->stmt_kill_msg);
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_reset(sb->stmt_kill_msg);

    if(sq3_prepare_stmt(sb->db, &sb->stmt_del_subf, del_sf_sql) != 0)
    {
        if(did_txn) sq3_rollback(sb);
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_del_subf, 1, (sqlite3_int64)uid);

    if(sqlite3_step(sb->stmt_del_subf) != SQLITE_DONE)
    {
        sqlite3_reset(sb->stmt_del_subf);
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_reset(sb->stmt_del_subf);
    sq3_remove_active_idx(sb, msgnum - 1);
    mh->num_msg  = sb->active_msgs;
    mh->high_msg = sb->active_msgs;

    if(sq3_end_write_txn(sb, did_txn) != 0)
    {
        return -1;
    }

    msgapierr = MERR_NONE;
    return 0;
}

#else
extern int sq3_write_sqlite_disabled(void);
#endif /* HAS_SQLITE */
