/*
 *  SMAPI; Modified Squish MSGAPI
 *
 *  SQLite3 driver: area open/close, locking, UID mapping, highwater, hash.
 */

#include <stdlib.h>
#include <string.h>

#include <huskylib/compiler.h>
#include <huskylib/huskylib.h>
#define DLLEXPORT
#include <huskylib/huskyext.h>

#include "sq3_int.h"

#ifdef HAS_SQLITE

static SQLITEBASE * sq3_open_list = NULL;

static struct _apifuncs sq3_funcs = {
    SqliteCloseArea,    SqliteOpenMsg,      SqliteCloseMsg,     SqliteReadMsg,
    SqliteWriteMsg,     SqliteKillMsg,      SqliteLock,         SqliteUnlock,
    SqliteSetCurPos,    SqliteGetCurPos,    SqliteMsgnToUid,    SqliteUidToMsgn,
    SqliteGetHighWater, SqliteSetHighWater, SqliteGetTextLen,   SqliteGetCtrlLen,
    SqliteGetNextUid,   SqliteGetHash
};

MSGA * MSGAPI SqliteOpenArea(byte * name, word mode, word type)
{
    MSGA * mh;
    SQLITEBASE * sb;

    if(!name || !*name)
    {
        msgapierr = MERR_BADNAME;
        return NULL;
    }

    mh = (MSGA *)palloc(sizeof(MSGA));
    if(!mh)
    {
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    memset(mh, 0, sizeof(MSGA));
    mh->id      = MSGAPI_ID;
    mh->len     = sizeof(MSGA);
    mh->type    = MSGTYPE_SQLITE;
    mh->sz_xmsg = sizeof(XMSG);
    mh->isecho  = (type & MSGTYPE_NOTH) ? SQ3_NOTH : ((type & MSGTYPE_ECHO) ? TRUE : FALSE);
    mh->api     = (struct _apifuncs *)palloc(sizeof(struct _apifuncs));
    sb          = (SQLITEBASE *)palloc(sizeof(SQLITEBASE));

    if(!mh->api || !sb)
    {
        pfree(mh->api);
        pfree(sb);
        pfree(mh);
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    memset(sb, 0, sizeof(SQLITEBASE));
    *mh->api      = sq3_funcs;
    mh->apidata   = sb;
    sb->mh        = mh;
    sb->base_name = (char *)palloc(strlen((char *)name) + 1);

    if(!sb->base_name)
    {
        pfree(mh->api);
        pfree(sb);
        pfree(mh);
        msgapierr = MERR_NOMEM;
        return NULL;
    }

    strcpy(sb->base_name, (char *)name);

    if(sq3_open_db(sb, &mode) != 0 || sq3_refresh_active_uids(mh, 1) != 0)
    {
        sq3_close_db(sb);
        pfree(sb->active_uids);
        pfree(sb->base_name);
        pfree(mh->api);
        pfree(sb);
        pfree(mh);
        return NULL;
    }

    sb->next      = sq3_open_list;
    sq3_open_list = sb;
    msgapierr     = MERR_NONE;
    return mh;
}

sword _XPENTRY SqliteCloseArea(MSGA * mh)
{
    SQLITEBASE * sb;
    SQLITEBASE ** pp;

    if(InvalidMh(mh))
    {
        return -1;
    }

    sb = Sqd(mh);

    if(sb->msgs_open)
    {
        msgapierr = MERR_EOPEN;
        return -1;
    }

    if(mh->locked)
    {
        if(SqliteUnlock(mh) != 0)
        {
            return -1;
        }
    }
    else if(sb->dirty || sb->highwater_mark != mh->high_water)
    {
        int save_rc;

        if(sq3_begin_immediate(sb) != 0)
        {
            return -1;
        }

        if(!sb->dirty)
        {
            save_rc = sq3_update_hwm_only(sb, mh->high_water);
        }
        else if(sq3_load_meta(sb) != 0)
        {
            save_rc = -1;
        }
        else
        {
            sb->highwater_mark = mh->high_water;
            save_rc            = sq3_save_meta(sb, 1);
        }

        if(save_rc != 0 || sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        sb->highwater_mark = mh->high_water;
        sb->dirty          = 0;
    }

    for(pp = &sq3_open_list; *pp; pp = &(*pp)->next)
    {
        if(*pp == sb)
        {
            *pp = sb->next;
            break;
        }
    }

    sq3_close_db(sb);
    pfree(sb->active_uids);
    pfree(sb->base_name);
    pfree(mh->api);
    pfree(sb);
    mh->id = 0L;
    memset(mh, 0, sizeof(MSGA));
    pfree(mh);
    msgapierr = MERR_NONE;
    return 0;
}

int SqliteCloseOpenAreas(void)
{
    SQLITEBASE * broken = NULL;
    SQLITEBASE ** tail  = &broken;
    int had_broken      = 0;

    while(sq3_open_list)
    {
        SQLITEBASE * cur = sq3_open_list;

        if(SqliteCloseArea(cur->mh) == -1)
        {
            sq3_open_list = cur->next;
            cur->next     = NULL;
            *tail         = cur;
            tail          = &cur->next;
            had_broken    = 1;
        }
    }

    sq3_open_list = broken;
    return had_broken ? -1 : 0;
}

sword _XPENTRY SqliteLock(MSGA * mh)
{
    SQLITEBASE * sb;

    if(InvalidMh(mh))
    {
        return -1;
    }

    if(mh->locked)
    {
        return 0;
    }

    sb = Sqd(mh);

    if(sq3_begin_immediate(sb) != 0)
    {
        return -1;
    }

    if(sq3_refresh_active_uids(mh, 0) != 0)
    {
        sq3_rollback(sb);
        return -1;
    }

    sb->dirty  = 0;
    mh->locked = TRUE;
    msgapierr  = MERR_NONE;
    return 0;
}

sword _XPENTRY SqliteUnlock(MSGA * mh)
{
    SQLITEBASE * sb;

    if(InvalidMh(mh))
    {
        return -1;
    }

    if(!mh->locked)
    {
        return -1;
    }

    sb = Sqd(mh);

    if(sb->dirty || sb->highwater_mark != mh->high_water)
    {
        sb->highwater_mark = mh->high_water;

        if(sq3_save_meta(sb, 1) != 0)
        {
            sq3_rollback(sb);
            mh->locked = FALSE;
            return -1;
        }

        sb->cached_mod_counter = sb->mod_counter;
        sb->dirty              = 0;
    }

    if(sq3_commit(sb) != 0)
    {
        sq3_rollback(sb);
        mh->locked = FALSE;
        return -1;
    }

    mh->locked = FALSE;
    msgapierr  = MERR_NONE;
    return 0;
}

UMSGID _XPENTRY SqliteMsgnToUid(MSGA * mh, dword msgnum)
{
    SQLITEBASE * sb;

    if(InvalidMh(mh))
    {
        return (UMSGID)-1;
    }

    msgapierr = MERR_NONE;

    if(msgnum == 0)
    {
        return (UMSGID)0;
    }

    sb = Sqd(mh);
    return (msgnum > mh->num_msg || !sb->active_uids) ?
           (UMSGID)-1 : (UMSGID)sb->active_uids[msgnum - 1];
}

dword _XPENTRY SqliteUidToMsgn(MSGA * mh, UMSGID umsgid, word type)
{
    SQLITEBASE * sb;
    dword lo, hi, mid;

    if(InvalidMh(mh))
    {
        return (dword)-1L;
    }

    msgapierr = MERR_NONE;

    if(umsgid == 0 || mh->num_msg == 0)
    {
        return 0;
    }

    sb = Sqd(mh);

    if(!sb->active_uids || sb->active_msgs == 0)
    {
        return 0;
    }

    lo = 0;
    hi = min(mh->num_msg, sb->active_msgs);

    while(lo < hi)
    {
        dword uid;

        mid = lo + (hi - lo) / 2;
        uid = sb->active_uids[mid];

        if(uid == umsgid)
        {
            return mid + 1;
        }
        else if(uid < umsgid)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }

    if(type == UID_EXACT)
    {
        return 0;
    }

    if(type == UID_PREV)
    {
        return lo;
    }

    return (lo < mh->num_msg) ? (lo + 1) : mh->num_msg;
}

dword _XPENTRY SqliteGetHighWater(MSGA * mh)
{
    return InvalidMh(mh) ? (dword)-1L : SqliteUidToMsgn(mh, mh->high_water, UID_PREV);
}

sword _XPENTRY SqliteSetHighWater(MSGA * mh, dword hwm)
{
    SQLITEBASE * sb;
    UMSGID uid;
    int did_txn;

    if(InvalidMh(mh))
    {
        return -1;
    }

    sb = Sqd(mh);

    if(sq3_begin_write_txn(mh, &did_txn) != 0)
    {
        return -1;
    }

    if(hwm > mh->num_msg)
    {
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_NOENT;
        return -1;
    }

    uid = (hwm == 0) ? 0 : SqliteMsgnToUid(mh, hwm);

    if(uid == (UMSGID)-1)
    {
        if(did_txn) sq3_rollback(sb);
        msgapierr = MERR_NOENT;
        return -1;
    }

    if(did_txn)
    {
        if(sq3_update_hwm_only(sb, uid) != 0 || sq3_commit(sb) != 0)
        {
            sq3_rollback(sb);
            return -1;
        }

        mh->high_water         = uid;
        sb->highwater_mark     = uid;
        sb->mod_counter++;
        sb->cached_mod_counter = sb->mod_counter;
    }
    else
    {
        mh->high_water     = uid;
        sb->highwater_mark = uid;
        sb->dirty          = 1;
    }

    msgapierr = MERR_NONE;
    return 0;
}

UMSGID _XPENTRY SqliteGetNextUid(HAREA ha)
{
    SQLITEBASE * sb;

    if(InvalidMh(ha))
    {
        return 0L;
    }

    if(!ha->locked)
    {
        msgapierr = MERR_NOLOCK;
        return 0L;
    }

    sb        = Sqd(ha);
    msgapierr = MERR_NONE;
    return (sb->max_msg_num < sb->base_msg_num) ? sb->base_msg_num : (sb->max_msg_num + 1);
}

dword _XPENTRY SqliteGetHash(HAREA mh, dword msgnum)
{
    XMSG xmsg;
    HMSG msgh;
    dword rc = 0L;

    msgh = SqliteOpenMsg(mh, MOPEN_READ, msgnum);

    if(!msgh)
    {
        return 0L;
    }

    if(SqliteReadMsg(msgh, &xmsg, 0L, 0L, NULL, 0L, NULL) != (dword)-1L)
    {
        rc = SquishHash(xmsg.to) | ((xmsg.attr & MSGREAD) ? 0x80000000UL : 0UL);
    }

    SqliteCloseMsg(msgh);
    msgapierr = MERR_NONE;
    return rc;
}

#else
extern int sq3_area_sqlite_disabled(void);
#endif /* HAS_SQLITE */
