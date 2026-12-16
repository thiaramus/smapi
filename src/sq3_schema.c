/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 schema initialization, pragmas, validation, and deletion.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <huskylib/compiler.h>
#ifdef __UNIX__
#include <fcntl.h>
#endif
#ifdef HAS_UNISTD_H
#include <unistd.h>
#endif

#include <huskylib/huskylib.h>
#include <huskylib/cvtdate.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

#if SQLITE_VERSION_NUMBER < 3037000
#error "MSGTYPE_SQLITE (.sq3) requires SQLite >= 3.37.0 (STRICT table support)"
#endif

static const char * sq3_conn_pragmas =
    "PRAGMA busy_timeout = 5000;"
#ifdef __DOS__
    "PRAGMA journal_mode = TRUNCATE;"
#else
    "PRAGMA journal_mode = WAL;"
#endif
    "PRAGMA synchronous = NORMAL;"
    "PRAGMA journal_size_limit = 16777216;"
    "PRAGMA foreign_keys = ON;";

static const char * sq3_ddl_sql =
    "PRAGMA application_id = 0x4A535133;"
    "PRAGMA user_version = 1;"
    "PRAGMA page_size = 4096;"
    "CREATE TABLE IF NOT EXISTS area_meta ("
    "  id INTEGER PRIMARY KEY CHECK (id = 1),"
    "  date_created INTEGER NOT NULL,"
    "  mod_counter INTEGER NOT NULL DEFAULT 1,"
    "  active_msgs INTEGER NOT NULL DEFAULT 0,"
    "  password_crc INTEGER NOT NULL DEFAULT 4294967295,"
    "  base_msg_num INTEGER NOT NULL DEFAULT 1,"
    "  highwater_mark INTEGER NOT NULL DEFAULT 0,"
    "  max_msg_num INTEGER NOT NULL DEFAULT 0"
    ") STRICT;"
    "CREATE TABLE IF NOT EXISTS messages ("
    "  msg_num INTEGER PRIMARY KEY,"
    "  is_deleted INTEGER NOT NULL DEFAULT 0 CHECK (is_deleted IN (0, 1)),"
    "  user_crc INTEGER NOT NULL DEFAULT 4294967295,"
    "  revision INTEGER NOT NULL DEFAULT 1,"
    "  reserved_word INTEGER NOT NULL DEFAULT 0,"
    "  times_read INTEGER NOT NULL DEFAULT 0,"
    "  msgid_crc INTEGER NOT NULL DEFAULT 4294967295,"
    "  reply_crc INTEGER NOT NULL DEFAULT 4294967295,"
    "  reply_to INTEGER NOT NULL DEFAULT 0,"
    "  reply_1st INTEGER NOT NULL DEFAULT 0,"
    "  reply_next INTEGER NOT NULL DEFAULT 0,"
    "  date_written INTEGER NOT NULL DEFAULT 0,"
    "  date_received INTEGER NOT NULL DEFAULT 0,"
    "  date_processed INTEGER NOT NULL DEFAULT 0,"
    "  attribute INTEGER NOT NULL DEFAULT 0,"
    "  attribute2 INTEGER NOT NULL DEFAULT 0,"
    "  password_crc INTEGER NOT NULL DEFAULT 4294967295,"
    "  cost INTEGER NOT NULL DEFAULT 0,"
    "  sender_name BLOB,"
    "  receiver_name BLOB,"
    "  subject BLOB,"
    "  orig_addr BLOB,"
    "  dest_addr BLOB,"
    "  body BLOB NOT NULL"
    ") STRICT;"
    "CREATE TABLE IF NOT EXISTS message_subfields ("
    "  msg_num INTEGER NOT NULL REFERENCES messages(msg_num) ON DELETE CASCADE,"
    "  seq INTEGER NOT NULL,"
    "  lo_id INTEGER NOT NULL,"
    "  hi_id INTEGER NOT NULL DEFAULT 0,"
    "  data BLOB NOT NULL,"
    "  PRIMARY KEY (msg_num, seq)"
    ") WITHOUT ROWID, STRICT;"
    "CREATE TABLE IF NOT EXISTS lastreads ("
    "  user_crc INTEGER PRIMARY KEY,"
    "  user_id INTEGER NOT NULL,"
    "  last_read_msg INTEGER NOT NULL DEFAULT 0,"
    "  high_read_msg INTEGER NOT NULL DEFAULT 0"
    ") WITHOUT ROWID, STRICT;"
    "CREATE INDEX IF NOT EXISTS idx_messages_active"
    "  ON messages (msg_num, user_crc, times_read, attribute)"
    "  WHERE is_deleted = 0;"
    "CREATE INDEX IF NOT EXISTS idx_messages_msgid_crc"
    "  ON messages (msgid_crc)"
    "  WHERE is_deleted = 0;"
    "CREATE INDEX IF NOT EXISTS idx_messages_reply_crc"
    "  ON messages (reply_crc)"
    "  WHERE is_deleted = 0;";

char * sq3_build_path(const char * base, const char * suffix)
{
    size_t blen;
    size_t slen;
    size_t cap;
    char * buf;

    if(!base || !suffix)
    {
        return NULL;
    }

    blen = strlen(base);
    slen = strlen(suffix);
    cap  = blen + slen + 1;
    buf  = (char *)palloc(cap);

    if(!buf)
    {
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    memcpy(buf, base, blen);
    memcpy(buf + blen, suffix, slen + 1);
    return buf;
}

int sq3_exec_sql(sqlite3 * db, const char * sql)
{
    char * errmsg = NULL;
    int rc        = sqlite3_exec(db, sql, NULL, NULL, &errmsg);

    if(errmsg)
    {
        sqlite3_free(errmsg);
    }

    return (rc == SQLITE_OK) ? 0 : -1;
}

int sq3_begin_immediate(SQLITEBASE * sb)
{
    if(!sb || !sb->db)
    {
        return -1;
    }

    if(sb->in_txn)
    {
        return 0;
    }

    if(sq3_exec_sql(sb->db, "BEGIN IMMEDIATE;") != 0)
    {
        msgapierr = MERR_SHARE;
        return -1;
    }

    sb->in_txn = 1;
    return 0;
}

int sq3_commit(SQLITEBASE * sb)
{
    if(!sb || !sb->db)
    {
        return -1;
    }

    if(!sb->in_txn)
    {
        return 0;
    }

    if(sq3_exec_sql(sb->db, "COMMIT;") != 0)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    sb->in_txn = 0;
    return 0;
}

void sq3_rollback(SQLITEBASE * sb)
{
    if(sb && sb->db && sb->in_txn)
    {
        sq3_exec_sql(sb->db, "ROLLBACK;");
        sb->in_txn = 0;
    }
}

int sq3_prepare_stmt(sqlite3 * db, sqlite3_stmt ** stmt, const char * sql)
{
    if(*stmt)
    {
        sqlite3_reset(*stmt);
        sqlite3_clear_bindings(*stmt);
        return 0;
    }

    if(sqlite3_prepare_v2(db, sql, -1, stmt, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    return 0;
}

void sq3_finalize_stmts(SQLITEBASE * sb)
{
    sqlite3_stmt ** stmts[16];
    size_t i;

    if(!sb)
    {
        return;
    }

    stmts[0]  = &sb->stmt_get_meta;
    stmts[1]  = &sb->stmt_upd_meta;
    stmts[2]  = &sb->stmt_list_uids;
    stmts[3]  = &sb->stmt_get_msg;
    stmts[4]  = &sb->stmt_get_subf;
    stmts[5]  = &sb->stmt_ins_msg;
    stmts[6]  = &sb->stmt_upd_msg;
    stmts[7]  = &sb->stmt_upd_hdr;
    stmts[8]  = &sb->stmt_ins_subf;
    stmts[9]  = &sb->stmt_del_subf;
    stmts[10] = &sb->stmt_kill_msg;
    stmts[11] = &sb->stmt_get_hdr;
    stmts[12] = &sb->stmt_upd_reply;
    stmts[13] = &sb->stmt_get_kludge;
    stmts[14] = &sb->stmt_get_lread;
    stmts[15] = &sb->stmt_put_lread;

    for(i = 0; i < sizeof(stmts) / sizeof(stmts[0]); i++)
    {
        if(*stmts[i])
        {
            sqlite3_finalize(*stmts[i]);
            *stmts[i] = NULL;
        }
    }
}

static int sq3_init_schema(SQLITEBASE * sb)
{
    sqlite3_stmt * stmt = NULL;
    int has_meta        = 0;
    dword now_ts;

    if(sq3_begin_immediate(sb) != 0)
    {
        return -1;
    }

    if(sqlite3_prepare_v2(sb->db,
                          "SELECT 1 FROM sqlite_master WHERE type='table' AND name='area_meta';",
                          -1, &stmt, NULL) == SQLITE_OK)
    {
        has_meta = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
    }

    if(!has_meta)
    {
        if(sq3_exec_sql(sb->db, sq3_ddl_sql) != 0)
        {
            sq3_rollback(sb);
            msgapierr = MERR_BADF;
            return -1;
        }

        now_ts = (dword)(time(NULL) + gettz());

        if(sqlite3_prepare_v2(sb->db,
                              "INSERT OR IGNORE INTO area_meta "
                              "(id, date_created, mod_counter, active_msgs, password_crc, "
                              " base_msg_num, highwater_mark, max_msg_num) "
                              "VALUES (1, ?, 1, 0, 4294967295, 1, 0, 0);",
                              -1, &stmt, NULL) != SQLITE_OK)
        {
            sq3_rollback(sb);
            msgapierr = MERR_BADF;
            return -1;
        }

        sqlite3_bind_int64(stmt, 1, (sqlite3_int64)now_ts);

        if(sqlite3_step(stmt) != SQLITE_DONE)
        {
            sqlite3_finalize(stmt);
            sq3_rollback(sb);
            msgapierr = MERR_BADF;
            return -1;
        }

        sqlite3_finalize(stmt);
    }

    if(sq3_commit(sb) != 0)
    {
        return -1;
    }

    if(!has_meta)
    {
        sq3_exec_sql(sb->db, "PRAGMA wal_checkpoint(PASSIVE);");
    }

    return 0;
}

static int sq3_read_pragma_u32(sqlite3 * db, const char * sql, dword * out)
{
    sqlite3_stmt * stmt = NULL;
    int rc;

    if(sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK)
    {
        return -1;
    }

    rc = sqlite3_step(stmt);
    if(rc == SQLITE_ROW)
    {
        *out = (dword)sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        return 0;
    }

    sqlite3_finalize(stmt);
    return -1;
}

static int sq3_check_existing_db(sqlite3 * db)
{
    sqlite3_stmt * stmt = NULL;
    int has_meta        = 0;
    dword app_id        = 0;
    dword user_ver      = 0;
    int rc;

    if(sqlite3_prepare_v2(db,
                          "SELECT 1 FROM sqlite_master WHERE type='table' AND name='area_meta';",
                          -1, &stmt, NULL) != SQLITE_OK)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    rc = sqlite3_step(stmt);
    if(rc == SQLITE_ROW)
    {
        has_meta = 1;
    }
    else if(rc != SQLITE_DONE)
    {
        sqlite3_finalize(stmt);
        msgapierr = MERR_BADF;
        return -1;
    }

    sqlite3_finalize(stmt);

    if(sq3_read_pragma_u32(db, "PRAGMA application_id;", &app_id) != 0 ||
       sq3_read_pragma_u32(db, "PRAGMA user_version;", &user_ver) != 0)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    if(has_meta)
    {
        if(app_id != SQ3_APP_ID || user_ver > SQ3_USER_VERSION)
        {
            msgapierr = MERR_BADF;
            return -1;
        }
    }
    else if((app_id != 0 && app_id != SQ3_APP_ID) || user_ver > SQ3_USER_VERSION)
    {
        msgapierr = MERR_BADF;
        return -1;
    }

    return 0;
}

int sq3_open_db(SQLITEBASE * sb, word * mode)
{
    char * path;
    struct stat st;
    int exists;
    int flags;
#ifdef __UNIX__
    int precreated = 0;
#endif

    if(!sb || !sb->base_name || !mode)
    {
        msgapierr = MERR_BADA;
        return -1;
    }

    path = sq3_build_path(sb->base_name, EXT_SQ3FILE);

    if(!path)
    {
        return -1;
    }

    if(*mode == MSGAREA_CREATE)
    {
        SqliteDeleteBase(sb->base_name);
        exists = 0;
    }
    else
    {
        exists = (stat(path, &st) == 0);

        if(!exists && *mode != MSGAREA_CRIFNEC)
        {
            pfree(path);
            msgapierr = MERR_NOENT;
            return -1;
        }
    }

    flags = SQLITE_OPEN_READWRITE |
            ((*mode == MSGAREA_CREATE || *mode == MSGAREA_CRIFNEC) ? SQLITE_OPEN_CREATE : 0);

#ifdef __UNIX__
    if(!exists && sb->mh && (flags & SQLITE_OPEN_CREATE))
    {
        int fd = open(path, O_CREAT | O_EXCL | O_RDWR, FILEMODE(sb->mh->isecho));

        if(fd >= 0)
        {
            close(fd);
            precreated = 1;
        }
    }
#endif

    if(sqlite3_open_v2(path, &sb->db, flags, NULL) != SQLITE_OK)
    {
        if(sb->db)
        {
            sqlite3_close_v2(sb->db);
            sb->db = NULL;
        }

#ifdef __UNIX__
        if(precreated)
        {
            unlink(path);
        }
#endif

        pfree(path);
        msgapierr = exists ? MERR_BADF : MERR_NOENT;
        return -1;
    }

#ifdef __UNIX__
    if(!exists && sb->mh && !precreated && stat(path, &st) == 0)
    {
        chmod(path, (mode_t)((st.st_mode & 0777) & FILEMODE(sb->mh->isecho)));
    }
#endif

    pfree(path);

    if(!exists)
    {
        sq3_exec_sql(sb->db,
                     "PRAGMA page_size = 4096;"
                     "PRAGMA application_id = 0x4A535133;"
                     "PRAGMA user_version = 1;");
    }

    if(sq3_exec_sql(sb->db, sq3_conn_pragmas) != 0)
    {
        sq3_close_db(sb);
        msgapierr = MERR_BADF;
        return -1;
    }

    if(exists && sq3_check_existing_db(sb->db) != 0)
    {
        sq3_close_db(sb);
        return -1;
    }

    if((!exists || *mode == MSGAREA_CREATE || *mode == MSGAREA_CRIFNEC) &&
       sq3_init_schema(sb) != 0)
    {
        sq3_close_db(sb);
        return -1;
    }

    if(sq3_load_meta(sb) != 0)
    {
        sq3_close_db(sb);
        return -1;
    }

    sb->mode = *mode;
    return 0;
}

void sq3_close_db(SQLITEBASE * sb)
{
    if(!sb)
    {
        return;
    }

    sq3_finalize_stmts(sb);

    if(sb->db)
    {
        sqlite3_close_v2(sb->db);
        sb->db = NULL;
    }
}

#else
extern int sq3_schema_sqlite_disabled(void);
#endif /* HAS_SQLITE */
