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

static dword sq3_map_sorted_uid(dword uid, dword after_uid,
                                const dword * orig_uids,
                                const dword * new_uid_by_idx,
                                dword count)
{
    dword lo, hi, mid;

    if(uid == 0 || uid <= after_uid || count == 0)
    {
        return uid;
    }

    lo = 0;
    hi = count;

    while(lo < hi)
    {
        mid = lo + (hi - lo) / 2;

        if(orig_uids[mid] == uid)
        {
            return new_uid_by_idx[mid];
        }
        else if(orig_uids[mid] < uid)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }

    return uid;
}

static int sq3_exec_uid_remap_pass(sqlite3_stmt * upd_msg, sqlite3_stmt * upd_sf,
                                   const dword * orig_uids, const dword * new_uid_by_idx,
                                   dword count, int to_negative)
{
    dword i;

    for(i = 0; i < count; i++)
    {
        sqlite3_int64 src_id;
        sqlite3_int64 dst_id;

        if(orig_uids[i] == new_uid_by_idx[i])
        {
            continue;
        }

        if(to_negative)
        {
            src_id = (sqlite3_int64)orig_uids[i];
            dst_id = -(sqlite3_int64)new_uid_by_idx[i];
        }
        else
        {
            src_id = -(sqlite3_int64)new_uid_by_idx[i];
            dst_id = (sqlite3_int64)new_uid_by_idx[i];
        }

        sqlite3_reset(upd_msg);
        sqlite3_bind_int64(upd_msg, 1, dst_id);
        sqlite3_bind_int64(upd_msg, 2, src_id);

        if(sqlite3_step(upd_msg) != SQLITE_DONE)
        {
            return -1;
        }

        sqlite3_reset(upd_sf);
        sqlite3_bind_int64(upd_sf, 1, dst_id);
        sqlite3_bind_int64(upd_sf, 2, src_id);

        if(sqlite3_step(upd_sf) != SQLITE_DONE)
        {
            return -1;
        }
    }

    return 0;
}

static int sq3_remap_reply_links(sqlite3 * db, dword after_uid,
                                 const dword * orig_uids, const dword * new_uid_by_idx,
                                 dword count)
{
    static const char * sel_sql =
        "SELECT msg_num, reply_to, reply_1st, reply_next FROM messages "
        "WHERE is_deleted = 0 AND (reply_to > ? OR reply_1st > ? OR reply_next > ?);";
    static const char * upd_sql =
        "UPDATE messages SET reply_to = ?, reply_1st = ?, reply_next = ? "
        "WHERE msg_num = ?;";
    sqlite3_stmt * sel = NULL;
    sqlite3_stmt * upd = NULL;
    int rc;

    if(sqlite3_prepare_v2(db, sel_sql, -1, &sel, NULL) != SQLITE_OK ||
       sqlite3_prepare_v2(db, upd_sql, -1, &upd, NULL) != SQLITE_OK)
    {
        if(sel) sqlite3_finalize(sel);
        if(upd) sqlite3_finalize(upd);
        return -1;
    }

    sqlite3_bind_int64(sel, 1, (sqlite3_int64)after_uid);
    sqlite3_bind_int64(sel, 2, (sqlite3_int64)after_uid);
    sqlite3_bind_int64(sel, 3, (sqlite3_int64)after_uid);

    while((rc = sqlite3_step(sel)) == SQLITE_ROW)
    {
        dword uid     = (dword)sqlite3_column_int64(sel, 0);
        dword r_to    = (dword)sqlite3_column_int64(sel, 1);
        dword r_1st   = (dword)sqlite3_column_int64(sel, 2);
        dword r_next  = (dword)sqlite3_column_int64(sel, 3);
        dword nr_to   = sq3_map_sorted_uid(r_to, after_uid, orig_uids, new_uid_by_idx, count);
        dword nr_1st  = sq3_map_sorted_uid(r_1st, after_uid, orig_uids, new_uid_by_idx, count);
        dword nr_next = sq3_map_sorted_uid(r_next, after_uid, orig_uids, new_uid_by_idx, count);

        if(nr_to != r_to || nr_1st != r_1st || nr_next != r_next)
        {
            sqlite3_reset(upd);
            sqlite3_bind_int64(upd, 1, (sqlite3_int64)nr_to);
            sqlite3_bind_int64(upd, 2, (sqlite3_int64)nr_1st);
            sqlite3_bind_int64(upd, 3, (sqlite3_int64)nr_next);
            sqlite3_bind_int64(upd, 4, (sqlite3_int64)uid);

            if(sqlite3_step(upd) != SQLITE_DONE)
            {
                sqlite3_finalize(sel);
                sqlite3_finalize(upd);
                return -1;
            }
        }
    }

    sqlite3_finalize(sel);
    sqlite3_finalize(upd);
    return (rc == SQLITE_DONE) ? 0 : -1;
}

static int sq3_sort_abort(SQLITEBASE * sb, int was_locked,
                          sq3_sort_key_t * keys, dword * orig_uids,
                          dword * new_uid_by_idx)
{
    pfree(keys);
    pfree(orig_uids);
    pfree(new_uid_by_idx);

    if(was_locked)
    {
        sq3_exec_sql(sb->db, "ROLLBACK TO sq3_sort;");
        sq3_exec_sql(sb->db, "RELEASE sq3_sort;");
        sq3_exec_sql(sb->db, "PRAGMA defer_foreign_keys = OFF;");
    }
    else
    {
        sq3_rollback(sb);
    }

    return -1;
}

int _XPENTRY Sqlite_SortUnread(HAREA mh, dword after_uid, unsigned int * sorted_count)
{
    static const char * list_sql =
        "SELECT msg_num, date_written FROM messages "
        "WHERE is_deleted = 0 AND msg_num > ? ORDER BY msg_num ASC;";
    static const char * upd_msg_sql =
        "UPDATE messages SET msg_num = ? WHERE msg_num = ?;";
    static const char * upd_sf_sql =
        "UPDATE message_subfields SET msg_num = ? WHERE msg_num = ?;";
    SQLITEBASE * sb;
    sqlite3_stmt * st      = NULL;
    sqlite3_stmt * upd_msg = NULL;
    sqlite3_stmt * upd_sf  = NULL;
    sq3_sort_key_t * keys  = NULL;
    dword * orig_uids      = NULL;
    dword * new_uid_by_idx = NULL;
    dword count = 0, cap = 0, i;
    int was_locked;
    int changed = 0;
    int rc;

    if(InvalidMh(mh) || !sorted_count)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    *sorted_count = 0;
    sb            = Sqd(mh);

    if(sb->msgs_open > 0)
    {
        msgapierr = MERR_EOPEN;
        return -1;
    }

    was_locked = mh->locked ? 1 : 0;

    if(was_locked)
    {
        if(sq3_exec_sql(sb->db, "SAVEPOINT sq3_sort;") != 0)
        {
            msgapierr = MERR_BADF;
            return -1;
        }
    }
    else if(sq3_begin_immediate(sb) != 0)
    {
        return -1;
    }

    if(sqlite3_prepare_v2(sb->db, list_sql, -1, &st, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)after_uid);

    while((rc = sqlite3_step(st)) == SQLITE_ROW)
    {
        if(count >= cap)
        {
            size_t ncap;
            sq3_sort_key_t * gk;
            dword * gu;

            if(cap == 0)
            {
                ncap = 64;
            }
            else if(cap > ((dword)-1) / 2 ||
                    (size_t)cap > ((size_t)-1) / (2 * sizeof(*keys)))
            {
                sqlite3_finalize(st);
                msgapierr = MERR_NOMEM;
                return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
            }
            else
            {
                ncap = (size_t)cap * 2;
            }

            gk = (sq3_sort_key_t *)realloc(keys, sizeof(*keys) * ncap);
            gu = (dword *)realloc(orig_uids, sizeof(dword) * ncap);

            if(!gk || !gu)
            {
                if(gk) keys = gk;
                if(gu) orig_uids = gu;
                sqlite3_finalize(st);
                msgapierr = MERR_NOMEM;
                return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
            }

            keys      = gk;
            orig_uids = gu;
            cap       = (dword)ncap;
        }

        orig_uids[count]         = (dword)sqlite3_column_int64(st, 0);
        keys[count].orig_uid     = orig_uids[count];
        keys[count].date_written = (dword)sqlite3_column_int64(st, 1);
        keys[count].orig_idx     = count;
        count++;
    }

    sqlite3_finalize(st);

    if(rc != SQLITE_DONE)
    {
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    if(count < 2)
    {
        pfree(keys);
        pfree(orig_uids);

        if(was_locked)
        {
            if(sq3_exec_sql(sb->db, "RELEASE sq3_sort;") != 0)
            {
                sq3_exec_sql(sb->db, "ROLLBACK TO sq3_sort;");
                sq3_exec_sql(sb->db, "RELEASE sq3_sort;");
                msgapierr = MERR_BADF;
                return -1;
            }
        }
        else if(sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        msgapierr = MERR_NONE;
        return 0;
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
        pfree(keys);
        pfree(orig_uids);

        if(was_locked)
        {
            if(sq3_exec_sql(sb->db, "RELEASE sq3_sort;") != 0)
            {
                sq3_exec_sql(sb->db, "ROLLBACK TO sq3_sort;");
                sq3_exec_sql(sb->db, "RELEASE sq3_sort;");
                msgapierr = MERR_BADF;
                return -1;
            }
        }
        else if(sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        msgapierr = MERR_NONE;
        return 0;
    }

    new_uid_by_idx = (dword *)palloc(sizeof(dword) * count);

    if(!new_uid_by_idx)
    {
        msgapierr = MERR_NOMEM;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    for(i = 0; i < count; i++)
    {
        new_uid_by_idx[keys[i].orig_idx] = orig_uids[i];
    }

    if(sq3_exec_sql(sb->db, "PRAGMA defer_foreign_keys = ON;") != 0)
    {
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    if(sqlite3_prepare_v2(sb->db, upd_msg_sql, -1, &upd_msg, NULL) != SQLITE_OK ||
       sqlite3_prepare_v2(sb->db, upd_sf_sql, -1, &upd_sf, NULL) != SQLITE_OK)
    {
        if(upd_msg) sqlite3_finalize(upd_msg);
        if(upd_sf) sqlite3_finalize(upd_sf);
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    if(sq3_exec_uid_remap_pass(upd_msg, upd_sf, orig_uids, new_uid_by_idx, count, 1) != 0 ||
       sq3_exec_uid_remap_pass(upd_msg, upd_sf, orig_uids, new_uid_by_idx, count, 0) != 0)
    {
        sqlite3_finalize(upd_msg);
        sqlite3_finalize(upd_sf);
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    sqlite3_finalize(upd_msg);
    sqlite3_finalize(upd_sf);

    if(sq3_remap_reply_links(sb->db, after_uid, orig_uids, new_uid_by_idx, count) != 0)
    {
        msgapierr = MERR_BADF;
        return sq3_sort_abort(sb, was_locked, keys, orig_uids, new_uid_by_idx);
    }

    pfree(keys);
    pfree(orig_uids);
    pfree(new_uid_by_idx);
    keys           = NULL;
    orig_uids      = NULL;
    new_uid_by_idx = NULL;

    if(sq3_bump_mod_counter(sb) != 0)
    {
        return sq3_sort_abort(sb, was_locked, NULL, NULL, NULL);
    }

    if(was_locked)
    {
        sq3_exec_sql(sb->db, "PRAGMA defer_foreign_keys = OFF;");

        if(sq3_exec_sql(sb->db, "RELEASE sq3_sort;") != 0)
        {
            msgapierr = MERR_BADF;
            return sq3_sort_abort(sb, was_locked, NULL, NULL, NULL);
        }

        sb->mod_counter++;
        sb->cached_mod_counter = sb->mod_counter;
    }
    else
    {
        if(sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        if(sq3_refresh_active_uids(mh, 1) != 0)
        {
            return -1;
        }
    }

    *sorted_count = (unsigned int)count;
    msgapierr     = MERR_NONE;
    return 0;
}

#else
extern int sq3_sort_sqlite_disabled(void);
#endif /* HAS_SQLITE */
