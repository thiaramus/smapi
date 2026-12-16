/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: area_meta, active_uids cache, txn helpers, validate/delete.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#ifdef HAS_UNISTD_H
#include <unistd.h>
#endif

#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

int sq3_load_meta(SQLITEBASE * sb)
{
    static const char * sql =
        "SELECT date_created, mod_counter, active_msgs, password_crc, "
        "       base_msg_num, highwater_mark, max_msg_num "
        "FROM area_meta WHERE id = 1;";

    if(!sb || !sb->db)
    {
        return -1;
    }

    if(sq3_prepare_stmt(sb->db, &sb->stmt_get_meta, sql) != 0)
    {
        return -1;
    }

    if(sqlite3_step(sb->stmt_get_meta) != SQLITE_ROW)
    {
        sqlite3_reset(sb->stmt_get_meta);
        msgapierr = MERR_BADF;
        return -1;
    }

    sb->date_created   = (dword)sqlite3_column_int64(sb->stmt_get_meta, 0);
    sb->mod_counter    = (dword)sqlite3_column_int64(sb->stmt_get_meta, 1);
    sb->active_msgs    = (dword)sqlite3_column_int64(sb->stmt_get_meta, 2);
    sb->password_crc   = (dword)sqlite3_column_int64(sb->stmt_get_meta, 3);
    sb->base_msg_num   = (dword)sqlite3_column_int64(sb->stmt_get_meta, 4);
    sb->highwater_mark = (dword)sqlite3_column_int64(sb->stmt_get_meta, 5);
    sb->max_msg_num    = (dword)sqlite3_column_int64(sb->stmt_get_meta, 6);
    sqlite3_reset(sb->stmt_get_meta);
    return 0;
}

int sq3_save_meta(SQLITEBASE * sb, int bump_mod)
{
    static const char * sql =
        "UPDATE area_meta "
        "SET mod_counter = ?, active_msgs = ?, base_msg_num = ?, "
        "    highwater_mark = ?, max_msg_num = ? "
        "WHERE id = 1;";

    if(!sb || !sb->db)
    {
        return -1;
    }

    if(bump_mod)
    {
        sb->mod_counter++;
    }

    if(sq3_prepare_stmt(sb->db, &sb->stmt_upd_meta, sql) != 0)
    {
        return -1;
    }

    sqlite3_bind_int64(sb->stmt_upd_meta, 1, (sqlite3_int64)sb->mod_counter);
    sqlite3_bind_int64(sb->stmt_upd_meta, 2, (sqlite3_int64)sb->active_msgs);
    sqlite3_bind_int64(sb->stmt_upd_meta, 3, (sqlite3_int64)sb->base_msg_num);
    sqlite3_bind_int64(sb->stmt_upd_meta, 4, (sqlite3_int64)sb->highwater_mark);
    sqlite3_bind_int64(sb->stmt_upd_meta, 5, (sqlite3_int64)sb->max_msg_num);

    if(sqlite3_step(sb->stmt_upd_meta) != SQLITE_DONE)
    {
        sqlite3_reset(sb->stmt_upd_meta);
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_reset(sb->stmt_upd_meta);
    return 0;
}

int sq3_update_hwm_only(SQLITEBASE * sb, dword hwm)
{
    static const char * sql =
        "UPDATE area_meta "
        "SET highwater_mark = ?, mod_counter = mod_counter + 1 "
        "WHERE id = 1;";
    sqlite3_stmt * st = NULL;
    int rc;

    if(!sb || !sb->db)
    {
        return -1;
    }

    if(sqlite3_prepare_v2(sb->db, sql, -1, &st, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_bind_int64(st, 1, (sqlite3_int64)hwm);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);

    if(rc != SQLITE_DONE)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    return 0;
}

int sq3_bump_mod_counter(SQLITEBASE * sb)
{
    static const char * sql =
        "UPDATE area_meta SET mod_counter = mod_counter + 1 WHERE id = 1;";

    if(!sb || !sb->db)
    {
        return -1;
    }

    if(sq3_exec_sql(sb->db, sql) != 0)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    return 0;
}

int sq3_append_active_uid(SQLITEBASE * sb, dword uid)
{
    dword * grown;
    size_t new_cap;

    if(sb->active_msgs >= sb->active_cap)
    {
        if(sb->active_cap == 0)
        {
            new_cap = 64;
        }
        else if(sb->active_cap > ((dword)-1) / 2 ||
                (size_t)sb->active_cap > ((size_t)-1) / (2 * sizeof(dword)))
        {
            msgapierr = MERR_NOMEM;
            return -1;
        }
        else
        {
            new_cap = (size_t)sb->active_cap * 2;
        }

        grown = (dword *)realloc(sb->active_uids, sizeof(dword) * new_cap);

        if(!grown)
        {
            msgapierr = MERR_NOMEM;
            return -1;
        }

        sb->active_uids = grown;
        sb->active_cap  = (dword)new_cap;
    }

    sb->active_uids[sb->active_msgs++] = uid;
    return 0;
}

void sq3_remove_active_idx(SQLITEBASE * sb, dword idx)
{
    if(!sb || idx >= sb->active_msgs)
    {
        return;
    }

    if(idx + 1 < sb->active_msgs)
    {
        memmove(&sb->active_uids[idx], &sb->active_uids[idx + 1],
                sizeof(dword) * (sb->active_msgs - idx - 1));
    }

    sb->active_msgs--;
}

int sq3_refresh_active_uids(MSGA * mh, int force)
{
    static const char * sql =
        "SELECT msg_num FROM messages WHERE is_deleted = 0 ORDER BY msg_num ASC;";
    SQLITEBASE * sb  = Sqd(mh);
    dword * tmp_uids = NULL;
    dword tmp_count  = 0;
    dword tmp_cap    = 0;
    int rc;

    if(sq3_load_meta(sb) != 0)
    {
        return -1;
    }

    if(!force &&
       sb->cached_mod_counter == sb->mod_counter &&
       mh->num_msg == sb->active_msgs &&
       (sb->active_msgs == 0 || sb->active_uids != NULL))
    {
        return 0;
    }

    if(sq3_prepare_stmt(sb->db, &sb->stmt_list_uids, sql) != 0)
    {
        return -1;
    }

    while((rc = sqlite3_step(sb->stmt_list_uids)) == SQLITE_ROW)
    {
        dword uid = (dword)sqlite3_column_int64(sb->stmt_list_uids, 0);

        if(tmp_count >= tmp_cap)
        {
            size_t new_cap;
            dword * grown;

            if(tmp_cap == 0)
            {
                new_cap = 64;
            }
            else if(tmp_cap > ((dword)-1) / 2 ||
                    (size_t)tmp_cap > ((size_t)-1) / (2 * sizeof(dword)))
            {
                pfree(tmp_uids);
                sqlite3_reset(sb->stmt_list_uids);
                msgapierr = MERR_NOMEM;
                return -1;
            }
            else
            {
                new_cap = (size_t)tmp_cap * 2;
            }

            grown = (dword *)realloc(tmp_uids, sizeof(dword) * new_cap);

            if(!grown)
            {
                pfree(tmp_uids);
                sqlite3_reset(sb->stmt_list_uids);
                msgapierr = MERR_NOMEM;
                return -1;
            }

            tmp_uids = grown;
            tmp_cap  = (dword)new_cap;
        }

        tmp_uids[tmp_count++] = uid;
    }

    sqlite3_reset(sb->stmt_list_uids);

    if(rc != SQLITE_DONE)
    {
        pfree(tmp_uids);
        msgapierr = MERR_BADF;
        return -1;
    }

    pfree(sb->active_uids);
    sb->active_uids        = tmp_uids;
    sb->active_cap         = tmp_cap;
    sb->active_msgs        = tmp_count;
    sb->cached_mod_counter = sb->mod_counter;
    mh->num_msg            = sb->active_msgs;
    mh->high_msg           = sb->active_msgs;
    mh->high_water         = sb->highwater_mark;
    return 0;
}

int sq3_begin_write_txn(MSGA * mh, int * did_txn)
{
    SQLITEBASE * sb = Sqd(mh);

    *did_txn = 0;

    if(mh->locked)
    {
        return 0;
    }

    if(sq3_begin_immediate(sb) != 0)
    {
        return -1;
    }

    if(sq3_refresh_active_uids(mh, 0) != 0)
    {
        sq3_rollback(sb);
        return -1;
    }

    *did_txn = 1;
    return 0;
}

int sq3_end_write_txn(SQLITEBASE * sb, int did_txn)
{
    if(!did_txn)
    {
        sb->dirty = 1;
        return 0;
    }

    if(sq3_save_meta(sb, 1) != 0 || sq3_commit(sb) != 0)
    {
        sq3_rollback(sb);
        return -1;
    }

    sb->cached_mod_counter = sb->mod_counter;
    return 0;
}

sword MSGAPI SqliteValidate(byte * name)
{
    static const unsigned char sq3_app_id_be[4] = { 0x4A, 0x53, 0x51, 0x33 };
    char * path;
    FILE * fp;
    unsigned char hdr[72];
    size_t nread;

    if(!name || !*name)
    {
        return FALSE;
    }

    path = sq3_build_path((const char *)name, EXT_SQ3FILE);

    if(!path)
    {
        return FALSE;
    }

    fp = fopen(path, "rb");
    pfree(path);

    if(!fp)
    {
        return FALSE;
    }

    nread = fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);
    return (nread == sizeof(hdr) &&
            memcmp(hdr, "SQLite format 3\0", 16) == 0 &&
            memcmp(hdr + 68, sq3_app_id_be, 4) == 0) ? TRUE : FALSE;
}

int SqliteDeleteBase(char * name)
{
    static const char * sidecars[] = {
#ifdef __DOS__
        ".sq3-wal", ".sq3-shm", ".sq3-journal", ".wal", ".shm", ".nal"
#else
        ".sq3-wal", ".sq3-shm", ".sq3-journal"
#endif
    };
    char * fn;
    int rc          = 1;
    int saved_errno = 0;
    size_t i;

    if(!name || !*name)
    {
        errno     = EINVAL;
        msgapierr = MERR_BADNAME;
        return 0;
    }

    fn = sq3_build_path(name, EXT_SQ3FILE);

    if(!fn)
    {
        errno = ENOMEM;
        return 0;
    }

    if(unlink(fn) != 0)
    {
        saved_errno = errno;
        rc          = 0;
    }

    pfree(fn);

    for(i = 0; i < sizeof(sidecars) / sizeof(sidecars[0]); i++)
    {
        char * sfn = sq3_build_path(name, sidecars[i]);

        if(!sfn)
        {
            if(saved_errno == 0)
            {
                saved_errno = ENOMEM;
            }

            rc = 0;
            continue;
        }

        if(unlink(sfn) != 0 && errno != ENOENT)
        {
            if(saved_errno == 0)
            {
                saved_errno = errno;
            }

            rc = 0;
        }

        pfree(sfn);
    }

    if(saved_errno != 0)
    {
        errno = saved_errno;
    }

    return rc;
}

#else
extern int sq3_meta_sqlite_disabled(void);
#endif /* HAS_SQLITE */
