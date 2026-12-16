/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: chronological message sorting (for hptutil sort).
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

typedef struct
{
    dword orig_uid;
    dword date_written;
    dword orig_idx;
} sq3_sort_key_t;

typedef struct
{
    word   lo_id;
    word   hi_id;
    byte * data;
    int    len;
} sq3_sort_sf_t;

typedef struct
{
    dword           user_crc, times_read, msgid_crc, reply_crc;
    word            revision, reserved_word;
    dword           date_written, date_received, date_processed;
    dword           attribute, attribute2, password_crc, cost;
    byte *          blobs[6]; /* sender, receiver, subj, orig, dest, body */
    int             blens[6];
    int             bnull[6];
    sq3_sort_sf_t * subfs;
    dword           sf_count;
} sq3_sort_row_t;

static int sq3_cmp_sort_key(const void * a, const void * b)
{
    const sq3_sort_key_t * ka = (const sq3_sort_key_t *)a;
    const sq3_sort_key_t * kb = (const sq3_sort_key_t *)b;
    if(ka->date_written != kb->date_written)
    {
        return (ka->date_written < kb->date_written) ? -1 : 1;
    }
    if(ka->orig_idx != kb->orig_idx)
    {
        return (ka->orig_idx < kb->orig_idx) ? -1 : 1;
    }
    return 0;
}

static void sq3_free_sort_rows(sq3_sort_row_t * rows, dword count)
{
    dword i, j;

    if(!rows)
    {
        return;
    }

    for(i = 0; i < count; i++)
    {
        for(j = 0; j < 6; j++)
        {
            pfree(rows[i].blobs[j]);
        }

        for(j = 0; j < rows[i].sf_count; j++)
        {
            pfree(rows[i].subfs[j].data);
        }

        pfree(rows[i].subfs);
    }

    pfree(rows);
}

static int sq3_load_sort_row(sqlite3 * db, dword uid, sq3_sort_row_t * out)
{
    static const char * msg_sql =
        "SELECT user_crc, revision, reserved_word, times_read, msgid_crc, "
        "       reply_crc, date_written, date_received, date_processed, "
        "       attribute, attribute2, password_crc, cost, "
        "       sender_name, receiver_name, subject, orig_addr, dest_addr, body "
        "FROM messages WHERE msg_num = ?;";
    static const char * sf_sql =
        "SELECT lo_id, hi_id, data FROM message_subfields "
        "WHERE msg_num = ? ORDER BY seq ASC;";
    sqlite3_stmt * st = NULL;
    int j, rc;

    memset(out, 0, sizeof(*out));

    if(sqlite3_prepare_v2(db, msg_sql, -1, &st, NULL) != SQLITE_OK)
    {
        return -1;
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)uid);

    if(sqlite3_step(st) != SQLITE_ROW)
    {
        sqlite3_finalize(st);
        return -1;
    }

    out->user_crc       = (dword)sqlite3_column_int64(st, 0);
    out->revision       = (word)sqlite3_column_int64(st, 1);
    out->reserved_word  = (word)sqlite3_column_int64(st, 2);
    out->times_read     = (dword)sqlite3_column_int64(st, 3);
    out->msgid_crc      = (dword)sqlite3_column_int64(st, 4);
    out->reply_crc      = (dword)sqlite3_column_int64(st, 5);
    out->date_written   = (dword)sqlite3_column_int64(st, 6);
    out->date_received  = (dword)sqlite3_column_int64(st, 7);
    out->date_processed = (dword)sqlite3_column_int64(st, 8);
    out->attribute      = (dword)sqlite3_column_int64(st, 9);
    out->attribute2     = (dword)sqlite3_column_int64(st, 10);
    out->password_crc   = (dword)sqlite3_column_int64(st, 11);
    out->cost           = (dword)sqlite3_column_int64(st, 12);

    for(j = 0; j < 6; j++)
    {
        int col = 13 + j;

        if(sqlite3_column_type(st, col) == SQLITE_NULL)
        {
            out->bnull[j] = 1;
        }
        else
        {
            int n         = sqlite3_column_bytes(st, col);
            const void * p = sqlite3_column_blob(st, col);

            out->blens[j]  = n;
            out->blobs[j]  = (byte *)palloc((size_t)n + 1);
            if(!out->blobs[j])
            {
                sqlite3_finalize(st);
                return -1;
            }
            if(n > 0 && p) memcpy(out->blobs[j], p, (size_t)n);
            out->blobs[j][n] = '\0';
        }
    }

    sqlite3_finalize(st);

    if(sqlite3_prepare_v2(db, sf_sql, -1, &st, NULL) != SQLITE_OK)
    {
        return -1;
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)uid);

    while((rc = sqlite3_step(st)) == SQLITE_ROW)
    {
        int n          = sqlite3_column_bytes(st, 2);
        const void * p = sqlite3_column_blob(st, 2);
        sq3_sort_sf_t * grown = (sq3_sort_sf_t *)realloc(
            out->subfs, sizeof(sq3_sort_sf_t) * (out->sf_count + 1));

        if(!grown)
        {
            sqlite3_finalize(st);
            return -1;
        }

        out->subfs                            = grown;
        out->subfs[out->sf_count].lo_id       = (word)sqlite3_column_int64(st, 0);
        out->subfs[out->sf_count].hi_id       = (word)sqlite3_column_int64(st, 1);
        out->subfs[out->sf_count].len         = n;
        out->subfs[out->sf_count].data        = (byte *)palloc((size_t)n + 1);
        if(!out->subfs[out->sf_count].data)
        {
            sqlite3_finalize(st);
            return -1;
        }
        if(n > 0 && p) memcpy(out->subfs[out->sf_count].data, p, (size_t)n);
        out->subfs[out->sf_count].data[n] = '\0';
        out->sf_count++;
    }

    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? 0 : -1;
}

static int sq3_insert_sort_row(sqlite3 * db, dword new_uid, const sq3_sort_row_t * r)
{
    static const char * ins_msg =
        "INSERT INTO messages "
        "(msg_num, is_deleted, user_crc, revision, reserved_word, times_read, "
        " msgid_crc, reply_crc, reply_to, reply_1st, reply_next, date_written, "
        " date_received, date_processed, attribute, attribute2, password_crc, cost, "
        " sender_name, receiver_name, subject, orig_addr, dest_addr, body) "
        "VALUES (?, 0, ?, ?, ?, ?, ?, ?, 0, 0, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    static const char * ins_sf =
        "INSERT INTO message_subfields (msg_num, seq, lo_id, hi_id, data) "
        "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt * st = NULL;
    dword j;

    if(sqlite3_prepare_v2(db, ins_msg, -1, &st, NULL) != SQLITE_OK)
    {
        return -1;
    }

    sqlite3_bind_int64(st, 1,  (sqlite3_int64)new_uid);
    sqlite3_bind_int64(st, 2,  (sqlite3_int64)r->user_crc);
    sqlite3_bind_int64(st, 3,  (sqlite3_int64)r->revision);
    sqlite3_bind_int64(st, 4,  (sqlite3_int64)r->reserved_word);
    sqlite3_bind_int64(st, 5,  (sqlite3_int64)r->times_read);
    sqlite3_bind_int64(st, 6,  (sqlite3_int64)r->msgid_crc);
    sqlite3_bind_int64(st, 7,  (sqlite3_int64)r->reply_crc);
    sqlite3_bind_int64(st, 8,  (sqlite3_int64)r->date_written);
    sqlite3_bind_int64(st, 9,  (sqlite3_int64)r->date_received);
    sqlite3_bind_int64(st, 10, (sqlite3_int64)r->date_processed);
    sqlite3_bind_int64(st, 11, (sqlite3_int64)r->attribute);
    sqlite3_bind_int64(st, 12, (sqlite3_int64)r->attribute2);
    sqlite3_bind_int64(st, 13, (sqlite3_int64)r->password_crc);
    sqlite3_bind_int64(st, 14, (sqlite3_int64)r->cost);

    for(j = 0; j < 6; j++)
    {
        int col = 15 + (int)j;

        if(r->bnull[j] && j < 5)
        {
            sqlite3_bind_null(st, col);
        }
        else
        {
            const void * ptr = (r->blobs[j] && r->blens[j] > 0) ?
                               (const void *)r->blobs[j] : (const void *)"";
            sqlite3_bind_blob(st, col, ptr, r->blens[j], SQLITE_STATIC);
        }
    }

    if(sqlite3_step(st) != SQLITE_DONE)
    {
        sqlite3_finalize(st);
        return -1;
    }

    sqlite3_finalize(st);

    if(r->sf_count > 0)
    {
        if(sqlite3_prepare_v2(db, ins_sf, -1, &st, NULL) != SQLITE_OK)
        {
            return -1;
        }

        for(j = 0; j < r->sf_count; j++)
        {
            const void * ptr = (r->subfs[j].data && r->subfs[j].len > 0) ?
                               (const void *)r->subfs[j].data : (const void *)"";

            sqlite3_reset(st);
            sqlite3_bind_int64(st, 1, (sqlite3_int64)new_uid);
            sqlite3_bind_int64(st, 2, (sqlite3_int64)j);
            sqlite3_bind_int64(st, 3, (sqlite3_int64)r->subfs[j].lo_id);
            sqlite3_bind_int64(st, 4, (sqlite3_int64)r->subfs[j].hi_id);
            sqlite3_bind_blob(st, 5, ptr, r->subfs[j].len, SQLITE_STATIC);

            if(sqlite3_step(st) != SQLITE_DONE)
            {
                sqlite3_finalize(st);
                return -1;
            }
        }

        sqlite3_finalize(st);
    }

    return 0;
}

static int sq3_sort_cleanup(SQLITEBASE * sb, sq3_sort_row_t * rows, dword count,
                            sq3_sort_key_t * keys, dword * orig_uids, int do_rollback, int rc)
{
    sq3_free_sort_rows(rows, count);
    pfree(keys);
    pfree(orig_uids);
    if(do_rollback) sq3_rollback(sb);
    return rc;
}

int _XPENTRY Sqlite_SortUnread(HAREA mh, dword after_uid, unsigned int * sorted_count)
{
    static const char * list_sql =
        "SELECT msg_num, date_written FROM messages "
        "WHERE is_deleted = 0 AND msg_num > ? ORDER BY msg_num ASC;";
    static const char * del_sql =
        "DELETE FROM messages WHERE is_deleted = 0 AND msg_num > ?;";
    SQLITEBASE * sb;
    sqlite3_stmt * st     = NULL;
    sq3_sort_key_t * keys = NULL;
    dword * orig_uids     = NULL;
    sq3_sort_row_t * rows = NULL;
    dword count = 0, cap = 0, i;
    int changed = 0, rc;

    if(InvalidMh(mh) || !sorted_count)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    *sorted_count = 0;
    sb            = Sqd(mh);

    if((mh->locked && SqliteUnlock(mh) != 0) || sq3_begin_immediate(sb) != 0)
    {
        return -1;
    }

    if(sqlite3_prepare_v2(sb->db, list_sql, -1, &st, NULL) != SQLITE_OK)
    {
        sq3_rollback(sb);
        return -1;
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)after_uid);

    while((rc = sqlite3_step(st)) == SQLITE_ROW)
    {
        if(count >= cap)
        {
            dword ncap          = cap ? (cap * 2) : 64;
            sq3_sort_key_t * gk = (sq3_sort_key_t *)realloc(keys, sizeof(*keys) * ncap);
            dword * gu          = (dword *)realloc(orig_uids, sizeof(dword) * ncap);

            if(!gk || !gu)
            {
                if(gk) keys = gk;
                if(gu) orig_uids = gu;
                sqlite3_finalize(st);
                msgapierr = MERR_NOMEM;
                return sq3_sort_cleanup(sb, NULL, 0, keys, orig_uids, 1, -1);
            }

            keys      = gk;
            orig_uids = gu;
            cap       = ncap;
        }

        orig_uids[count]         = (dword)sqlite3_column_int64(st, 0);
        keys[count].orig_uid     = orig_uids[count];
        keys[count].date_written = (dword)sqlite3_column_int64(st, 1);
        keys[count].orig_idx     = count;
        count++;
    }

    sqlite3_finalize(st);

    if(rc != SQLITE_DONE || count < 2)
    {
        sq3_commit(sb);
        return sq3_sort_cleanup(sb, NULL, 0, keys, orig_uids, 0, (rc == SQLITE_DONE) ? 0 : -1);
    }

    qsort(keys, count, sizeof(sq3_sort_key_t), sq3_cmp_sort_key);

    for(i = 0; i < count; i++)
    {
        if(keys[i].orig_idx != i)
        {
            changed = 1;
            break;
        }
    }

    if(!changed)
    {
        sq3_commit(sb);
        return sq3_sort_cleanup(sb, NULL, 0, keys, orig_uids, 0, 0);
    }

    rows = (sq3_sort_row_t *)calloc(count, sizeof(sq3_sort_row_t));

    if(!rows)
    {
        msgapierr = MERR_NOMEM;
        return sq3_sort_cleanup(sb, NULL, 0, keys, orig_uids, 1, -1);
    }

    for(i = 0; i < count; i++)
    {
        if(sq3_load_sort_row(sb->db, keys[i].orig_uid, &rows[i]) != 0)
        {
            return sq3_sort_cleanup(sb, rows, count, keys, orig_uids, 1, -1);
        }
    }

    if(sqlite3_prepare_v2(sb->db, del_sql, -1, &st, NULL) != SQLITE_OK)
    {
        return sq3_sort_cleanup(sb, rows, count, keys, orig_uids, 1, -1);
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)after_uid);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);

    if(rc != SQLITE_DONE)
    {
        return sq3_sort_cleanup(sb, rows, count, keys, orig_uids, 1, -1);
    }

    for(i = 0; i < count; i++)
    {
        if(sq3_insert_sort_row(sb->db, orig_uids[i], &rows[i]) != 0)
        {
            return sq3_sort_cleanup(sb, rows, count, keys, orig_uids, 1, -1);
        }
    }

    sq3_sort_cleanup(sb, rows, count, keys, orig_uids, 0, 0);

    if(sq3_save_meta(sb, 1) != 0 || sq3_commit(sb) != 0)
    {
        sq3_rollback(sb);
        return -1;
    }

    if(sq3_refresh_active_uids(mh, 1) != 0)
    {
        return -1;
    }

    *sorted_count = (unsigned int)count;
    msgapierr     = MERR_NONE;
    return 0;
}

#else
extern int sq3_sort_sqlite_disabled(void);
#endif /* HAS_SQLITE */
