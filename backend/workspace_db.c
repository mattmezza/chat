#include "chat.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool key_valid(const char *key)
{
    return strlen(key)==10 && strspn(key,"0123456789abcdef")==10;
}

/* A new table needs an explicit review of its cascade or filtering rules.
 * Copying an unclassified table would risk leaking another workspace's data. */
static bool snapshot_schema_supported(sqlite3 *db)
{
    static const char *const tables[]={
        "account_mail_requests", "account_tokens", "activity", "audit", "bare_jobs", "bare_migrations", "bare_schedules", "bare_webhook_deliveries", "blob_gc", "bot_channels",
        "bots", "channel_bookmarks", "channel_members", "channel_reads", "channels", "digest_due",
        "files", "group_channels", "group_members", "hidden_dms", "hook_receipts", "integrations", "invitation_mail_links", "invitations",
        "link_cards", "link_gc", "live_user_versions", "live_workspace_versions", "meeting_remote_closures", "members", "message_links",
        "message_search", "messages", "organizations", "participants", "pinned_messages", "push_subscriptions",
        "reactions", "rooms", "saved", "scheduled_messages", "section_channels", "sections", "sessions",
        "sidebar_orders", "sign_in_limits", "signals", "signup_emails", "signup_links", "signup_rules", "slash_commands", "slash_responses", "thread_followers", "thread_reads",
        "user_groups", "user_preferences", "users", "workspace_placement", "workspace_profile_versions",
        "workspace_profiles", "workspaces", NULL,
    };
    sqlite3_stmt *s=sql(db,"SELECT name FROM pragma_table_list WHERE schema='main' AND "
                           "type IN ('table','virtual') AND name NOT GLOB 'sqlite_*'","");
    if (!s) return false;
    int rc;
    while ((rc=sqlite3_step(s))==SQLITE_ROW) {
        const char *name=col(s,0);
        const char *const *table=tables;
        while (*table && strcmp(*table,name)) ++table;
        if (!*table) {
            fprintf(stderr,"Workspace extraction does not recognize the table %s.\n",name);
            break;
        }
    }
    sqlite3_finalize(s);
    return rc==SQLITE_DONE;
}

bare_status workspace_db_check(app_state *app, const char *expected_key)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,false,&tx);
    if (!db) return BARE_IO;
    sqlite3_stmt *s=sql(db,"SELECT w.url_key,(SELECT count(*) FROM workspaces) FROM workspace_placement p "
                          "LEFT JOIN workspaces w ON w.id=p.workspace_id","");
    int rc=s ? sqlite3_step(s) : SQLITE_ERROR;
    app->dedicated_workspace=rc==SQLITE_ROW;
    bool valid=rc==SQLITE_DONE ? !expected_key : rc==SQLITE_ROW && sqlite3_column_int(s,1)==1 &&
        key_valid(col(s,0)) && (!expected_key || !strcmp(col(s,0),expected_key));
    sqlite3_finalize(s);
    db_end(tx,false);
    if (!valid) fputs("Workspace placement does not match this database or CHAT_WORKSPACE_KEY.\n",stderr);
    return valid ? BARE_OK : BARE_CONFLICT;
}

/* Preserve historical author IDs. Only current members and workspace bots
 * retain credentials and private profile fields in the new deployment. */
static bool keep_referenced_authors(sqlite3 *db)
{
    sqlite3_stmt *s=sql(db,"SELECT t.name,f.\"from\" FROM sqlite_schema t "
        "JOIN pragma_foreign_key_list(t.name) f WHERE t.type='table' AND f.\"table\"='users'","");
    if (!s) return false;
    int rc;
    while ((rc=sqlite3_step(s))==SQLITE_ROW) {
        char *insert=sqlite3_mprintf("INSERT OR IGNORE INTO retained_authors SELECT \"%w\" FROM \"%w\" "
            "WHERE \"%w\" IS NOT NULL",col(s,1),col(s,0),col(s,1));
        bool added=insert && run_sql(db,insert,"");
        sqlite3_free(insert);
        if (!added) break;
    }
    sqlite3_finalize(s);
    return rc==SQLITE_DONE;
}

static bool prune_scheduled_jobs(sqlite3 *db)
{
    return run_sql(db,"DELETE FROM bare_jobs WHERE kind='scheduled_message' AND NOT EXISTS "
                   "(SELECT 1 FROM scheduled_messages s WHERE s.id=CAST(bare_jobs.payload AS INTEGER) AND "
                   "(bare_jobs.payload=printf('%lld:%lld',s.id,s.generation) OR "
                   "(s.generation=1 AND bare_jobs.payload=printf('%lld',s.id))))","");
}

static bool prune_digest_jobs(sqlite3 *db)
{
    return run_sql(db,"DELETE FROM digest_due WHERE NOT EXISTS (SELECT 1 FROM activity a "
        "JOIN messages m ON m.id=a.message_id JOIN channels c ON c.id=m.channel_id "
        "WHERE a.user_id=digest_due.user_id AND c.workspace_id=digest_due.workspace_id AND a.read_at IS NULL)","") &&
        run_sql(db,"DELETE FROM bare_jobs WHERE kind='digest_mail' AND state IN ('pending','running') "
            "AND NOT EXISTS(SELECT 1 FROM digest_due WHERE mail_job_id=bare_jobs.id)","");
}

static bool scope_snapshot(sqlite3 *db, Id workspace)
{
    if (sqlite3_exec(db,"PRAGMA secure_delete=ON",NULL,NULL,NULL)!=SQLITE_OK ||
        !run_sql(db,"BEGIN IMMEDIATE","")) return false;
    bool pruned=run_sql(db,"DELETE FROM workspaces WHERE id<>?","i",workspace) &&
        run_sql(db,"DELETE FROM organizations WHERE id NOT IN (SELECT org_id FROM workspaces)","") &&
        run_sql(db,"CREATE TEMP TABLE active_accounts(id INTEGER PRIMARY KEY)","") &&
        run_sql(db,"INSERT INTO active_accounts SELECT user_id FROM members UNION SELECT user_id FROM bots","") &&
        run_sql(db,"DELETE FROM sessions","") && run_sql(db,"DELETE FROM sign_in_limits","") &&
        run_sql(db,"DELETE FROM account_tokens","") && run_sql(db,"DELETE FROM account_mail_requests","") &&
        run_sql(db,"DELETE FROM push_subscriptions","") && run_sql(db,"DELETE FROM slash_responses","") &&
        run_sql(db,"DELETE FROM activity WHERE user_id NOT IN (SELECT id FROM active_accounts)","") &&
        prune_digest_jobs(db) &&
        run_sql(db,"DELETE FROM saved WHERE user_id NOT IN (SELECT id FROM active_accounts)","") &&
        run_sql(db,"DELETE FROM thread_reads WHERE user_id NOT IN (SELECT id FROM active_accounts)","") &&
        run_sql(db,"DELETE FROM user_preferences WHERE user_id NOT IN (SELECT id FROM active_accounts)","") &&
        run_sql(db,"DELETE FROM live_user_versions","") &&
        run_sql(db,"UPDATE invitations SET mail_status='failed' WHERE mail_status='queued'","") &&
        prune_scheduled_jobs(db) &&
        /* Integration and message triggers already dropped other workspaces' webhook deliveries and files. */
        run_sql(db,"DELETE FROM bare_jobs WHERE state IN ('done','failed') OR NOT ("
                   "(kind='scheduled_message' AND EXISTS (SELECT 1 FROM scheduled_messages s "
                   "WHERE s.id=CAST(bare_jobs.payload AS INTEGER) AND s.state='pending')) OR "
                   "(kind='attachment_color' AND EXISTS (SELECT 1 FROM files f "
                   "WHERE f.id=CAST(bare_jobs.payload AS INTEGER) AND f.image_color IS NULL)) OR "
                   "(kind='bare_webhook_delivery' AND EXISTS (SELECT 1 FROM bare_webhook_deliveries d "
                   "WHERE d.id=bare_jobs.payload AND d.status='pending')))","") &&
        run_sql(db,"DELETE FROM bare_schedules","") &&
        run_sql(db,"UPDATE bare_jobs SET lease_until=0 WHERE state='running'","") &&
        run_sql(db,"DELETE FROM link_cards WHERE NOT EXISTS (SELECT 1 FROM message_links WHERE link_id=link_cards.id) "
                   "AND NOT EXISTS (SELECT 1 FROM channel_bookmarks WHERE link_id=link_cards.id)","") &&
        run_sql(db,"DELETE FROM meeting_remote_closures","") &&
        run_sql(db,"DELETE FROM signals","") &&
        run_sql(db,"UPDATE participants SET left_at=unixepoch() WHERE left_at IS NULL","") &&
        run_sql(db,"UPDATE rooms SET ended=coalesce(ended,unixepoch()),remote_closed=1,"
            "recording_by=NULL,recording_ticket=NULL,recording_until=0","") &&
        run_sql(db,"CREATE TEMP TABLE retained_authors(id INTEGER PRIMARY KEY)","") &&
        keep_referenced_authors(db) &&
        run_sql(db,"DELETE FROM users WHERE id NOT IN (SELECT id FROM active_accounts UNION SELECT id FROM retained_authors)","") &&
        run_sql(db,"UPDATE users SET email=lower(hex(randomblob(16)))||'@chat.invalid', password=NULL, issuer=NULL, subject=NULL, "
                   "status_text='',status_emoji='',status_until=NULL,presence='automatic',timezone='',timezone_manual=0, "
                   "job_title='',pronouns='',location='',bio='',status_snooze=0,avatar_key='',avatar_storage=0, "
                   "avatar_mime='',avatar_bytes=0,avatar_version=0 WHERE id NOT IN (SELECT id FROM active_accounts)","") &&
        /* Cascades above queue deletions on shared object storage. A copy must not inherit any of those. */
        run_sql(db,"DELETE FROM blob_gc","") &&
        run_sql(db,"INSERT INTO workspace_placement(singleton,workspace_id) VALUES(1,?) "
                   "ON CONFLICT(singleton) DO UPDATE SET workspace_id=excluded.workspace_id","i",workspace) &&
        run_sql(db,"INSERT INTO message_search(message_search) VALUES('rebuild')","") &&
        run_sql(db,"INSERT INTO message_search(message_search,rank) VALUES('integrity-check',1)","");
    if (pruned) pruned=run_sql(db,"COMMIT","");
    if (!pruned) run_sql(db,"ROLLBACK","");
    return pruned;
}

static bool scope_remainder(sqlite3 *db, Id workspace)
{
    if (!run_sql(db,"BEGIN IMMEDIATE","")) return false;
    /* Delete the workspace's metadata while retaining the original cleanup
     * queue. Both deployments may still need the original object versions. */
    bool ok=run_sql(db,"CREATE TEMP TABLE previous_gc AS SELECT * FROM blob_gc","") &&
        run_sql(db,"DELETE FROM workspaces WHERE id=?","i",workspace) &&
        run_sql(db,"DELETE FROM organizations WHERE id NOT IN (SELECT org_id FROM workspaces)","") &&
        prune_scheduled_jobs(db) &&
        prune_digest_jobs(db) &&
        run_sql(db,"DELETE FROM link_cards WHERE NOT EXISTS (SELECT 1 FROM message_links WHERE link_id=link_cards.id) "
                   "AND NOT EXISTS (SELECT 1 FROM channel_bookmarks WHERE link_id=link_cards.id)","") &&
        run_sql(db,"DELETE FROM blob_gc","") &&
        run_sql(db,"INSERT INTO blob_gc SELECT * FROM previous_gc","") &&
        run_sql(db,"INSERT INTO message_search(message_search) VALUES('rebuild')","") &&
        run_sql(db,"INSERT INTO message_search(message_search,rank) VALUES('integrity-check',1)","") &&
        run_sql(db,"COMMIT", "");
    if (!ok) run_sql(db,"ROLLBACK","");
    return ok;
}

static bool validate_snapshot(sqlite3 *db)
{
    sqlite3_stmt *s=sql(db,"PRAGMA foreign_key_check","");
    bool valid=s && sqlite3_step(s)==SQLITE_DONE;
    sqlite3_finalize(s);
    if (!valid) return false;
    s=sql(db,"PRAGMA integrity_check","");
    valid=s && sqlite3_step(s)==SQLITE_ROW && !strcmp(col(s,0),"ok") && sqlite3_step(s)==SQLITE_DONE;
    sqlite3_finalize(s);
    return valid;
}

/* The snapshot is a private copy made by bare_db_backup and deleted afterwards, with no bare_db. Pruning it needs
 * what bare's pool denies on purpose: transaction control, secure_delete, integrity checks and VACUUM. */
static sqlite3 *open_copy(const char *path)
{
    sqlite3 *db=NULL;
    if (sqlite3_open_v2(path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_NOMUTEX,NULL)!=SQLITE_OK ||
        sqlite3_exec(db,"PRAGMA foreign_keys=ON",NULL,NULL,NULL)!=SQLITE_OK) {
        sqlite3_close(db);
        return NULL;
    }
    return db;
}

bare_status workspace_db_snapshot(const app_state *source, const char *key, const char *destination, bool remainder)
{
    if (!key_valid(key) || !*destination) {
        fputs("Supply the workspace URL key and an output path.\n",stderr);
        return BARE_INVALID;
    }
    struct stat unused;
    if (!lstat(destination,&unused)) {
        fputs("The output path already exists. Choose a new path.\n",stderr);
        return BARE_CONFLICT;
    }
    if (errno!=ENOENT) return BARE_IO;
    const char *slash=strrchr(destination,'/');
    char *folder=sqlite3_mprintf("%.*s.chat-workspace-XXXXXX",slash?(int)(slash-destination+1):0,destination);
    if (!folder || !mkdtemp(folder)) {
        sqlite3_free(folder);
        return BARE_IO;
    }
    char *file=sqlite3_mprintf("%s/chat.db",folder);
    bare_status result=file ? bare_db_backup(source->db,file) : BARE_INTERNAL;
    if (result==BARE_OK) {
        sqlite3 *db=open_copy(file);
        Id workspace=db ? number(db,"SELECT id FROM workspaces WHERE url_key=?","s",key) : 0;
        if (!db) result=BARE_IO;
        else if (!workspace) {
            fputs("The source database does not contain that workspace key.\n",stderr);
            result=BARE_NOT_FOUND;
        } else if (remainder && number(db,"SELECT count(*) FROM workspaces","")<2) {
            fputs("A remainder database requires at least one workspace to stay behind.\n",stderr);
            result=BARE_CONFLICT;
        } else if (!snapshot_schema_supported(db) ||
                   !(remainder ? scope_remainder(db,workspace) : scope_snapshot(db,workspace)) ||
                   !run_sql(db,"VACUUM","") || !validate_snapshot(db)) {
            fputs("Workspace snapshot failed its extraction or validation checks.\n",stderr);
            result=BARE_IO;
        }
        sqlite3_close_v2(db);
        if (result==BARE_OK && link(file,destination)) result=errno==EEXIST ? BARE_CONFLICT : BARE_IO;
    }
    if (file) unlink(file);
    sqlite3_free(file);
    rmdir(folder);
    sqlite3_free(folder);
    return result;
}

bare_status workspace_db_objects(const app_state *app)
{
    bare_tx *tx;
    sqlite3 *db=db_begin(app,false,&tx);
    if (!db) return BARE_IO;
    sqlite3_stmt *s=sql(db,"SELECT storage,object_key,size FROM files WHERE storage IN (1,2) "
        "UNION SELECT avatar_storage,avatar_key,avatar_bytes FROM users WHERE avatar_key<>'' AND avatar_storage IN (1,2) "
        "UNION SELECT avatar_storage,avatar_key,avatar_bytes FROM workspace_profiles WHERE avatar_key<>'' AND avatar_storage IN (1,2) "
        "UNION SELECT icon_storage,icon_key,icon_bytes FROM workspaces WHERE icon_key<>'' AND icon_storage IN (1,2) "
        "ORDER BY 1,2", "");
    int rc=SQLITE_ERROR;
    if (s) while ((rc=sqlite3_step(s))==SQLITE_ROW) {
        const char *key=col(s,1);
        if (strlen(key)!=64 || strspn(key,"0123456789abcdef")!=64 ||
            printf("%s\t%s\t%lld\n", sqlite3_column_int(s,0)==1 ? "local" : "s3", key,
                   (Id)sqlite3_column_int64(s,2))<0) {
            rc=SQLITE_ERROR;
            break;
        }
    }
    sqlite3_finalize(s);
    db_end(tx,false);
    return rc==SQLITE_DONE && !fflush(stdout) ? BARE_OK : BARE_IO;
}
