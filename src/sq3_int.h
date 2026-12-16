/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  Internal declarations shared by the SQLite3 storage driver modules.
 */

#ifndef __SQ3_INT_H__
#define __SQ3_INT_H__

#ifdef HAS_SQLITE
#include <sqlite3.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>

#define MSGAPI_HANDLERS
#include "msgapi.h"
#include "api_sq3.h"

#define SQ3_NOTH 3
#define Sqd(mh)      ((SQLITEBASE *)((mh)->apidata))
#define MsghSq(msgh) ((SQLITEBASE *)(((struct _msgh *)(msgh))->sq->apidata))

/* From api_jam.c */
HUSKYEXT dword Jam_Crc32(unsigned char * buff, dword len);

/* sq3_schema.c */
char * sq3_build_path(const char * base, const char * suffix);
int sq3_exec_sql(sqlite3 * db, const char * sql);
int sq3_begin_immediate(SQLITEBASE * sb);
int sq3_commit(SQLITEBASE * sb);
void sq3_rollback(SQLITEBASE * sb);
int sq3_prepare_stmt(sqlite3 * db, sqlite3_stmt ** stmt, const char * sql);
void sq3_finalize_stmts(SQLITEBASE * sb);
int sq3_open_db(SQLITEBASE * sb, word * mode);
void sq3_close_db(SQLITEBASE * sb);

/* sq3_meta.c */
int sq3_load_meta(SQLITEBASE * sb);
int sq3_save_meta(SQLITEBASE * sb, int bump_mod);
int sq3_update_hwm_only(SQLITEBASE * sb, dword hwm);
int sq3_bump_mod_counter(SQLITEBASE * sb);
int sq3_append_active_uid(SQLITEBASE * sb, dword uid);
void sq3_remove_active_idx(SQLITEBASE * sb, dword idx);
int sq3_refresh_active_uids(MSGA * mh, int force);
int sq3_begin_write_txn(MSGA * mh, int * did_txn);
int sq3_end_write_txn(SQLITEBASE * sb, int did_txn);

/* sq3_area.c */
sword _XPENTRY SqliteCloseArea(MSGA * mh);
sword _XPENTRY SqliteLock(MSGA * mh);
sword _XPENTRY SqliteUnlock(MSGA * mh);
UMSGID _XPENTRY SqliteMsgnToUid(MSGA * mh, dword msgnum);
dword _XPENTRY SqliteUidToMsgn(MSGA * mh, UMSGID umsgid, word type);
dword _XPENTRY SqliteGetHighWater(MSGA * mh);
sword _XPENTRY SqliteSetHighWater(MSGA * mh, dword hwm);
UMSGID _XPENTRY SqliteGetNextUid(HAREA mh);
dword _XPENTRY SqliteGetHash(HAREA mh, dword msgnum);

/* sq3_read.c */
dword sq3_resolve_msgnum(MSGA * mh, dword msgnum);
MSGH * _XPENTRY SqliteOpenMsg(MSGA * mh, word mode, dword msgnum);
sword _XPENTRY SqliteCloseMsg(MSGH * msgh);
dword _XPENTRY SqliteReadMsg(MSGH * msgh, XMSG * msg, dword offset, dword bytes,
                             byte * text, dword clen, byte * ctxt);
sword _XPENTRY SqliteSetCurPos(MSGH * msgh, dword pos);
dword _XPENTRY SqliteGetCurPos(MSGH * msgh);
dword _XPENTRY SqliteGetTextLen(MSGH * msgh);
dword _XPENTRY SqliteGetCtrlLen(MSGH * msgh);

/* sq3_write.c */
sword _XPENTRY SqliteWriteMsg(MSGH * msgh, word append, XMSG * msg, byte * text,
                              dword textlen, dword totlen, dword clen, byte * ctxt);
sword _XPENTRY SqliteKillMsg(MSGA * mh, dword msgnum);

/* sq3_xmsg.c */
void sq3_subf_init(SQ3SUBFIELDLIST * list);
void sq3_subf_free(SQ3SUBFIELDLIST * list);
int sq3_subf_add(SQ3SUBFIELDLIST * list, word lo_id, word hi_id, const byte * data, dword len);
int sq3_dup_blob(const byte * src, dword len, byte ** dst, dword * dst_len);
dword sq3_xmsg_attr_mask(int isecho);
int sq3_xmsg_to_msgh(struct _msgh * msgh, XMSG * msg);
void sq3_msgh_to_xmsg(struct _msgh * msgh, XMSG * msg);

/* sq3_subf.c */
int sq3_ctrl_to_subf(struct _msgh * msgh, dword clen, const byte * ctxt);
byte * sq3_delim_text(struct _msgh * msgh, const byte * text, dword textlen, dword * out_len);
int sq3_decode_subf(struct _msgh * msgh);

#endif /* HAS_SQLITE */

#endif /* __SQ3_INT_H__ */
