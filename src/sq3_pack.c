/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: purge compaction, lastread/reply-link snapping, WAL checkpoint.
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

static dword sq3_next_surviving(sqlite3_stmt * lookup, dword start_uid)
{
    dword cur = start_uid;
    int hops  = 0;

    if(cur == 0 || !lookup)
    {
        return 0;
    }

    while(cur != 0 && hops < 4096)
    {
        int is_del;
        dword nxt;

        sqlite3_reset(lookup);
        sqlite3_bind_int64(lookup, 1, (sqlite3_int64)cur);

        if(sqlite3_step(lookup) != SQLITE_ROW)
        {
            cur = 0;
            break;
        }

        nxt    = (dword)sqlite3_column_int64(lookup, 0);
        is_del = sqlite3_column_int(lookup, 1);

        if(is_del == 0)
        {
            break;
        }

        cur = nxt;
        hops++;
    }

    sqlite3_reset(lookup);
    return (hops >= 4096) ? 0 : cur;
}

static int sq3_fix_reply_chains(sqlite3 * db)
{
    static const char * lookup_sql =
        "SELECT reply_next, is_deleted FROM messages WHERE msg_num = ?;";
    static const char * sel_sql =
        "SELECT msg_num, reply_1st, reply_next FROM messages "
        "WHERE is_deleted = 0 AND (reply_1st != 0 OR reply_next != 0);";
    static const char * upd_sql =
        "UPDATE messages SET reply_1st = ?, reply_next = ? WHERE msg_num = ?;";
    sqlite3_stmt * lookup = NULL;
    sqlite3_stmt * sel    = NULL;
    sqlite3_stmt * upd    = NULL;
    int rc;

    if(sq3_exec_sql(db,
                    "UPDATE messages SET reply_to = 0, reply_next = 0 "
                    "WHERE is_deleted = 0 AND reply_to != 0 "
                    "  AND NOT EXISTS (SELECT 1 FROM messages p "
                    "                  WHERE p.msg_num = messages.reply_to "
                    "                    AND p.is_deleted = 0);") != 0)
    {
        return -1;
    }

    if(sq3_exec_sql(db,
                    "UPDATE messages SET reply_next = 0 "
                    "WHERE is_deleted = 0 AND reply_to = 0 AND reply_next != 0;") != 0)
    {
        return -1;
    }

    if(sqlite3_prepare_v2(db, lookup_sql, -1, &lookup, NULL) != SQLITE_OK ||
       sqlite3_prepare_v2(db, sel_sql, -1, &sel, NULL) != SQLITE_OK ||
       sqlite3_prepare_v2(db, upd_sql, -1, &upd, NULL) != SQLITE_OK)
    {
        if(lookup) sqlite3_finalize(lookup);
        if(sel) sqlite3_finalize(sel);
        if(upd) sqlite3_finalize(upd);
        return -1;
    }

    while((rc = sqlite3_step(sel)) == SQLITE_ROW)
    {
        dword uid  = (dword)sqlite3_column_int64(sel, 0);
        dword r1   = (dword)sqlite3_column_int64(sel, 1);
        dword rn   = (dword)sqlite3_column_int64(sel, 2);
        dword nr1  = r1 ? sq3_next_surviving(lookup, r1) : 0;
        dword nrn  = rn ? sq3_next_surviving(lookup, rn) : 0;

        if(nr1 != r1 || nrn != rn)
        {
            sqlite3_reset(upd);
            sqlite3_bind_int64(upd, 1, (sqlite3_int64)nr1);
            sqlite3_bind_int64(upd, 2, (sqlite3_int64)nrn);
            sqlite3_bind_int64(upd, 3, (sqlite3_int64)uid);

            if(sqlite3_step(upd) != SQLITE_DONE)
            {
                sqlite3_finalize(lookup);
                sqlite3_finalize(sel);
                sqlite3_finalize(upd);
                return -1;
            }
        }
    }

    sqlite3_finalize(lookup);
    sqlite3_finalize(sel);
    sqlite3_finalize(upd);
    return (rc == SQLITE_DONE) ? 0 : -1;
}

static sqlite3_int64 sq3_query_pragma_i64(sqlite3 * db, const char * pragma_sql)
{
    sqlite3_stmt * stmt = NULL;
    sqlite3_int64 val   = 0;

    if(sqlite3_prepare_v2(db, pragma_sql, -1, &stmt, NULL) == SQLITE_OK)
    {
        if(sqlite3_step(stmt) == SQLITE_ROW)
        {
            val = sqlite3_column_int64(stmt, 0);
        }

        sqlite3_finalize(stmt);
    }

    return val;
}

int _XPENTRY Sqlite_CompactArea(HAREA mh)
{
    static const char * meta_sql =
        "UPDATE area_meta "
        "SET active_msgs = (SELECT COUNT(*) FROM messages WHERE is_deleted = 0), "
        "    base_msg_num = COALESCE((SELECT MIN(msg_num) FROM messages WHERE is_deleted = 0), base_msg_num), "
        "    highwater_mark = COALESCE((SELECT MAX(msg_num) FROM messages "
        "                               WHERE is_deleted = 0 AND msg_num <= highwater_mark), 0), "
        "    mod_counter = mod_counter + 1 "
        "WHERE id = 1;";
    static const char * lread_sql =
        "UPDATE lastreads "
        "SET last_read_msg = COALESCE((SELECT MAX(msg_num) FROM messages "
        "                              WHERE msg_num <= last_read_msg), 0), "
        "    high_read_msg = COALESCE((SELECT MAX(msg_num) FROM messages "
        "                              WHERE msg_num <= high_read_msg), 0);";
    SQLITEBASE * sb;
    sqlite3_int64 page_count;
    sqlite3_int64 freelist_count;
    sqlite3_int64 page_size;
    sqlite3_int64 wasted_bytes;
    int was_locked;

    if(InvalidMh(mh))
    {
        return -1;
    }

    sb = Sqd(mh);

    if(sb->msgs_open > 0)
    {
        msgapierr = MERR_EOPEN;
        return -1;
    }

    was_locked = mh->locked ? 1 : 0;

    if(was_locked && SqliteUnlock(mh) != 0)
    {
        return -1;
    }

    if(sq3_begin_immediate(sb) != 0)
    {
        if(was_locked)
        {
            word saved_err = msgapierr;
            SqliteLock(mh);
            msgapierr = saved_err;
        }
        return -1;
    }

    if(sq3_fix_reply_chains(sb->db) != 0 ||
       sq3_exec_sql(sb->db, "DELETE FROM messages WHERE is_deleted = 1;") != 0 ||
       sq3_exec_sql(sb->db, lread_sql) != 0 ||
       sq3_exec_sql(sb->db, meta_sql) != 0)
    {
        sq3_rollback(sb);
        if(was_locked)
        {
            SqliteLock(mh);
        }
        msgapierr = MERR_BADF;
        return -1;
    }

    if(sq3_commit(sb) != 0)
    {
        word saved_err = msgapierr;
        sq3_rollback(sb);
        if(was_locked)
        {
            SqliteLock(mh);
        }
        msgapierr = saved_err;
        return -1;
    }

    if(sq3_refresh_active_uids(mh, 1) != 0)
    {
        if(was_locked)
        {
            word saved_err = msgapierr;
            SqliteLock(mh);
            msgapierr = saved_err;
        }
        return -1;
    }

    sq3_exec_sql(sb->db, "PRAGMA wal_checkpoint(TRUNCATE);");

    page_count     = sq3_query_pragma_i64(sb->db, "PRAGMA page_count;");
    freelist_count = sq3_query_pragma_i64(sb->db, "PRAGMA freelist_count;");
    page_size      = sq3_query_pragma_i64(sb->db, "PRAGMA page_size;");
    wasted_bytes   = freelist_count * page_size;

    if(page_count > 0 &&
       (freelist_count * 100) / page_count >= 25 &&
       wasted_bytes >= (4LL * 1024LL * 1024LL))
    {
        sq3_exec_sql(sb->db, "VACUUM;");
        sq3_exec_sql(sb->db, "PRAGMA wal_checkpoint(TRUNCATE);");
    }

    if(was_locked && SqliteLock(mh) != 0)
    {
        return -1;
    }

    msgapierr = MERR_NONE;
    return 0;
}

int _XPENTRY Sqlite_LastreadRange(HAREA mh, dword * min_lread, dword * max_lread)
{
    static const char * sql =
        "SELECT COALESCE(MIN(last_read_msg), 0), COALESCE(MAX(last_read_msg), 0) "
        "FROM lastreads;";
    SQLITEBASE * sb;
    sqlite3_stmt * st = NULL;

    if(InvalidMh(mh))
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    if(min_lread) *min_lread = 0;
    if(max_lread) *max_lread = 0;

    sb = Sqd(mh);

    if(sqlite3_prepare_v2(sb->db, sql, -1, &st, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    if(sqlite3_step(st) == SQLITE_ROW)
    {
        if(min_lread) *min_lread = (dword)sqlite3_column_int64(st, 0);
        if(max_lread) *max_lread = (dword)sqlite3_column_int64(st, 1);
    }

    sqlite3_finalize(st);
    msgapierr = MERR_NONE;
    return 0;
}

#else
extern int sq3_pack_sqlite_disabled(void);
#endif /* HAS_SQLITE */
