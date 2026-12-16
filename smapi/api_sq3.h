/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  Per-area JAM-compatible SQLite3 storage driver (MSGTYPE_SQLITE).
 */

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __API_SQ3_H__
#define __API_SQ3_H__

#include <huskylib/compiler.h>
#include <huskylib/huskyext.h>

#include "msgapi.h"
#include "api_jam.h"

#define EXT_SQ3FILE      ".sq3"
#define SQ3_APP_ID       0x4A535133UL /* 'JSQ3' */
#define SQ3_USER_VERSION 1

struct sqlite3;
struct sqlite3_stmt;

typedef struct
{
    word   LoID;
    word   HiID;
    dword  DatLen;
    byte * Buffer;
} SQ3SUBFIELD;

typedef struct
{
    dword         count;
    dword         capacity;
    SQ3SUBFIELD * items;
} SQ3SUBFIELDLIST;

typedef struct SQLITEBASE_s
{
    char *                base_name;
    struct sqlite3 *      db;
    word                  mode;
    word                  msgs_open;
    dword                 date_created;
    dword                 mod_counter;
    dword                 active_msgs;
    dword                 password_crc;
    dword                 base_msg_num;
    dword                 highwater_mark;
    dword                 max_msg_num;
    dword                 cached_mod_counter;
    dword *               active_uids;
    dword                 active_cap;
    byte                  dirty;
    byte                  in_txn;
    MSGA *                mh;
    struct SQLITEBASE_s * next;

    struct sqlite3_stmt * stmt_get_meta;
    struct sqlite3_stmt * stmt_upd_meta;
    struct sqlite3_stmt * stmt_list_uids;
    struct sqlite3_stmt * stmt_get_msg;
    struct sqlite3_stmt * stmt_get_subf;
    struct sqlite3_stmt * stmt_ins_msg;
    struct sqlite3_stmt * stmt_upd_msg;
    struct sqlite3_stmt * stmt_upd_hdr;
    struct sqlite3_stmt * stmt_ins_subf;
    struct sqlite3_stmt * stmt_del_subf;
    struct sqlite3_stmt * stmt_kill_msg;
    struct sqlite3_stmt * stmt_get_hdr;
    struct sqlite3_stmt * stmt_upd_reply;
    struct sqlite3_stmt * stmt_get_kludge;
    struct sqlite3_stmt * stmt_get_lread;
    struct sqlite3_stmt * stmt_put_lread;
} SQLITEBASE;

#if defined(MSGAPI_HANDLERS)
struct _msgh
{
    MSGA *          sq;
    dword           id;
    dword           bytes_written;
    dword           cur_pos;
    dword           msgnum;
    dword           uid;
    word            mode;
    JAMHDR          hdr;
    dword           user_crc;
    byte *          sender_name;
    dword           sender_len;
    byte *          receiver_name;
    dword           receiver_len;
    byte *          subject;
    dword           subject_len;
    byte *          orig_addr;
    dword           orig_len;
    byte *          dest_addr;
    dword           dest_len;
    byte *          body;
    dword           body_len;
    SQ3SUBFIELDLIST subf;
    byte *          ctrl;
    dword           clen;
    byte *          lctrl;
    dword           lclen;
};
#endif

typedef int (*sq3_lread_cb)(const JAMLREAD * lr, void * ctx);

HUSKYEXT int _XPENTRY Sqlite_GetHdr(HAREA mh, dword msgnum, JAMHDR * hdr);
HUSKYEXT int _XPENTRY Sqlite_WriteReplyLinks(HAREA mh,
                                             dword msgnum,
                                             dword reply_to,
                                             dword reply_1st,
                                             dword reply_next);
HUSKYEXT char * _XPENTRY Sqlite_GetKludge(HAREA mh, dword msgnum, word what);
HUSKYEXT int _XPENTRY Sqlite_ReadLastread(HAREA mh, dword user_crc, JAMLREAD * lread);
HUSKYEXT int _XPENTRY Sqlite_WriteLastread(HAREA mh, const JAMLREAD * lread);
HUSKYEXT int _XPENTRY Sqlite_EnumLastreads(HAREA mh, sq3_lread_cb cb, void * ctx);
HUSKYEXT int _XPENTRY Sqlite_CompactArea(HAREA mh);
HUSKYEXT int _XPENTRY Sqlite_LastreadRange(HAREA mh, dword * min_lread, dword * max_lread);
HUSKYEXT int _XPENTRY Sqlite_SortUnread(HAREA mh, dword after_uid, unsigned int * sorted_count);

#endif /* __API_SQ3_H__ */

#ifdef __cplusplus
}
#endif
